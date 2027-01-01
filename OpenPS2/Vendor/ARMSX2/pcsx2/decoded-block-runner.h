// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>

namespace NoJITImprovements::Detail
{

template <typename Opcode>
struct DecodedBlockView
{
	const std::uint32_t* code = nullptr;
	const Opcode* const* opcodes = nullptr;
	const std::uint8_t* instruction_count = nullptr;
};

template <typename Opcode, typename ExecuteInstruction>
inline void RunDecodedBlock(const DecodedBlockView<Opcode>& block, std::uint32_t pc,
	ExecuteInstruction&& execute_instruction)
{
	for (std::uint32_t i = 0; i < *block.instruction_count; i++)
	{
		if (!execute_instruction(pc + (i * 4u), block.code[i], *block.opcodes[i]))
			break;
	}
}

}
