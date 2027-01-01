// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstdint>
#include <mutex>
#if defined(__APPLE__)
#include <mach/mach.h>
#endif
namespace nwvita::official {
struct PresentGeneration {
    uint64_t displayed=0, pending=0, displayedUI=0, pendingUI=0;
    bool auxiliaryOnly=false;
    bool begin(uint64_t ready, uint64_t ui=0) {
        pending=ready; pendingUI=ui;
        auxiliaryOnly=ready==displayed && ui>displayedUI;
        return ready>displayed || ui>displayedUI;
    }
    void presented() { displayed=pending; displayedUI=pendingUI; }
    void reset() { displayed=pending=displayedUI=pendingUI=0; auxiliaryOnly=false; }
};
struct GuestDisplayRate {
    int rate=60, lowWindows=0, slowWindows=0;
    int sample(double fps) {
        if (!std::isfinite(fps) || fps<0) return rate;
        if (fps>34) { rate=60; lowWindows=0; slowWindows=0; }
        else if (fps<32) { if (++lowWindows>=3) rate=30; }
        else lowWindows=0;
        if (rate==30 && ++slowWindows>=15) { rate=60; lowWindows=2; slowWindows=0; }
        return rate;
    }
    void reset() { rate=60; lowWindows=slowWindows=0; }
};
struct ThreadCPUTimes { uint64_t mainNS=0, renderNS=0; bool mainValid=false, renderValid=false; };
struct EnergyCounters { ThreadCPUTimes cpu; uint64_t uiFrames=0, uiPresents=0; };
class ThreadCPUClock {
    std::mutex mutex;
#if defined(__APPLE__)
    mach_port_t port=MACH_PORT_NULL;
#endif
public:
    ~ThreadCPUClock() { clear(); }
    void clear();
    void bind_current();
    bool read(uint64_t &ns);
};
}
