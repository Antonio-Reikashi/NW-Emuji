// SPDX-License-Identifier: GPL-3.0-or-later
#include "cache.h"
#include <spirv_msl.hpp>
#include <TargetConditionals.h>
#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <cstring>
#include <future>
#include <map>
#include <optional>
#include <stdexcept>

namespace nwvk {
namespace {
using namespace SPIRV_CROSS_NAMESPACE;
using Result = std::shared_ptr<const Function>;
using Specs = std::map<uint32_t, std::string>;
using Model = spv::ExecutionModel;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Model model(VkShaderStageFlagBits stage) {
    switch (stage) {
    case VK_SHADER_STAGE_VERTEX_BIT:
        return spv::ExecutionModelVertex;
    case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT:
        return spv::ExecutionModelTessellationControl;
    case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT:
        return spv::ExecutionModelTessellationEvaluation;
    case VK_SHADER_STAGE_FRAGMENT_BIT:
        return spv::ExecutionModelFragment;
    case VK_SHADER_STAGE_COMPUTE_BIT:
        return spv::ExecutionModelGLCompute;
    default:
        throw std::runtime_error("Unsupported shader stage");
    }
}

Specs constants(const VkSpecializationInfo* info) {
    Specs result;
    if (!info || !info->mapEntryCount) return result;
    require(info->pData && info->pMapEntries, "Missing specialization data");
    for (uint32_t i = 0; i < info->mapEntryCount; ++i) {
        const auto& m = info->pMapEntries[i];
        require(m.size && m.offset <= info->dataSize && m.size <= info->dataSize - m.offset,
                "Invalid specialization range");
        require(
            result
                .emplace(m.constantID, std::string(static_cast<const char*>(info->pData) + m.offset, m.size))
                .second,
            "Duplicate specialization constant");
    }
    return result;
}

void specialize(CompilerMSL& c, const Specs& values) {
    for (const auto& spec : c.get_specialization_constants()) {
        auto& value = c.get_constant(spec.id);
        const auto& type = c.get_type(value.constant_type);
        auto it = values.find(spec.constant_id);
        if (it != values.end()) {
            const bool boolean = type.basetype == SPIRType::Boolean;
            size_t bytes = boolean ? sizeof(VkBool32) : type.width / 8;
            require(bytes && bytes <= 8 && it->second.size() == bytes && type.vecsize == 1 &&
                        type.columns == 1,
                    "Invalid specialization size");
            uint64_t bits = 0;
            std::memcpy(&bits, it->second.data(), bytes);
            value.m.c[0].r[0].u64 = boolean ? uint64_t(bits != 0) : bits;
        }
        value.specialization = false;
        c.unset_decoration(spec.id, spv::DecorationSpecId);
    }
}

std::string cacheKey(const ShaderModule& module, const VkPipelineShaderStageCreateInfo& stage,
                     const PipelineLayout& layout, const ShaderCompiler::Options& opt, const Specs& values) {
    std::string key;
    auto put = [&](uint64_t n) { key.append(reinterpret_cast<const char*>(&n), sizeof(n)); };
    put(stage.stage);
    put(stage.flags);
    key.append(stage.pName);
    key.push_back(0);
    put(opt.domain.points);
    if (opt.domain.points) {
        put(opt.domain.quad);
        if (opt.previous) {
            put(opt.previous->pointBytes);
            put(opt.previous->patchBytes);
            put(opt.previous->outputs.size());
            for (const auto& f : opt.previous->outputs) {
                put(f.location);
                put(f.component);
                put(f.lanes);
                put(f.builtin);
                put(f.perPatch);
            }
        }
    }
    put(opt.pointTopology);
    put(opt.disableRasterization);
    put(opt.colorMask);
    put(opt.samples);
    put(opt.alphaToOne);
    put(opt.sampleShading);
    put(opt.sampleMask);
    put(opt.logicOp);
    if (opt.logicOp != VK_LOGIC_OP_COPY)
        for (auto format : opt.logicFormats) put(format);
    put(layout.pushBytes);
    put(layout.setCount);
    for (uint32_t s = 0; s < layout.setCount; ++s) {
        const auto& set = layout.sets[s];
        put(set.slots);
        put(set.bindings.size());
        for (const auto& b : set.bindings) {
            put(b.type);
            put(b.count);
            put(b.stages);
            put(b.slot);
        }
    }
    put(values.size());
    for (const auto& [id, data] : values) {
        put(id);
        put(data.size());
        key.append(data);
    }
    key.append(reinterpret_cast<const char*>(module.code.data()), module.code.size() * sizeof(uint32_t));
    return key;
}

bool storage(VkDescriptorType type) {
    return type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}

struct Set {
    std::map<uint32_t, uint32_t> widths;
    std::map<uint32_t, uint32_t> lengthArrays;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> lengths;
    uint32_t slots{};
};
using Sets = std::array<Set, MaxSets>;

void remap(CompilerMSL& c, Model execution, uint32_t set, uint32_t binding, uint32_t slot, uint32_t count = 1,
           uint32_t samplerOffset = 0) {
    MSLResourceBinding r{};
    r.stage = execution;
    r.desc_set = set;
    r.binding = binding;
    r.count = count;
    r.msl_buffer = r.msl_texture = slot;
    r.msl_sampler = slot + samplerOffset;
    c.add_msl_resource_binding(r);
}

Sets bind(CompilerMSL& c, const PipelineLayout& layout, VkShaderStageFlagBits stage, Function& fn) {
    auto active = c.get_active_interface_variables();
    const auto resources = c.get_shader_resources(active);
    c.set_enabled_interface_variables(std::move(active));
    const auto execution = model(stage);
    Sets sets;
    auto add = [&](const Resource& r, VkDescriptorType expected) {
        const auto s = c.get_decoration(r.id, spv::DecorationDescriptorSet);
        const auto number = c.get_decoration(r.id, spv::DecorationBinding);
        require(s < layout.setCount, "Shader set missing from pipeline layout");
        const auto& desc = layout.sets[s];
        require(number < desc.bindings.size(), "Shader binding missing from pipeline layout");
        const auto& b = desc.bindings[number];
        const bool pair = expected == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bool valid = b.type == expected ||
                     (expected == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER &&
                      b.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) ||
                     (storage(expected) && storage(b.type));
        require(valid && b.count && (b.stages & stage), "Descriptor type, count or visibility mismatch");
        const unsigned multiplier = (storage(b.type) || pair) ? 2 : 1;
        require(desc.slots <= 65536 && b.slot < desc.slots && b.count <= (desc.slots - b.slot) / multiplier,
                "Invalid argument buffer slot range");
        auto& set = sets[s];
        set.slots = desc.slots;
        const auto& type = c.get_type(r.type_id);
        require(type.array.size() <= 1, "Multidimensional descriptor array");
        uint32_t width = 1;
        if (!type.array.empty()) {
            width = type.array_size_literal[0] ? type.array[0] : c.get_constant(type.array[0]).scalar();
            if (!width) width = b.count;
        }
        require(width <= b.count, "Descriptor array exceeds layout");
        set.widths[b.slot] = width;
        if (pair) set.widths[b.slot + b.count] = width;
        if (storage(b.type)) {
            set.lengths[b.slot] = {b.slot + b.count, b.count};
            if (!type.array.empty()) set.lengthArrays[b.slot + b.count] = b.count;
        }
        remap(c, execution, s, number, b.slot, b.count, pair ? b.count : 0);
        fn.setMask |= 1u << s;
    };
    for (const auto& r : resources.uniform_buffers)
        add(r, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    for (const auto& r : resources.storage_buffers)
        add(r, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    for (const auto& r : resources.sampled_images)
        add(r, c.get_type(r.type_id).image.dim == spv::DimBuffer ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
                                                                 : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    for (const auto& r : resources.separate_images)
        add(r, c.get_type(r.type_id).image.dim == spv::DimBuffer ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
                                                                 : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    for (const auto& r : resources.separate_samplers)
        add(r, VK_DESCRIPTOR_TYPE_SAMPLER);
    for (const auto& r : resources.storage_images)
        add(r, c.get_type(r.type_id).image.dim == spv::DimBuffer ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER
                                                                 : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    for (const auto& r : resources.subpass_inputs)
        add(r, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT);
    for (uint32_t s = 0; s < MaxSets; ++s)
        if (fn.setMask & (1u << s)) {
            remap(c, execution, s, kArgumentBufferBinding, Slot::Set0 + s);
            remap(c, execution, s, kBufferSizeBufferBinding, sets[s].slots);
        }
    fn.usesPush = !resources.push_constant_buffers.empty();
    if (fn.usesPush) {
        require(resources.push_constant_buffers.size() == 1 && layout.pushBytes &&
                    layout.pushBytes <= MaxPushConstants,
                "Push constants missing from layout");
        for (const auto& range : c.get_active_buffer_ranges(resources.push_constant_buffers.front().id))
            require(range.offset <= layout.pushBytes && range.range <= layout.pushBytes - range.offset,
                    "Push constant range exceeds layout");
        remap(c, execution, kPushConstDescSet, kPushConstBinding, Slot::Push);
    }
    return sets;
}

uint32_t decimal(std::string_view text) {
    uint32_t value{};
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    require(ec == std::errc{} && end == text.data() + text.size(), "Unrecognised resource index");
    return value;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
    for (size_t p = 0; (p = text.find(from, p)) != std::string::npos; p += to.size())
        text.replace(p, from.size(), to);
}

void shape(std::string& source, const Sets& sets, uint32_t mask) {
    bool table = false;
    bool lengths = false;
    for (uint32_t s = 0; s < MaxSets; ++s) {
        if (!(mask & (1u << s))) continue;
        const auto& set = sets[s];
        lengths |= !set.lengths.empty();
        const std::string suffix = std::to_string(s);
        auto name = "struct spvDescriptorSetBuffer" + suffix + "\n";
        size_t begin = source.find(name);
        require(begin != std::string::npos, "Missing Metal argument buffer");
        begin = source.find("{\n", begin);
        require(begin != std::string::npos, "Missing argument fields");
        begin += 2;
        size_t end = source.find("};", begin);
        require(end != std::string::npos, "Incomplete argument buffer");
        std::string fields;
        uint32_t slot = 0;
        auto fill = [&](uint32_t until) {
            require(until <= set.slots && until >= slot, "Argument slot overlap");
            while (slot < until) {
                auto n = std::to_string(slot);
                auto it = set.lengthArrays.find(slot);
                uint32_t count = it == set.lengthArrays.end() ? 1 : it->second;
                require(count <= until - slot, "Overlapping buffer length array");
                bool length = false;
                for (const auto& item : set.lengths)
                    if (item.second.first == slot) length = true;
                fields += (length ? "    NWLength nwPad" : "    uint2 nwPad") + n + " [[id(" + n + ")]]";
                if (it != set.lengthArrays.end()) fields += "[" + std::to_string(count) + "]";
                fields += ";\n";
                slot += count;
            }
        };
        for (auto p = begin; p < end;) {
            auto next = source.find('\n', p);
            require(next != std::string::npos && next < end, "Unexpected argument field");
            auto line = source.substr(p, next - p);
            p = next + 1;
            if (line.empty() || line.find(" spvBufferSizeConstants ") != std::string::npos ||
                line.find("// Overlapping binding:") != std::string::npos)
                continue;
            auto id = line.find("[[id(");
            require(id != std::string::npos, "Missing Metal argument ID");
            const auto idx = decimal(std::string_view(line).substr(id + 5, line.find(')', id) - id - 5));
            fill(idx);
            auto it = set.widths.find(idx);
            require(it != set.widths.end(), "Unmapped Metal argument ID");
            fields += line + "\n";
            slot += it->second;
        }
        fill(set.slots);
        source.replace(begin, end - begin, fields);
        const auto setName = "spvDescriptorSet" + suffix;
        const auto expr = setName + ".spvBufferSizeConstants[";
        for (size_t p; (p = source.find(expr)) != std::string::npos;) {
            auto close = source.find(']', p);
            require(close != std::string::npos, "Incomplete length reference");
            auto base = decimal(std::string_view(source).substr(p + expr.size(), close - p - expr.size()));
            auto it = set.lengths.find(base);
            require(it != set.lengths.end(), "Missing storage buffer length");
            const auto first = std::to_string(it->second.first);
            const auto field = setName + ".nwPad" + first;
            if (p && source[p - 1] == '&') {
                auto start = source.rfind("constant uint* ", p);
                require(start != std::string::npos && source.find('\n', start) > p,
                        "Unrecognised buffer length array");
                source.replace(p - 1, close - p + 2, "NWLengthTable{" + field + "}");
                source.replace(start, 15, "NWLengthTable ");
                table = true;
            } else
                source.replace(p, close - p + 1,
                               "(*reinterpret_cast<constant uint*>(&" + field +
                                   (set.lengthArrays.contains(it->second.first) ? "[0]" : "") + "))");
        }
    }
    if (lengths) {
        const auto p = source.find("using namespace metal;");
        require(p != std::string::npos, "Missing Metal namespace");
        std::string decl = "\nusing NWLength = uint2;\n";
        if (table)
            decl +=
                "struct NWLengthTable { constant NWLength* data; uint operator[](uint i) const thread {return data[i].x;} };\n";
        source.insert(p + 22, decl);
    }
    const std::string sizes =
        "constant uint* spvBufferSizeConstants [[buffer(" + std::to_string(Slot::Sizes) + ")]]";
    replaceAll(source, ", " + sizes, "");
    replaceAll(source, sizes + ", ", "");
    require(source.find("spvBufferSizeConstants") == std::string::npos,
            "Unsupported buffer length expression");
}

struct Channels {
    uint32_t max[4]{};
    bool integer = false;
};
std::optional<Channels> channels(MTLPixelFormat format) {
    switch (format) {
    case MTLPixelFormatR8Unorm:
    case MTLPixelFormatRG8Unorm:
    case MTLPixelFormatRGBA8Unorm:
    case MTLPixelFormatBGRA8Unorm: return Channels{{255, 255, 255, 255}, false};
    case MTLPixelFormatR16Unorm:
    case MTLPixelFormatRG16Unorm:
    case MTLPixelFormatRGBA16Unorm: return Channels{{65535, 65535, 65535, 65535}, false};
    case MTLPixelFormatRGB10A2Unorm:
    case MTLPixelFormatBGR10A2Unorm: return Channels{{1023, 1023, 1023, 3}, false};
    case MTLPixelFormatB5G6R5Unorm: return Channels{{31, 63, 31, 1}, false};
    case MTLPixelFormatA1BGR5Unorm:
    case MTLPixelFormatBGR5A1Unorm: return Channels{{31, 31, 31, 1}, false};
    case MTLPixelFormatABGR4Unorm: return Channels{{15, 15, 15, 15}, false};
    case MTLPixelFormatR8Uint:
    case MTLPixelFormatRG8Uint:
    case MTLPixelFormatRGBA8Uint: return Channels{{255, 255, 255, 255}, true};
    case MTLPixelFormatR16Uint:
    case MTLPixelFormatRG16Uint:
    case MTLPixelFormatRGBA16Uint: return Channels{{65535, 65535, 65535, 65535}, true};
    case MTLPixelFormatRGB10A2Uint: return Channels{{1023, 1023, 1023, 3}, true};
    case MTLPixelFormatR32Uint:
    case MTLPixelFormatRG32Uint:
    case MTLPixelFormatRGBA32Uint: return Channels{{~0u, ~0u, ~0u, ~0u}, true};
    default: return {};
    }
}

const char* operation(VkLogicOp op) {
    switch (op) {
    case VK_LOGIC_OP_CLEAR: return "uint4(0)";
    case VK_LOGIC_OP_AND: return "s & d";
    case VK_LOGIC_OP_AND_REVERSE: return "s & ~d";
    case VK_LOGIC_OP_AND_INVERTED: return "~s & d";
    case VK_LOGIC_OP_NO_OP: return "d";
    case VK_LOGIC_OP_XOR: return "s ^ d";
    case VK_LOGIC_OP_OR: return "s | d";
    case VK_LOGIC_OP_NOR: return "~(s | d)";
    case VK_LOGIC_OP_EQUIVALENT: return "~(s ^ d)";
    case VK_LOGIC_OP_INVERT: return "~d";
    case VK_LOGIC_OP_OR_REVERSE: return "s | ~d";
    case VK_LOGIC_OP_COPY_INVERTED: return "~s";
    case VK_LOGIC_OP_OR_INVERTED: return "~s | d";
    case VK_LOGIC_OP_NAND: return "~(s & d)";
    case VK_LOGIC_OP_SET: return "~uint4(0)";
    default: return nullptr;
    }
}

void logic(std::string& source, const std::string& entry, const ShaderCompiler::Options& opt) {
    const char* expression = operation(opt.logicOp);
    if (!expression) return;
    const auto head = "struct " + entry + "_out\n{\n";
    auto p = source.find(head);
    if (p == std::string::npos) return;
    p += head.size();
    const auto end = source.find("};", p);
    require(end != std::string::npos, "Incomplete fragment outputs");
    std::string parameters, writes;
    while (p < end) {
        const auto next = source.find('\n', p);
        const auto line = source.substr(p, next - p);
        p = next + 1;
        const auto tag = line.find("[[color(");
        if (tag == std::string::npos || line.find("index(", tag) != std::string::npos) continue;
        const auto index = decimal(std::string_view(line).substr(tag + 8, line.find(')', tag) - tag - 8));
        const auto info = index < MaxColors ? channels(opt.logicFormats[index]) : std::nullopt;
        if (!info) continue;
        const auto start = line.find_first_not_of(' ');
        const auto gap = line.find(' ', start);
        const auto type = line.substr(start, gap - start);
        const auto name = line.substr(gap + 1, line.find_first_of(" [", gap + 1) - gap - 1);
        const char digit = type.back();
        const bool wide = digit >= '2' && digit <= '4';
        const auto scalar = wide ? type.substr(0, type.size() - 1) : type;
        require(info->integer ? scalar == "uint" : scalar == "float", "Fragment output type for a logic operation");
        const auto n = std::to_string(index);
        const std::string swizzle = wide ? std::string("xyzw").substr(0, digit - '0') : "x";
        const auto all = scalar + "4";
        const auto limit = "uint4(" + std::to_string(info->max[0]) + "u, " + std::to_string(info->max[1]) + "u, " +
                           std::to_string(info->max[2]) + "u, " + std::to_string(info->max[3]) + "u)";
        parameters += all + " nwTarget" + n + " [[color(" + n + ")]], ";
        const std::string widened =
            digit == '4' ? "out." + name
                         : all + "(out." + name + (digit == '3' ? ", 0" : digit == '2' ? ", 0, 0" : ", 0, 0, 0") + ")";
        writes += "    { const uint4 m = " + limit + "; ";
        if (info->integer)
            writes += "const uint4 s = " + widened + ", d = nwTarget" + n + "; out." + name + " = ((" + expression + ") & m)." + swizzle + "; }\n";
        else
            writes += "const uint4 s = uint4(rint(saturate(" + widened + ") * float4(m))), d = uint4(rint(nwTarget" + n +
                      " * float4(m))); out." + name + " = (float4((" + expression + ") & m) / float4(m))." + swizzle + "; }\n";
    }
    if (parameters.empty()) return;
    const auto signature = "fragment " + entry + "_out " + entry + "(";
    const auto at = source.find(signature);
    require(at != std::string::npos, "Missing fragment signature");
    auto where = at + signature.size();
    if (source[where] == ')') parameters.resize(parameters.size() - 2);
    for (size_t r = source.rfind("    return out;"); r != std::string::npos && r > where; r = source.rfind("    return out;", r - 1))
        source.insert(r, writes);
    source.insert(where, parameters);
}

std::vector<uint32_t> plain(std::vector<uint32_t> code) {
    for (size_t at = 5; at < code.size();) {
        const uint32_t words = code[at] >> 16;
        if (!words || at + words > code.size()) break;
        if ((code[at] & 0xffff) == spv::OpDecorate && words == 3 && code[at + 2] == spv::DecorationNoContraction)
            std::fill_n(code.begin() + ptrdiff_t(at), 3, uint32_t(1) << 16 | spv::OpNop);
        at += words;
    }
    return code;
}

class StoredGroups {
public:
    id<MTLFunction> Find(id<MTLDevice> gpu, const ProgramStore& store, const Place& place) {
        std::promise<Functions> mine;
        std::shared_future<Functions> functions;
        bool first;
        {
            std::scoped_lock lock{mutex_};
            const auto [it, fresh] = groups_.try_emplace(place.group());
            if (fresh) it->second = mine.get_future().share();
            functions = it->second;
            first = fresh;
        }
        if (first) {
            try {
                mine.set_value(Build(gpu, store, place.group()));
            } catch (...) {
                mine.set_exception(std::current_exception());
            }
        }
        const auto& all = functions.get();
        return place.index() < all.size() ? all[place.index()] : nil;
    }

private:
    using Functions = std::vector<id<MTLFunction>>;

    static Functions Build(id<MTLDevice> gpu, const ProgramStore& store, uint32_t group) {
        const auto programs = store.Group(group);
        std::vector<Text> texts(programs.size());
        std::vector<const Text*> order;
        for (size_t i = 0; i < programs.size(); ++i) {
            Function ignored;
            if (programs[i]->At().index() != i || !programs[i]->Unpack(ignored, texts[i])) return {};
            order.push_back(&texts[i]);
        }
        if (order.size() < 2 || Place::Name(Join(order)) != group) return {};
        CompilerTurn turn;
        return CompileGroup(gpu, order);
    }

    std::mutex mutex_;
    std::unordered_map<uint32_t, std::shared_future<Functions>> groups_;
};

Result restore(id<MTLDevice> gpu, const ProgramStore& store, StoredGroups& groups, const Digest& key) {
    auto program = store.Find(key);
    auto fn = std::make_shared<Function>();
    Text text;
    if (!program || !program->Unpack(*fn, text)) return {};
    try {
        if (const auto place = program->At(); place.value) {
            fn->mtl = groups.Find(gpu, store, place);
            if (!fn->mtl) return {};
        } else {
            CompilerTurn turn;
            fn->mtl = CompileAlone(gpu, text);
        }
    } catch (const std::exception&) {
        return {};
    }
    fn->program = std::move(program);
    return fn;
}

Result translate(id<MTLDevice> gpu, const ShaderModule& module, const VkPipelineShaderStageCreateInfo& stage,
                 const PipelineLayout& layout, const ShaderCompiler::Options& opt, const Specs& values,
                 const Digest& key) {
    auto fn = std::make_shared<Function>();
    const auto execution = model(stage.stage);
    CompilerMSL c(plain(module.code));
    c.set_entry_point(stage.pName, execution);
    specialize(c, values);
    if (execution == spv::ExecutionModelGLCompute) {
        SpecializationConstant local[3]{};
        c.get_work_group_size_specialization_constants(local[0], local[1], local[2]);
        auto dimension = [&](uint32_t i) {
            if (local[i].id) return c.get_constant(local[i].id).scalar();
            return c.get_execution_mode_argument(spv::ExecutionModeLocalSize, i);
        };
        fn->localSize = MTLSizeMake(dimension(0), dimension(1), dimension(2));
        auto size = fn->localSize;
        auto max = gpu.maxThreadsPerThreadgroup;
        require(size.width && size.height && size.depth && size.width <= max.width &&
                    size.height <= max.height && size.depth <= max.depth &&
                    size.width * size.height * size.depth <= max.width,
                "Invalid workgroup size");
    }
    const auto sets = bind(c, layout, stage.stage, *fn);
    auto common = c.get_common_options();
    const bool patchVertex = opt.domain.points && execution == spv::ExecutionModelVertex;
    const bool control = execution == spv::ExecutionModelTessellationControl;
    const bool evaluation = execution == spv::ExecutionModelTessellationEvaluation;
    common.vertex.flip_vert_y = evaluation || (execution == spv::ExecutionModelVertex && !patchVertex);
    common.vertex.fixup_clipspace = false;
    c.set_common_options(common);
    auto msl = c.get_msl_options();
    msl.set_msl_version(3, 2);
#if TARGET_OS_OSX
    msl.platform = CompilerMSL::Options::macOS;
#else
    msl.platform = CompilerMSL::Options::iOS;
    msl.ios_support_base_vertex_instance = true;
    msl.ios_use_simdgroup_functions = true;
#endif
    msl.argument_buffers = true;
    msl.argument_buffers_tier = CompilerMSL::Options::ArgumentBuffersTier::Tier2;
    msl.texture_buffer_native = true;
    msl.texture_1D_as_2D = true;
    msl.buffer_size_buffer_index = Slot::Sizes;
    msl.draw_id_buffer_index = Slot::Draw;
    msl.enable_point_size_builtin = opt.pointTopology;
    msl.enable_point_size_default = opt.pointTopology;
    msl.enable_frag_output_mask = opt.colorMask;
    msl.disable_rasterization = opt.disableRasterization;
    if (execution == spv::ExecutionModelFragment) {
        msl.force_sample_rate_shading = opt.sampleShading;
        msl.additional_fixed_sample_mask = opt.sampleMask;
    }
    if (opt.domain.points) {
        msl.vertex_for_tessellation = patchVertex;
        msl.multi_patch_workgroup = control;
        msl.raw_buffer_tese_input = evaluation;
        msl.shader_input_buffer_index = Slot::PatchIn;
        msl.shader_output_buffer_index = Slot::PatchOut;
        msl.indirect_params_buffer_index = Slot::PatchParams;
        msl.shader_patch_input_buffer_index = msl.shader_patch_output_buffer_index = Slot::PatchData;
        msl.shader_tess_factor_buffer_index = Slot::Factors;
        if (patchVertex) {
            msl.vertex_index_type = CompilerMSL::Options::IndexType::UInt32;
            msl.shader_index_buffer_index = Slot::VertexIndices;
        }
        if (control) c.set_execution_mode(opt.domain.quad ? spv::ExecutionModeQuads : spv::ExecutionModeTriangles);
        if (evaluation) c.set_execution_mode(spv::ExecutionModeOutputVertices, opt.domain.points);
        if (opt.previous) {
            for (const auto& field : opt.previous->outputs) {
                MSLShaderInterfaceVariable input{};
                input.location = field.location;
                input.component = field.component;
                input.builtin = spv::BuiltIn(field.builtin);
                input.vecsize = field.lanes;
                input.rate = field.perPatch ? MSL_SHADER_VARIABLE_RATE_PER_PATCH : MSL_SHADER_VARIABLE_RATE_PER_VERTEX;
                c.add_msl_shader_input(input);
            }
        }
    }
    c.set_msl_options(msl);
    c.update_active_builtins();
    fn->writesLayer = c.has_active_builtin(spv::BuiltInLayer, spv::StorageClassOutput);
    if (patchVertex || control) {
        const auto resources = c.get_shader_resources(c.get_active_interface_variables());
        for (const auto& r : resources.stage_outputs) {
            const auto& t = c.get_type(r.type_id);
            const bool patch = c.has_decoration(r.id, spv::DecorationPatch);
            require(c.has_decoration(r.id, spv::DecorationLocation) && t.width == 32 && t.columns == 1 &&
                    t.array.size() == size_t(control && !patch), "Unsupported patch output shape");
            fn->outputs.push_back({c.get_decoration(r.id, spv::DecorationLocation),
                                   c.get_decoration(r.id, spv::DecorationComponent), t.vecsize,
                                   uint32_t(spv::BuiltInMax), patch});
        }
    }
    auto source = c.compile();
    if (patchVertex || control) {
        for (auto bi : {spv::BuiltInPosition, spv::BuiltInPointSize}) {
            auto location = c.get_automatic_builtin_output_location(bi);
            if (location != ~0u)
                fn->outputs.push_back({location, 0, bi == spv::BuiltInPosition ? 4u : 1u, uint32_t(bi), false});
        }
        for (const auto& field : fn->outputs)
            (field.perPatch ? fn->patchBytes : fn->pointBytes) += 16;
    }
    if (patchVertex) {
        replaceAll(source, "spvIndices[gl_GlobalInvocationID.x] + spvDispatchBase.x", "spvIndices[gl_GlobalInvocationID.x]");
        replaceAll(source, "gl_GlobalInvocationID.y + spvDispatchBase.y", "gl_GlobalInvocationID.y + spvDispatchBase.w");
        replaceAll(source, "uint3 spvDispatchBase [[grid_origin]]",
                   "constant uint4& spvDispatchBase [[buffer(" + std::to_string(Slot::PatchBase) + ")]]");
    }
    if (control || evaluation) {
        const auto name = c.get_cleansed_entry_point_name(stage.pName, execution);
        const auto start = source.find(" " + name + "(");
        require(start != std::string::npos, "Missing patch entry");
        const auto at = start + name.size() + 2;
        const auto slot = control ? Slot::PatchBase : Slot::PatchParams;
        std::string params = "constant uint4& nwPatch [[buffer(" + std::to_string(slot) + ")]], ";
        if (evaluation) params += "uint nwInstance [[instance_id]], ";
        source.insert(at, params);
        const auto body = source.find("\n{", at);
        require(body != std::string::npos, "Missing patch body");
        const auto args = source.substr(at, body - at);
        std::string adjust;
        if (control) {
            require(args.find("gl_GlobalInvocationID") != args.npos, "Missing patch invocation ID");
            adjust += "    uint nwInstance = gl_GlobalInvocationID.y;\n";
        }
        const auto advance = [&](std::string field, std::string stride) {
            if (args.find(" " + field + " [[buffer(") != args.npos)
                adjust += "    " + field + " += nwInstance * " + stride + ";\n";
        };
        const auto points = std::to_string(opt.domain.points) + "u";
        advance("spvIn", "nwPatch.y * " + (control ? "nwPatch.x" : points));
        advance("spvOut", "nwPatch.y * " + points);
        advance("spvPatchIn", "nwPatch.y");
        advance("spvPatchOut", "nwPatch.y");
        advance("spvTessLevel", "nwPatch.z");
        source.insert(body + 3, adjust);
    }
    if (opt.domain.points) {
        const auto name = c.get_cleansed_entry_point_name(stage.pName, execution);
        const auto check = [&](const char* suffix, uint32_t bytes) {
            const std::string type = name + suffix;
            if (source.find("struct " + type + "\n") != std::string::npos)
                source += "\nstatic_assert(sizeof(" + type + ") <= " + std::to_string(bytes) + ", \"patch stride\");\n";
        };
        if (patchVertex || control) {
            check("_out", fn->pointBytes);
            check("_patchOut", fn->patchBytes);
        }
        if (opt.previous) {
            check("_in", opt.previous->pointBytes);
            check("_patchIn", opt.previous->patchBytes);
        }
    }
    fn->writesPointSize = source.find("[[point_size]]") != std::string::npos;
    shape(source, sets, fn->setMask);
    fn->usesDrawInfo = source.find("spvDrawIndex [[buffer(") != std::string::npos;
    if (fn->usesDrawInfo) {
        static_assert(offsetof(DrawInfo, drawIndex) == sizeof(uint32_t) * 2);
        require(source.find("*spvDrawIndex") != std::string::npos, "Unrecognised draw index");
        replaceAll(source, "*spvDrawIndex", "spvDrawIndex[2]");
    }
    if (execution == spv::ExecutionModelFragment && opt.logicOp != VK_LOGIC_OP_COPY)
        logic(source, c.get_cleansed_entry_point_name(stage.pName, execution), opt);
    source.insert(0, "#pragma METAL fp contract(off)\n");
    const Text text{c.get_cleansed_entry_point_name(stage.pName, execution), std::move(source)};
    Place place;
    fn->mtl = CompileWaiting(gpu, text, place);
    if (!opt.domain.points) fn->program = Program::Pack(key, *fn, text, place);
    return fn;
}

class Compiler final : public ShaderCompiler {
    struct Entry {
        std::condition_variable done;
        bool ready = false;
        Result result;
        std::string error;
        uint64_t stamp{};
    };
    id<MTLDevice> gpu;
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<Entry>> cache;
    uint64_t stamp{};
    size_t bytes{};
    StoredGroups groups;

  public:
    explicit Compiler(id<MTLDevice> device) : gpu(device) {}
    Result Compile(const VkPipelineShaderStageCreateInfo& stage, const PipelineLayout& layout,
                   const Options& options, std::string& error, const PipelineCache* stored) override {
        error.clear();
        try {
            auto* module = From<ShaderModule>(stage.module);
            require(module && stage.pName && stage.pName[0] && layout.setCount <= MaxSets,
                    "Invalid stage or layout");
            auto& words = module->code;
            require(words.size() > 5 && words[0] == spv::MagicNumber && words[3] && words[3] <= 0x3fffff,
                    "Invalid SPIR-V header");
            for (size_t p = 5; p < words.size();) {
                auto n = words[p] >> 16;
                require(n && n <= words.size() - p, "Malformed SPIR-V instruction");
                p += n;
            }
            auto values = constants(stage.pSpecializationInfo);
            auto key = cacheKey(*module, stage, layout, options, values);
            std::unique_lock lock(mutex);
            auto it = cache.find(key);
            if (it != cache.end()) {
                auto entry = it->second;
                entry->stamp = ++stamp;
                entry->done.wait(lock, [&] { return entry->ready; });
                error = entry->error;
                return entry->result;
            }
            auto entry = std::make_shared<Entry>();
            entry->stamp = ++stamp;
            auto size = key.size();
            const auto& held = cache.emplace(std::move(key), entry).first->first;
            bytes += size;
            lock.unlock();
            try {
                @autoreleasepool {
                    const auto digest = Digest::Of(held.data(), size);
                    if (stored && !options.domain.points) entry->result = restore(gpu, stored->programs, groups, digest);
                    if (!entry->result) entry->result = translate(gpu, *module, stage, layout, options, values, digest);
                }
            } catch (const std::exception& e) {
                entry->error = e.what();
            } catch (...) {
                entry->error = "Shader translation failed";
            }
            lock.lock();
            entry->ready = true;
            entry->done.notify_all();
            while (cache.size() > 2048 || bytes > (64u << 20)) {
                auto oldest = cache.end();
                for (auto cur = cache.begin(); cur != cache.end(); ++cur)
                    if (cur->second->ready &&
                        (oldest == cache.end() || cur->second->stamp < oldest->second->stamp))
                        oldest = cur;
                if (oldest == cache.end()) break;
                bytes -= oldest->first.size();
                cache.erase(oldest);
            }
            error = entry->error;
            return entry->result;
        } catch (const std::exception& e) {
            error = e.what();
            return {};
        }
    }
};
}

bool PatchModes(const VkPipelineShaderStageCreateInfo& control, const VkPipelineShaderStageCreateInfo& evaluation,
                PatchDomain& domain, std::string& error) try {
    CompilerMSL hull(From<ShaderModule>(control.module)->code);
    CompilerMSL post(From<ShaderModule>(evaluation.module)->code);
    hull.set_entry_point(control.pName, spv::ExecutionModelTessellationControl);
    post.set_entry_point(evaluation.pName, spv::ExecutionModelTessellationEvaluation);
    domain.points = hull.get_execution_mode_argument(spv::ExecutionModeOutputVertices);
    const auto& modes = post.get_execution_mode_bitset();
    domain.quad = modes.get(spv::ExecutionModeQuads);
    domain.clockwise = modes.get(spv::ExecutionModeVertexOrderCw);
    require(domain.points && domain.points <= 32, "Invalid patch output count");
    require(domain.quad || modes.get(spv::ExecutionModeTriangles), "Unsupported patch domain");
    require(!modes.get(spv::ExecutionModePointMode), "Point mode patches");
    if (modes.get(spv::ExecutionModeSpacingFractionalOdd))
        domain.partition = MTLTessellationPartitionModeFractionalOdd;
    else if (modes.get(spv::ExecutionModeSpacingFractionalEven))
        domain.partition = MTLTessellationPartitionModeFractionalEven;
    return true;
} catch (const std::exception& e) {
    error = e.what();
    return false;
}

std::unique_ptr<ShaderCompiler> ShaderCompiler::Create(id<MTLDevice> gpu) {
    if (!gpu || gpu.argumentBuffersSupport != MTLArgumentBuffersTier2) return {};
    return std::make_unique<Compiler>(gpu);
}
}
