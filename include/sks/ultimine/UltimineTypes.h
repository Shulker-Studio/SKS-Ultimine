#pragma once

#include <cstdint>

namespace sks::ultimine {

enum class UltimineMode : uint8_t {
    Shapeless    = 0,
    SmallTunnel  = 1,
    LargeTunnel  = 2,
    SmallSquare  = 3,
    MiningTunnel = 4,
    EscapeTunnel = 5,
};

enum class DestroyMode : uint8_t {
    Face6  = 0,
    Cube26 = 1,
};

enum class SilkTouchMode : uint8_t {
    Unlimited = 0,
    Forbid    = 1,
    Need      = 2,
};

enum class UltimineAbortReason : uint8_t {
    Completed = 0,
    PlayerOfflineOrDead,
    DimensionChanged,
    NotSurvival,
    ToolOrSlotChanged,
    DurabilityReserveHit,
    LowHunger,
    CancelledByPlugin,
    Shutdown,
};

} // namespace sks::ultimine
