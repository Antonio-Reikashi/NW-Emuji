// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "MTVU.h"

enum UnpackOffset {
	OFFSET_X = 0,
	OFFSET_Y = 1,
	OFFSET_Z = 2,
	OFFSET_W = 3
};

static __fi u32 setVifRow(vifStruct& vif, u32 reg, u32 data) {
	vif.MaskRow._u32[reg] = data;
	return data;
}

// cycle derives from vif.cl
// mode derives from vifRegs.mode
template< uint idx, uint mode, bool doMask >
static __ri void writeXYZW(u32 offnum, u32 &dest, u32 data) {
	int n = 0;

	vifStruct& vif = MTVU_VifX;

	if (doMask) {
		const VIFregisters& regs = MTVU_VifXRegs;
		switch (vif.cl) {
			case 0:  n = (regs.mask >> (offnum * 2)) & 0x3;		break;
			case 1:  n = (regs.mask >> ( 8 + (offnum * 2))) & 0x3;	break;
			case 2:  n = (regs.mask >> (16 + (offnum * 2))) & 0x3;	break;
			default: n = (regs.mask >> (24 + (offnum * 2))) & 0x3;	break;
		}
	}

	// Four possible types of masking are handled below:
	//   0 - Data
	//   1 - MaskRow
	//   2 - MaskCol
	//   3 - Write protect

	switch (n) {
		case 0:
			switch (mode) {
				case 1:  dest = data + vif.MaskRow._u32[offnum]; break;
				case 2:  dest = setVifRow(vif, offnum, vif.MaskRow._u32[offnum] + data); break;
				case 3:  dest = setVifRow(vif, offnum, data); break;
				default: dest = data; break;
			}
			break;
		case 1: dest = vif.MaskRow._u32[offnum]; break;
		case 2: dest = vif.MaskCol._u32[std::min(vif.cl,3)]; break;
		case 3: break;
	}
}
#define tParam idx,mode,doMask

template < uint idx, uint mode, bool doMask, class T >
static void UNPACK_S(u32* dest, const T* src)
{
	u32 data = *src;

	//S-# will always be a complete packet, no matter what. So we can skip the offset bits
	writeXYZW<tParam>(OFFSET_X, *(dest+0), data);
	writeXYZW<tParam>(OFFSET_Y, *(dest+1), data);
	writeXYZW<tParam>(OFFSET_Z, *(dest+2), data);
	writeXYZW<tParam>(OFFSET_W, *(dest+3), data);
}

// The PS2 console actually writes v1v0v1v0 for all V2 unpacks -- the second v1v0 pair
// being officially "indeterminate" but some games very much depend on it.
template < uint idx, uint mode, bool doMask, class T >
static void UNPACK_V2(u32* dest, const T* src)
{
	writeXYZW<tParam>(OFFSET_X, *(dest+0), *(src+0));
	writeXYZW<tParam>(OFFSET_Y, *(dest+1), *(src+1));
	writeXYZW<tParam>(OFFSET_Z, *(dest+2), *(src+0));
	writeXYZW<tParam>(OFFSET_W, *(dest+3), *(src+1));
}

// V3 and V4 unpacks both use the V4 unpack logic, even though most of the OFFSET_W fields
// during V3 unpacking end up being overwritten by the next unpack.  This is confirmed real
// hardware behavior that games such as Ape Escape 3 depend on.
template < uint idx, uint mode, bool doMask, class T >
static void UNPACK_V4(u32* dest, const T* src)
{
	writeXYZW<tParam>(OFFSET_X, *(dest+0), *(src+0));
	writeXYZW<tParam>(OFFSET_Y, *(dest+1), *(src+1));
	writeXYZW<tParam>(OFFSET_Z, *(dest+2), *(src+2));
	writeXYZW<tParam>(OFFSET_W, *(dest+3), *(src+3));
}

// V4_5 unpacks do not support the MODE register, and act as mode==0 always.
template< uint idx, bool doMask >
static void UNPACK_V4_5(u32 *dest, const u32* src)
{
	u32 data = *src;

	writeXYZW<idx,0,doMask>(OFFSET_X, *(dest+0),	((data & 0x001f) << 3));
	writeXYZW<idx,0,doMask>(OFFSET_Y, *(dest+1),	((data & 0x03e0) >> 2));
	writeXYZW<idx,0,doMask>(OFFSET_Z, *(dest+2),	((data & 0x7c00) >> 7));
	writeXYZW<idx,0,doMask>(OFFSET_W, *(dest+3),	((data & 0x8000) >> 8));
}

