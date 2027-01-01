// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace NW3DS {
inline std::optional<std::uint32_t> RebasedIndexByteCount(std::size_t count) {
    if(!count || count>std::numeric_limits<std::uint32_t>::max()/sizeof(std::uint32_t))return {};
    return static_cast<std::uint32_t>(count*sizeof(std::uint32_t));
}
inline bool RebaseIndexBytes(std::span<const std::uint8_t> input,bool index8,
                             std::uint32_t minimum,std::span<std::uint32_t> output) {
    if(!RebasedIndexByteCount(output.size()))return false;
    const std::size_t bytes=index8 ? 1:2;
    if(input.size()!=output.size()*bytes || minimum>(index8 ? 255u:65535u))return false;
    for(std::size_t i=0;i<output.size();++i){
        const std::uint32_t value=index8 ? input[i]:std::uint32_t(input[i*2])|(std::uint32_t(input[i*2+1])<<8);
        if(value<minimum)return false;
        output[i]=value-minimum;
    }
    return true;
}
}
