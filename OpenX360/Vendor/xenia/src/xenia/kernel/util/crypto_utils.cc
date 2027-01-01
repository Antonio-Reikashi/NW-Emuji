/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2024 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <cstring>

#include "xenia/kernel/util/crypto_utils.h"

#include <array>
#include <fstream>
#include <map>
#include <mutex>
#include <random>

#include "mbedtls/sha256.h"

namespace xe {
namespace kernel {
namespace util {

namespace {
std::mutex install_key_mutex;
std::filesystem::path install_seed_path;
std::array<uint8_t, 32> install_seed;
bool install_seed_ready = false;
std::map<uint32_t, std::array<uint8_t, 32>> install_keys;

void LoadInstallSeed() {
  if (install_seed_ready) {
    return;
  }
  bool loaded = false;
  if (!install_seed_path.empty()) {
    std::ifstream in(install_seed_path, std::ios::binary);
    loaded = in.read(reinterpret_cast<char*>(install_seed.data()),
                     install_seed.size()) &&
             in.gcount() == std::streamsize(install_seed.size());
  }
  if (!loaded) {
    std::random_device rd;
    for (auto& b : install_seed) {
      b = static_cast<uint8_t>(rd());
    }
    if (!install_seed_path.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(install_seed_path.parent_path(), ec);
      std::ofstream out(install_seed_path, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(install_seed.data()),
                install_seed.size());
    }
  }
  install_seed_ready = true;
}
}

void SetInstallSeedPath(const std::filesystem::path& path) {
  std::lock_guard<std::mutex> lock(install_key_mutex);
  install_seed_path = path;
  install_seed_ready = false;
  install_keys.clear();
}

const uint8_t* GetInstallKey(uint32_t idx) {
  std::lock_guard<std::mutex> lock(install_key_mutex);
  auto it = install_keys.find(idx);
  if (it != install_keys.end()) {
    return it->second.data();
  }
  LoadInstallSeed();
  uint8_t input[36];
  std::memcpy(input, install_seed.data(), 32);
  input[32] = uint8_t(idx >> 24);
  input[33] = uint8_t(idx >> 16);
  input[34] = uint8_t(idx >> 8);
  input[35] = uint8_t(idx);
  std::array<uint8_t, 32> key;
  mbedtls_sha256(input, sizeof(input), key.data(), 0);
  return install_keys.emplace(idx, key).first->second.data();
}



const uint8_t* GetXeKey(uint32_t idx, bool devkit) {
  (void)devkit;
  return GetInstallKey(idx);
}

void RC4(const uint8_t* key, uint32_t key_size_in, const uint8_t* data,
         uint32_t data_size, uint8_t* out, uint32_t out_size) {
  uint8_t tmp_key[0x10];
  uint32_t sbox_size;
  uint8_t sbox[0x100];
  uint32_t i;
  uint32_t j;

  // Setup RC4 session...
  std::memcpy(tmp_key, key, 0x10);
  i = j = 0;
  sbox_size = 0x100;
  for (uint32_t x = 0; x < sbox_size; x++) {
    sbox[x] = (uint8_t)x;
  }

  uint32_t idx = 0;
  for (uint32_t x = 0; x < sbox_size; x++) {
    idx = (idx + sbox[x] + key[x % 0x10]) % sbox_size;
    uint8_t temp = sbox[idx];
    sbox[idx] = sbox[x];
    sbox[x] = temp;
  }

  // Crypt data
  for (uint32_t idx = 0; idx < data_size; idx++) {
    i = (i + 1) % sbox_size;
    j = (j + sbox[i]) % sbox_size;
    uint8_t temp = sbox[i];
    sbox[i] = sbox[j];
    sbox[j] = temp;

    uint8_t a = data[idx];
    uint8_t b = sbox[(sbox[i] + sbox[j]) % sbox_size];
    out[idx] = (uint8_t)(a ^ b);
  }
}

}  // namespace util
}  // namespace kernel
}  // namespace xe
