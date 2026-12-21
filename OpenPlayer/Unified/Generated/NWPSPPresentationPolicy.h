// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <mutex>
#include <cmath>
#include <algorithm>


struct NWPSPPresentationState {
    bool native = false;
    bool settings = false;
    bool playing = false;
    bool viewport = false;
    float scale = 1.0f;
    float offsetY = 0.5f;
    float offsetX = 0.5f;
    float viewportW = 0, viewportH = 0, canvasAspect = 0;
    bool outputValid = false;
    float outputX=0, outputY=0, outputW=1, outputH=1;
    int canvasW=0, canvasH=0, rotation=0;
};
inline std::atomic<int> NWPSPRenderZoomOverride{0};
inline int NWPSPRenderZoom(int configured) {
    const int zoom=NWPSPRenderZoomOverride.load(std::memory_order_relaxed);
    return zoom>0 ? zoom : configured;
}
inline std::mutex NWPSPPresentationMutex;
inline NWPSPPresentationState NWPSPPresentation;
inline NWPSPPresentationState NWPSPReadPresentation() {
    std::lock_guard<std::mutex> lock(NWPSPPresentationMutex);
    return NWPSPPresentation;
}
inline void NWPSPRecordOutputRect(float x,float y,float width,float height,int canvasW,int canvasH,int rotation) {
    std::lock_guard<std::mutex> lock(NWPSPPresentationMutex);
    if (!NWPSPPresentation.playing || NWPSPPresentation.settings || canvasW<=0 || canvasH<=0 ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) || width<0 || height<0) return;
    auto &s=NWPSPPresentation;
    s.outputX=x/canvasW; s.outputY=y/canvasH; s.outputW=width/canvasW; s.outputH=height/canvasH;
    s.canvasW=canvasW; s.canvasH=canvasH; s.rotation=rotation; s.outputValid=true;
}
inline void NWPSPSetPresentation(bool native, bool playing, bool viewport, float scale, float y, float x=0.5f, float width=0, float height=0, float canvasAspect=0) {
    std::lock_guard<std::mutex> lock(NWPSPPresentationMutex);
    if (NWPSPPresentation.native!=native) NWPSPPresentation.outputValid=false;
    NWPSPPresentation.native=native; NWPSPPresentation.playing=playing;
    NWPSPPresentation.viewport=viewport && std::isfinite(scale) && std::isfinite(y) && std::isfinite(x) && scale>0 && y>=0 && y<=1 && x>=0 && x<=1;
    NWPSPPresentation.scale=scale; NWPSPPresentation.offsetY=y; NWPSPPresentation.offsetX=x;
    NWPSPPresentation.viewportW=width; NWPSPPresentation.viewportH=height; NWPSPPresentation.canvasAspect=canvasAspect;
}
inline void NWPSPSettingsPresentation(bool settings) {
    std::lock_guard<std::mutex> lock(NWPSPPresentationMutex);
    NWPSPPresentation.settings=settings;
}
inline bool NWPSPHideNativeTouch() {
    const auto state=NWPSPReadPresentation();
    return !state.native && !state.settings;
}
template<class DisplayLayout> DisplayLayout NWPSPComposeDisplay(const DisplayLayout &stored) {
    auto runtime=stored;
    const auto state=NWPSPReadPresentation();
    if (!state.native && !state.settings && state.playing && state.viewport) {
        runtime.fDisplayScale=state.scale;
        runtime.fDisplayOffsetX=state.offsetX;
        runtime.fDisplayOffsetY=state.offsetY;
        runtime.bDisplayStretch=false;
        runtime.bDisplayIntegerScale=false;
        runtime.fDisplayAspectRatio=1.0f;
        runtime.sOverlay.clear();
    }
    return runtime;
}

inline void NWPSPConstrainOutputRect(float &x,float &y,float &width,float &height,int canvasW,int canvasH) {
    const auto state=NWPSPReadPresentation();
    if (state.settings || !state.playing || !state.viewport || canvasW<=0 || canvasH<=0 ||
        !std::isfinite(state.viewportW) || !std::isfinite(state.viewportH) ||
        state.viewportW<=0 || state.viewportH<=0 || state.viewportW>1 || state.viewportH>1) return;
    if (state.canvasAspect>0 && ((state.canvasAspect>1)!=(canvasW>canvasH))) {width=height=0;return;}
    const float left=std::ceil((state.offsetX-state.viewportW/2)*canvasW);
    const float top=std::ceil((state.offsetY-state.viewportH/2)*canvasH);
    const float right=std::floor((state.offsetX+state.viewportW/2)*canvasW);
    const float bottom=std::floor((state.offsetY+state.viewportH/2)*canvasH);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0 || right<=left || bottom<=top) {
        x=left;y=top;width=height=0;return;
    }
    const float factor=std::min(1.0f,std::min((right-left)/width,(bottom-top)/height));
    width=std::floor(width*factor);height=std::floor(height*factor);
    x=std::max(left,std::min(x,right-width));y=std::max(top,std::min(y,bottom-height));
}