static void UNPACK_INVALID(u32* dest, const u32* src)
{
	Console.Warning("Vpu/Vif: Invalid Unpack");
}

// =====================================================================================================

// --------------------------------------------------------------------------------------
//  Main table for function unpacking.
// --------------------------------------------------------------------------------------
// The extra data bsize/dsize/etc are all duplicated between the doMask enabled and
// disabled versions.  This is probably simpler and more efficient than bothering
// to generate separate tables.
//
// The double-cast function pointer nonsense is to appease GCC, which gives some rather
// cryptic error about being unable to deduce the type parameters (I think it's a bug
// relating to __fastcall, which I recall having some other places as well).  It's fixed
// by explicitly casting the function to itself prior to casting it to what we need it
// to be cast as. --air
//

#define _upk              (UNPACKFUNCTYPE)
#define _unpk(usn, bits)  (UNPACKFUNCTYPE_##usn##bits)
#define _unpk_invalid     (UNPACKFUNCTYPE)UNPACK_INVALID

#define UnpackFuncSet( vt, idx, mode, usn, doMask ) \
	(UNPACKFUNCTYPE)_unpk(u,32)		UNPACK_##vt<idx, mode, doMask, u32>, \
	(UNPACKFUNCTYPE)_unpk(usn,16)	UNPACK_##vt<idx, mode, doMask, usn##16>, \
	(UNPACKFUNCTYPE)_unpk(usn,8)	UNPACK_##vt<idx, mode, doMask, usn##8> \

#define UnpackV4_5set(idx, doMask) \
	(UNPACKFUNCTYPE)_unpk(u,32) UNPACK_V4_5<idx, doMask> \

#define UnpackModeSet(idx, mode) \
	UnpackFuncSet( S,  idx, mode, s, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V2, idx, mode, s, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, s, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, s, 0 ), UnpackV4_5set(idx, 0), \
 \
	UnpackFuncSet( S,  idx, mode, s, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V2, idx, mode, s, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, s, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, s, 1 ), UnpackV4_5set(idx, 1), \
 \
	UnpackFuncSet( S,  idx, mode, u, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V2, idx, mode, u, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, u, 0 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, u, 0 ), UnpackV4_5set(idx, 0), \
 \
	UnpackFuncSet( S,  idx, mode, u, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V2, idx, mode, u, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, u, 1 ), _unpk_invalid,  \
	UnpackFuncSet( V4, idx, mode, u, 1 ), UnpackV4_5set(idx, 1)

alignas(16) const UNPACKFUNCTYPE VIFfuncTable[2][4][4 * 4 * 2 * 2] =
{
	{
		{ UnpackModeSet(0,0) },
		{ UnpackModeSet(0,1) },
		{ UnpackModeSet(0,2) },
		{ UnpackModeSet(0,3) }
	},

	{
		{ UnpackModeSet(1,0) },
		{ UnpackModeSet(1,1) },
		{ UnpackModeSet(1,2) },
		{ UnpackModeSet(1,3) }
	}
};

//----------------------------------------------------------------------------
// Unpack Setup Code
//----------------------------------------------------------------------------

