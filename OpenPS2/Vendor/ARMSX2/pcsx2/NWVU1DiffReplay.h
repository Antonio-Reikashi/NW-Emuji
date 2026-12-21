// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_CACHED_TAIL_DIFF
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK && \
    (NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK || NW_NOJIT_VU1_LEGACY_REASONS)
#define NW_NOJIT_VU1_CACHED_TAIL_DIFF 1
#else
#define NW_NOJIT_VU1_CACHED_TAIL_DIFF 0
#endif
#endif
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
namespace NWVU1DiffReplay {inline thread_local bool active=false;}
#endif
