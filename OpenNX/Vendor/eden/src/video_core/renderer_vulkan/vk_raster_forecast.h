// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace Vulkan::RasterForecast {
using Word = std::uint64_t;
struct Sample {
    Word family;
    Word raster;
};
struct Candidate {
    std::size_t source;
    Word raster;
    unsigned votes;
    unsigned total;
};

inline std::vector<Candidate> Predict(std::span<const Sample> known) {
    constexpr std::size_t limit = 16;
    constexpr Word fixed = 0x0f000000fffffff8ULL;
    using States = std::map<Word, std::size_t>;
    std::map<Word, States> families;
    for (std::size_t i = 0; i < known.size(); ++i)
        families[known[i].family].try_emplace(known[i].raster, i);

    std::map<Word, std::vector<const States*>> owners;
    for (const auto& [id, states] : families) {
        if (states.size() > 32) continue;
        for (auto [raster, source] : states)
            owners[raster].push_back(&states);
    }

    struct Evidence {
        unsigned total{};
        std::map<Word, unsigned> votes;
    };
    std::map<std::vector<Word>, Evidence> contexts;
    auto better = [known](const Candidate& a, const Candidate& b) {
        const auto lhs = Word(a.votes) * b.total, rhs = Word(b.votes) * a.total;
        if (lhs != rhs) return lhs > rhs;
        if (a.votes != b.votes) return a.votes > b.votes;
        if (known[a.source].family != known[b.source].family)
            return known[a.source].family < known[b.source].family;
        return a.raster < b.raster;
    };
    std::vector<Candidate> result;
    for (const auto& [id, states] : families) {
        if (states.size() > 32) continue;
        std::map<Word, std::vector<Word>> groups;
        for (auto [raster, source] : states)
            groups[raster & fixed].push_back(raster);
        for (const auto& [mask, group] : groups) {
            const auto anchor = *std::min_element(group.begin(), group.end(), [&](Word a, Word b) {
                return owners.at(a).size() < owners.at(b).size();
            });
            const auto& peers = owners.at(anchor);
            if (peers.size() < 4) continue;
            auto [it, inserted] = contexts.try_emplace(group);
            auto& evidence = it->second;
            if (inserted) {
                for (const auto* peer : peers) {
                    if (peer->size() < group.size() ||
                        !std::all_of(group.begin(), group.end(),
                                     [&](Word raster) { return peer->contains(raster); }))
                        continue;
                    ++evidence.total;
                    for (auto [raster, source] : *peer) {
                        if ((raster & fixed) == mask && !states.contains(raster))
                            ++evidence.votes[raster];
                    }
                }
            }
            for (auto [to, count] : evidence.votes) {
                if (count < 3 || 100ULL * count < 65ULL * evidence.total) continue;
                const bool supported = group.size() == 1 || std::any_of(group.begin(), group.end(), [&](Word from) {
                    const auto& pool = owners.at(from);
                    const auto paired = std::count_if(pool.begin(), pool.end(),
                        [to](const States* family) { return family->contains(to); });
                    return 100ULL * paired >= 65ULL * pool.size();
                });
                if (supported) result.push_back({states.at(anchor), to, count, evidence.total});
            }
        }
    }
    const auto wanted = std::min(result.size(), limit);
    std::partial_sort(result.begin(), result.begin() + wanted, result.end(), better);
    result.resize(wanted);
    return result;
}
}