_vifT void vifUnpackSetup(const u32 *data) {

	vifStruct& vifX = GetVifX;

	GetVifX.unpackcalls++;

	if (GetVifX.unpackcalls > 3)
	{
		vifExecQueue(idx);
	}
	//if (!idx) vif0FLUSH(); // Only VU0?

	vifX.usn   = (vifXRegs.code >> 14) & 0x01;
	int vifNum = (vifXRegs.code >> 16) & 0xff;

	if (vifNum == 0) vifNum = 256;
	vifXRegs.num =  vifNum;

	// This is for use when XGKick is synced as VIF can overwrite XG Kick data as it's transferring out
	// Test with Aggressive Inline Skating, or K-1 Premium 2005 Dynamite!
	// VU currently flushes XGKICK on VU1 end so no need for this, yet
	/*if (idx == 1 && VU1.xgkickenable && !(VU0.VI[REG_TPC].UL & 0x100))
	{
		// Catch up first, then the unpack cycles
		_vuXGKICKTransfer(cpuRegs.cycle - VU1.xgkicklastcycle, false);
		_vuXGKICKTransfer(vifNum * 2, false);
	}*/

	// Traditional-style way of calculating the gsize, based on VN/VL parameters.
	// Useful when VN/VL are known template params, but currently they are not so we use
	// the LUT instead (for now).
	//uint vl = vifX.cmd & 0x03;
	//uint vn = (vifX.cmd >> 2) & 0x3;
	//uint gsize = ((32 >> vl) * (vn+1)) / 8;

	const u8& gsize = nVifT[vifX.cmd & 0x0f];

	uint wl = vifXRegs.cycle.wl ? vifXRegs.cycle.wl : 256;

	if (wl <= vifXRegs.cycle.cl) { //Skipping write
		vifX.tag.size = ((vifNum * gsize) + 3) / 4;
	}
	else { //Filling write
		int n = vifXRegs.cycle.cl * (vifNum / wl) +
		        _limit(vifNum % wl, vifXRegs.cycle.cl);

		vifX.tag.size = ((n * gsize) + 3) >> 2;
	}

	u32 addr = vifXRegs.code;
	if (idx && ((addr>>15)&1)) addr += vif1Regs.tops;
	vifX.tag.addr = (addr<<4) & (idx ? 0x3ff0 : 0xff0);

	VIF_LOG("Unpack VIF%x, QWC %x tagsize %x", idx, vifNum, vifX.tag.size);

	vifX.cl			 = 0;
	vifX.tag.cmd	 = vifX.cmd;
	GetVifX.pass	 = 1;

	//Ugh things are never easy.
	//Alright, in most cases with V2 and V3 we only need to know if its offset 32bits.
	//However in V3-16 if the data it requires ends on a QW boundary of the source data
	//the W vector becomes 0, so we need to know how far through the current QW the data begins.
	//same happens with V3 8
	vifX.start_aligned = 4-((vifX.vifpacketsize-1) & 0x3);
	//DevCon.Warning("Aligned %d packetsize at data start %d", vifX.start_aligned, vifX.vifpacketsize - 1);
}

template void vifUnpackSetup<0>(const u32 *data);
template void vifUnpackSetup<1>(const u32 *data);

alignas(16) nVifStruct nVif[2];

// Interpreter-style SSE unpacks.  Array layout matches the interpreter C unpacks.
//  ([USN][Masking][Unpack Type]) [curCycle]
alignas(16) nVifCall nVifUpk[(2 * 2 * 16) * 4];

// This is used by the interpreted SSE unpacks only.  Recompiled SSE unpacks
// and the interpreted C unpacks use the vif.MaskRow/MaskCol members directly.
//  [MaskNumber][CycleNumber][Vector]
alignas(16) u32 nVifMask[3][4][4] = {};

// Number of bytes of data in the source stream needed for each vector.
// [equivalent to ((32 >> VL) * (VN+1)) / 8]
alignas(16) const u8 nVifT[16] = {
	4, // S-32
	2, // S-16
	1, // S-8
	0, // ----
	8, // V2-32
	4, // V2-16
	2, // V2-8
	0, // ----
	12,// V3-32
	6, // V3-16
	3, // V3-8
	0, // ----
	16,// V4-32
	8, // V4-16
	4, // V4-8
	2, // V4-5
};

// ----------------------------------------------------------------------------
template <int idx, bool doMode, bool isFill>
__ri void _nVifUnpackLoop(const u8* data);

typedef void FnType_VifUnpackLoop(const u8* data);
typedef FnType_VifUnpackLoop* Fnptr_VifUnpackLoop;

// Unpacks Until 'Num' is 0
alignas(16) static const Fnptr_VifUnpackLoop UnpackLoopTable[2][2][2] = {
	{
		{_nVifUnpackLoop<0, 0, 0>, _nVifUnpackLoop<0, 0, 1>},
		{_nVifUnpackLoop<0, 1, 0>, _nVifUnpackLoop<0, 1, 1>},
	},
	{
		{_nVifUnpackLoop<1, 0, 0>, _nVifUnpackLoop<1, 0, 1>},
		{_nVifUnpackLoop<1, 1, 0>, _nVifUnpackLoop<1, 1, 1>},
	},
};
// ----------------------------------------------------------------------------

void resetNewVif(int idx)
{
	// Safety Reset : Reassign all VIF structure info, just in case the VU1 pointers have
	// changed for some reason.

	nVif[idx].idx   = idx;
	nVif[idx].bSize = 0;
	std::memset(nVif[idx].buffer, 0, sizeof(nVif[idx].buffer));

	if (CanUseVifDynarec())
		dVifReset(idx);
}

