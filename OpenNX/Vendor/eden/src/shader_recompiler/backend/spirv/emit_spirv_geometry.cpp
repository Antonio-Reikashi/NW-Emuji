// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <bit>

#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"

namespace Shader::Backend::SPIRV {
namespace {

constexpr u32 RESTART_INDEX = 0xFFFFFFFFU;

enum class Param : u32 {
    VertexBase,
    InstanceBase,
    Capacity,
    PrimitiveCount,
    FirstIndex,
    BaseVertex,
    RestartIndex,
    IndexSize,
};

u32 RecordWords(u32 generics) {
    return 4 * (1 + static_cast<u32>(std::popcount(generics)));
}

u32 EmittedGenerics(const IR::Program& program) {
    u32 generics{};
    for (u32 index = 0; index < IR::NUM_GENERICS; ++index) {
        if (program.info.stores.Generic(index)) {
            generics |= 1U << index;
        }
    }
    return generics;
}

Id LoadParam(EmitContext& ctx, Param param) {
    const Id pointer_type{ctx.TypePointer(spv::StorageClass::PushConstant, ctx.U32[1])};
    const Id pointer{ctx.OpAccessChain(pointer_type, ctx.rescaling_push_constants,
                                       ctx.Const(ctx.geometry_member_index),
                                       ctx.Const(static_cast<u32>(param)))};
    return ctx.OpLoad(ctx.U32[1], pointer);
}

Id DefineBuffer(EmitContext& ctx, u32 binding, std::string_view name) {
    if (!Sirit::ValidId(ctx.geometry_storage_u32)) {
        if (Sirit::ValidId(ctx.storage_types.U32.array)) {
            ctx.geometry_storage_u32 = ctx.storage_types.U32.array;
        } else {
            const Id array_type{ctx.TypeRuntimeArray(ctx.U32[1])};
            ctx.Decorate(array_type, spv::Decoration::ArrayStride, 4U);
            const Id struct_type{ctx.TypeStruct(array_type)};
            ctx.Decorate(struct_type, spv::Decoration::Block);
            ctx.MemberDecorate(struct_type, 0, spv::Decoration::Offset, 0U);
            ctx.geometry_storage_u32 =
                ctx.TypePointer(spv::StorageClass::StorageBuffer, struct_type);
        }
    }
    const Id id{ctx.AddGlobalVariable(ctx.geometry_storage_u32, spv::StorageClass::StorageBuffer)};
    ctx.Decorate(id, spv::Decoration::Binding, binding);
    ctx.Decorate(id, spv::Decoration::DescriptorSet, 0U);
    ctx.Name(id, name);
    if (ctx.profile.supported_spirv >= 0x00010400) {
        ctx.interfaces.push_back(id);
    }
    return id;
}

Id WordPointer(EmitContext& ctx, Id buffer, Id index) {
    const Id pointer_type{ctx.TypePointer(spv::StorageClass::StorageBuffer, ctx.U32[1])};
    return ctx.OpAccessChain(pointer_type, buffer, ctx.u32_zero_value, index);
}

void StoreWord(EmitContext& ctx, Id buffer, Id index, Id value) {
    ctx.OpStore(WordPointer(ctx, buffer, index), value);
}

Id LoadWord(EmitContext& ctx, Id buffer, Id index) {
    return ctx.OpLoad(ctx.U32[1], WordPointer(ctx, buffer, index));
}

Id DefinePrivate(EmitContext& ctx, std::string_view name) {
    const Id id{ctx.AddGlobalVariable(ctx.private_u32, spv::StorageClass::Private,
                                      ctx.u32_zero_value)};
    ctx.Name(id, name);
    if (ctx.profile.supported_spirv >= 0x00010400) {
        ctx.interfaces.push_back(id);
    }
    return id;
}

Id DefineBuiltIn(EmitContext& ctx, Id type, spv::BuiltIn builtin) {
    const Id id{ctx.AddGlobalVariable(ctx.TypePointer(spv::StorageClass::Input, type),
                                      spv::StorageClass::Input)};
    ctx.Decorate(id, spv::Decoration::BuiltIn, builtin);
    ctx.interfaces.push_back(id);
    return id;
}

Id BeginIf(EmitContext& ctx, Id condition) {
    const Id then_label{ctx.OpLabel()};
    const Id merge_label{ctx.OpLabel()};
    ctx.OpSelectionMerge(merge_label, spv::SelectionControlMask::MaskNone);
    ctx.OpBranchConditional(condition, then_label, merge_label);
    ctx.AddLabel(then_label);
    return merge_label;
}

void EndIf(EmitContext& ctx, Id merge_label) {
    ctx.OpBranch(merge_label);
    ctx.AddLabel(merge_label);
}

void StoreGeneric(EmitContext& ctx, Id buffer, Id base, const std::array<GenericElementInfo, 4>& info,
                  Id pointer_type) {
    for (u32 element = 0; element < 4; ++element) {
        const GenericElementInfo& element_info{info[element]};
        Id value{ctx.u32_zero_value};
        if (element_info.num_components == 1) {
            value = ctx.OpBitcast(ctx.U32[1], ctx.OpLoad(ctx.F32[1], element_info.id));
        } else if (element_info.num_components > 1) {
            const Id component{ctx.Const(element - element_info.first_element)};
            const Id pointer{ctx.OpAccessChain(pointer_type, element_info.id, component)};
            value = ctx.OpBitcast(ctx.U32[1], ctx.OpLoad(ctx.F32[1], pointer));
        }
        StoreWord(ctx, buffer, ctx.OpIAdd(ctx.U32[1], base, ctx.Const(element)), value);
    }
}

void StoreRecord(EmitContext& ctx, Id buffer, Id base, u32 generics, Id pointer_type) {
    for (u32 element = 0; element < 4; ++element) {
        Id value{element == 3 ? ctx.Const(0x3f800000U) : ctx.u32_zero_value};
        if (Sirit::ValidId(ctx.output_position)) {
            const Id pointer{ctx.OpAccessChain(pointer_type, ctx.output_position,
                                               ctx.Const(element))};
            value = ctx.OpBitcast(ctx.U32[1], ctx.OpLoad(ctx.F32[1], pointer));
        }
        StoreWord(ctx, buffer, ctx.OpIAdd(ctx.U32[1], base, ctx.Const(element)), value);
    }
    u32 word{4};
    for (u32 index = 0; index < IR::NUM_GENERICS; ++index) {
        if (((generics >> index) & 1) == 0) {
            continue;
        }
        StoreGeneric(ctx, buffer, ctx.OpIAdd(ctx.U32[1], base, ctx.Const(word)),
                     ctx.output_generics[index], pointer_type);
        word += 4;
    }
}

void DefineCaptureFunction(EmitContext& ctx) {
    if (!Sirit::ValidId(ctx.vertex_index)) {
        ctx.vertex_index = DefineBuiltIn(ctx, ctx.U32[1], spv::BuiltIn::VertexIndex);
    }
    if (!Sirit::ValidId(ctx.instance_index)) {
        ctx.instance_index = DefineBuiltIn(ctx, ctx.U32[1], spv::BuiltIn::InstanceIndex);
    }
    const u32 generics{ctx.runtime_info.geometry_record_generics};
    const Id func{ctx.OpFunction(ctx.void_id, spv::FunctionControlMask::MaskNone,
                                 ctx.TypeFunction(ctx.void_id))};
    ctx.AddLabel();
    const Id vertex{ctx.OpISub(ctx.U32[1], ctx.OpLoad(ctx.U32[1], ctx.vertex_index),
                               LoadParam(ctx, Param::VertexBase))};
    const Id instance{ctx.OpISub(ctx.U32[1], ctx.OpLoad(ctx.U32[1], ctx.instance_index),
                                 LoadParam(ctx, Param::InstanceBase))};
    const Id capacity{LoadParam(ctx, Param::Capacity)};
    const Id merge{BeginIf(ctx, ctx.OpULessThan(ctx.U1, vertex, capacity))};
    const Id record{ctx.OpIAdd(ctx.U32[1], ctx.OpIMul(ctx.U32[1], instance, capacity), vertex)};
    const Id base{ctx.OpIMul(ctx.U32[1], record, ctx.Const(RecordWords(generics)))};
    StoreRecord(ctx, ctx.geometry_records, base, generics, ctx.output_f32);
    EndIf(ctx, merge);
    ctx.OpReturn();
    ctx.OpFunctionEnd();
    ctx.geometry_capture_func = func;
}

void DefineEmitFunctions(EmitContext& ctx, const IR::Program& program) {
    const u32 generics{EmittedGenerics(program)};
    const u32 max_vertices{program.output_vertices};
    const u32 max_indices{max_vertices * 2};
    {
        const Id func{ctx.OpFunction(ctx.void_id, spv::FunctionControlMask::MaskNone,
                                     ctx.TypeFunction(ctx.void_id))};
        ctx.AddLabel();
        const Id emitted{ctx.OpLoad(ctx.U32[1], ctx.geometry_emitted)};
        const Id count{ctx.OpLoad(ctx.U32[1], ctx.geometry_index_count)};
        const Id fits{ctx.OpLogicalAnd(ctx.U1,
                                       ctx.OpULessThan(ctx.U1, emitted, ctx.Const(max_vertices)),
                                       ctx.OpULessThan(ctx.U1, count, ctx.Const(max_indices)))};
        const Id merge{BeginIf(ctx, fits)};
        const Id slot{
            ctx.OpIAdd(ctx.U32[1], ctx.OpLoad(ctx.U32[1], ctx.geometry_out_base), emitted)};
        const Id base{ctx.OpIMul(ctx.U32[1], slot, ctx.Const(RecordWords(generics)))};
        StoreRecord(ctx, ctx.geometry_out_vertices, base, generics, ctx.output_f32);
        const Id index{
            ctx.OpIAdd(ctx.U32[1], ctx.OpLoad(ctx.U32[1], ctx.geometry_index_base), count)};
        StoreWord(ctx, ctx.geometry_out_indices, index, slot);
        ctx.OpStore(ctx.geometry_emitted, ctx.OpIAdd(ctx.U32[1], emitted, ctx.Const(1U)));
        ctx.OpStore(ctx.geometry_index_count, ctx.OpIAdd(ctx.U32[1], count, ctx.Const(1U)));
        EndIf(ctx, merge);
        ctx.OpReturn();
        ctx.OpFunctionEnd();
        ctx.geometry_emit_func = func;
    }
    {
        const Id func{ctx.OpFunction(ctx.void_id, spv::FunctionControlMask::MaskNone,
                                     ctx.TypeFunction(ctx.void_id))};
        ctx.AddLabel();
        const Id count{ctx.OpLoad(ctx.U32[1], ctx.geometry_index_count)};
        const Id merge{BeginIf(ctx, ctx.OpULessThan(ctx.U1, count, ctx.Const(max_indices)))};
        const Id index{
            ctx.OpIAdd(ctx.U32[1], ctx.OpLoad(ctx.U32[1], ctx.geometry_index_base), count)};
        StoreWord(ctx, ctx.geometry_out_indices, index, ctx.Const(RESTART_INDEX));
        ctx.OpStore(ctx.geometry_index_count, ctx.OpIAdd(ctx.U32[1], count, ctx.Const(1U)));
        EndIf(ctx, merge);
        ctx.OpReturn();
        ctx.OpFunctionEnd();
        ctx.geometry_end_func = func;
    }
}

Id StreamPosition(EmitContext& ctx, Id primitive, u32 vertex, Id primitive_count) {
    const u32 num_vertices{InputTopologyVertices::vertices(ctx.runtime_info.input_topology)};
    const Id k{ctx.Const(vertex)};
    switch (ctx.runtime_info.geometry_assembly) {
    case PrimitiveAssembly::List:
        return ctx.OpIAdd(ctx.U32[1], ctx.OpIMul(ctx.U32[1], primitive, ctx.Const(num_vertices)),
                          k);
    case PrimitiveAssembly::Strip:
        if (num_vertices == 3 && vertex < 2) {
            const Id odd{ctx.OpBitwiseAnd(ctx.U32[1], primitive, ctx.Const(1U))};
            const Id offset{vertex == 0 ? odd : ctx.OpISub(ctx.U32[1], ctx.Const(1U), odd)};
            return ctx.OpIAdd(ctx.U32[1], primitive, offset);
        }
        return ctx.OpIAdd(ctx.U32[1], primitive, k);
    case PrimitiveAssembly::Fan:
        if (vertex == 0) {
            return ctx.u32_zero_value;
        }
        return ctx.OpIAdd(ctx.U32[1], primitive, k);
    case PrimitiveAssembly::Loop: {
        if (vertex == 0) {
            return primitive;
        }
        const Id next{ctx.OpIAdd(ctx.U32[1], primitive, ctx.Const(1U))};
        return ctx.OpSelect(ctx.U32[1], ctx.OpIEqual(ctx.U1, next, primitive_count),
                            ctx.u32_zero_value, next);
    }
    }
    return primitive;
}

Id LoadIndex(EmitContext& ctx, Id position, Id index_size, Id indexed) {
    const Id is_word{ctx.OpIEqual(ctx.U1, index_size, ctx.Const(4U))};
    const Id is_half{ctx.OpIEqual(ctx.U1, index_size, ctx.Const(2U))};
    const Id word{ctx.OpSelect(
        ctx.U32[1], is_word, position,
        ctx.OpSelect(ctx.U32[1], is_half, ctx.OpShiftRightLogical(ctx.U32[1], position, ctx.Const(1U)),
                     ctx.OpShiftRightLogical(ctx.U32[1], position, ctx.Const(2U))))};
    const Id shift{ctx.OpSelect(
        ctx.U32[1], is_word, ctx.u32_zero_value,
        ctx.OpSelect(ctx.U32[1], is_half,
                     ctx.OpShiftLeftLogical(
                         ctx.U32[1], ctx.OpBitwiseAnd(ctx.U32[1], position, ctx.Const(1U)),
                         ctx.Const(4U)),
                     ctx.OpShiftLeftLogical(
                         ctx.U32[1], ctx.OpBitwiseAnd(ctx.U32[1], position, ctx.Const(3U)),
                         ctx.Const(3U))))};
    const Id mask{ctx.OpSelect(ctx.U32[1], is_word, ctx.Const(0xFFFFFFFFU),
                               ctx.OpSelect(ctx.U32[1], is_half, ctx.Const(0xFFFFU),
                                            ctx.Const(0xFFU)))};
    const Id value{LoadWord(ctx, ctx.geometry_indices,
                            ctx.OpSelect(ctx.U32[1], indexed, word, ctx.u32_zero_value))};
    return ctx.OpBitwiseAnd(ctx.U32[1], ctx.OpShiftRightLogical(ctx.U32[1], value, shift), mask);
}

void LoadComponent(EmitContext& ctx, Id pointer_type, Id component_type, Id variable, Id vertex,
                   u32 element, Id record_base, u32 word, Id in_range) {
    const Id bits{LoadWord(ctx, ctx.geometry_records,
                           ctx.OpIAdd(ctx.U32[1], record_base, ctx.Const(word)))};
    const Id fallback{ctx.Const(element == 3 ? 0x3f800000U : 0U)};
    const Id value{ctx.OpSelect(ctx.U32[1], in_range, bits, fallback)};
    const Id pointer{ctx.OpAccessChain(pointer_type, variable, vertex, ctx.Const(element))};
    ctx.OpStore(pointer, component_type.value == ctx.U32[1].value ? value
                                                                    : ctx.OpBitcast(component_type, value));
}

Id LoadVertex(EmitContext& ctx, u32 vertex, Id primitive, Id instance, Id primitive_count) {
    const Id position{StreamPosition(ctx, primitive, vertex, primitive_count)};
    const Id index_size{LoadParam(ctx, Param::IndexSize)};
    const Id first_index{LoadParam(ctx, Param::FirstIndex)};
    const Id base_vertex{LoadParam(ctx, Param::BaseVertex)};
    const Id indexed{ctx.OpINotEqual(ctx.U1, index_size, ctx.u32_zero_value)};
    const Id index{
        LoadIndex(ctx, ctx.OpIAdd(ctx.U32[1], first_index, position), index_size, indexed)};
    const Id restart{ctx.OpLogicalAnd(
        ctx.U1, indexed, ctx.OpIEqual(ctx.U1, index, LoadParam(ctx, Param::RestartIndex)))};
    const Id vertex_id{ctx.OpIAdd(ctx.U32[1], base_vertex,
                                  ctx.OpSelect(ctx.U32[1], indexed, index, position))};
    const Id relative{ctx.OpISub(ctx.U32[1], vertex_id, LoadParam(ctx, Param::VertexBase))};
    const Id capacity{LoadParam(ctx, Param::Capacity)};
    const Id in_range{ctx.OpULessThan(ctx.U1, relative, capacity)};
    const Id record{ctx.OpIAdd(ctx.U32[1], ctx.OpIMul(ctx.U32[1], instance, capacity),
                               ctx.OpSelect(ctx.U32[1], in_range, relative, ctx.u32_zero_value))};
    const u32 generics{ctx.runtime_info.geometry_record_generics};
    const Id record_base{ctx.OpIMul(ctx.U32[1], record, ctx.Const(RecordWords(generics)))};
    const Id vertex_id_const{ctx.Const(vertex)};
    if (Sirit::ValidId(ctx.input_position)) {
        for (u32 element = 0; element < 4; ++element) {
            LoadComponent(ctx, ctx.input_f32, ctx.F32[1], ctx.input_position, vertex_id_const,
                          element, record_base, element, in_range);
        }
    }
    u32 word{4};
    for (u32 index_generic = 0; index_generic < IR::NUM_GENERICS; ++index_generic) {
        if (((generics >> index_generic) & 1) == 0) {
            continue;
        }
        const InputGenericInfo& generic{ctx.input_generics[index_generic]};
        if (Sirit::ValidId(generic.id)) {
            for (u32 element = 0; element < 4; ++element) {
                LoadComponent(ctx, generic.pointer_type, generic.component_type, generic.id,
                              vertex_id_const, element, record_base, word + element, in_range);
            }
        }
        word += 4;
    }
    return ctx.OpLogicalAnd(ctx.U1, in_range, ctx.OpLogicalNot(ctx.U1, restart));
}

void FillRestart(EmitContext& ctx, Id begin, Id end) {
    ctx.OpStore(ctx.geometry_loop_counter, begin);
    const Id header{ctx.OpLabel()};
    const Id check{ctx.OpLabel()};
    const Id body{ctx.OpLabel()};
    const Id continue_label{ctx.OpLabel()};
    const Id merge{ctx.OpLabel()};
    ctx.OpBranch(header);
    ctx.AddLabel(header);
    ctx.OpLoopMerge(merge, continue_label, spv::LoopControlMask::MaskNone);
    ctx.OpBranch(check);
    ctx.AddLabel(check);
    const Id counter{ctx.OpLoad(ctx.U32[1], ctx.geometry_loop_counter)};
    ctx.OpBranchConditional(ctx.OpULessThan(ctx.U1, counter, end), body, merge);
    ctx.AddLabel(body);
    StoreWord(ctx, ctx.geometry_out_indices, counter, ctx.Const(RESTART_INDEX));
    ctx.OpBranch(continue_label);
    ctx.AddLabel(continue_label);
    ctx.OpStore(ctx.geometry_loop_counter, ctx.OpIAdd(ctx.U32[1], counter, ctx.Const(1U)));
    ctx.OpBranch(header);
    ctx.AddLabel(merge);
}

}

void DefineGeometryEmulation(EmitContext& ctx, const IR::Program& program) {
    const RuntimeInfo& info{ctx.runtime_info};
    const u32 binding{info.geometry_binding};
    if (info.geometry_emulation == GeometryEmulation::CaptureVertex &&
        ctx.stage == Stage::VertexB) {
        ctx.geometry_records = DefineBuffer(ctx, binding, "geometry_records");
        DefineCaptureFunction(ctx);
        return;
    }
    if (!ctx.geometry_compute) {
        return;
    }
    ctx.geometry_records = DefineBuffer(ctx, binding, "geometry_records");
    ctx.geometry_indices = DefineBuffer(ctx, binding + 1, "geometry_indices");
    ctx.global_invocation_id = DefineBuiltIn(ctx, ctx.U32[3], spv::BuiltIn::GlobalInvocationId);
    if (!info.geometry_emits_vertices) {
        return;
    }
    ctx.geometry_out_vertices = DefineBuffer(ctx, binding + 2, "geometry_out_vertices");
    ctx.geometry_out_indices = DefineBuffer(ctx, binding + 3, "geometry_out_indices");
    ctx.geometry_emitted = DefinePrivate(ctx, "geometry_emitted");
    ctx.geometry_index_count = DefinePrivate(ctx, "geometry_index_count");
    ctx.geometry_out_base = DefinePrivate(ctx, "geometry_out_base");
    ctx.geometry_index_base = DefinePrivate(ctx, "geometry_index_base");
    ctx.geometry_loop_counter = DefinePrivate(ctx, "geometry_loop_counter");
    DefineEmitFunctions(ctx, program);
}

Id DefineGeometryComputeMain(EmitContext& ctx, const IR::Program& program, Id body) {
    const RuntimeInfo& info{ctx.runtime_info};
    const Id main{ctx.OpFunction(ctx.void_id, spv::FunctionControlMask::MaskNone,
                                 ctx.TypeFunction(ctx.void_id))};
    ctx.AddLabel();
    const Id invocation{ctx.OpLoad(ctx.U32[3], ctx.global_invocation_id)};
    const Id thread{ctx.OpCompositeExtract(ctx.U32[1], invocation, 0U)};
    const Id instance{ctx.OpCompositeExtract(ctx.U32[1], invocation, 1U)};
    const u32 invocations{(std::max)(program.invocations, 1U)};
    const Id primitive{invocations > 1
                           ? ctx.OpUDiv(ctx.U32[1], thread, ctx.Const(invocations))
                           : thread};
    const Id primitive_count{LoadParam(ctx, Param::PrimitiveCount)};
    const Id in_range_merge{BeginIf(ctx, ctx.OpULessThan(ctx.U1, primitive, primitive_count))};
    if (Sirit::ValidId(ctx.primitive_id)) {
        ctx.OpStore(ctx.primitive_id, primitive);
    }
    if (Sirit::ValidId(ctx.invocation_id)) {
        ctx.OpStore(ctx.invocation_id,
                    invocations > 1 ? ctx.OpUMod(ctx.U32[1], thread, ctx.Const(invocations))
                                    : ctx.u32_zero_value);
    }
    Id complete{ctx.true_value};
    const u32 num_vertices{InputTopologyVertices::vertices(info.input_topology)};
    for (u32 vertex = 0; vertex < num_vertices; ++vertex) {
        const Id loaded{LoadVertex(ctx, vertex, primitive, instance, primitive_count)};
        complete = ctx.OpLogicalAnd(ctx.U1, complete, loaded);
    }
    if (info.geometry_emits_vertices) {
        const u32 max_vertices{program.output_vertices};
        const Id owner{ctx.OpIAdd(
            ctx.U32[1], ctx.OpIMul(ctx.U32[1], instance, ctx.OpIMul(ctx.U32[1], primitive_count,
                                                                  ctx.Const(invocations))),
            thread)};
        const Id index_base{ctx.OpIMul(ctx.U32[1], owner, ctx.Const(max_vertices * 2))};
        ctx.OpStore(ctx.geometry_out_base, ctx.OpIMul(ctx.U32[1], owner, ctx.Const(max_vertices)));
        ctx.OpStore(ctx.geometry_index_base, index_base);
        ctx.OpStore(ctx.geometry_emitted, ctx.u32_zero_value);
        ctx.OpStore(ctx.geometry_index_count, ctx.u32_zero_value);
        FillRestart(ctx, index_base,
                    ctx.OpIAdd(ctx.U32[1], index_base, ctx.Const(max_vertices * 2)));
    }
    const Id complete_merge{BeginIf(ctx, complete)};
    ctx.OpFunctionCall(ctx.void_id, body);
    EndIf(ctx, complete_merge);
    EndIf(ctx, in_range_merge);
    ctx.OpReturn();
    ctx.OpFunctionEnd();
    return main;
}

std::vector<u32> EmitGeometryReplayVertex(const Profile& profile, u32 generics, u32 binding) {
    Sirit::Module module{profile.supported_spirv};
    module.AddCapability(spv::Capability::Shader);
    const Id void_id{module.TypeVoid()};
    const Id u32_id{module.TypeInt(32, false)};
    const Id f32_id{module.TypeFloat(32)};
    const Id vec4_id{module.TypeVector(f32_id, 4)};
    const Id array_type{module.TypeRuntimeArray(u32_id)};
    module.Decorate(array_type, spv::Decoration::ArrayStride, 4U);
    const Id struct_type{module.TypeStruct(array_type)};
    module.Decorate(struct_type, spv::Decoration::Block);
    module.MemberDecorate(struct_type, 0, spv::Decoration::Offset, 0U);
    const Id buffer{module.AddGlobalVariable(
        module.TypePointer(spv::StorageClass::StorageBuffer, struct_type),
        spv::StorageClass::StorageBuffer)};
    module.Decorate(buffer, spv::Decoration::Binding, binding);
    module.Decorate(buffer, spv::Decoration::DescriptorSet, 0U);
    module.Decorate(buffer, spv::Decoration::NonWritable);

    std::vector<Id> interfaces;
    const Id vertex_index{module.AddGlobalVariable(
        module.TypePointer(spv::StorageClass::Input, u32_id), spv::StorageClass::Input)};
    module.Decorate(vertex_index, spv::Decoration::BuiltIn, spv::BuiltIn::VertexIndex);
    interfaces.push_back(vertex_index);
    const Id output_vec4{module.TypePointer(spv::StorageClass::Output, vec4_id)};
    const Id position{module.AddGlobalVariable(output_vec4, spv::StorageClass::Output)};
    module.Decorate(position, spv::Decoration::BuiltIn, spv::BuiltIn::Position);
    interfaces.push_back(position);
    std::vector<std::pair<u32, Id>> outputs;
    for (u32 index = 0; index < IR::NUM_GENERICS; ++index) {
        if (((generics >> index) & 1) == 0) {
            continue;
        }
        const Id output{module.AddGlobalVariable(output_vec4, spv::StorageClass::Output)};
        module.Decorate(output, spv::Decoration::Location, index);
        interfaces.push_back(output);
        outputs.emplace_back(index, output);
    }
    if (profile.supported_spirv >= 0x00010400) {
        interfaces.push_back(buffer);
    }

    const Id main{module.OpFunction(void_id, spv::FunctionControlMask::MaskNone,
                                    module.TypeFunction(void_id))};
    module.AddLabel();
    const Id word_pointer{module.TypePointer(spv::StorageClass::StorageBuffer, u32_id)};
    const Id zero{module.Constant(u32_id, 0U)};
    const Id base{module.OpIMul(u32_id, module.OpLoad(u32_id, vertex_index),
                                module.Constant(u32_id, RecordWords(generics)))};
    const auto load_vec4 = [&](u32 word) {
        std::array<Id, 4> components;
        for (u32 element = 0; element < 4; ++element) {
            const Id offset{module.OpIAdd(u32_id, base, module.Constant(u32_id, word + element))};
            const Id bits{module.OpLoad(u32_id,
                                        module.OpAccessChain(word_pointer, buffer, zero, offset))};
            components[element] = module.OpBitcast(f32_id, bits);
        }
        return module.OpCompositeConstruct(vec4_id, components);
    };
    module.OpStore(position, load_vec4(0));
    u32 word{4};
    for (const auto& [index, output] : outputs) {
        module.OpStore(output, load_vec4(word));
        word += 4;
    }
    module.OpReturn();
    module.OpFunctionEnd();
    module.AddEntryPoint(spv::ExecutionModel::Vertex, main, "main", interfaces);
    return module.Assemble();
}

}
