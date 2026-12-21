// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
namespace nwvita::official {
inline bool thermal_preparation_allowed(int state,bool enabled) {return !enabled || state<2;}
struct ThermalController {
    int state=0;
    bool enabled=true, limited=false, autoPaused=false;
    uint64_t transitions=0;
    double secondsInSerious=0, secondsInCritical=0;
    double previous=-1, coolSince=-1;
    void sample(int next, bool on, bool running, double now) {
        next=std::clamp(next,0,3);
        if(previous>=0) {
            const double dt=std::max(0.,now-previous);
            if(state==2) secondsInSerious+=dt;
            if(state==3) secondsInCritical+=dt;
        }
        previous=now;
        if(next!=state) {++transitions;state=next;}
        enabled=on;
        if(!on) {limited=false;autoPaused=false;coolSince=-1;return;}
        if(state>=2) {limited=true;coolSince=-1;}
        else if(limited) {
            if(coolSince<0) coolSince=now;
            if(now-coolSince>=30) {limited=false;coolSince=-1;}
        }
        if(!running) autoPaused=false;
        else if(state==3) autoPaused=true;
    }
    bool canResume() const {return !enabled || state<3;}
    bool resume() {if(!canResume())return false;autoPaused=false;return true;}
    int displayHz(int userRate) const {return limited?std::min(30,userRate):userRate;}
    double resolution(double userScale) const {return limited?1.:userScale;}
};
}
