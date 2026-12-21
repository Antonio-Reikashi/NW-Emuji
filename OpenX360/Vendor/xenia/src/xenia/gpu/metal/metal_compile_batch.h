#pragma once
#include <Foundation/Foundation.hpp>
#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

namespace metal_compile {

class Batch {
 public:
  void Add(std::function<void()> job) { jobs_.push_back(std::move(job)); }

  void Run() {
    std::atomic_size_t next{};
    auto worker = [&] {
      for (;;) {
        const size_t index = next.fetch_add(1, std::memory_order_relaxed);
        if (index >= jobs_.size()) break;
        auto* pool = NS::AutoreleasePool::alloc()->init();
        jobs_[index]();
        pool->release();
      }
    };
    const auto count = std::min<size_t>(
        jobs_.size(), std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
    std::vector<std::thread> threads;
    for (size_t i = 1; i < count; ++i) threads.emplace_back(worker);
    worker();
    for (auto& t : threads) t.join();
    jobs_.clear();
  }

 private:
  std::vector<std::function<void()>> jobs_;
};

}
