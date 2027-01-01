// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_CACHED_EBIT
#define NW_NOJIT_VU1_CACHED_EBIT 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_XGKICK
#define NW_NOJIT_VU1_CACHED_XGKICK 0
#endif
#ifndef NW_NOJIT_VU1_RECORDS_KICK
#define NW_NOJIT_VU1_RECORDS_KICK 0
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
static inline void NWVU1RunEbitTail(VURegs& v);
#endif
