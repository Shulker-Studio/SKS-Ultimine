#pragma once

#include "engine/GridPos.h"

#include <cstdint>

namespace sks::ultimine {

[[nodiscard]] constexpr uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x  = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x  = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

[[nodiscard]] constexpr uint64_t hashBlockPos(int32_t dimId, GridPos pos) noexcept {
    constexpr uint64_t kPrimeDim = 0x9e3779b185ebca87ULL;
    constexpr uint64_t kPrimeX   = 0xc2b2ae3d27d4eb4fULL;
    constexpr uint64_t kPrimeY   = 0x165667b19e3779f9ULL;
    constexpr uint64_t kPrimeZ   = 0x85ebca77c2b2ae63ULL;

    uint64_t const d = static_cast<uint64_t>(static_cast<uint32_t>(dimId));
    uint64_t const x = static_cast<uint64_t>(static_cast<uint32_t>(pos.x));
    uint64_t const y = static_cast<uint64_t>(static_cast<uint32_t>(pos.y));
    uint64_t const z = static_cast<uint64_t>(static_cast<uint32_t>(pos.z));

    uint64_t h = splitmix64(d * kPrimeDim);
    h          = splitmix64(h ^ (x * kPrimeX));
    h          = splitmix64(h ^ (y * kPrimeY));
    h          = splitmix64(h ^ (z * kPrimeZ));
    return h;
}

} // namespace sks::ultimine