void releaseNewVif(int idx)
{
}

static __fi u8* getVUptr(uint idx, int offset)
{
	return (u8*)(vuRegs[idx].Mem + (offset & (idx ? 0x3ff0 : 0xff0)));
}


_vifT int nVifUnpack(const u8* data)
{
	nVifStruct&   v       = nVif[idx];
	vifStruct&    vif     = GetVifX;
	VIFregisters& vifRegs = vifXRegs;

	const uint wl     = vifRegs.cycle.wl ? vifRegs.cycle.wl : 256;
	const uint ret    = std::min(vif.vifpacketsize, vif.tag.size);
	const bool isFill = (vifRegs.cycle.cl < wl);
	s32        size   = ret << 2;

	if (ret == vif.tag.size) // Full Transfer
	{
		if (v.bSize) // Last transfer was partial
		{
			memcpy(&v.buffer[v.bSize], data, size);
			v.bSize += size;
			size = v.bSize;
			data = v.buffer;

			vif.cl = 0;
			vifRegs.num = (vifXRegs.code >> 16) & 0xff; // grab NUM form the original VIFcode input.
			if (!vifRegs.num)
				vifRegs.num = 256;
		}

		if (!idx || !THREAD_VU1)
		{
			if (CanUseVifDynarec())
				dVifUnpack<idx>(data, isFill);
			else
				_nVifUnpack(idx, data, vifRegs.mode, isFill);
		}
		else
			vu1Thread.VifUnpack(vif, vifRegs, (u8*)data, size);

		vif.pass     = 0;
		vif.tag.size = 0;
		vif.cmd      = 0;
		vifRegs.num  = 0;
		v.bSize      = 0;
	}
	else // Partial Transfer
	{
		memcpy(&v.buffer[v.bSize], data, size);
		v.bSize += size;
		vif.tag.size -= ret;

		const u8& vSize = nVifT[vif.cmd & 0x0f];

		// We need to provide accurate accounting of the NUM register, in case games decided
		// to read back from it mid-transfer.  Since so few games actually use partial transfers
		// of VIF unpacks, this code should not be any bottleneck.

		if (!isFill)
		{
			vifRegs.num -= (size / vSize);
		}
		else
		{
			int dataSize = (size / vSize);
			vifRegs.num = vifRegs.num - (((dataSize / vifRegs.cycle.cl) * (vifRegs.cycle.wl - vifRegs.cycle.cl)) + dataSize);
		}
	}

	return ret;
}

template int nVifUnpack<0>(const u8* data);
template int nVifUnpack<1>(const u8* data);

// This is used by the interpreted SSE unpacks only.  Recompiled SSE unpacks
// and the interpreted C unpacks use the vif.MaskRow/MaskCol members directly.
static void setMasks(const vifStruct& vif, const VIFregisters& v)
{
	for (int i = 0; i < 16; i++)
	{
		int m = (v.mask >> (i * 2)) & 3;
		switch (m)
		{
			case 0: // Data
				nVifMask[0][i / 4][i % 4] = 0xffffffff;
				nVifMask[1][i / 4][i % 4] = 0;
				nVifMask[2][i / 4][i % 4] = 0;
				break;
			case 1: // MaskRow
				nVifMask[0][i / 4][i % 4] = 0;
				nVifMask[1][i / 4][i % 4] = 0;
				nVifMask[2][i / 4][i % 4] = vif.MaskRow._u32[i % 4];
				break;
			case 2: // MaskCol
				nVifMask[0][i / 4][i % 4] = 0;
				nVifMask[1][i / 4][i % 4] = 0;
				nVifMask[2][i / 4][i % 4] = vif.MaskCol._u32[i / 4];
				break;
			case 3: // Write Protect
				nVifMask[0][i / 4][i % 4] = 0;
				nVifMask[1][i / 4][i % 4] = 0xffffffff;
				nVifMask[2][i / 4][i % 4] = 0;
				break;
		}
	}
}

