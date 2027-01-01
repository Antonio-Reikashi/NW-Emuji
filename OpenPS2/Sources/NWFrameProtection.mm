// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWFrameProtection.h"
#include <algorithm>
#include <cmath>
#include <os/lock.h>
#include <vector>

namespace {
constexpr NSInteger kMaxRects = 64;
os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
std::vector<float> &stored() {
    static std::vector<float> *rects = new std::vector<float>;
    return *rects;
}
float storedCrop[4] = {0, 0, 1, 1};

struct Box {
    float x0, y0, x1, y1;
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
    float area() const { return std::max(0.0f, w()) * std::max(0.0f, h()); }
    Box operator|(const Box &o) const { return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)}; }
    Box shifted(float dx, float dy) const { return {x0 + dx, y0 + dy, x1 + dx, y1 + dy}; }
};

struct Track {
    Box box;
    float vx = 0, vy = 0;
    double seen = 0;
};
std::vector<Track> &tracks() {
    static std::vector<Track> *list = new std::vector<Track>;
    return *list;
}

float EdgeShift(float a0, float a1, float b0, float b1) {
    const float d0 = b0 - a0, d1 = b1 - a1;
    return std::fabs(d0) < std::fabs(d1) ? d0 : d1;
}

void Merge(std::vector<Box> &boxes, size_t limit) {
    while (boxes.size() > limit) {
        size_t bi = 0, bj = 1;
        float best = INFINITY;
        for (size_t i = 0; i < boxes.size(); i++)
            for (size_t j = i + 1; j < boxes.size(); j++) {
                const float grown = (boxes[i] | boxes[j]).area() - boxes[i].area() - boxes[j].area();
                if (grown < best) { best = grown; bi = i; bj = j; }
            }
        boxes[bi] = boxes[bi] | boxes[bj];
        boxes.erase(boxes.begin() + bj);
    }
}
}

@implementation NWFrameProtection
+ (void)setCrop:(CGRect)crop {
    os_unfair_lock_lock(&lock);
    storedCrop[0] = float(crop.origin.x);
    storedCrop[1] = float(crop.origin.y);
    storedCrop[2] = float(crop.size.width);
    storedCrop[3] = float(crop.size.height);
    os_unfair_lock_unlock(&lock);
}

+ (void)replaceRects:(const float *)rects count:(NSInteger)count within:(CGRect)area {
    const NSInteger n = rects ? std::clamp<NSInteger>(count, 0, kMaxRects) : 0;
    const float ax0 = float(CGRectGetMinX(area)), ay0 = float(CGRectGetMinY(area));
    const float ax1 = float(CGRectGetMaxX(area)), ay1 = float(CGRectGetMaxY(area));
    os_unfair_lock_lock(&lock);
    std::vector<float> kept;
    const std::vector<float> &old = stored();
    for (size_t i = 0; i + 3 < old.size(); i += 4) {
        const bool meets = old[i] < ax1 && old[i] + old[i + 2] > ax0 && old[i + 1] < ay1 && old[i + 1] + old[i + 3] > ay0;
        if (!meets)
            kept.insert(kept.end(), old.begin() + i, old.begin() + i + 4);
    }
    kept.insert(kept.end(), rects, rects + n * 4);
    if (kept.size() > size_t(kMaxRects * 4))
        kept.erase(kept.begin(), kept.end() - kMaxRects * 4);
    stored().swap(kept);
    tracks().clear();
    os_unfair_lock_unlock(&lock);
}

