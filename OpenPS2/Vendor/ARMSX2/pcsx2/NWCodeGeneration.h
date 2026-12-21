// SPDX-License-Identifier: GPL-3.0+
#pragma once
#include "common/Pcsx2Defs.h"

namespace NWCodeGeneration
{
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
struct EEStamp
{
	uptr pages[2]{};
	u64 generations[2]{};
	u64 boundary = 0;
};
bool ReadEEStamp(u32 pc, u32 bytes, EEStamp& stamp);
void WriteEE(const void* destination, size_t bytes);
void BoundaryEE();
#else
inline void WriteEE(const void*, size_t) {}
inline void BoundaryEE() {}
#endif
#if (defined(NW_NOJIT_IOP_DECODED_BLOCKS) && NW_NOJIT_IOP_DECODED_BLOCKS) || (defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS)
u64 ReadIOPGeneration(u32 pc);
void WriteIOP(u32 address, u32 bytes);
void WriteIOPHost(const void* destination, size_t bytes);
#else
inline void WriteIOP(u32, u32) {}
inline void WriteIOPHost(const void*, size_t) {}
#endif
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
u64 ReadIOPBoundary();
void BoundaryIOP();
#endif
}
