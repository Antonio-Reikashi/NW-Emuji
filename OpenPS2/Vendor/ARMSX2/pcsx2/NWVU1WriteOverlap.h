// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

namespace NWVU1WriteOverlap {
inline bool Linear(std::uintptr_t destination,std::size_t bytes,
                   std::uintptr_t micro,std::size_t microBytes)
{
    if(!bytes||!microBytes)return false;
    constexpr auto max=std::numeric_limits<std::uintptr_t>::max();
    if(bytes>max-destination||microBytes>max-micro)return true;
    return destination<micro+microBytes&&micro<destination+bytes;
}
inline bool Wrapped(std::uintptr_t base,std::uint32_t start,std::uint32_t ring,
                    std::uint32_t length,std::uintptr_t micro,std::size_t microBytes)
{
    if(!length||!microBytes)return false;
    constexpr auto max=std::numeric_limits<std::uintptr_t>::max();
    if(!ring||start>=ring||length>std::numeric_limits<std::uint32_t>::max()-start||
       length>std::numeric_limits<std::uint32_t>::max()/16u||start>max/16u||
       base>max-std::uintptr_t(start)*16u)return true;
    const std::uint32_t end=start+length;
    const auto first=base+std::uintptr_t(start)*16u;
    if(end<ring)return Linear(first,std::size_t(length)*16u,micro,microBytes);
    const auto firstBytes=std::size_t(ring-start)*16u;
    const auto secondBytes=std::size_t(end%ring)*16u;
    return Linear(first,firstBytes,micro,microBytes)||Linear(base,secondBytes,micro,microBytes);
}
}