// ----------------------------------------------------------------------------
//  Unpacking Optimization notes:
// ----------------------------------------------------------------------------
// Some games send a LOT of single-cycle packets (God of War, SotC, TriAce games, etc),
// so we always need to be weary of keeping loop setup code optimized.  It's not always
// a "win" to move code outside the loop, like normally in most other loop scenarios.
//
// The biggest bottleneck of the current code is the call/ret needed to invoke the SSE
// unpackers.  A better option is to generate the entire vifRegs.num loop code as part
// of the SSE template, and inline the SSE code into the heart of it.  This both avoids
// the call/ret and opens the door for resolving some register dependency chains in the
// current emitted functions.  (this is what zero's SSE does to get it's final bit of
// speed advantage over the new vif). --air
//
// The BEST optimizatin strategy here is to use data available to us from the UNPACK dispatch
// -- namely the unpack type and mask flag -- in combination mode and usn values -- to
// generate ~600 special versions of this function.  But since it's an interpreter, who gives
// a crap?  Really? :p
//

#if defined(NW_NOJIT_VIF_UNPACK_KERNELS) && NW_NOJIT_VIF_UNPACK_KERNELS && defined(__aarch64__)
#include <arm_neon.h>
#if defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY
static u64 s_nwVifVerifyQwords = 0, s_nwVifVerifyMismatch = 0;
#endif
template <int idx, bool isFill>
static __noinline bool nwVifUnpackKernel(const u8* data, vifStruct& vif, VIFregisters& vifRegs, int skipSize,
	u8 vSize, uint upkNum, int usn, uint mode, UNPACKFUNCTYPE original)
{
	const uint fmt = upkNum & 0x0f;
	const UNPACKFUNCTYPE plain = VIFfuncTable[idx][0][usn * 32 + fmt];
	if (plain == (UNPACKFUNCTYPE)UNPACK_INVALID)
		return false;
	if (fmt == 0x0f)
		mode = 0;
	const bool doMask = (upkNum & 0x10) != 0;
	uint32x4_t selData[4], selRow[4], selCol[4], col[4];
	for (int c = 0; c < 4; ++c)
	{
		u32 d[4], r[4], k[4];
		for (int lane = 0; lane < 4; ++lane)
		{
			const u32 n = doMask ? ((vifRegs.mask >> (c * 8 + lane * 2)) & 3u) : 0u;
			d[lane] = n == 0 ? ~0u : 0u;
			r[lane] = n == 1 ? ~0u : 0u;
			k[lane] = n == 2 ? ~0u : 0u;
		}
		selData[c] = vld1q_u32(d);
		selRow[c] = vld1q_u32(r);
		selCol[c] = vld1q_u32(k);
		col[c] = vdupq_n_u32(vif.MaskCol._u32[c]);
	}
	uint32x4_t row = vld1q_u32(vif.MaskRow._u32);
	alignas(16) u32 tmp[4];
	do
	{
		u32* dest = reinterpret_cast<u32*>(getVUptr(idx, vif.tag.addr));
		plain(tmp, data);
		const uint c = std::min(vif.cl, 3);
		const uint32x4_t d = vld1q_u32(tmp);
#if defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY
		const uint32x4_t rowPrev = row;
#endif
		uint32x4_t v;
		switch (mode)
		{
			case 1: v = vaddq_u32(d, row); break;
			case 2: v = vaddq_u32(row, d); row = vbslq_u32(selData[c], v, row); break;
			case 3: v = d; row = vbslq_u32(selData[c], d, row); break;
			default: v = d; break;
		}
		const uint32x4_t old = vld1q_u32(dest);
		const uint32x4_t out = vbslq_u32(selData[c], v, vbslq_u32(selRow[c], row, vbslq_u32(selCol[c], col[c], old)));
#if defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY
		{
			alignas(16) u32 rowBefore[4];
			vst1q_u32(rowBefore, rowPrev);
			std::memcpy(vif.MaskRow._u32, rowBefore, 16);
			original(dest, data);
			const uint32x4_t ref = vld1q_u32(dest);
			const uint32x4_t refRow = vld1q_u32(vif.MaskRow._u32);
			++s_nwVifVerifyQwords;
			if (vminvq_u32(vceqq_u32(ref, out)) != ~0u || vminvq_u32(vceqq_u32(refRow, row)) != ~0u)
			{
				if (s_nwVifVerifyMismatch++ < 16)
					Console.WriteLn("@@NW_VIF_VERIFY_MISMATCH@@ upk=%02x usn=%d mode=%u cl=%u mask=%08x", upkNum, usn, mode, vif.cl, vifRegs.mask);
			}
			if ((s_nwVifVerifyQwords & 0xFFFFF) == 0)
				Console.WriteLn("@@NW_VIF_VERIFY@@ qwords=%llu mismatches=%llu", (unsigned long long)s_nwVifVerifyQwords, (unsigned long long)s_nwVifVerifyMismatch);
		}
#endif
		vst1q_u32(dest, out);

		vif.tag.addr += 16;
		--vifRegs.num;
		++vif.cl;

		if (isFill)
		{
			if (vif.cl <= vifRegs.cycle.cl)
				data += vSize;
			else if (vif.cl == vifRegs.cycle.wl)
				vif.cl = 0;
		}
		else
		{
			data += vSize;

			if (vif.cl >= vifRegs.cycle.wl)
			{
				vif.tag.addr += skipSize;
				vif.cl = 0;
			}
		}
	} while (vifRegs.num);
	vst1q_u32(vif.MaskRow._u32, row);
	return true;
}
#endif

