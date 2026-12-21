// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FUSED_UARCH
#define NW_NOJIT_VU1_FUSED_UARCH 0
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
#if NW_NOJIT_VU1_RECORDS
#error NW_NOJIT_VU1_FUSED_UARCH is incompatible with NW_NOJIT_VU1_RECORDS; measure each lane separately
#endif
#if !(NW_NOJIT_VU1_FUSED_PAIRS && NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_LEAN_ARITH) || NW_VU1_BOOKKEEPING || NW_NOJIT_VU1_STATIC_FLAGS || NW_NOJIT_VU1_SCHEDULED_FLAGS2
#error FUSED_UARCH requires fused lean pairs and eager flag/bookkeeping handlers
#endif
#endif
