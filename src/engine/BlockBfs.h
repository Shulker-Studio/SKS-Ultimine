#pragma once

#include "engine/BlockPosHash.h"
#include "engine/GridPos.h"
#include "sks/ultimine/UltimineTypes.h"

#include "parallel_hashmap/phmap.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sks::ultimine {

inline constexpr std::array<GridPos, 6> kFace6 = {
    {
     {1, 0, 0},
     {-1, 0, 0},
     {0, 1, 0},
     {0, -1, 0},
     {0, 0, 1},
     {0, 0, -1},
     }
};

inline constexpr std::array<GridPos, 26> kCube26 = {
    {
     // 6 face neighbors
        {1, 0, 0},
     {-1, 0, 0},
     {0, 1, 0},
     {0, -1, 0},
     {0, 0, 1},
     {0, 0, -1},
     // 12 edge neighbors
        {1, 1, 0},
     {1, -1, 0},
     {-1, 1, 0},
     {-1, -1, 0},
     {1, 0, 1},
     {1, 0, -1},
     {-1, 0, 1},
     {-1, 0, -1},
     {0, 1, 1},
     {0, 1, -1},
     {0, -1, 1},
     {0, -1, -1},
     // 8 corner neighbors
        {1, 1, 1},
     {1, 1, -1},
     {1, -1, 1},
     {1, -1, -1},
     {-1, 1, 1},
     {-1, 1, -1},
     {-1, -1, 1},
     {-1, -1, -1},
     }
};

class BlockBfs {
public:
    static constexpr size_t kMaxInitialReserve = 4096;

    void reset(int32_t dimId, GridPos anchor, DestroyMode mode, size_t maxBlocks) {
        mQueue.clear();
        mVisited.clear();

        mDimId           = dimId;
        mDestroyMode     = mode;
        mLimit           = maxBlocks;
        mExpandIdx       = 0;
        mYieldIdx        = 1;
        mEnqueuedMatches = 0;

        size_t const reserveCount = std::min<size_t>(maxBlocks, kMaxInitialReserve);
        mQueue.reserve(reserveCount + 1);
        mVisited.reserve((reserveCount + 1) * 2);

        mVisited.insert(hashBlockPos(mDimId, anchor));
        mQueue.push_back(anchor);
    }

    template <typename MatchFn>
    [[nodiscard]] std::optional<GridPos> next(MatchFn&& match) {
        std::span<GridPos const> const offsets = (mDestroyMode == DestroyMode::Cube26)
                                                   ? std::span<GridPos const>{kCube26}
                                                   : std::span<GridPos const>{kFace6};

        while (mYieldIdx >= mQueue.size() && mExpandIdx < mQueue.size() && mEnqueuedMatches < mLimit) {
            GridPos const current = mQueue[mExpandIdx++];
            for (GridPos const& offset : offsets) {
                if (mEnqueuedMatches >= mLimit) {
                    break;
                }
                std::optional<GridPos> const adj = checkedAdd(current, offset);
                if (!adj.has_value()) {
                    continue;
                }
                uint64_t const key = hashBlockPos(mDimId, *adj);
                if (!mVisited.insert(key).second) {
                    continue;
                }
                if (!match(*adj)) {
                    continue;
                }
                mQueue.push_back(*adj);
                ++mEnqueuedMatches;
            }
        }

        if (mYieldIdx < mQueue.size()) {
            return mQueue[mYieldIdx++];
        }
        return std::nullopt;
    }

    template <typename MatchFn>
    [[nodiscard]] std::vector<GridPos> collectAll(MatchFn&& match) {
        std::vector<GridPos> results;
        results.reserve(std::min<size_t>(mLimit, kMaxInitialReserve));
        while (std::optional<GridPos> pos = next(match)) {
            results.push_back(*pos);
        }
        return results;
    }

    [[nodiscard]] bool isExhausted() const noexcept {
        return mYieldIdx >= mQueue.size() && (mExpandIdx >= mQueue.size() || mEnqueuedMatches >= mLimit);
    }

    [[nodiscard]] size_t yieldedCount() const noexcept { return mYieldIdx > 0 ? mYieldIdx - 1 : 0; }

    [[nodiscard]] size_t visitedCount() const noexcept { return mVisited.size(); }

private:
    std::vector<GridPos>           mQueue;
    phmap::flat_hash_set<uint64_t> mVisited;
    int32_t                        mDimId           = 0;
    DestroyMode                    mDestroyMode     = DestroyMode::Face6;
    size_t                         mLimit           = 0;
    size_t                         mExpandIdx       = 0;
    size_t                         mYieldIdx        = 1;
    size_t                         mEnqueuedMatches = 0;
};

} // namespace sks::ultimine
