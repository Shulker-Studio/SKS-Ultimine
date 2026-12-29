#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace sks::ultimine {

struct GridPos {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;

    bool operator==(GridPos const&) const noexcept = default;
};

[[nodiscard]] constexpr GridPos operator+(GridPos a, GridPos b) noexcept {
    return GridPos{
        static_cast<int32_t>(static_cast<uint32_t>(a.x) + static_cast<uint32_t>(b.x)),
        static_cast<int32_t>(static_cast<uint32_t>(a.y) + static_cast<uint32_t>(b.y)),
        static_cast<int32_t>(static_cast<uint32_t>(a.z) + static_cast<uint32_t>(b.z)),
    };
}

[[nodiscard]] constexpr GridPos operator-(GridPos a, GridPos b) noexcept {
    return GridPos{
        static_cast<int32_t>(static_cast<uint32_t>(a.x) - static_cast<uint32_t>(b.x)),
        static_cast<int32_t>(static_cast<uint32_t>(a.y) - static_cast<uint32_t>(b.y)),
        static_cast<int32_t>(static_cast<uint32_t>(a.z) - static_cast<uint32_t>(b.z)),
    };
}

[[nodiscard]] constexpr GridPos operator*(GridPos a, int32_t scalar) noexcept {
    uint32_t const s = static_cast<uint32_t>(scalar);
    return GridPos{
        static_cast<int32_t>(static_cast<uint32_t>(a.x) * s),
        static_cast<int32_t>(static_cast<uint32_t>(a.y) * s),
        static_cast<int32_t>(static_cast<uint32_t>(a.z) * s),
    };
}

[[nodiscard]] constexpr GridPos operator*(int32_t scalar, GridPos a) noexcept { return a * scalar; }

[[nodiscard]] constexpr std::optional<GridPos> checkedAdd(GridPos a, GridPos b) noexcept {
    constexpr int64_t kMin = std::numeric_limits<int32_t>::min();
    constexpr int64_t kMax = std::numeric_limits<int32_t>::max();
    int64_t const     nx   = static_cast<int64_t>(a.x) + static_cast<int64_t>(b.x);
    int64_t const     ny   = static_cast<int64_t>(a.y) + static_cast<int64_t>(b.y);
    int64_t const     nz   = static_cast<int64_t>(a.z) + static_cast<int64_t>(b.z);
    if (nx < kMin || nx > kMax || ny < kMin || ny > kMax || nz < kMin || nz > kMax) {
        return std::nullopt;
    }
    return GridPos{static_cast<int32_t>(nx), static_cast<int32_t>(ny), static_cast<int32_t>(nz)};
}

} // namespace sks::ultimine
