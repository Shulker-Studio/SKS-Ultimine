#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include "ll/api/event/Cancellable.h"
#include "ll/api/event/Event.h"
#include "ll/api/event/EventId.h"
#include "mc/world/level/BlockPos.h"

#include <cstdint>

class Player;

namespace sks::ultimine {

class PreUltimineEvent final : public ll::event::Cancellable<ll::event::Event> {
public:
    PreUltimineEvent(Player& player, BlockPos anchorPos, int32_t dimId, UltimineMode mode, int maxBlocks)
    : mPlayer(player),
      mAnchorPos(anchorPos),
      mDimId(dimId),
      mMode(mode),
      mMaxBlocks(maxBlocks) {}

    [[nodiscard]] ll::event::EventId getId() const override { return ll::event::getEventId<PreUltimineEvent>; }
    [[nodiscard]] Player&            player() const noexcept { return mPlayer; }
    [[nodiscard]] BlockPos           anchorPos() const noexcept { return mAnchorPos; }
    [[nodiscard]] int32_t            dimId() const noexcept { return mDimId; }
    [[nodiscard]] UltimineMode       mode() const noexcept { return mMode; }
    [[nodiscard]] int                maxBlocks() const noexcept { return mMaxBlocks; }

private:
    Player&      mPlayer;
    BlockPos     mAnchorPos;
    int32_t      mDimId;
    UltimineMode mMode;
    int          mMaxBlocks;
};

} // namespace sks::ultimine
