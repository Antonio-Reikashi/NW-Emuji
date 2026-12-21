// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bit>
#include <format>
#include <initializer_list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "shader_recompiler/ir_opt/passes.h"
#include "shader_recompiler/program_header.h"

namespace Shader::Optimization {
namespace {

constexpr u32 TRIANGLE_VERTICES = 3;

struct Known {
    enum class Kind { Unknown, Constant, Input };
    Kind kind{Kind::Unknown};
    u32 constant{};
    IR::Attribute attribute{};
    u32 vertex{};
};

class Walker {
public:
    explicit Walker(u32 input_vertices_) : input_vertices{input_vertices_} {}

    Known Eval(const IR::Value& value) {
        if (value.IsImmediate()) {
            switch (value.Type()) {
            case IR::Type::U1:
                return Constant(value.U1() ? 1 : 0);
            case IR::Type::U32:
                return Constant(value.U32());
            default:
                return {};
            }
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (const auto it = known.find(inst); it != known.end()) {
            return it->second;
        }
        return known[inst] = Compute(*inst);
    }

    void SetPhi(const IR::Inst& phi, const IR::Block* predecessor) {
        for (size_t index = 0; index < phi.NumArgs(); ++index) {
            if (phi.PhiBlock(index) == predecessor) {
                known[&phi] = Eval(phi.Arg(index));
                return;
            }
        }
        known[&phi] = {};
    }

private:
    static Known Constant(u32 value) {
        return {.kind = Known::Kind::Constant, .constant = value};
    }

    std::optional<u32> Const(const IR::Value& value) {
        const Known k{Eval(value)};
        if (k.kind != Known::Kind::Constant) {
            return std::nullopt;
        }
        return k.constant;
    }

    Known Compute(const IR::Inst& inst) {
        const auto binary = [&](auto&& op) -> Known {
            const auto a{Const(inst.Arg(0))};
            const auto b{Const(inst.Arg(1))};
            return a && b ? Constant(op(*a, *b)) : Known{};
        };
        switch (inst.GetOpcode()) {
        case IR::Opcode::Identity:
        case IR::Opcode::ConditionRef:
        case IR::Opcode::BitCastU32F32:
        case IR::Opcode::BitCastF32U32:
            return Eval(inst.Arg(0));
        case IR::Opcode::InvocationInfo:
            return Constant(input_vertices << 16);
        case IR::Opcode::BitFieldUExtract: {
            const auto base{Const(inst.Arg(0))};
            const auto offset{Const(inst.Arg(1))};
            const auto count{Const(inst.Arg(2))};
            if (!base || !offset || !count || *offset >= 32 || *count == 0 || *count > 32) {
                return {};
            }
            const u32 mask{*count == 32 ? ~0U : (1U << *count) - 1};
            return Constant((*base >> *offset) & mask);
        }
        case IR::Opcode::IAdd32:
            return binary([](u32 a, u32 b) { return a + b; });
        case IR::Opcode::ISub32:
            return binary([](u32 a, u32 b) { return a - b; });
        case IR::Opcode::IMul32:
            return binary([](u32 a, u32 b) { return a * b; });
        case IR::Opcode::ShiftLeftLogical32:
            return binary([](u32 a, u32 b) { return b < 32 ? a << b : 0U; });
        case IR::Opcode::ShiftRightLogical32:
            return binary([](u32 a, u32 b) { return b < 32 ? a >> b : 0U; });
        case IR::Opcode::BitwiseAnd32:
            return binary([](u32 a, u32 b) { return a & b; });
        case IR::Opcode::BitwiseOr32:
            return binary([](u32 a, u32 b) { return a | b; });
        case IR::Opcode::ULessThan:
            return binary([](u32 a, u32 b) { return a < b ? 1U : 0U; });
        case IR::Opcode::ULessThanEqual:
            return binary([](u32 a, u32 b) { return a <= b ? 1U : 0U; });
        case IR::Opcode::UGreaterThan:
            return binary([](u32 a, u32 b) { return a > b ? 1U : 0U; });
        case IR::Opcode::UGreaterThanEqual:
            return binary([](u32 a, u32 b) { return a >= b ? 1U : 0U; });
        case IR::Opcode::IEqual:
            return binary([](u32 a, u32 b) { return a == b ? 1U : 0U; });
        case IR::Opcode::INotEqual:
            return binary([](u32 a, u32 b) { return a != b ? 1U : 0U; });
        case IR::Opcode::LogicalNot: {
            const auto a{Const(inst.Arg(0))};
            return a ? Constant(*a ? 0U : 1U) : Known{};
        }
        case IR::Opcode::LogicalAnd:
            return binary([](u32 a, u32 b) { return a && b ? 1U : 0U; });
        case IR::Opcode::LogicalOr:
            return binary([](u32 a, u32 b) { return a || b ? 1U : 0U; });
        case IR::Opcode::GetAttribute: {
            const auto vertex{Const(inst.Arg(1))};
            if (!vertex) {
                return {};
            }
            return {.kind = Known::Kind::Input, .attribute = inst.Arg(0).Attribute(), .vertex = *vertex};
        }
        default:
            return {};
        }
    }

    u32 input_vertices;
    std::unordered_map<const IR::Inst*, Known> known;
};

bool IsAllowedEffect(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::Prologue:
    case IR::Opcode::Epilogue:
    case IR::Opcode::Join:
    case IR::Opcode::Reference:
    case IR::Opcode::ConditionRef:
    case IR::Opcode::EmitVertex:
    case IR::Opcode::EndPrimitive:
    case IR::Opcode::SetAttribute:
        return true;
    default:
        return false;
    }
}

bool IsMemoryStore(IR::Opcode op) {
    const std::string name{std::format("{}", op)};
    return name.starts_with("WriteStorage") || name.starts_with("WriteGlobal") ||
           name.starts_with("StorageAtomic") || name.starts_with("GlobalAtomic") ||
           name.starts_with("ImageWrite") || name.starts_with("ImageAtomic") ||
           name.starts_with("BindlessImageWrite") || name.starts_with("BindlessImageAtomic") ||
           name.starts_with("BoundImageWrite") || name.starts_with("BoundImageAtomic");
}

bool TakesOnly(const IR::Value& value, std::initializer_list<u32> allowed, u32 depth = 0) {
    if (depth > 16) {
        return false;
    }
    if (value.IsImmediate()) {
        u32 bits{};
        switch (value.Type()) {
        case IR::Type::U1:
            bits = value.U1() ? 1 : 0;
            break;
        case IR::Type::U32:
            bits = value.U32();
            break;
        case IR::Type::F32:
            bits = std::bit_cast<u32>(value.F32());
            break;
        default:
            return false;
        }
        return std::ranges::find(allowed, bits) != allowed.end();
    }
    const IR::Inst* const inst{value.InstRecursive()};
    switch (inst->GetOpcode()) {
    case IR::Opcode::Identity:
    case IR::Opcode::BitCastU32F32:
    case IR::Opcode::BitCastF32U32:
        return TakesOnly(inst->Arg(0), allowed, depth + 1);
    case IR::Opcode::SelectU32:
    case IR::Opcode::SelectF32:
        return TakesOnly(inst->Arg(1), allowed, depth + 1) &&
               TakesOnly(inst->Arg(2), allowed, depth + 1);
    case IR::Opcode::Phi:
        for (size_t index = 0; index < inst->NumArgs(); ++index) {
            if (!TakesOnly(inst->Arg(index), allowed, depth + 1)) {
                return false;
            }
        }
        return true;
    default:
        return false;
    }
}

std::optional<IR::Attribute> CopiedInput(const IR::Value& value, u32 depth = 0) {
    if (value.IsImmediate() || depth > 16) {
        return std::nullopt;
    }
    const IR::Inst* const inst{value.InstRecursive()};
    switch (inst->GetOpcode()) {
    case IR::Opcode::Identity:
    case IR::Opcode::BitCastU32F32:
    case IR::Opcode::BitCastF32U32:
        return CopiedInput(inst->Arg(0), depth + 1);
    case IR::Opcode::GetAttribute:
        if (!inst->Arg(1).IsImmediate()) {
            return std::nullopt;
        }
        return inst->Arg(0).Attribute();
    default:
        return std::nullopt;
    }
}

std::string CheckPassthroughBody(const IR::Program& geometry,
                                 std::optional<IR::Attribute>& layer_source,
                                 std::string& left_out) {
    for (const IR::Block* const block : geometry.blocks) {
        for (const IR::Inst& inst : block->Instructions()) {
            const IR::Opcode op{inst.GetOpcode()};
            if (op == IR::Opcode::EmitVertex || op == IR::Opcode::EndPrimitive) {
                return "its passthrough program emits vertices";
            }
            if (inst.MayHaveSideEffects() && !IsAllowedEffect(op)) {
                if (!IsMemoryStore(op)) {
                    return std::format("its passthrough program uses {}", op);
                }
                const std::string name{std::format("{}", op)};
                if (left_out.find(name) == std::string::npos) {
                    left_out += left_out.empty() ? name : ", " + name;
                }
                continue;
            }
            if (op != IR::Opcode::SetAttribute) {
                continue;
            }
            const IR::Attribute attribute{inst.Arg(0).Attribute()};
            const IR::Value value{inst.Arg(1)};
            switch (attribute) {
            case IR::Attribute::Layer: {
                const std::optional<IR::Attribute> source{CopiedInput(value)};
                if (!source) {
                    return "its passthrough program computes the layer";
                }
                if (layer_source && *layer_source != *source) {
                    return "its passthrough program chooses the layer in more than one way";
                }
                layer_source = source;
                break;
            }
            case IR::Attribute::ViewportIndex:
                if (!TakesOnly(value, {0U})) {
                    return "its passthrough program chooses a viewport";
                }
                break;
            case IR::Attribute::ViewportMask:
                if (!TakesOnly(value, {0U, 1U})) {
                    return "its passthrough program sends primitives to other viewports";
                }
                break;
            default:
                return std::format("its passthrough program writes {}", attribute);
            }
        }
    }
    return {};
}

std::string WriteLayerInVertex(IR::Program& vertex, IR::Attribute layer_source) {
    IR::Block* source_block{};
    IR::Block::iterator source_inst{};
    u32 writes{};
    for (IR::Block* const block : vertex.blocks) {
        for (auto it = block->begin(); it != block->end(); ++it) {
            if (it->GetOpcode() == IR::Opcode::SetAttributeIndexed) {
                return "the vertex shader writes outputs by index";
            }
            if (it->GetOpcode() == IR::Opcode::SetAttribute &&
                it->Arg(0).Attribute() == layer_source) {
                source_block = block;
                source_inst = it;
                ++writes;
            }
        }
    }
    if (writes != 1) {
        return std::format("the vertex shader writes the layer source {} {} times", layer_source,
                           writes);
    }
    source_block->PrependNewInst(std::next(source_inst), IR::Opcode::SetAttribute,
                                 {IR::Value{IR::Attribute::Layer}, source_inst->Arg(1),
                                  source_inst->Arg(2)});
    vertex.info.stores.Set(IR::Attribute::Layer, true);
    return {};
}

}

std::string FoldGeometryIntoVertex(IR::Program& vertex, const IR::Program& geometry,
                                   u32 input_vertices, std::string* left_out) {
    if (geometry.stage != Stage::Geometry || vertex.stage != Stage::VertexB) {
        return "the stage before it is not a vertex shader";
    }
    if (geometry.is_geometry_passthrough) {
        if (geometry.invocations > 1) {
            return std::format("it runs {} invocations per primitive", geometry.invocations);
        }
        std::optional<IR::Attribute> layer_source;
        std::string stores;
        if (std::string refused{CheckPassthroughBody(geometry, layer_source, stores)};
            !refused.empty()) {
            return refused;
        }
        if (left_out != nullptr) {
            *left_out = std::move(stores);
        }
        return layer_source ? WriteLayerInVertex(vertex, *layer_source) : std::string{};
    }
    if (input_vertices != TRIANGLE_VERTICES) {
        return "its input primitives are not triangles";
    }
    if (geometry.invocations > 1) {
        return std::format("it runs {} invocations per primitive", geometry.invocations);
    }
    if (geometry.output_topology != OutputTopology::TriangleStrip) {
        return "it does not output triangles";
    }

    Walker walker{input_vertices};
    std::vector<std::map<IR::Attribute, Known>> emitted(1);
    const IR::Block* previous{};
    const IR::Block* skip_to{};
    std::string refused;
    const auto run_block = [&](const IR::Block& block) {
        for (const IR::Inst& inst : block.Instructions()) {
            const IR::Opcode op{inst.GetOpcode()};
            if (op == IR::Opcode::Phi) {
                walker.SetPhi(inst, previous);
                continue;
            }
            if (inst.MayHaveSideEffects() && !IsAllowedEffect(op)) {
                refused = std::format("it uses {}", op);
                return;
            }
            switch (op) {
            case IR::Opcode::SetAttribute:
                emitted.back()[inst.Arg(0).Attribute()] = walker.Eval(inst.Arg(1));
                break;
            case IR::Opcode::EmitVertex: {
                const Known stream{walker.Eval(inst.Arg(0))};
                if (stream.kind != Known::Kind::Constant || stream.constant != 0) {
                    refused = "it writes to more than one stream";
                    return;
                }
                emitted.push_back(emitted.back());
                break;
            }
            case IR::Opcode::EndPrimitive:
                if (emitted.size() != TRIANGLE_VERTICES + 1) {
                    refused = "it ends a primitive that is not one triangle";
                    return;
                }
                break;
            default:
                break;
            }
        }
        previous = &block;
    };
    for (const IR::AbstractSyntaxNode& node : geometry.syntax_list) {
        if (!refused.empty()) {
            return refused;
        }
        switch (node.type) {
        case IR::AbstractSyntaxNode::Type::Block:
            if (skip_to != nullptr) {
                if (node.data.block != skip_to) {
                    continue;
                }
                skip_to = nullptr;
            }
            run_block(*node.data.block);
            break;
        case IR::AbstractSyntaxNode::Type::If: {
            if (skip_to != nullptr) {
                continue;
            }
            const Known cond{walker.Eval(node.data.if_node.cond)};
            if (cond.kind != Known::Kind::Constant) {
                return "it branches on something only known while it runs";
            }
            if (cond.constant == 0) {
                skip_to = node.data.if_node.merge;
            }
            break;
        }
        case IR::AbstractSyntaxNode::Type::EndIf:
        case IR::AbstractSyntaxNode::Type::Return:
        case IR::AbstractSyntaxNode::Type::Unreachable:
            break;
        default:
            if (skip_to == nullptr) {
                return "it loops";
            }
            break;
        }
    }
    if (!refused.empty()) {
        return refused;
    }
    if (emitted.size() != TRIANGLE_VERTICES + 1) {
        return std::format("it emits {} vertices", emitted.size() - 1);
    }
    emitted.pop_back();

    std::optional<IR::Attribute> layer_source;
    for (u32 index = 0; index < TRIANGLE_VERTICES; ++index) {
        for (const auto& [attribute, value] : emitted[index]) {
            if (value.kind != Known::Kind::Input) {
                return std::format("output {} is computed", attribute);
            }
            if (attribute == IR::Attribute::Layer) {
                if (layer_source && *layer_source != value.attribute) {
                    return "its vertices choose the layer differently";
                }
                layer_source = value.attribute;
                continue;
            }
            if (attribute == IR::Attribute::ViewportIndex) {
                return "it chooses a viewport";
            }
            if (value.attribute != attribute || value.vertex != index) {
                return std::format("output {} is not its input copied through", attribute);
            }
        }
    }
    if (!layer_source) {
        return "it does not choose a layer";
    }

    return WriteLayerInVertex(vertex, *layer_source);
}

}
