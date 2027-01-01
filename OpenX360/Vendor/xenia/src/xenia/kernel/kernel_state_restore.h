// SPDX-License-Identifier: BSD-3-Clause

#ifndef XENIA_KERNEL_KERNEL_STATE_RESTORE_H_
#define XENIA_KERNEL_KERNEL_STATE_RESTORE_H_

#include <string>
#include <utility>
#include <vector>

#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/util/object_table.h"
#include "xenia/kernel/xobject.h"

namespace xe {
namespace kernel {

struct KernelState::RestoreData {
  struct Object {
    XObject::SavedCommon common;
    std::vector<uint8_t> blob;
    XObject* object = nullptr;
    bool kept = false;
  };
  struct Entry {
    uint32_t slot;
    int32_t refs;
    uint32_t id;
  };
  uint32_t kernel_guest_globals = 0;
  uint32_t ke_timestamp_bundle_ptr = 0;
  uint32_t title_loader_lock = 0;
  uint32_t notification_position = 0;
  uint32_t dash_context = 0;
  bool has_notified_startup = false;
  bool has_notified_live_startup = false;
  bool has_notified_xmp_startup = false;
  uint32_t quantum_timer_counter = 0;
  std::vector<uint8_t> title_ids;
  std::vector<uint8_t> system_ids;
  std::vector<TerminateNotification> terminate_notifications;
  uint32_t executable_module = 0;
  std::vector<uint32_t> user_modules;
  std::vector<uint32_t> notify_listeners;
  uint32_t capacity[2] = {};
  uint32_t last_free[2] = {};
  std::vector<Entry> entries[2];
  std::vector<std::pair<std::string, X_HANDLE>> names;
  std::vector<std::pair<uint32_t, uint32_t>> bodies;
  std::vector<Object> objects;
  std::vector<object_ref<XObject>> created;
};

}
}

#endif
