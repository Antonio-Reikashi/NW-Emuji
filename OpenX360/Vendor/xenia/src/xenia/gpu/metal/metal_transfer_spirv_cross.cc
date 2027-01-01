/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/gpu/metal/metal_transfer_spirv_cross.h"

#include <TargetConditionals.h>

#include <exception>

#include "spirv_msl.hpp"
#include "xenia/gpu/metal/metal_pipeline_compiler.h"

namespace xe {
namespace gpu {
namespace metal {

static MTL::Function* CompileInternalMsl(MTL::Device* device,
                                         const std::vector<uint32_t>& spirv,
                                         spv::ExecutionModel stage,
                                         std::string* error_out) {
  const bool compute = stage == spv::ExecutionModelGLCompute;
  if (!device || spirv.empty()) {
    *error_out = "Missing Metal device or SPIR-V module";
    return nullptr;
  }
  std::string msl_source;
  std::string entry_point_name;
  try {
    spirv_cross::CompilerMSL compiler(spirv.data(), spirv.size());
    spirv_cross::CompilerMSL::Options options = compiler.get_msl_options();
#if TARGET_OS_IPHONE
    options.platform = spirv_cross::CompilerMSL::Options::iOS;
#else
    options.platform = spirv_cross::CompilerMSL::Options::macOS;
#endif
    // Stencil reference output needs 2.1; the guest MSL path uses 2.4.
    options.msl_version =
        spirv_cross::CompilerMSL::Options::make_msl_version(2, 4);
    options.argument_buffers = false;
    compiler.set_msl_options(options);
    if (compute) {
      const EdramDumpShaderOptions layout;
      spirv_cross::MSLResourceBinding dest = {};
      dest.stage = stage;
      dest.desc_set = layout.descriptor_set_dest;
      dest.binding = 0;
      dest.msl_buffer = kDumpDestination;
      compiler.add_msl_resource_binding(dest);
      spirv_cross::MSLResourceBinding texture = {};
      texture.stage = stage;
      texture.desc_set = layout.descriptor_set_dest;
      texture.binding = 1;
      texture.msl_texture = kDumpResolveTexture;
      compiler.add_msl_resource_binding(texture);
      texture.binding = 2;
      texture.msl_texture = kDumpResolveTextureRaw;
      compiler.add_msl_resource_binding(texture);
      for (uint32_t i = 0; i < 2; ++i) {
        spirv_cross::MSLResourceBinding image = {};
        image.stage = stage;
        image.desc_set = layout.descriptor_set_source;
        image.binding = i;
        image.msl_texture = i ? kDumpStencil : kDumpSource;
        compiler.add_msl_resource_binding(image);
      }
    } else {
      for (uint32_t set = 0; set < kTransferDescriptorSetCount; ++set) {
        for (uint32_t binding = 0; binding < kTransferBindingsPerSet;
             ++binding) {
          spirv_cross::MSLResourceBinding resource_binding = {};
          resource_binding.stage = stage;
          resource_binding.desc_set = set;
          resource_binding.binding = binding;
          // The host depth source is the only buffer, and it declares the
          // lowest descriptor set, so it is always set 0 binding 0.
          resource_binding.msl_buffer = kTransferMslHostDepthBufferIndex;
          resource_binding.msl_texture = TransferMslTextureIndex(set, binding);
          compiler.add_msl_resource_binding(resource_binding);
        }
      }
    }
    {
      spirv_cross::MSLResourceBinding resource_binding = {};
      resource_binding.stage = stage;
      resource_binding.desc_set = spirv_cross::kPushConstDescSet;
      resource_binding.binding = spirv_cross::kPushConstBinding;
      resource_binding.msl_buffer =
          compute ? kDumpConstants : kTransferMslPushConstantBufferIndex;
      compiler.add_msl_resource_binding(resource_binding);
    }
    msl_source = compiler.compile();
    entry_point_name = compiler.get_cleansed_entry_point_name("main", stage);
  } catch (const std::exception& e) {
    *error_out = std::string("SPIRV-Cross: ") + e.what();
    return nullptr;
  }

  NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
  NS::Error* error = nullptr;
  MTL::CompileOptions* compile_options = MTL::CompileOptions::alloc()->init();
  compile_options->setFastMathEnabled(!compute);
  compile_options->setLanguageVersion(MTL::LanguageVersion2_4);
  MTL::Library* library = metal_compile::Library(
      device, NS::String::string(msl_source.c_str(), NS::UTF8StringEncoding),
      compile_options, &error);
  compile_options->release();
  MTL::Function* function = nullptr;
  if (!library) {
    *error_out = error && error->localizedDescription()
                     ? error->localizedDescription()->utf8String()
                     : "unknown Metal compiler error";
  } else {
    function = library->newFunction(
        NS::String::string(entry_point_name.c_str(), NS::UTF8StringEncoding));
    if (!function) {
      *error_out = "no function named " + entry_point_name;
    }
    library->release();
  }
  pool->release();
  return function;
}

MTL::Function* CompileTransferFragmentFunctionMsl(
    MTL::Device* device, const std::vector<uint32_t>& spirv,
    std::string* error_out) {
  return CompileInternalMsl(device, spirv, spv::ExecutionModelFragment,
                            error_out);
}

MTL::ComputePipelineState* CreateEdramDumpPipelineMsl(
    MTL::Device* device, const std::vector<uint32_t>& spirv,
    std::string* error_out, metal_compile::Compiler* compiler) {
  MTL::Function* function = CompileInternalMsl(
      device, spirv, spv::ExecutionModelGLCompute, error_out);
  if (!function) {
    return nullptr;
  }
  NS::Error* error = nullptr;
  metal_compile::Compiler standalone;
  MTL::ComputePipelineState* pipeline =
      (compiler ? *compiler : standalone).Compute(device, function, &error);
  function->release();
  if (!pipeline) {
    *error_out = error && error->localizedDescription()
                     ? error->localizedDescription()->utf8String()
                     : "Failed to create EDRAM pipeline";
  }
  return pipeline;
}

}  // namespace metal
}  // namespace gpu
}  // namespace xe