#if defined(NW_NOJIT_VIF_UNPACK_KERNELS2) && NW_NOJIT_VIF_UNPACK_KERNELS2 && defined(__aarch64__)
#include "Vif_UnpackKernels2.h"
#if defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY
alignas(16) static u8 s_nwK2Before[0x4000], s_nwK2After[0x4000];
static u64 s_nwK2Codes = 0, s_nwK2Mismatch = 0;
#endif
template <int idx, bool isFill>
static __noinline bool nwVifUnpackKernels2(const u8* data, vifStruct& vif, VIFregisters& vifRegs, int skipSize,
	u8 vSize, int upkNum, int usn, uint mode, UNPACKFUNCTYPE ft)
{
	const NWVifK2::Kernel k = NWVifK2::Select(static_cast<unsigned>(upkNum), usn, mode);
	if (!k)
		return false;
	u8* const mem = reinterpret_cast<u8*>(vuRegs[idx].Mem);
	constexpr uptr memSize = idx ? 0x4000 : 0x1000;
	const uptr lo = reinterpret_cast<uptr>(data);
	const uptr hi = lo + static_cast<uptr>(vifRegs.num) * 16 + 16;
	if (lo < reinterpret_cast<uptr>(mem) + memSize && hi > reinterpret_cast<uptr>(mem))
		return false;

	NWVifK2::Ctx c;
	c.mem = mem;
	c.addrMask = idx ? 0x3ff0u : 0xff0u;
	c.addr = vif.tag.addr;
	c.num = vifRegs.num;
	c.cl = vif.cl;
	c.data = data;
	c.skipSize = skipSize;
	c.vSize = vSize;
	c.cycCl = vifRegs.cycle.cl;
	c.cycWl = vifRegs.cycle.wl;
	c.isFill = isFill;
	c.mask = vifRegs.mask;
	std::memcpy(c.row, vif.MaskRow._u32, 16);
	std::memcpy(c.col, vif.MaskCol._u32, 16);
#if defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY
	std::memcpy(s_nwK2Before, mem, memSize);
	k(c);
	std::memcpy(s_nwK2After, mem, memSize);
	std::memcpy(mem, s_nwK2Before, memSize);
	do
	{
		ft(getVUptr(idx, vif.tag.addr), data);
		vif.tag.addr += 16;
		--vifRegs.num;
		++vif.cl;
		if (isFill)
		{
			if (vif.cl <= vifRegs.cycle.cl)
				data += vSize;
			else if (vif.cl == vifRegs.cycle.wl)
				vif.cl = 0;
		}
		else
		{
			data += vSize;
			if (vif.cl >= vifRegs.cycle.wl)
			{
				vif.tag.addr += skipSize;
				vif.cl = 0;
			}
		}
	} while (vifRegs.num);
	++s_nwK2Codes;
	if (std::memcmp(mem, s_nwK2After, memSize) || std::memcmp(vif.MaskRow._u32, c.row, 16) ||
		vif.tag.addr != c.addr || vifRegs.num != c.num || vif.cl != c.cl)
	{
		if (s_nwK2Mismatch++ < 16)
			Console.WriteLn("@@NW_VIF_K2_MISMATCH@@ upk=%02x usn=%d mode=%u mask=%08x cycle=%u/%u", upkNum, usn, mode,
				vifRegs.mask, vifRegs.cycle.cl, vifRegs.cycle.wl);
	}
	if ((s_nwK2Codes & 0x3FFF) == 0)
		Console.WriteLn("@@NW_VIF_K2_VERIFY@@ vifcodes=%llu mismatches=%llu", static_cast<unsigned long long>(s_nwK2Codes),
			static_cast<unsigned long long>(s_nwK2Mismatch));
#else
	(void)ft;
#if defined(NW_VIF_FASTPATH2) && NW_VIF_FASTPATH2
	if (NWVifK2::NoFillOK(c))
	{
		if (const NWVifK2::Kernel nf = NWVifK2::SelectNoFill(static_cast<unsigned>(upkNum), usn, mode))
		{
			nf(c);
			vif.tag.addr = c.addr;
			vifRegs.num = c.num;
			vif.cl = c.cl;
			std::memcpy(vif.MaskRow._u32, c.row, 16);
			return true;
		}
	}
#endif
	k(c);
	vif.tag.addr = c.addr;
	vifRegs.num = c.num;
	vif.cl = c.cl;
	std::memcpy(vif.MaskRow._u32, c.row, 16);
#endif
	return true;
}
#endif

