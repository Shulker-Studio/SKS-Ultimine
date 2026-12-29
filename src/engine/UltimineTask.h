#pragma once

#include "engine/BlockBfs.h"
#include "engine/DurabilityMath.h"
#include "engine/GridPos.h"
#include "engine/TaskDispatcher.h"
#include "sks/ultimine/UltimineTypes.h"

#include "mc/world/inventory/network/ItemStackNetIdVariant.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

class BlockSource;
class ItemStack;
class Player;

namespace sks::ultimine {

class BlockBreakAdapter;
class BlockRuleRegistry;
class LandBridge;
class UltimineConfigManager;
class UltimineRepository;

[[nodiscard]] int32_t extractItemStackNetIdRaw(ItemStackNetIdVariant const& variant) noexcept;

[[nodiscard]] float readPlayerHunger(Player const& player) noexcept;

[[nodiscard]] ToolFingerprint
captureToolFingerprint(ItemStack const& item, ItemStackNetIdVariant& outNetIdVariant, int32_t& outNetIdRaw);

[[nodiscard]] bool
matchesToolIdentity(ItemStack const& cur, ToolFingerprint const& expected, ItemStackNetIdVariant const& expectedNetId);

[[nodiscard]] bool matchesToolIdentityIgnoreDamage(
    ItemStack const&             cur,
    ToolFingerprint const&       expected,
    ItemStackNetIdVariant const& expectedNetId
);

[[nodiscard]] bool isBlockSafeToMine(
    Player&           player,
    BlockSource&      bs,
    LandBridge const& landBridge,
    std::string_view  playerXuid,
    int32_t           dimId,
    GridPos           pos,
    bool              geometricMode
);

// @mainthread
// Pure value-snapshot state machine: holds zero cross-tick Player*, BlockSource*, or ItemStack* pointers.
class UltimineTask final : public IUltimineTask {
public:
    UltimineTask(
        UltimineLaunchSnapshot              snapshot,
        UltimineConfigManager const&        config,
        BlockRuleRegistry const&            blockRules,
        std::shared_ptr<UltimineRepository> repository,
        BlockBreakAdapter&                  breakAdapter,
        LandBridge const&                   landBridge,
        int                                 cooldownSeconds
    );

    [[nodiscard]] std::string_view playerXuid() const noexcept override { return mSnap.playerXuid; }
    [[nodiscard]] int              totalBroken() const noexcept override { return mTotalBroken; }
    [[nodiscard]] UltimineMode     mode() const noexcept override { return mSnap.mode; }

    TaskStepResult step(int grant) override;
    void           onFinish(UltimineAbortReason reason) override;

private:
    [[nodiscard]] uint64_t nextRngSeed() noexcept;

    UltimineLaunchSnapshot              mSnap;
    UltimineConfigManager const&        mConfig;
    BlockRuleRegistry const&            mBlockRules;
    std::shared_ptr<UltimineRepository> mRepository;
    BlockBreakAdapter&                  mBreakAdapter;
    LandBridge const&                   mLandBridge;
    int                                 mCooldownSeconds = 0;
    int                                 mTotalBroken     = 0;
    uint64_t                            mRngState        = 0;
    BlockBfs                            mBfs;
    std::vector<GridPos>                mShapeTargets;
    size_t                              mShapeIndex = 0;
};

} // namespace sks::ultimine
