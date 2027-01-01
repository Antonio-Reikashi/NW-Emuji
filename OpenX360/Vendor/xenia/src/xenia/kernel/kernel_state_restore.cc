// SPDX-License-Identifier: BSD-3-Clause

#include "xenia/kernel/kernel_state_restore.h"

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/clock.h"
#include "xenia/base/logging.h"
#include "xenia/base/threading.h"
#include "xenia/kernel/guest_scheduler.h"
#include "xenia/kernel/user_module.h"
#include "xenia/kernel/xenumerator.h"
#include "xenia/kernel/xevent.h"
#include "xenia/kernel/xfile.h"
#include "xenia/kernel/xiocompletion.h"
#include "xenia/kernel/xmodule.h"
#include "xenia/kernel/xmutant.h"
#include "xenia/kernel/xnotifylistener.h"
#include "xenia/kernel/xsemaphore.h"
#include "xenia/kernel/xsymboliclink.h"
#include "xenia/kernel/xthread.h"
#include "xenia/kernel/xtimer.h"

namespace xe {
namespace kernel {

namespace {

std::vector<uint8_t> ReadIdTable(StateReader& r) {
  StateWriter w;
  const uint32_t free_slot = r.U32();
  const uint32_t count = r.U32();
  w.U32(free_slot);
  w.U32(count);
  for (uint32_t i = 0; i < count && r.ok(); ++i) {
    w.U32(r.U32());
  }
  return w.data();
}

bool IsGuestThread(XObject* object) {
  return object->type() == XObject::Type::Thread &&
         static_cast<XThread*>(object)->is_guest_thread();
}

}

bool KernelState::RestoreBegin(const std::vector<uint8_t>& data,
                               std::string* failure) {
  auto d = std::make_unique<RestoreData>();
  StateReader r(data);
  d->kernel_guest_globals = r.U32();
  d->ke_timestamp_bundle_ptr = r.U32();
  d->title_loader_lock = r.U32();
  d->notification_position = r.U32();
  d->dash_context = r.U32();
  d->has_notified_startup = r.Bool();
  d->has_notified_live_startup = r.Bool();
  d->has_notified_xmp_startup = r.Bool();
  d->quantum_timer_counter = r.U32();
  d->title_ids = ReadIdTable(r);
  d->system_ids = ReadIdTable(r);
  const uint32_t terminate = r.U32();
  for (uint32_t i = 0; i < terminate && r.ok(); ++i) {
    d->terminate_notifications.push_back(r.Pod<TerminateNotification>());
  }
  d->executable_module = r.U32();
  const uint32_t modules = r.U32();
  for (uint32_t i = 0; i < modules && r.ok(); ++i) {
    d->user_modules.push_back(r.U32());
  }
  const uint32_t listeners = r.U32();
  for (uint32_t i = 0; i < listeners && r.ok(); ++i) {
    d->notify_listeners.push_back(r.U32());
  }
  for (int host = 0; host < 2; ++host) {
    d->capacity[host] = r.U32();
    d->last_free[host] = r.U32();
    const uint32_t used = r.U32();
    for (uint32_t i = 0; i < used && r.ok(); ++i) {
      RestoreData::Entry e;
      e.slot = r.U32();
      e.refs = r.I32();
      e.id = r.U32();
      d->entries[host].push_back(e);
    }
  }
  const uint32_t names = r.U32();
  for (uint32_t i = 0; i < names && r.ok(); ++i) {
    std::string name = r.Str();
    d->names.emplace_back(std::move(name), r.U32());
  }
  const uint32_t bodies = r.U32();
  for (uint32_t i = 0; i < bodies && r.ok(); ++i) {
    const uint32_t body = r.U32();
    d->bodies.emplace_back(body, r.U32());
  }
  const uint32_t objects = r.U32();
  for (uint32_t i = 0; i < objects && r.ok(); ++i) {
    RestoreData::Object o;
    o.common = XObject::ReadCommon(r);
    o.blob = r.Bytes();
    d->objects.push_back(std::move(o));
  }
  if (!r.ok()) {
    *failure = "kernel section damaged";
    return false;
  }
  for (int host = 0; host < 2; ++host) {
    for (const auto& e : d->entries[host]) {
      if (e.id >= d->objects.size()) {
        *failure = "kernel section damaged";
        return false;
      }
    }
  }
  if (d->kernel_guest_globals != kernel_guest_globals_ ||
      d->ke_timestamp_bundle_ptr != ke_timestamp_bundle_ptr_) {
    *failure = "kernel layout differs from the saved one";
    return false;
  }

  auto current = object_table_.SlotEntries();
  auto find_current = [&](bool host, uint32_t slot) -> XObject* {
    for (const auto& e : current) {
      if (e.host == host && e.slot == slot) {
        return e.object;
      }
    }
    return nullptr;
  };
  std::vector<XObject*> keep;
  for (int host = 0; host < 2; ++host) {
    for (const auto& e : d->entries[host]) {
      auto& o = d->objects[e.id];
      XObject* existing = find_current(bool(host), e.slot);
      if (!existing || uint32_t(existing->type()) != o.common.type ||
          IsGuestThread(existing)) {
        continue;
      }
      const auto type = existing->type();
      const bool booted =
          std::find(boot_host_objects_.begin(), boot_host_objects_.end(),
                    std::make_pair(e.slot, uint32_t(type))) !=
          boot_host_objects_.end();
      const bool keepable = type == XObject::Type::Module ||
                            (host && booted);
      if (!keepable || (o.object && o.object != existing)) {
        continue;
      }
      o.object = existing;
      o.kept = true;
      keep.push_back(existing);

    }
  }
  for (const auto& o : d->objects) {
    if (o.common.type == uint32_t(XObject::Type::Module) && !o.kept) {
      *failure = "the saved title loaded other modules";
      return false;
    }
  }
  auto kept = [&](XObject* object) {
    return std::find(keep.begin(), keep.end(), object) != keep.end();
  };
  for (const auto& e : current) {
    if (!kept(e.object) && IsGuestThread(e.object)) {
      auto* thread = static_cast<XThread*>(e.object);
      if (thread->guest_object() &&
          thread->guest_object<X_KTHREAD>()->thread_state !=
              KTHREAD_STATE_TERMINATED) {
        thread->Terminate(0);
      }
    }
  }
  for (const auto& e : object_table_.SlotEntries()) {
    if (!kept(e.object)) {
      e.object->DetachGuestMemory();
      object_table_.DropSlot(e.host, e.slot);
    }
  }
  for (const auto& e : object_table_.SlotEntries()) {
    if (!kept(e.object)) {
      *failure = "a boot object could not be released";
      return false;
    }
  }
  restore_ = std::move(d);
  return true;
}

bool KernelState::RestoreObjects(std::string* failure) {
  auto& d = *restore_;
  for (auto& o : d.objects) {
    if (o.kept) {
      o.object->handles() = o.common.handles;
      if (o.common.type == uint32_t(XObject::Type::Thread)) {
        StateReader r(o.blob);
        if (r.U8() == XThread::kCaptureHost) {
          r.Str();
          r.U32();
          r.Pod<XThread::CreationParams>();
          const int32_t priority = r.I32();
          const int32_t base_priority = r.I32();
          if (r.ok()) {
            static_cast<XThread*>(o.object)->RestoreHostPriority(
                priority, base_priority);
          }
        }
      }
      continue;
    }
    XObject* object = nullptr;
    const auto type = XObject::Type(o.common.type);
    const bool host = o.common.host_object;
    switch (type) {
      case XObject::Type::Event:
        object = new XEvent(this, host);
        break;
      case XObject::Type::Semaphore:
        object = new XSemaphore(this, host);
        break;
      case XObject::Type::Mutant:
        object = new XMutant(this, host);
        break;
      case XObject::Type::Timer:
        object = new XTimer(this, host);
        break;
      case XObject::Type::IOCompletion:
        object = new XIOCompletion(this);
        break;
      case XObject::Type::NotifyListener:
        object = new XNotifyListener(this);
        break;
      case XObject::Type::SymbolicLink:
        object = new XSymbolicLink(this);
        break;
      case XObject::Type::File:
        object = XFile::CreateForRestore(this, StateReader(o.blob));
        break;
      case XObject::Type::Enumerator: {
        StateReader r(o.blob);
        const uint64_t per = r.U64();
        const uint64_t size = r.U64();
        if (r.ok()) {
          object = new XStaticUntypedEnumerator(this, size_t(per),
                                                size_t(size));
        }
        break;
      }
      case XObject::Type::Thread: {
        StateReader r(o.blob);
        const uint8_t kind = r.U8();
        r.Str();
        r.U32();
        const auto params = r.Pod<XThread::CreationParams>();
        bool guest_thread = true;
        bool main_thread = false;
        if (kind != XThread::kCaptureExited) {
          for (int i = 0; i < 8; ++i) {
            r.U32();
          }
          guest_thread = r.Bool();
          main_thread = r.Bool();
        }
        if (r.ok() && kind != XThread::kCaptureHost) {
          object = new XThread(this, params.stack_size,
                               params.xapi_thread_startup,
                               params.start_address, params.start_context,
                               params.creation_flags, guest_thread,
                               main_thread, params.guest_process);
        }
        break;
      }
      default:
        break;
    }
    if (!object) {
      *failure = fmt::format("cannot recreate object type {} '{}'",
                             o.common.type, o.common.name);
      return false;
    }
    d.created.push_back(object_ref<XObject>(object));
    const std::vector<X_HANDLE> fresh = object->handles();
    for (X_HANDLE handle : fresh) {
      const bool host_handle = XObject::is_handle_host_object(handle);
      const uint32_t slot =
          (handle & ~(host_handle ? XObject::kHandleHostBase
                                  : XObject::kHandleBase)) >>
          2;
      object_table_.DropSlot(host_handle, slot);
    }
    object->RestoreCommon(o.common);
    o.object = object;
  }
  util::ObjectTable::SavedTable tables[2];
  for (int host = 0; host < 2; ++host) {
    tables[host].capacity = d.capacity[host];
    tables[host].last_free = d.last_free[host];
    for (const auto& e : d.entries[host]) {
      tables[host].entries.push_back(
          {bool(host), e.slot, e.refs, d.objects[e.id].object});
    }
  }
  std::vector<std::pair<uint32_t, XObject*>> bodies;
  for (const auto& [body, id] : d.bodies) {
    if (id < d.objects.size()) {
      bodies.emplace_back(body, d.objects[id].object);
    }
  }
  if (!object_table_.RestoreSlots(tables, d.names, bodies)) {
    *failure = "handle table could not be rebuilt";
    return false;
  }
  for (int pass = 0; pass < 2; ++pass) {
    for (auto& o : d.objects) {
      const bool thread = o.common.type == uint32_t(XObject::Type::Thread);
      if (o.kept || thread != (pass == 0)) {
        continue;
      }
      StateReader r(o.blob);
      if (!o.object->RestoreTypeState(r)) {
        *failure = fmt::format("object {:08X} type {} could not be restored",
                               o.common.handles.empty() ? 0
                                                        : o.common.handles[0],
                               o.common.type);
        return false;
      }
    }
  }
  {
    auto global_lock = global_critical_region_.Acquire();
    title_loader_lock_ = d.title_loader_lock;
    notification_position_ = d.notification_position;
    dash_context_ = d.dash_context;
    has_notified_startup_ = d.has_notified_startup;
    has_notified_live_startup_ = d.has_notified_live_startup;
    has_notified_xmp_startup_ = d.has_notified_xmp_startup;
    quantum_timer_counter_ = d.quantum_timer_counter;
    StateReader title_ids(d.title_ids);
    StateReader system_ids(d.system_ids);
    title_thread_ids_.RestoreState(title_ids);
    system_thread_ids_.RestoreState(system_ids);
    terminate_notifications_ = d.terminate_notifications;
    notify_listeners_.clear();
    for (uint32_t handle : d.notify_listeners) {
      auto listener = object_table_.LookupObject<XNotifyListener>(handle);
      if (listener) {
        notify_listeners_.push_back(listener);
      }
    }
    threads_by_id_.clear();
    for (auto& thread : object_table_.GetObjectsByType<XThread>()) {
      if (!thread->guest_object() ||
          thread->guest_object<X_KTHREAD>()->thread_state !=
              KTHREAD_STATE_TERMINATED) {
        threads_by_id_[thread->thread_id()] = thread.get();
      }
    }
  }
  if (!executable_module_ ||
      executable_module_->handle() != d.executable_module) {
    *failure = "executable module handle differs";
    return false;
  }
  d.created.clear();
  return true;
}

object_ref<XThread> KernelState::RestoredMainThread() {
  for (auto& thread : object_table_.GetObjectsByType<XThread>()) {
    if (thread->main_thread() && thread->is_guest_thread()) {
      return thread;
    }
  }
  return object_ref<XThread>();
}

void KernelState::RestoreStart() {
  if (!restore_) {
    return;
  }
  for (auto& o : restore_->objects) {
    if (!o.kept && o.object &&
        o.common.type == uint32_t(XObject::Type::Thread)) {
      static_cast<XThread*>(o.object)->StartRestored();
    }
  }
  restore_.reset();
}

void KernelState::RestoreAbort() { restore_.reset(); }

void KernelState::RecordBootObjects() {
  boot_host_objects_.clear();
  for (const auto& e : object_table_.SlotEntries()) {
    if (e.host && !IsGuestThread(e.object)) {
      boot_host_objects_.emplace_back(e.slot, uint32_t(e.object->type()));
    }
  }
}

bool KernelState::DropGuestThreads(uint32_t timeout_ms) {
  std::vector<object_ref<XThread>> threads;
  for (auto& thread : object_table_.GetObjectsByType<XThread>()) {
    if (thread->is_guest_thread() && thread->thread_state()) {
      threads.push_back(thread);
    }
  }
  for (auto& thread : threads) {
    if (thread->guest_object<X_KTHREAD>()->thread_state !=
        KTHREAD_STATE_TERMINATED) {
      thread->Terminate(0);
    }
  }
  std::vector<XThread*> raw;
  for (auto& thread : threads) {
    raw.push_back(thread.get());
  }
  guest_scheduler_->SetPaused(false);
  const uint64_t deadline = Clock::QueryHostUptimeMillis() + timeout_ms;
  bool gone = false;
  while (!(gone = guest_scheduler_->ThreadsParkedForGood(raw)) &&
         Clock::QueryHostUptimeMillis() < deadline) {
    xe::threading::Sleep(std::chrono::milliseconds(1));
  }
  guest_scheduler_->SetPaused(true);
  if (gone) {
    for (auto& thread : threads) {
      thread->DetachGuestMemory();
    }
  }
  return gone;
}

}
}