// size - size of the packet fragment incoming from DMAC.
template <int idx, bool doMode, bool isFill>
__ri void _nVifUnpackLoop(const u8* data)
{

	vifStruct& vif = MTVU_VifX;
	VIFregisters& vifRegs = MTVU_VifXRegs;

	// skipSize used for skipping writes only
	const int skipSize = (vifRegs.cycle.cl - vifRegs.cycle.wl) * 16;

	//DevCon.WriteLn("[%d][%d][%d][num=%d][upk=%d][cl=%d][bl=%d][skip=%d]", isFill, doMask, doMode, vifRegs.num, upkNum, vif.cl, blockSize, skipSize);

	// Mode 0 historically used the generated interpreter-unpack table while
	// modes 1-3 used VIFfuncTable.  Without executable code memory that table
	// is not initialized, so mode 0 must use the same precompiled C path too.
	const bool useGeneratedModeZero = !doMode && CanUseVifDynarec();
	if (useGeneratedModeZero && (vif.cmd & 0x10))
		setMasks(vif, vifRegs);

	const int usn    = !!vif.usn;
	const int upkNum = vif.cmd & 0x1f;
	const u8& vSize  = nVifT[upkNum & 0x0f];
	//uint vl = vif.cmd & 0x03;
	//uint vn = (vif.cmd >> 2) & 0x3;
	//uint vSize = ((32 >> vl) * (vn+1)) / 8;		// size of data (in bytes) used for each write cycle

	const nVifCall* fnbase = useGeneratedModeZero ?
		&nVifUpk[((usn * 2 * 16) + upkNum) * (4 * 1)] : nullptr;
	const UNPACKFUNCTYPE ft = VIFfuncTable[idx][doMode ? vifRegs.mode : 0][((usn * 2 * 16) + upkNum)];

	pxAssume(vif.cl == 0);
	//pxAssume (vifRegs.cycle.wl > 0);

#if defined(NW_NOJIT_VIF_UNPACK_KERNELS2) && NW_NOJIT_VIF_UNPACK_KERNELS2 && defined(__aarch64__)
	if (!useGeneratedModeZero &&
		nwVifUnpackKernels2<idx, isFill>(data, vif, vifRegs, skipSize, vSize, upkNum, usn, doMode ? vifRegs.mode : 0, ft))
		return;
#endif
#if defined(NW_NOJIT_VIF_UNPACK_KERNELS) && NW_NOJIT_VIF_UNPACK_KERNELS && defined(__aarch64__)
	if (!useGeneratedModeZero && ((upkNum & 0x10) || (doMode && vifRegs.mode)))
	{
		if (nwVifUnpackKernel<idx, isFill>(data, vif, vifRegs, skipSize, vSize, upkNum, usn, doMode ? vifRegs.mode : 0, ft))
			return;
	}
#endif

	do
	{
		u8* dest = getVUptr(idx, vif.tag.addr);

		if (!useGeneratedModeZero)
		{
			ft(dest, data);
		}
		else
		{
			uint cl3 = std::min(vif.cl, 3);
			fnbase[cl3](dest, data);
		}

		vif.tag.addr += 16;
		--vifRegs.num;
		++vif.cl;

		if (isFill)
		{
			//DevCon.WriteLn("isFill!");
			if (vif.cl <= vifRegs.cycle.cl)
				data += vSize;
			else if (vif.cl == vifRegs.cycle.wl)
				vif.cl = 0;
		}
		else
		{
			data += vSize;

			if (vif.cl >= vifRegs.cycle.wl)
			{
				vif.tag.addr += skipSize;
				vif.cl = 0;
			}
		}
	} while (vifRegs.num);
}

