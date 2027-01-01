// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstring>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#include "common/common_types.h"

namespace Common {

class StateWriter {
public:
    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void Put(const T& value) {
        const auto* p = reinterpret_cast<const u8*>(&value);
        m_data.insert(m_data.end(), p, p + sizeof(T));
    }

    void PutBytes(std::span<const u8> bytes) {
        Put<u64>(bytes.size());
        m_data.insert(m_data.end(), bytes.begin(), bytes.end());
    }

    void PutString(std::string_view text) {
        PutBytes({reinterpret_cast<const u8*>(text.data()), text.size()});
    }

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void PutVector(const std::vector<T>& values) {
        Put<u64>(values.size());
        const auto* p = reinterpret_cast<const u8*>(values.data());
        m_data.insert(m_data.end(), p, p + values.size() * sizeof(T));
    }

    void PutRaw(const void* data, size_t size) {
        const auto* p = static_cast<const u8*>(data);
        m_data.insert(m_data.end(), p, p + size);
    }

    std::vector<u8>& Data() {
        return m_data;
    }

private:
    std::vector<u8> m_data;
};

class StateReader {
public:
    explicit StateReader(std::span<const u8> data) : m_data{data} {}

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    T Get() {
        T value{};
        if (!Take(sizeof(T))) {
            return value;
        }
        std::memcpy(&value, m_data.data() + m_pos - sizeof(T), sizeof(T));
        return value;
    }

    bool GetRaw(void* data, size_t size) {
        if (!Take(size)) {
            return false;
        }
        std::memcpy(data, m_data.data() + m_pos - size, size);
        return true;
    }

    std::span<const u8> GetBytes(u64 max_size = UINT64_MAX) {
        const u64 size = Get<u64>();
        if (!m_ok || size > max_size || size > Remaining()) {
            m_ok = false;
            return {};
        }
        m_pos += size;
        return m_data.subspan(m_pos - size, size);
    }

    std::string GetString(u64 max_size = 4096) {
        const auto bytes = GetBytes(max_size);
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    std::vector<T> GetVector(u64 max_count) {
        const u64 count = Get<u64>();
        if (!m_ok || count > max_count || count * sizeof(T) > Remaining()) {
            m_ok = false;
            return {};
        }
        std::vector<T> out(count);
        std::memcpy(out.data(), m_data.data() + m_pos, count * sizeof(T));
        m_pos += count * sizeof(T);
        return out;
    }

    void Fail() {
        m_ok = false;
    }

    bool Ok() const {
        return m_ok;
    }
    bool AtEnd() const {
        return m_pos == m_data.size();
    }
    u64 Remaining() const {
        return m_data.size() - m_pos;
    }

private:
    bool Take(u64 size) {
        if (!m_ok || size > Remaining()) {
            m_ok = false;
            return false;
        }
        m_pos += size;
        return true;
    }

    std::span<const u8> m_data;
    u64 m_pos{};
    bool m_ok{true};
};

}
