#pragma once

#include "engine/GridPos.h"

#include "parallel_hashmap/phmap.h"

#include <cstddef>
#include <cstdint>

class BlockSource;
class Player;

namespace sks::ultimine {

enum class BreakBlockOutcome : uint8_t {
    Broken = 0,
    AlreadyAir,
    CancelledByEvent,
    OutOfBoundsOrUnloaded,
    Failed,
};

// @mainthread
class BlockBreakAdapter {
public:
    BlockBreakAdapter()  = default;
    ~BlockBreakAdapter() = default;

    BlockBreakAdapter(BlockBreakAdapter const&)            = delete;
    BlockBreakAdapter(BlockBreakAdapter&&)                 = delete;
    BlockBreakAdapter& operator=(BlockBreakAdapter const&) = delete;
    BlockBreakAdapter& operator=(BlockBreakAdapter&&)      = delete;

    [[nodiscard]] bool   isProcessingBlock(int32_t dimId, GridPos pos) const noexcept;
    [[nodiscard]] size_t processingCount() const noexcept;
    void                 clearProcessing() noexcept;

    [[nodiscard]] BreakBlockOutcome
    breakBlock(Player& player, BlockSource& bs, int32_t dimId, GridPos pos, bool useBatchedNeighborUpdate);

private:
    phmap::flat_hash_set<uint64_t> mProcessingBlocks;
    bool                           mWarnedBatchedFallback = false;
};

} // namespace sks::ultimine
