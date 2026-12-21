// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWVulkanPresenter.h"
bool NWVKAttach(void *){return false;}
bool NWVKAttached(){return false;}
bool NWVKEnvironment(unsigned,void *){return false;}
bool NWVKInitialize(){return false;}
void NWVKResetCoreContext(){}
void NWVKDestroyCoreContext(){}
void NWVKBeginFrame(){}
bool NWVKPresent(unsigned,unsigned){return false;}
void NWVKResize(unsigned,unsigned){}
bool NWVKCopyRGBA(uint32_t *,size_t,unsigned,unsigned){return false;}
void NWVKClose(){}
const char *NWVKError(){return "Vulkan was not compiled in this framework";}
void NWVKSetTimingEnabled(bool){}
bool NWVKReadTimings(NW3DSGPUTimings *){return false;}
void NWVKReadPacing(NW3DSPacingStats *,bool){}
void NWVKSetPresentTime(double){}
void NWVKSetOutputFilter(unsigned,unsigned){}
void NWVKSetFrameInfo(bool,NWVKScreen,NWVKScreen,bool){}
void NWVKForgetShown(){}
bool NWVKHasImage(){return false;}
void NWVKForgetImage(){}
