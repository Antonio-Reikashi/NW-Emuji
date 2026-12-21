#ifndef XENIA_GPU_METAL_METAL_PIPELINE_COMPILER_H_
#define XENIA_GPU_METAL_METAL_PIPELINE_COMPILER_H_

#include <TargetConditionals.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <Metal/Metal.hpp>
#include "xenia/gpu/metal/metal_blend_cache.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace metal_compile {

template <typename T, typename Start>
T* Await(Start start, NS::Error** error) {
  struct Result {
    T* value;
    NS::Error* error;
  };
  auto promise = std::make_shared<std::promise<Result>>();
  auto future = promise->get_future();
  start([promise](T* value, NS::Error* failure) {
    promise->set_value({value ? value->retain() : nullptr,
                        failure ? failure->retain() : nullptr});
  });
  auto result = future.get();
  if (error) {
    *error = result.error ? result.error->autorelease() : nullptr;
  } else if (result.error) {
    result.error->release();
  }
  return result.value;
}

inline MTL::Library* Library(MTL::Device* device, const NS::String* source,
                             const MTL::CompileOptions* options,
                             NS::Error** error) {
  return Await<MTL::Library>(
      [&](auto done) {
        device->newLibrary(
            source, options,
            MTL::NewLibraryCompletionHandlerFunction(std::move(done)));
      },
      error);
}

class Compiler {
 public:
  Compiler() = default;
  Compiler(const Compiler&) = delete;
  Compiler& operator=(const Compiler&) = delete;
  ~Compiler() { Close(); }

  struct Stats {
    std::atomic_uint64_t hits{}, built{}, added{}, saved{}, failures{};
    std::atomic_uint64_t hit_ns{}, build_ns{};
  } stats;

