#pragma once

#include "engine/GridPos.h"
#include "sks/ultimine/UltimineTypes.h"

#include <cstdint>
#include <vector>

namespace sks::ultimine {

struct ShapeBasis {
    GridPos hForward;
    GridPos right;
    GridPos forward;
    GridPos uAxis;
    GridPos vAxis;
    bool    isVertical = false;
};

[[nodiscard]] ShapeBasis computeShapeBasis(float yawDeg, float pitchDeg) noexcept;

[[nodiscard]] std::vector<GridPos>
generateShapeOffsets(UltimineMode mode, GridPos anchor, int32_t feetY, float yawDeg, float pitchDeg, int maxBlocks);

} // namespace sks::ultimine
