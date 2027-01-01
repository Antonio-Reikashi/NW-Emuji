// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace nwvita::official {
struct LifecycleState {
    bool appActive = true;
    bool sceneActive = true;
    bool audioInterrupted = false;

    void applicationChanged(bool active) { appActive = active; }
    void sceneChanged(bool active) { sceneActive = active; }
    void audioChanged(bool interrupted) { audioInterrupted = interrupted; }
    template <typename SetBackground> void synchronize(SetBackground set) const {
        set(backgroundPause());
    }

    bool foreground() const { return appActive && sceneActive; }
    bool backgroundPause() const { return !foreground() || audioInterrupted; }
    bool preventIdle(bool running, bool paused) const {
        return running && !paused && !backgroundPause();
    }
    void reconcile(bool app, bool scene) { appActive = app; sceneActive = scene; }
};

struct IdleTimerLease {
    bool owns = false;
    bool previous = false;
    bool update(bool prevent, bool current) {
        if (prevent && !owns) { previous = current; owns = true; }
        if (!owns) return current;
        const bool desired = prevent || previous;
        if (!prevent) owns = false;
        return desired;
    }
};
}
