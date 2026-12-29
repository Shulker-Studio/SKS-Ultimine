#include "engine/BlockBreakAdapter.h"

#include "engine/BlockPosHash.h"
#include "mod/SksUltimine.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDestroyBlockEvent.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/ActorChangeContext.h"
#include "mc/world/level/block/BedrockBlockNames.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"

namespace sks::ultimine {

namespace {

constexpr int kSafeSetBlockUpdateFlags = 3;

class ProcessingGuard {
public:
    ProcessingGuard(phmap::flat_hash_set<uint64_t>& set, uint64_t key)
    : mSet(set),
      mKey(key),
      mInserted(mSet.insert(mKey).second) {}

    ~ProcessingGuard() {
        if (!mInserted) {
            return;
        }
        try {
            mSet.erase(mKey);
        } catch (...) {}
    }

    ProcessingGuard(ProcessingGuard const&)            = delete;
    ProcessingGuard(ProcessingGuard&&)                 = delete;
    ProcessingGuard& operator=(ProcessingGuard const&) = delete;
    ProcessingGuard& operator=(ProcessingGuard&&)      = delete;

    [[nodiscard]] bool inserted() const noexcept { return mInserted; }

private:
    phmap::flat_hash_set<uint64_t>& mSet;
    uint64_t                        mKey      = 0;
    bool                            mInserted = false;
};

} // namespace

bool BlockBreakAdapter::isProcessingBlock(int32_t dimId, GridPos pos) const noexcept {
    try {
        return mProcessingBlocks.contains(hashBlockPos(dimId, pos));
    } catch (...) {
        return false;
    }
}

size_t BlockBreakAdapter::processingCount() const noexcept { return mProcessingBlocks.size(); }

void BlockBreakAdapter::clearProcessing() noexcept {
    try {
        mProcessingBlocks.clear();
    } catch (...) {}
}

BreakBlockOutcome BlockBreakAdapter::breakBlock(
    Player&      player,
    BlockSource& bs,
    int32_t      dimId,
    GridPos      pos,
    bool         useBatchedNeighborUpdate
) {
    try {
        BlockPos const bp{pos.x, pos.y, pos.z};
        if (pos.y < bs.getMinHeight() || pos.y >= bs.getMaxHeight() || bs.getChunkAt(bp) == nullptr) {
            return BreakBlockOutcome::OutOfBoundsOrUnloaded;
        }

        if (bs.getBlock(bp).isAir()) {
            return BreakBlockOutcome::AlreadyAir;
        }

        auto const airBlock = Block::tryGetFromRegistry(BedrockBlockNames::Air());
        if (!airBlock) {
            return BreakBlockOutcome::Failed;
        }

        uint64_t const key = hashBlockPos(dimId, pos);
        if (mProcessingBlocks.contains(key)) {
            return BreakBlockOutcome::CancelledByEvent;
        }

        ProcessingGuard const guard{mProcessingBlocks, key};
        if (!guard.inserted()) {
            return BreakBlockOutcome::CancelledByEvent;
        }

        ll::event::player::PlayerDestroyBlockEvent ev{player, bp};
        ll::event::EventBus::getInstance().publish(ev);
        if (ev.isCancelled()) {
            return BreakBlockOutcome::CancelledByEvent;
        }

        Block const& freshBlock = bs.getBlock(bp);
        if (freshBlock.isAir()) {
            return BreakBlockOutcome::AlreadyAir;
        }

        if (useBatchedNeighborUpdate && !mWarnedBatchedFallback) {
            mWarnedBatchedFallback = true;
            try {
                SksUltimine::getInstance().getSelf().getLogger().warn(
                    "useBatchedNeighborUpdate requested, but NeighborChangeHistory is non-constructible in "
                    "BDS 26.60.14 SDK; using safe flags=3 fallback."
                );
            } catch (...) {}
        }

        ActorChangeContext actorCtx{};
        actorCtx.mActorContext = &player;

        BlockChangeContext changeCtx{};
        changeCtx.mContextSource         = actorCtx;
        changeCtx.mCommandVersion        = 0;
        changeCtx.mTickSchedulingEnabled = true;

        freshBlock.playerDestroy(player, bp);
        if (!bs.getBlock(bp).isAir()) {
            bool const placed = bs.setBlock(bp, *airBlock, kSafeSetBlockUpdateFlags, nullptr, changeCtx);
            if (!placed && !bs.getBlock(bp).isAir()) {
                return BreakBlockOutcome::Failed;
            }
        }

        return BreakBlockOutcome::Broken;
    } catch (...) {
        return BreakBlockOutcome::Failed;
    }
}

} // namespace sks::ultimine