  void Open(MTL::Device* device, const std::filesystem::path& directory,
            std::string version) {
    Close();
    stats.hits = stats.built = stats.added = stats.saved = stats.failures = 0;
    stats.hit_ns = stats.build_ns = 0;
#if TARGET_OS_SIMULATOR
    return;
#endif
    if (!device || directory.empty()) return;
    device_ = NS::RetainPtr(device);
    disabled_ = false;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
      ++stats.failures;
      return;
    }
    version += TARGET_OS_SIMULATOR ? "-sim" : "-native";
    version += "-" + std::to_string(device->registryID());
    if (auto* name = device->name())
      version.append("-").append(name->utf8String());
    for (auto key : {"kern.osversion", "hw.machine"}) {
      char data[256] = {};
      size_t size = sizeof(data);
      if (sysctlbyname(key, data, &size, nullptr, 0) != 0 || !size) return;
      version.append("-").append(data, size);
    }
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : version) hash = (hash ^ c) * 1099511628211ull;
    auto root = directory / std::to_string(hash);
    std::filesystem::create_directories(root, ec);
    if (ec) {
      ++stats.failures;
      return;
    }
    std::vector<NS::SharedPtr<MTL::BinaryArchive>> archives;
    std::vector<const NS::Object*> objects;
    std::filesystem::directory_iterator it(root, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      const auto& file = it->path();
      if (file.extension() != ".metallib" ||
          !file.filename().string().starts_with("pipelines-"))
        continue;
      auto archive = NS::TransferPtr(NewArchive(&file));
      if (archive) {
        objects.push_back(archive.get());
        archives.push_back(std::move(archive));
      } else {
        ++stats.failures;
        std::error_code ignored;
        std::filesystem::rename(file, file.string() + ".invalid", ignored);
      }
    }
    if (!objects.empty()) {
      readers_ = NS::TransferPtr(
          NS::Array::alloc()->init(objects.data(), objects.size()));
    }
    root_ = root;
    closing_ = false;
    writer_ = std::thread([this] { WriteArchives(); });
  }

  void Close() {
    if (writer_.joinable()) {
      {
        std::lock_guard lock(mutex_);
        closing_ = true;
      }
      changed_.notify_one();
      writer_.join();
    }
    blend_cache_.Clear();
    readers_.reset();
    device_.reset();
  }

  MTL::RenderPipelineState* Render(MTL::Device* device,
                                   MTL::RenderPipelineDescriptor* desc,
                                   NS::Error** error,
                                   MTL::Library* vertex = nullptr,
                                   MTL::Library* fragment = nullptr) {
    return Build<MTL::RenderPipelineState>(
        desc, error, [device, desc](MTL::PipelineOption options, auto done) {
          device->newRenderPipelineState(
              desc, options,
              MTL::
                  NewRenderPipelineStateWithReflectionCompletionHandlerFunction(
                      [done](auto* value, auto*, auto* failure) {
                        done(value, failure);
                      }));
        }, vertex, fragment);
  }

  MTL::ComputePipelineState* Compute(MTL::Device* device,
                                     MTL::Function* function,
                                     NS::Error** error) {
    auto desc =
        NS::TransferPtr(MTL::ComputePipelineDescriptor::alloc()->init());
    desc->setComputeFunction(function);
    return Build<MTL::ComputePipelineState>(
        desc.get(), error,
        [device, &desc](MTL::PipelineOption options, auto done) {
          device->newComputePipelineState(
              desc.get(), options,
              MTL::
                  NewComputePipelineStateWithReflectionCompletionHandlerFunction(
                      [done](auto* value, auto*, auto* failure) {
                        done(value, failure);
                      }));
        });
  }

 private:
  BlendCache blend_cache_;
  using Clock = std::chrono::steady_clock;
  struct Job {
    NS::SharedPtr<MTL::RenderPipelineDescriptor> render;
    NS::SharedPtr<MTL::ComputePipelineDescriptor> compute;
  };

  static NS::URL* Url(const std::filesystem::path& path) {
    return NS::URL::fileURLWithPath(
        NS::String::string(path.c_str(), NS::UTF8StringEncoding));
  }

  MTL::BinaryArchive* NewArchive(const std::filesystem::path* file) const {
    auto desc = NS::TransferPtr(MTL::BinaryArchiveDescriptor::alloc()->init());
    if (file) desc->setUrl(Url(*file));
    NS::Error* error = nullptr;
    return device_->newBinaryArchive(desc.get(), &error);
  }

  template <typename State, typename Desc, typename Start>
  State* Build(Desc* desc, NS::Error** error, Start start,
               MTL::Library* vertex = nullptr, MTL::Library* fragment = nullptr) {
    auto begin = Clock::now();
    if (readers_) {
      desc->setBinaryArchives(readers_.get());
      NS::Error* probe_error = nullptr;
      State* state = nullptr;
      if constexpr (std::is_same_v<Desc, MTL::RenderPipelineDescriptor>) {
        state = device_->newRenderPipelineState(
            desc, MTL::PipelineOptionFailOnBinaryArchiveMiss, nullptr,
            &probe_error);
      } else {
        state = device_->newComputePipelineState(
            desc, MTL::PipelineOptionFailOnBinaryArchiveMiss, nullptr,
            &probe_error);
      }
      desc->setBinaryArchives(nullptr);
      if (state) {
        if (error) *error = nullptr;
        ++stats.hits;
        stats.hit_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                            Clock::now() - begin)
                            .count();
        return state;
      }
    }
    State* state = nullptr;
    if constexpr (std::is_same_v<Desc, MTL::RenderPipelineDescriptor>) {
      if (vertex && fragment) {
        state = blend_cache_.Try(vertex->device(), desc, vertex, fragment);
        if (state && error) *error = nullptr;
      }
    }
    if (!state) {
      state = Await<State>(
          [&](auto done) { start(MTL::PipelineOptionNone, std::move(done)); },
          error);
    }
    if (!state) return nullptr;
    ++stats.built;
    stats.build_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                          Clock::now() - begin)
                          .count();
    if (writer_.joinable() && !disabled_.load(std::memory_order_relaxed)) {
      Job job;
      if constexpr (std::is_same_v<Desc, MTL::RenderPipelineDescriptor>) {
        job.render = NS::TransferPtr(desc->copy());
      } else {
        job.compute = NS::TransferPtr(desc->copy());
      }
      {
        std::lock_guard lock(mutex_);
        if (!disabled_.load(std::memory_order_relaxed)) {
          jobs_.push_back(std::move(job));
        }
      }
      changed_.notify_one();
    }
    return state;
  }

  bool Save(MTL::BinaryArchive* archive) {
    const auto path = root_ / ("pipelines-" + std::to_string(getpid()) + "-" +
                               std::to_string(Clock::now().time_since_epoch().count()) +
                               ".metallib");
    auto tmp = path;
    tmp += "." + std::to_string(getpid()) + "." +
           std::to_string(reinterpret_cast<uintptr_t>(this)) + ".tmp";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    NS::Error* error = nullptr;
    if (archive->serializeToURL(Url(tmp), &error) &&
        std::rename(tmp.c_str(), path.c_str()) == 0) {
      ++stats.saved;
      return true;
    }
    std::filesystem::remove(tmp, ec);
    ++stats.failures;
    return false;
  }

  void WriteArchives() {
    auto* outer = NS::AutoreleasePool::alloc()->init();
    auto archive = NS::TransferPtr(NewArchive(nullptr));
    if (!archive) {
      std::lock_guard lock(mutex_);
      disabled_ = true;
      jobs_.clear();
      ++stats.failures;
    }
    auto saved = Clock::now();
    bool dirty = false;
    while (archive) {
      Job job;
      bool flush = false;
      {
        std::unique_lock lock(mutex_);
        auto ready = [&] { return closing_ || !jobs_.empty(); };
        if (dirty) {
          changed_.wait_for(lock, std::chrono::seconds(2), ready);
        } else {
          changed_.wait(lock, ready);
        }
        if (closing_ && jobs_.empty()) break;
        if (jobs_.empty()) {
          flush = true;
        } else {
          job = std::move(jobs_.front());
          jobs_.pop_front();
        }
      }
      auto* pool = NS::AutoreleasePool::alloc()->init();
      if (!flush) {
        NS::Error* error = nullptr;
        bool ok = job.render ? archive->addRenderPipelineFunctions(
                                   job.render.get(), &error)
                             : archive->addComputePipelineFunctions(
                                   job.compute.get(), &error);
        if (ok) {
          dirty = true;
          ++stats.added;
        } else {
          ++stats.failures;
        }
      }
      if (dirty &&
          (flush || Clock::now() - saved >= std::chrono::seconds(30))) {
        Save(archive.get());
        dirty = false;
        saved = Clock::now();
        archive = NS::TransferPtr(NewArchive(nullptr));
        if (!archive) {
          std::lock_guard lock(mutex_);
          disabled_ = true;
          jobs_.clear();
          ++stats.failures;
        }
      }
      job = {};
      pool->release();
    }
    if (dirty) Save(archive.get());
    archive.reset();
    outer->release();
  }

  NS::SharedPtr<MTL::Device> device_;
  NS::SharedPtr<NS::Array> readers_;
  std::filesystem::path root_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<Job> jobs_;
  bool closing_ = false;
  std::atomic_bool disabled_{false};
  std::thread writer_;
};

}
#endif
