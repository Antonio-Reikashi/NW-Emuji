// SPDX-License-Identifier: GPL-3.0-or-later
#include "NativeFrameObserver.h"
#include <atomic>
#include <mutex>
#include <unordered_map>
namespace nwvita {
namespace {
struct Observer { void *context = nullptr; DrawableChanged drawable = nullptr; FramePresented presented = nullptr; };
std::mutex observers_mutex;
std::unordered_map<const renderer::FrameHost *, Observer> observers;
std::atomic<size_t> observer_count{0};
Observer find(const renderer::FrameHost *host) {
    if (!observer_count.load(std::memory_order_acquire)) return {};
    const std::lock_guard lock(observers_mutex);
    const auto entry = observers.find(host);
    return entry == observers.end() ? Observer{} : entry->second;
}
}
void set_frame_observer(const renderer::FrameHost *host, void *context, DrawableChanged drawable, FramePresented presented) {
    if (!host) return;
    const std::lock_guard lock(observers_mutex);
    observers[host] = {context, drawable, presented};
    observer_count.store(observers.size(), std::memory_order_release);
}
void clear_frame_observer(const renderer::FrameHost *host) {
    const std::lock_guard lock(observers_mutex);
    observers.erase(host);
    observer_count.store(observers.size(), std::memory_order_release);
}
void publish_drawable_changed(const renderer::FrameHost *host, int width, int height) {
    const auto observer = find(host);
    if (observer.drawable) observer.drawable(observer.context, width, height);
}
void publish_frame_presented(const renderer::FrameHost *host) {
    const auto observer = find(host);
    if (observer.presented) observer.presented(observer.context);
}
}
