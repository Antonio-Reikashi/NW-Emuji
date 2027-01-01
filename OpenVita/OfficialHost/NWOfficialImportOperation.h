// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <exception>
#include <functional>
namespace nwvita::official {
enum class ImportPhase : unsigned { Extracting, Cancelled, Committing, Finished };
class ImportCallbackGate {
    std::atomic<bool> is_attached{true};
public:
    bool attached() const { return is_attached.load(std::memory_order_acquire); }
    void detach() { is_attached.store(false, std::memory_order_release); }
    bool deliver(const std::function<void()> &callback) const {
        if (!attached()) return false;
        callback();
        return true;
    }
};
class ImportAdmission {
    std::atomic<ImportPhase> phase{ImportPhase::Extracting};
public:
    bool cancel() {
        auto expected = ImportPhase::Extracting;
        return phase.compare_exchange_strong(expected, ImportPhase::Cancelled, std::memory_order_acq_rel)
            || expected == ImportPhase::Cancelled;
    }
    bool cancelled() const { return phase.load(std::memory_order_acquire) == ImportPhase::Cancelled; }
    bool begin_commit() {
        auto expected = ImportPhase::Extracting;
        return phase.compare_exchange_strong(expected, ImportPhase::Committing, std::memory_order_acq_rel);
    }
    void finished() {
        auto current = phase.load(std::memory_order_acquire);
        while (current != ImportPhase::Cancelled && current != ImportPhase::Finished
            && !phase.compare_exchange_weak(current, ImportPhase::Finished, std::memory_order_acq_rel)) {}
    }
};
struct ImportCancelled final : std::exception {
    const char *what() const noexcept override { return "Package import cancelled before commit"; }
};
struct ImportControl {
    std::function<bool()> cancelled;
    std::function<bool()> begin_commit;
    void check() const { if (cancelled && cancelled()) throw ImportCancelled{}; }
};
}
