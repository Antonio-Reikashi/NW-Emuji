#pragma once
#include <TargetConditionals.h>
#include <Metal/Metal.hpp>
#include <algorithm>
#include <array>
#include <mutex>

namespace metal_compile {

inline size_t CompileWorkers(size_t normal, size_t logical, size_t device) {
  return std::max(normal, std::min({logical, device, size_t(8)}));
}

class BlendCache {
 public:
  MTL::RenderPipelineState* Try(MTL::Device* gpu, MTL::RenderPipelineDescriptor* src,
                                MTL::Library* vertex, MTL::Library* fragment) {
#if !TARGET_OS_SIMULATOR
    if (!vertex || !fragment || !src->vertexFunction() || !src->fragmentFunction() ||
        !src->isRasterizationEnabled() || src->rasterSampleCount() != 1 ||
        src->isAlphaToCoverageEnabled() || src->isAlphaToOneEnabled()) return nullptr;
    if (__builtin_available(macOS 26.0, iOS 26.0, *)) {
      if (!gpu->supportsFamily(MTL::GPUFamilyMetal4)) return nullptr;
      if (auto* inputs = src->vertexDescriptor()) {
        for (unsigned i = 0; i < 31; ++i)
          if (inputs->attributes()->object(i)->format() != MTL::VertexFormatInvalid)
            return nullptr;
      }
      auto* colors = src->colorAttachments();
      for (unsigned i = 1; i < 4; ++i)
        if (colors->object(i)->pixelFormat() != MTL::PixelFormatInvalid) return nullptr;
      auto* color = colors->object(0);
      if (color->writeMask() != MTL::ColorWriteMaskAll) return nullptr;
      switch (color->pixelFormat()) {
        case MTL::PixelFormatRGBA8Unorm:
        case MTL::PixelFormatRGBA8Unorm_sRGB:
        case MTL::PixelFormatBGRA8Unorm:
        case MTL::PixelFormatBGRA8Unorm_sRGB:
        case MTL::PixelFormatRGBA16Float: break;
        default: return nullptr;
      }
      NS::SharedPtr<MTL4::Compiler> compiler;
      NS::SharedPtr<MTL::RenderPipelineState> base;
      {
        std::lock_guard lock(mutex_);
        compiler = compiler_;
        for (auto& item : entries_) {
          if (item.vs.get() == src->vertexFunction() &&
              item.fs.get() == src->fragmentFunction() &&
              item.format == color->pixelFormat()) {
            base = item.state;
            break;
          }
        }
      }
      NS::Error* error = nullptr;
      if (!compiler) {
        auto setup = NS::TransferPtr(MTL4::CompilerDescriptor::alloc()->init());
        compiler = NS::TransferPtr(gpu->newCompiler(setup.get(), &error));
        if (!compiler) return nullptr;
        std::lock_guard lock(mutex_);
        if (!compiler_) compiler_ = compiler;
        compiler = compiler_;
      }
      auto desc = NS::TransferPtr(MTL4::RenderPipelineDescriptor::alloc()->init());
      auto* target = desc->colorAttachments()->object(0);
      target->setPixelFormat(color->pixelFormat());
      target->setWriteMask(color->writeMask());
      if (!base) {
        auto v = NS::TransferPtr(MTL4::LibraryFunctionDescriptor::alloc()->init());
        auto f = NS::TransferPtr(MTL4::LibraryFunctionDescriptor::alloc()->init());
        v->setLibrary(vertex);
        v->setName(src->vertexFunction()->name());
        f->setLibrary(fragment);
        f->setName(src->fragmentFunction()->name());
        desc->setVertexFunctionDescriptor(v.get());
        desc->setFragmentFunctionDescriptor(f.get());
        target->setBlendingState(MTL4::BlendStateUnspecialized);
        base = NS::TransferPtr(compiler->newRenderPipelineState(desc.get(), nullptr, &error));
        if (!base) return nullptr;
        std::lock_guard lock(mutex_);
        entries_[next_++ % entries_.size()] = {
            NS::RetainPtr(src->vertexFunction()), NS::RetainPtr(src->fragmentFunction()),
            color->pixelFormat(), base};
      }
      target->setBlendingState(color->isBlendingEnabled() ? MTL4::BlendStateEnabled
                                                          : MTL4::BlendStateDisabled);
      target->setSourceRGBBlendFactor(color->sourceRGBBlendFactor());
      target->setDestinationRGBBlendFactor(color->destinationRGBBlendFactor());
      target->setRgbBlendOperation(color->rgbBlendOperation());
      target->setSourceAlphaBlendFactor(color->sourceAlphaBlendFactor());
      target->setDestinationAlphaBlendFactor(color->destinationAlphaBlendFactor());
      target->setAlphaBlendOperation(color->alphaBlendOperation());
      return compiler->newRenderPipelineStateBySpecialization(desc.get(), base.get(), &error);
    }
#endif
    return nullptr;
  }

  void Clear() {
#if !TARGET_OS_SIMULATOR
    std::lock_guard lock(mutex_);
    entries_ = {};
    compiler_.reset();
    next_ = 0;
#endif
  }

 private:
#if !TARGET_OS_SIMULATOR
  struct Base {
    NS::SharedPtr<MTL::Function> vs, fs;
    MTL::PixelFormat format{};
    NS::SharedPtr<MTL::RenderPipelineState> state;
  };
  std::mutex mutex_;
  NS::SharedPtr<MTL4::Compiler> compiler_;
  std::array<Base, 64> entries_{};
  size_t next_ = 0;
#endif
};

}