+ (BOOL)trackRects:(const float *)rects count:(NSInteger)count time:(double)time interval:(double)interval {
    const NSInteger n = rects ? std::max<NSInteger>(count, 0) : 0;
    interval = std::max(0.05, interval);
    os_unfair_lock_lock(&lock);
    std::vector<Track> &old = tracks();
    std::vector<bool> used(old.size(), false);
    std::vector<Track> next;
    bool changed = false;
    for (NSInteger i = 0; i < n; i++) {
        const float *r = rects + i * 4;
        if (!(r[2] > 0 && r[3] > 0))
            continue;
        Track t;
        t.box = {r[0], r[1], r[0] + r[2], r[1] + r[3]};
        t.seen = time;
        int match = -1;
        float nearest = INFINITY, ex = 0, ey = 0;
        for (size_t j = 0; j < old.size(); j++) {
            if (used[j])
                continue;
            const Track &o = old[j];
            const float tall = std::max(o.box.h(), t.box.h());
            if (std::fabs(o.box.h() - t.box.h()) > 0.4f * tall)
                continue;
            const float elapsed = float(time - o.seen);
            const Box expected = o.box.shifted(o.vx * elapsed, o.vy * elapsed);
            const float dx = EdgeShift(expected.x0, expected.x1, t.box.x0, t.box.x1);
            const float dy = EdgeShift(expected.y0, expected.y1, t.box.y0, t.box.y1);
            const float distance = std::hypot(dx, dy);
            if (distance <= 1.5f * tall + 0.02f && distance < nearest) {
                nearest = distance;
                match = int(j);
                ex = dx;
                ey = dy;
            }
        }
        if (match < 0) {
            changed = true;
        } else {
            used[size_t(match)] = true;
            const Track &o = old[size_t(match)];
            const float still = 0.15f * t.box.h();
            const float elapsed = float(time - o.seen);
            const float dx = EdgeShift(o.box.x0, o.box.x1, t.box.x0, t.box.x1);
            const float dy = EdgeShift(o.box.y0, o.box.y1, t.box.y0, t.box.y1);
            if (elapsed > 0.001f) {
                t.vx = std::fabs(dx) < still ? 0 : dx / elapsed;
                t.vy = std::fabs(dy) < still ? 0 : dy / elapsed;
            }
            if (std::fabs(ex) >= still || std::fabs(ey) >= still)
                changed = true;
        }
        next.push_back(t);
    }
    const double hold = 2.2 * interval;
    for (size_t j = 0; j < old.size(); j++)
        if (!used[j] && time - old[j].seen <= hold)
            next.push_back(old[j]);

    std::vector<Box> cover;
    cover.reserve(next.size());
    for (const Track &t : next) {
        const float since = float(time - t.seen);
        const float s0 = since - 0.1f, s1 = since + 1.5f * float(interval);
        auto reach = [](float v, float s) { return std::clamp(v * s, -0.5f, 0.5f); };
        Box b = t.box.shifted(reach(t.vx, s0), reach(t.vy, s0)) | t.box.shifted(reach(t.vx, s1), reach(t.vy, s1));
        if (since > 0)
            b = b | t.box.shifted(reach(t.vx, since), reach(t.vy, since));
        const float mx = 0.12f * t.box.h(), my = 0.15f * t.box.h();
        b = {std::max(0.0f, b.x0 - mx), std::max(0.0f, b.y0 - my), std::min(1.0f, b.x1 + mx), std::min(1.0f, b.y1 + my)};
        if (b.w() > 0 && b.h() > 0)
            cover.push_back(b);
    }
    Merge(cover, size_t(kMaxRects));
    std::vector<float> out;
    out.reserve(cover.size() * 4);
    for (const Box &b : cover)
        out.insert(out.end(), {b.x0, b.y0, b.w(), b.h()});
    stored().swap(out);
    old.swap(next);
    os_unfair_lock_unlock(&lock);
    return changed;
}

+ (void)clear {
    os_unfair_lock_lock(&lock);
    stored().clear();
    tracks().clear();
    os_unfair_lock_unlock(&lock);
}

+ (NSInteger)copyRects:(float *)rects max:(NSInteger)max crop:(float *)crop {
    os_unfair_lock_lock(&lock);
    const NSInteger n = std::min<NSInteger>(max, NSInteger(stored().size() / 4));
    std::copy(stored().begin(), stored().begin() + n * 4, rects);
    std::copy(storedCrop, storedCrop + 4, crop);
    os_unfair_lock_unlock(&lock);
    return n;
}
@end
