// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <NWGraphicsKeyFile.h>
#include <util/hash.h>
#include <vulkan/vulkan.hpp>
#include <algorithm>
#include <bit>
#include <string>
#include <array>
#include <functional>
#include <cmath>
namespace renderer::vulkan {
// SPDX-License-Identifier: GPL-3.0-or-later
using nwvita::graphics::Bytes;
using nwvita::graphics::Writer;
using nwvita::graphics::Reader;
template<class T> static void warm_put(Writer &w,T v) {
    if constexpr(std::is_same_v<T,float>) w.u32(std::bit_cast<uint32_t>(v));
    else w.u32(static_cast<uint32_t>(v));
}
template<class T> static void warm_get(Reader &r,T &v) {
    if constexpr(std::is_same_v<T,float>) v=std::bit_cast<float>(r.u32());
    else v=static_cast<T>(r.u32());
}
static void warm_put(Writer &w,const vk::VertexInputBindingDescription &v) {warm_put(w,v.binding);warm_put(w,v.stride);warm_put(w,v.inputRate);}
static void warm_get(Reader &r,vk::VertexInputBindingDescription &v) {warm_get(r,v.binding);warm_get(r,v.stride);warm_get(r,v.inputRate);}
static void warm_put(Writer &w,const vk::VertexInputAttributeDescription &v) {warm_put(w,v.location);warm_put(w,v.binding);warm_put(w,v.format);warm_put(w,v.offset);}
static void warm_get(Reader &r,vk::VertexInputAttributeDescription &v) {warm_get(r,v.location);warm_get(r,v.binding);warm_get(r,v.format);warm_get(r,v.offset);}
static void warm_put(Writer &w,const vk::PipelineInputAssemblyStateCreateInfo &v) {warm_put(w,v.flags);warm_put(w,v.topology);warm_put(w,v.primitiveRestartEnable);}
static void warm_get(Reader &r,vk::PipelineInputAssemblyStateCreateInfo &v) {warm_get(r,v.flags);warm_get(r,v.topology);warm_get(r,v.primitiveRestartEnable);}
static void warm_put(Writer &w,const vk::PipelineRasterizationStateCreateInfo &v) {warm_put(w,v.flags);warm_put(w,v.depthClampEnable);warm_put(w,v.rasterizerDiscardEnable);warm_put(w,v.polygonMode);warm_put(w,v.cullMode);warm_put(w,v.frontFace);warm_put(w,v.depthBiasEnable);warm_put(w,v.depthBiasConstantFactor);warm_put(w,v.depthBiasClamp);warm_put(w,v.depthBiasSlopeFactor);warm_put(w,v.lineWidth);}
static void warm_get(Reader &r,vk::PipelineRasterizationStateCreateInfo &v) {warm_get(r,v.flags);warm_get(r,v.depthClampEnable);warm_get(r,v.rasterizerDiscardEnable);warm_get(r,v.polygonMode);warm_get(r,v.cullMode);warm_get(r,v.frontFace);warm_get(r,v.depthBiasEnable);warm_get(r,v.depthBiasConstantFactor);warm_get(r,v.depthBiasClamp);warm_get(r,v.depthBiasSlopeFactor);warm_get(r,v.lineWidth);}
static void warm_put(Writer &w,const vk::PipelineMultisampleStateCreateInfo &v) {warm_put(w,v.flags);warm_put(w,v.rasterizationSamples);warm_put(w,v.sampleShadingEnable);warm_put(w,v.minSampleShading);warm_put(w,v.alphaToCoverageEnable);warm_put(w,v.alphaToOneEnable);}
static void warm_get(Reader &r,vk::PipelineMultisampleStateCreateInfo &v) {warm_get(r,v.flags);warm_get(r,v.rasterizationSamples);warm_get(r,v.sampleShadingEnable);warm_get(r,v.minSampleShading);warm_get(r,v.alphaToCoverageEnable);warm_get(r,v.alphaToOneEnable);}
static void warm_put(Writer &w,const vk::StencilOpState &v) {warm_put(w,v.failOp);warm_put(w,v.passOp);warm_put(w,v.depthFailOp);warm_put(w,v.compareOp);warm_put(w,v.compareMask);warm_put(w,v.writeMask);warm_put(w,v.reference);}
static void warm_get(Reader &r,vk::StencilOpState &v) {warm_get(r,v.failOp);warm_get(r,v.passOp);warm_get(r,v.depthFailOp);warm_get(r,v.compareOp);warm_get(r,v.compareMask);warm_get(r,v.writeMask);warm_get(r,v.reference);}
static void warm_put(Writer &w,const vk::PipelineDepthStencilStateCreateInfo &v) {warm_put(w,v.flags);warm_put(w,v.depthTestEnable);warm_put(w,v.depthWriteEnable);warm_put(w,v.depthCompareOp);warm_put(w,v.depthBoundsTestEnable);warm_put(w,v.stencilTestEnable);warm_put(w,v.minDepthBounds);warm_put(w,v.maxDepthBounds);warm_put(w,v.front);warm_put(w,v.back);}
static void warm_get(Reader &r,vk::PipelineDepthStencilStateCreateInfo &v) {warm_get(r,v.flags);warm_get(r,v.depthTestEnable);warm_get(r,v.depthWriteEnable);warm_get(r,v.depthCompareOp);warm_get(r,v.depthBoundsTestEnable);warm_get(r,v.stencilTestEnable);warm_get(r,v.minDepthBounds);warm_get(r,v.maxDepthBounds);warm_get(r,v.front);warm_get(r,v.back);}
static void warm_put(Writer &w,const vk::PipelineColorBlendAttachmentState &v) {warm_put(w,v.blendEnable);warm_put(w,v.srcColorBlendFactor);warm_put(w,v.dstColorBlendFactor);warm_put(w,v.colorBlendOp);warm_put(w,v.srcAlphaBlendFactor);warm_put(w,v.dstAlphaBlendFactor);warm_put(w,v.alphaBlendOp);warm_put(w,v.colorWriteMask);}
static void warm_get(Reader &r,vk::PipelineColorBlendAttachmentState &v) {warm_get(r,v.blendEnable);warm_get(r,v.srcColorBlendFactor);warm_get(r,v.dstColorBlendFactor);warm_get(r,v.colorBlendOp);warm_get(r,v.srcAlphaBlendFactor);warm_get(r,v.dstAlphaBlendFactor);warm_get(r,v.alphaBlendOp);warm_get(r,v.colorWriteMask);}
static void warm_put(Writer &w,const vk::SpecializationMapEntry &v) {warm_put(w,v.constantID);warm_put(w,v.offset);w.u32(uint32_t(v.size));}
static void warm_get(Reader &r,vk::SpecializationMapEntry &v) {warm_get(r,v.constantID);warm_get(r,v.offset);v.size=r.u32();}
template<class T> static void warm_array(Writer &w,const T *a,uint32_t n) {
    if(n>32)throw std::runtime_error("graphics state count");w.u32(n);for(uint32_t i=0;i<n;++i)warm_put(w,a[i]);
}
template<class T> static std::vector<T> warm_array(Reader &r) {
    auto n=r.u32();if(n>32)throw std::runtime_error("graphics state count");std::vector<T> a(n);for(auto &v:a)warm_get(r,v);return a;
}
struct OfficialPipelineRecipe {
    struct Stage {vk::ShaderStageFlagBits stage; Bytes code,spec;std::string entry;std::vector<vk::SpecializationMapEntry> entries;};
    struct Recipe {
        std::array<uint32_t,6> pass{};uint32_t vert=0,frag=0;
        std::vector<Stage> stages;
        std::vector<vk::VertexInputBindingDescription> bindings;
        std::vector<vk::VertexInputAttributeDescription> attributes;
        vk::PipelineInputAssemblyStateCreateInfo assembly{};
        vk::PipelineRasterizationStateCreateInfo raster{};
        vk::PipelineMultisampleStateCreateInfo samples{};
        vk::PipelineDepthStencilStateCreateInfo depth{};
        vk::PipelineColorBlendStateCreateFlags blendFlags{};
        vk::Bool32 logicEnable=0;vk::LogicOp logic{};std::array<float,4> constants{};
        std::vector<vk::PipelineColorBlendAttachmentState> attachments;
        std::vector<vk::DynamicState> dynamic;
        uint32_t viewports=1,scissors=1;
        Bytes encode() const {
            Writer w;for(auto v:pass)w.u32(v);w.u32(vert);w.u32(frag);w.u32(uint32_t(stages.size()));
            for(auto &s:stages){warm_put(w,s.stage);auto hash=sha256(s.code.data(),s.code.size());w.blob(hash.data(),hash.size());w.blob(s.entry.data(),s.entry.size());warm_array(w,s.entries.data(),s.entries.size());w.blob(s.spec.data(),s.spec.size());}
            warm_array(w,bindings.data(),bindings.size());warm_array(w,attributes.data(),attributes.size());
            warm_put(w,assembly);warm_put(w,raster);warm_put(w,samples);warm_put(w,depth);
            warm_put(w,blendFlags);warm_put(w,logicEnable);warm_put(w,logic);for(auto v:constants)warm_put(w,v);
            warm_array(w,attachments.data(),attachments.size());warm_array(w,dynamic.data(),dynamic.size());w.u32(viewports);w.u32(scissors);return w.data;
        }
        static Recipe decode(const Bytes &bytes,const std::function<Bytes(const Bytes &)> &resolve) {
            Reader r{bytes};Recipe o;for(auto &v:o.pass)v=r.u32();o.vert=r.u32();o.frag=r.u32();
            if(o.vert>16||o.frag>16||o.pass[0]>1||o.pass[2]>1||o.pass[3]>1||o.pass[4]>1||o.pass[5]>1)throw std::runtime_error("invalid pipeline layout");
            auto count=r.u32();if(count<1||count>2)throw std::runtime_error("invalid shader stages");
            while(count--){Stage s;warm_get(r,s.stage);if(s.stage!=vk::ShaderStageFlagBits::eVertex&&s.stage!=vk::ShaderStageFlagBits::eFragment)throw std::runtime_error("invalid shader stage");auto h=r.blob();if(h.size()!=32)throw std::runtime_error("invalid shader hash");s.code=resolve(h);auto expected=sha256(s.code.data(),s.code.size());if(h.size()!=32||!std::equal(h.begin(),h.end(),expected.begin())||s.code.size()<20||s.code.size()%4)throw std::runtime_error("invalid shader code");uint32_t magic=0;memcpy(&magic,s.code.data(),4);if(magic!=0x07230203)throw std::runtime_error("invalid SPIRV");auto e=r.blob();if(e.size()>64||e.empty()||std::find(e.begin(),e.end(),0)!=e.end())throw std::runtime_error("invalid entry");s.entry.assign(e.begin(),e.end());s.entries=warm_array<vk::SpecializationMapEntry>(r);s.spec=r.blob();if(s.spec.size()>256)throw std::runtime_error("invalid specialization");for(auto &v:s.entries)if(v.offset>s.spec.size()||v.size>s.spec.size()-v.offset)throw std::runtime_error("invalid specialization offset");o.stages.push_back(std::move(s));}
            o.bindings=warm_array<vk::VertexInputBindingDescription>(r);o.attributes=warm_array<vk::VertexInputAttributeDescription>(r);
            warm_get(r,o.assembly);warm_get(r,o.raster);warm_get(r,o.samples);warm_get(r,o.depth);
            warm_get(r,o.blendFlags);warm_get(r,o.logicEnable);warm_get(r,o.logic);for(auto &v:o.constants)warm_get(r,v);
            o.attachments=warm_array<vk::PipelineColorBlendAttachmentState>(r);o.dynamic=warm_array<vk::DynamicState>(r);o.viewports=r.u32();o.scissors=r.u32();r.end();
            if(o.attachments.size()!=1||o.viewports!=1||o.scissors!=1||o.samples.rasterizationSamples!=vk::SampleCountFlagBits::e1)throw std::runtime_error("invalid pipeline state");
            if(o.pass[1]>184 || (!o.pass[0] && o.pass[1]==0) || uint32_t(o.assembly.topology)>10 || o.assembly.flags || o.raster.flags || uint32_t(o.raster.polygonMode)>2 || uint32_t(o.raster.cullMode)>3 || uint32_t(o.raster.frontFace)>1 || !std::isfinite(o.raster.lineWidth) || o.raster.lineWidth<=0)
                throw std::runtime_error("invalid cached raster state");
            auto stencil_valid=[](const vk::StencilOpState &v){return uint32_t(v.failOp)<=7 && uint32_t(v.passOp)<=7 && uint32_t(v.depthFailOp)<=7 && uint32_t(v.compareOp)<=7;};
            if(uint32_t(o.depth.depthCompareOp)>7 || !stencil_valid(o.depth.front) || !stencil_valid(o.depth.back) || o.logicEnable>1 || uint32_t(o.logic)>15 || o.raster.depthClampEnable>1 || o.raster.rasterizerDiscardEnable>1 || o.raster.depthBiasEnable>1 || o.assembly.primitiveRestartEnable>1 || o.samples.sampleShadingEnable>1 || o.samples.alphaToCoverageEnable>1 || o.samples.alphaToOneEnable>1 || o.depth.depthTestEnable>1 || o.depth.depthWriteEnable>1 || o.depth.depthBoundsTestEnable>1 || o.depth.stencilTestEnable>1)
                throw std::runtime_error("invalid cached depth state");
            const auto &blend=o.attachments[0];
            if(blend.blendEnable>1 || uint32_t(blend.srcColorBlendFactor)>18 || uint32_t(blend.dstColorBlendFactor)>18 || uint32_t(blend.srcAlphaBlendFactor)>18 || uint32_t(blend.dstAlphaBlendFactor)>18 || uint32_t(blend.colorBlendOp)>4 || uint32_t(blend.alphaBlendOp)>4 || (uint32_t(blend.colorWriteMask)&~15U))throw std::runtime_error("invalid cached blend state");
            for(auto &binding:o.bindings)if(binding.binding>=16 || uint32_t(binding.inputRate)>1)throw std::runtime_error("invalid cached binding");
            for(auto &attribute:o.attributes)if(attribute.location>=32 || attribute.binding>=16 || uint32_t(attribute.format)==0 || uint32_t(attribute.format)>184)throw std::runtime_error("invalid cached attribute");
            for(auto dynamic:o.dynamic)if(dynamic!=vk::DynamicState::eViewport && dynamic!=vk::DynamicState::eScissor && dynamic!=vk::DynamicState::eStencilCompareMask && dynamic!=vk::DynamicState::eStencilReference && dynamic!=vk::DynamicState::eStencilWriteMask && dynamic!=vk::DynamicState::eDepthBias && dynamic!=vk::DynamicState::eLineWidth)throw std::runtime_error("invalid cached dynamic state");
            if(o.stages[0].stage!=vk::ShaderStageFlagBits::eVertex || (o.stages.size()==2 && o.stages[1].stage!=vk::ShaderStageFlagBits::eFragment))throw std::runtime_error("invalid shader stage order");
            return o;
        }
    };
};
}
