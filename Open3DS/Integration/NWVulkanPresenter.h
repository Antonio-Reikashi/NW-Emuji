// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include "NW3DSEngine.h"
bool NWVKAttach(void *layer);
bool NWVKAttached();
bool NWVKEnvironment(unsigned command,void *data);
bool NWVKInitialize();
void NWVKResetCoreContext();
void NWVKDestroyCoreContext();
void NWVKBeginFrame();
bool NWVKPresent(unsigned width,unsigned height);
void NWVKResize(unsigned width,unsigned height);
bool NWVKCopyRGBA(uint32_t *pixels,size_t capacity,unsigned width,unsigned height);
void NWVKClose();
const char *NWVKError();
void NWVKSetTimingEnabled(bool enabled);
bool NWVKReadTimings(NW3DSGPUTimings *timings);
void NWVKReadPacing(NW3DSPacingStats *stats,bool reset);
void NWVKSetPresentTime(double hostSeconds);
void NWVKSetOutputFilter(unsigned filter,unsigned flags);
struct NWVKScreen {unsigned x,y,width,height;};
void NWVKSetFrameInfo(bool newFrame,NWVKScreen top,NWVKScreen bottom,bool unchanged);
void NWVKForgetShown();
bool NWVKHasImage();
void NWVKForgetImage();
