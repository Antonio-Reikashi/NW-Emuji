// SPDX-License-Identifier: BSD-3-Clause

#ifndef XENIA_BASE_STATE_STREAM_H_
#define XENIA_BASE_STATE_STREAM_H_

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace xe {

class StateWriter {
 public:
  void U8(uint8_t v) { Raw(&v, 1); }
  void U16(uint16_t v) { Raw(&v, 2); }
  void U32(uint32_t v) { Raw(&v, 4); }
  void U64(uint64_t v) { Raw(&v, 8); }
  void I32(int32_t v) { Raw(&v, 4); }
  void Bool(bool v) { U8(v ? 1 : 0); }
  void Str(std::string_view s) {
    U32(uint32_t(s.size()));
    Raw(s.data(), s.size());
  }
  void Bytes(const void* p, size_t n) {
    U32(uint32_t(n));
    Raw(p, n);
  }
  void Raw(const void* p, size_t n) {
    const size_t at = data_.size();
    data_.resize(at + n);
    if (n) {
      std::memcpy(data_.data() + at, p, n);
    }
  }
  template <typename T>
  void Pod(const T& v) {
    Raw(&v, sizeof(T));
  }
  size_t size() const { return data_.size(); }
  const std::vector<uint8_t>& data() const { return data_; }
  std::vector<uint8_t>& data() { return data_; }

 private:
  std::vector<uint8_t> data_;
};

class StateReader {
 public:
  StateReader(const uint8_t* p, size_t n) : p_(p), end_(p + n) {}
  explicit StateReader(const std::vector<uint8_t>& v)
      : StateReader(v.data(), v.size()) {}
  uint8_t U8() {
    uint8_t v = 0;
    Raw(&v, 1);
    return v;
  }
  uint16_t U16() {
    uint16_t v = 0;
    Raw(&v, 2);
    return v;
  }
  uint32_t U32() {
    uint32_t v = 0;
    Raw(&v, 4);
    return v;
  }
  uint64_t U64() {
    uint64_t v = 0;
    Raw(&v, 8);
    return v;
  }
  int32_t I32() {
    int32_t v = 0;
    Raw(&v, 4);
    return v;
  }
  bool Bool() { return U8() != 0; }
  std::string Str() {
    const uint32_t n = U32();
    if (!Check(n)) {
      return {};
    }
    std::string s(reinterpret_cast<const char*>(p_), n);
    p_ += n;
    return s;
  }
  std::vector<uint8_t> Bytes() {
    const uint32_t n = U32();
    if (!Check(n)) {
      return {};
    }
    std::vector<uint8_t> v(p_, p_ + n);
    p_ += n;
    return v;
  }
  void Raw(void* out, size_t n) {
    if (!Check(n)) {
      std::memset(out, 0, n);
      return;
    }
    std::memcpy(out, p_, n);
    p_ += n;
  }
  template <typename T>
  T Pod() {
    T v{};
    Raw(&v, sizeof(T));
    return v;
  }
  bool ok() const { return ok_; }
  void Fail() { ok_ = false; }
  size_t remaining() const { return size_t(end_ - p_); }

 private:
  bool Check(size_t n) {
    if (!ok_ || size_t(end_ - p_) < n) {
      ok_ = false;
      return false;
    }
    return true;
  }
  const uint8_t* p_;
  const uint8_t* end_;
  bool ok_ = true;
};

}

#endif
