#include "engine/ShapeGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

namespace sks::ultimine {

namespace {

constexpr size_t kMaxInitialReserve = 4096;
constexpr float  kVerticalPitchDeg  = 55.0f;

[[nodiscard]] GridPos snapHorizontalForward(float yawDeg) noexcept {
    float yaw = std::isfinite(yawDeg) ? std::fmod(yawDeg, 360.0f) : 0.0f;
    if (yaw < 0.0f) {
        yaw += 360.0f;
    }
    if (yaw >= 360.0f) {
        yaw -= 360.0f;
    }

    if (yaw >= 45.0f && yaw < 135.0f) {
        return GridPos{-1, 0, 0};
    }
    if (yaw >= 135.0f && yaw < 225.0f) {
        return GridPos{0, 0, -1};
    }
    if (yaw >= 225.0f && yaw < 315.0f) {
        return GridPos{1, 0, 0};
    }
    return GridPos{0, 0, 1};
}

[[nodiscard]] std::optional<GridPos>
checkedOffset(GridPos anchor, GridPos a, int64_t sa, GridPos b, int64_t sb, GridPos c, int64_t sc) noexcept {
    constexpr int64_t kMin = std::numeric_limits<int32_t>::min();
    constexpr int64_t kMax = std::numeric_limits<int32_t>::max();
    int64_t const     nx   = static_cast<int64_t>(anchor.x) + a.x * sa + b.x * sb + c.x * sc;
    int64_t const     ny   = static_cast<int64_t>(anchor.y) + a.y * sa + b.y * sb + c.y * sc;
    int64_t const     nz   = static_cast<int64_t>(anchor.z) + a.z * sa + b.z * sb + c.z * sc;
    if (nx < kMin || nx > kMax || ny < kMin || ny > kMax || nz < kMin || nz > kMax) {
        return std::nullopt;
    }
    return GridPos{static_cast<int32_t>(nx), static_cast<int32_t>(ny), static_cast<int32_t>(nz)};
}

void tryPush(std::vector<GridPos>& out, std::optional<GridPos> candidate, size_t limit) {
    if (candidate.has_value() && out.size() < limit) {
        out.push_back(*candidate);
    }
}

} // namespace

ShapeBasis computeShapeBasis(float yawDeg, float pitchDeg) noexcept {
    GridPos const hForward   = snapHorizontalForward(yawDeg);
    GridPos const right      = GridPos{-hForward.z, 0, hForward.x};
    bool const    isVertical = std::isfinite(pitchDeg) && (std::abs(pitchDeg) > kVerticalPitchDeg);

    if (isVertical) {
        GridPos const forward = (pitchDeg > 0.0f) ? GridPos{0, -1, 0} : GridPos{0, 1, 0};
        return ShapeBasis{
            .hForward   = hForward,
            .right      = right,
            .forward    = forward,
            .uAxis      = right,
            .vAxis      = hForward,
            .isVertical = true,
        };
    }

    return ShapeBasis{
        .hForward   = hForward,
        .right      = right,
        .forward    = hForward,
        .uAxis      = right,
        .vAxis      = GridPos{0, 1, 0},
        .isVertical = false,
    };
}

std::vector<GridPos>
generateShapeOffsets(UltimineMode mode, GridPos anchor, int32_t feetY, float yawDeg, float pitchDeg, int maxBlocks) {
    if (maxBlocks <= 0 || mode == UltimineMode::Shapeless) {
        return {};
    }

    size_t const         limit = static_cast<size_t>(maxBlocks);
    ShapeBasis const     basis = computeShapeBasis(yawDeg, pitchDeg);
    std::vector<GridPos> out;
    out.reserve(std::min<size_t>(limit, kMaxInitialReserve));

    constexpr GridPos kUp{0, 1, 0};
    constexpr GridPos kZero{0, 0, 0};

    switch (mode) {
    case UltimineMode::SmallTunnel: {
        int64_t const dy = (anchor.y <= feetY) ? 1 : -1;
        for (int64_t step = 0; out.size() < limit; ++step) {
            bool anyInBounds = false;
            if (step >= 1) {
                std::optional<GridPos> const primary = checkedOffset(anchor, basis.hForward, step, kZero, 0, kZero, 0);
                if (primary.has_value()) {
                    anyInBounds = true;
                    tryPush(out, primary, limit);
                }
            }
            if (out.size() < limit) {
                std::optional<GridPos> const secondary = checkedOffset(anchor, basis.hForward, step, kUp, dy, kZero, 0);
                if (secondary.has_value()) {
                    anyInBounds = true;
                    tryPush(out, secondary, limit);
                }
            }
            if (step >= 1 && !anyInBounds) {
                break;
            }
        }
        break;
    }

    case UltimineMode::LargeTunnel: {
        for (int64_t step = 0; out.size() < limit; ++step) {
            bool anyInBounds = false;
            for (int64_t u = -1; u <= 1 && out.size() < limit; ++u) {
                for (int64_t v = -1; v <= 1 && out.size() < limit; ++v) {
                    if (step == 0 && u == 0 && v == 0) {
                        continue;
                    }
                    std::optional<GridPos> const pos =
                        checkedOffset(anchor, basis.forward, step, basis.uAxis, u, basis.vAxis, v);
                    if (pos.has_value()) {
                        anyInBounds = true;
                        out.push_back(*pos);
                    }
                }
            }
            if (step >= 1 && !anyInBounds) {
                break;
            }
        }
        break;
    }

    case UltimineMode::SmallSquare: {
        for (int64_t step = 0; out.size() < limit; ++step) {
            bool anyInBounds = false;
            for (int64_t u = 0; u <= 1 && out.size() < limit; ++u) {
                for (int64_t v = 0; v <= 1 && out.size() < limit; ++v) {
                    if (step == 0 && u == 0 && v == 0) {
                        continue;
                    }
                    std::optional<GridPos> const pos =
                        checkedOffset(anchor, basis.forward, step, basis.uAxis, u, basis.vAxis, v);
                    if (pos.has_value()) {
                        anyInBounds = true;
                        out.push_back(*pos);
                    }
                }
            }
            if (step >= 1 && !anyInBounds) {
                break;
            }
        }
        break;
    }

    case UltimineMode::MiningTunnel: {
        GridPos const stepVec = basis.hForward + GridPos{0, -1, 0};
        for (int64_t step = 1; out.size() < limit; ++step) {
            bool                         anyInBounds = false;
            std::optional<GridPos> const base        = checkedOffset(anchor, stepVec, step, kZero, 0, kZero, 0);
            if (base.has_value()) {
                anyInBounds = true;
                tryPush(out, base, limit);
            }
            if (out.size() < limit) {
                std::optional<GridPos> const upper = checkedOffset(anchor, stepVec, step, kUp, 1, kZero, 0);
                if (upper.has_value()) {
                    anyInBounds = true;
                    tryPush(out, upper, limit);
                }
            }
            if (!anyInBounds) {
                break;
            }
        }
        break;
    }

    case UltimineMode::EscapeTunnel: {
        GridPos const stepVec = basis.hForward + GridPos{0, 1, 0};
        for (int64_t step = 1; out.size() < limit; ++step) {
            bool                         anyInBounds = false;
            std::optional<GridPos> const base        = checkedOffset(anchor, stepVec, step, kZero, 0, kZero, 0);
            if (base.has_value()) {
                anyInBounds = true;
                tryPush(out, base, limit);
            }
            if (out.size() < limit) {
                std::optional<GridPos> const upper = checkedOffset(anchor, stepVec, step, kUp, 1, kZero, 0);
                if (upper.has_value()) {
                    anyInBounds = true;
                    tryPush(out, upper, limit);
                }
            }
            if (!anyInBounds) {
                break;
            }
        }
        break;
    }

    case UltimineMode::Shapeless:
        break;
    }

    return out;
}

} // namespace sks::ultimine