__fi void _nVifUnpack(int idx, const u8* data, uint mode, bool isFill)
{
	UnpackLoopTable[idx][!!mode][isFill](data);
}

#if defined(NW_VIF_UNPACK_DIRECT) && NW_VIF_UNPACK_DIRECT && defined(__aarch64__)
#include "Vif_UnpackDirect.h"
bool nwVifUnpackDirect(const u8* record, const VIFregistersMTVU& regs, const u8* data)
{
	const auto field = [&](size_t at) {
		u32 v;
		std::memcpy(&v, record + at - offsetof(vifStruct, tag), 4);
		return v;
	};
	const u32 cmd = field(offsetof(vifStruct, cmd)), cl = field(offsetof(vifStruct, cl)), mode = regs.mode;
	const u32 wl = regs.cycle.wl, num = regs.num;
	if ((cmd & 0x10) || mode > 1 || regs.cycle.cl < wl || cl >= wl || !num || CanUseVifDynarec())
		return false;
	const NWVifDirect::Run run = NWVifDirect::kTable.run[mode][record[offsetof(vifStruct, usn) - offsetof(vifStruct, tag)] != 0][cmd & 15];
	if (!run)
		return false;
	run(reinterpret_cast<u8*>(VU1.Mem), field(offsetof(vifStruct, tag) + offsetof(vifCode, addr)), data, num, cl, wl, (regs.cycle.cl - wl) * 16,
		vld1q_u32(vu1Thread.vif.MaskRow._u32));
	return true;
}
#endif

#if defined(NW_VIF_FASTPATH2) && NW_VIF_FASTPATH2 && defined(NW_NOJIT_VIF_UNPACK_KERNELS2) && NW_NOJIT_VIF_UNPACK_KERNELS2 && \
	defined(__aarch64__) && !(defined(NW_NOJIT_VIF_UNPACK_VERIFY) && NW_NOJIT_VIF_UNPACK_VERIFY)
void nwVifUnpackMTVU(const u8* data, bool isFill)
{
	if (THREAD_VU1)
	{
		vifStruct& vif = vu1Thread.vif;
		VIFregisters& vifRegs = vu1Thread.vifRegs;
		const uint mode = vifRegs.mode;
		const int usn = !!vif.usn;
		const int upkNum = vif.cmd & 0x1f;
		const NWVifK2::Kernel k = NWVifK2::Select(static_cast<unsigned>(upkNum), usn, mode);
		u8* const mem = reinterpret_cast<u8*>(VU1.Mem);
		const uptr lo = reinterpret_cast<uptr>(data);
		const uptr hi = lo + static_cast<uptr>(vifRegs.num) * 16 + 16;
		if (k && !(lo < reinterpret_cast<uptr>(mem) + 0x4000 && hi > reinterpret_cast<uptr>(mem)))
		{
			NWVifK2::Ctx c;
			c.mem = mem;
			c.addrMask = 0x3ff0u;
			c.addr = vif.tag.addr;
			c.num = vifRegs.num;
			c.cl = vif.cl;
			c.data = data;
			c.skipSize = (vifRegs.cycle.cl - vifRegs.cycle.wl) * 16;
			c.vSize = nVifT[upkNum & 0x0f];
			c.cycCl = vifRegs.cycle.cl;
			c.cycWl = vifRegs.cycle.wl;
			c.isFill = isFill;
			c.mask = vifRegs.mask;
			std::memcpy(c.row, vif.MaskRow._u32, 16);
			std::memcpy(c.col, vif.MaskCol._u32, 16);
			NWVifK2::Kernel run = k;
			if (NWVifK2::NoFillOK(c))
			{
				if (const NWVifK2::Kernel nf = NWVifK2::SelectNoFill(static_cast<unsigned>(upkNum), usn, mode))
					run = nf;
			}
			run(c);
			vif.tag.addr = c.addr;
			vifRegs.num = c.num;
			vif.cl = c.cl;
			std::memcpy(vif.MaskRow._u32, c.row, 16);
			return;
		}
	}
	_nVifUnpack(1, data, vu1Thread.vifRegs.mode, isFill);
}
#endif
