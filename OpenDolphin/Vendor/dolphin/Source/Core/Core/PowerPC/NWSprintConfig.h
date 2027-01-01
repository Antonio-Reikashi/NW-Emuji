// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Core/PowerPC/NWSprintLocal.h"

#ifndef NW_CI_FAST_MEM1
#define NW_CI_FAST_MEM1 1
#endif

#ifndef NW_CI_BRANCH_FOLLOW
#define NW_CI_BRANCH_FOLLOW 1
#endif

#ifndef NW_CI_FP_CONFIG
#define NW_CI_FP_CONFIG 1
#endif

#ifndef NW_CI_THREADED
#define NW_CI_THREADED 1
#endif

#ifndef NW_CI_BLOCKLINK
#define NW_CI_BLOCKLINK 1
#endif

#ifndef NW_CI_ENDBLOCK_FAST
#define NW_CI_ENDBLOCK_FAST 1
#endif

#ifndef NW_CI_SPECIALIZED
#define NW_CI_SPECIALIZED 1
#endif

#if NW_CI_BLOCKLINK && !NW_CI_THREADED
#error "NW_CI_BLOCKLINK requires NW_CI_THREADED"
#endif

#ifndef NW_CI_HISTO
#define NW_CI_HISTO 0
#endif

#ifndef NW_CI_DIRECT
#define NW_CI_DIRECT 1
#endif

#ifndef NW_CI_GP_STORE
#define NW_CI_GP_STORE 1
#endif

#ifndef NW_CI_FUSE_CMPBC
#define NW_CI_FUSE_CMPBC 0
#endif

#ifndef NW_CI_IDLE_EXT
#define NW_CI_IDLE_EXT 1
#endif
#ifndef NW_CI_IDLE_EXT_DEFAULT
#define NW_CI_IDLE_EXT_DEFAULT 1
#endif

#ifndef NW_CI_FP
#define NW_CI_FP 1
#endif

#ifndef NW_CI_FAST_MEM2
#define NW_CI_FAST_MEM2 1
#endif

#ifndef NW_CI_PSQ
#define NW_CI_PSQ 1
#endif

#ifndef NW_CI_GP_FAST
#define NW_CI_GP_FAST 1
#endif
#ifndef NW_CI_BC_SPEC
#define NW_CI_BC_SPEC 1
#endif
#ifndef NW_CI_FUSE_PAIRS
#define NW_CI_FUSE_PAIRS 1
#endif
#ifndef NW_CI_MEM_SPLIT
#define NW_CI_MEM_SPLIT 1
#endif
#ifndef NW_CI_CTX_CACHE
#define NW_CI_CTX_CACHE 1
#endif

#ifndef NW_CI_MEM_FORMS
#define NW_CI_MEM_FORMS 1
#endif

#ifndef NW_CI_HOST_DBAT
#define NW_CI_HOST_DBAT 1
#endif

#ifndef NW_CI_FAST_EXIT
#define NW_CI_FAST_EXIT 1
#endif

#ifndef NW_CI_MEM_DR
#define NW_CI_MEM_DR 1
#endif

#ifndef NW_CI_REG_SPEC
#define NW_CI_REG_SPEC 1
#endif

#ifndef NW_CI_FUSE_CMPEXIT
#define NW_CI_FUSE_CMPEXIT 1
#endif

#ifndef NW_CI_FUSE
#if NW_CI_THREADED && NW_CI_SPECIALIZED && NW_CI_DIRECT && NW_CI_FP && NW_CI_FP_CONFIG &&               \
    NW_CI_MEM_DR && NW_CI_REG_SPEC && NW_CI_PSQ && NW_CI_MEM_FORMS && NW_CI_FAST_EXIT &&                 \
    NW_CI_FUSE_CMPEXIT && NW_CI_BLOCKLINK && NW_CI_IDLE_EXT
#define NW_CI_FUSE 1
#else
#define NW_CI_FUSE 0
#endif
#endif

#ifndef NW_CI_CALL
#if defined(__aarch64__) && defined(__has_attribute)
#if __has_attribute(preserve_none)
#define NW_CI_CALL __attribute__((preserve_none))
#endif
#endif
#ifndef NW_CI_CALL
#define NW_CI_CALL
#endif
#endif
