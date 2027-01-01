// SPDX-License-Identifier: BSD-3-Clause

#ifndef X360_CORE_STATE_FILE_H_
#define X360_CORE_STATE_FILE_H_

#include <cstdint>
#include <string>

namespace xe {
class Emulator;
}

namespace x360core {

constexpr uint32_t kStateFormatVersion = 1;
constexpr uint32_t kOldestStateFormat = 1;
constexpr uint64_t kStateLayout1 = 4402456208977249925ull;

struct StateHeader {
  char magic[8];
  uint32_t format_version;
  uint32_t header_size;
  uint8_t build_id[16];
  uint32_t title_id;
  uint32_t disc_number;
  uint64_t module_hash;
  uint64_t created_unix;
  uint64_t guest_frame;
  uint64_t raw_size;
  uint64_t file_size;
  uint32_t section_count;
  uint32_t flags;
  uint64_t layout;
  uint32_t reserved[14];
};
static_assert(sizeof(StateHeader) == 152);

struct SaveStats {
  uint64_t raw_size = 0;
  uint64_t file_size = 0;
  uint64_t memory_raw = 0;
  uint64_t memory_zero = 0;
  uint32_t threads = 0;
  uint32_t objects = 0;
  uint32_t collect_us = 0;
  uint32_t write_us = 0;
  bool edram = false;
};

bool EngineBuildId(uint8_t out[16]);
bool SaveStateFile(xe::Emulator* emulator, const std::string& path,
                   SaveStats* stats, std::string* failure);
bool ReadStateHeader(const std::string& path, StateHeader* header);
bool StateReadable(const StateHeader& header);
struct LoadStats {
  uint32_t validate_us = 0;
  uint32_t kernel_us = 0;
  uint32_t memory_us = 0;
  uint32_t objects_us = 0;
  uint32_t devices_us = 0;
};
bool ValidateStateFile(const std::string& path, uint32_t title_id,
                       StateHeader* header, std::string* failure);
bool LoadStateFile(xe::Emulator* emulator, const std::string& path,
                   LoadStats* stats, std::string* failure);

}

#endif
