// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace emuji_bios {

class StateWriter {
public:
    void u8(std::uint8_t v) { out_.push_back(v); }
    void flag(bool v) { u8(v ? 1 : 0); }
    void u16(std::uint16_t v) { u8(static_cast<std::uint8_t>(v)); u8(static_cast<std::uint8_t>(v >> 8)); }
    void u32(std::uint32_t v) { for (int i = 0; i < 4; ++i) u8(static_cast<std::uint8_t>(v >> (8 * i))); }
    void u64(std::uint64_t v) { u32(static_cast<std::uint32_t>(v)); u32(static_cast<std::uint32_t>(v >> 32)); }
    void count(std::size_t n) { u32(static_cast<std::uint32_t>(n)); }
    void text(const std::string& s) { count(s.size()); out_.insert(out_.end(), s.begin(), s.end()); }
    void bytes(const std::vector<std::uint8_t>& b) { count(b.size()); out_.insert(out_.end(), b.begin(), b.end()); }
    void raw(const void* p, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(p);
        out_.insert(out_.end(), b, b + n);
    }
    std::size_t begin(std::uint32_t tag) { u32(tag); const std::size_t at = out_.size(); u32(0); return at; }
    void end(std::size_t at) {
        const auto n = static_cast<std::uint32_t>(out_.size() - at - 4);
        for (int i = 0; i < 4; ++i) out_[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(n >> (8 * i));
    }
    std::size_t size() const noexcept { return out_.size(); }
    const std::vector<std::uint8_t>& data() const noexcept { return out_; }
    std::vector<std::uint8_t>& data() noexcept { return out_; }

private:
    std::vector<std::uint8_t> out_;
};

class StateReader {
public:
    StateReader(const std::uint8_t* data, std::size_t size) : p_(data), end_(data + size) {}

    bool ok() const noexcept { return ok_; }
    const std::string& error() const noexcept { return error_; }
    void fail(const std::string& why) { if (ok_) { ok_ = false; error_ = why; } p_ = end_; }
    std::size_t left() const noexcept { return static_cast<std::size_t>(end_ - p_); }

    std::uint8_t u8() {
        if (p_ >= end_) { fail("state data ends early"); return 0; }
        return *p_++;
    }
    bool flag() {
        const std::uint8_t v = u8();
        if (v > 1) fail("bad flag value");
        return v == 1;
    }
    std::uint16_t u16() { const std::uint16_t lo = u8(); return static_cast<std::uint16_t>(lo | (u8() << 8)); }
    std::uint32_t u32() {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(u8()) << (8 * i);
        return v;
    }
    std::uint64_t u64() { const std::uint64_t lo = u32(); return lo | (static_cast<std::uint64_t>(u32()) << 32); }
    std::size_t count(std::size_t limit) {
        const std::uint32_t n = u32();
        if (n > limit || n > left()) { fail("element count out of range"); return 0; }
        return n;
    }
    std::string text(std::size_t limit = 4096) {
        const std::size_t n = count(limit);
        std::string s(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return s;
    }
    std::vector<std::uint8_t> bytes(std::size_t limit) {
        const std::size_t n = count(limit);
        std::vector<std::uint8_t> b(p_, p_ + n);
        p_ += n;
        return b;
    }
    void raw(void* out, std::size_t n) {
        if (n > left()) { fail("state data ends early"); return; }
        auto* b = static_cast<std::uint8_t*>(out);
        for (std::size_t i = 0; i < n; ++i) b[i] = p_[i];
        p_ += n;
    }
    StateReader section(std::uint32_t tag) {
        const std::uint32_t found = u32();
        const std::uint32_t n = u32();
        if (!ok_ || found != tag || n > left()) {
            fail("state section missing or damaged");
            return StateReader(end_, 0, false);
        }
        StateReader inner(p_, n);
        p_ += n;
        return inner;
    }
    bool finish() {
        if (ok_ && p_ != end_) fail("state section has unread data");
        return ok_;
    }

private:
    StateReader(const std::uint8_t* at, std::size_t size, bool ok) : p_(at), end_(at + size), ok_(ok) {
        if (!ok) error_ = "state section missing or damaged";
    }
    const std::uint8_t* p_;
    const std::uint8_t* end_;
    bool ok_ = true;
    std::string error_;
};

}
