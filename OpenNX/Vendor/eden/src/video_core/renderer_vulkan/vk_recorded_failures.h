// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <new>
#include <vector>

namespace Vulkan {

template <class Key>
class RecordedFailures {
public:
    void Reset() { keys.clear(); }

    void Record(const Key& key) {
        if (keys.size() < 256) {
            try {
                keys.push_back(key);
            } catch (const std::bad_alloc&) {
                return;
            }
        }
    }

    template <class Pipeline>
    [[nodiscard]] bool Repeated(const Key& key, const Pipeline& pipeline) const {
        return !keys.empty() && pipeline.IsBuilt() && !pipeline.IsBound() &&
               std::find(keys.begin(), keys.end(), key) != keys.end();
    }

private:
    std::vector<Key> keys;
};
}
