#include "engine/UltimineTask.h"

#include "bridge/LandBridge.h"
#include "config/BlockRuleRegistry.h"
#include "config/UltimineConfig.h"
#include "engine/BlockBreakAdapter.h"
#include "engine/BlockPosHash.h"
#include "engine/ShapeGenerator.h"
#include "storage/UltimineRepository.h"
#include "ui/UltimineForms.h"

#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/CompoundTagVariant.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/item/ItemActor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/AttributeInstanceConstRef.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/enchanting/Enchant.h"
#include "mc/world/item/enchanting/EnchantUtils.h"
#include "mc/world/item/enchanting/EnchantmentInstance.h"
#include "mc/world/item/enchanting/ItemEnchants.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockProperty.h"
#include "mc/world/level/dimension/DimensionType.h"
#include "mc/world/phys/AABB.h"

#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sks::ultimine {

namespace {

constexpr uint64_t         kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
constexpr std::string_view kTagUnbreakable    = "Unbreakable";

constexpr uint64_t splitMix64(uint64_t value) noexcept {
    value += kSplitMixIncrement;
    value  = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value  = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

[[nodiscard]] uint64_t computeEnchantHash(ItemStack const& item) {
    if (item.isNull() || !item.isEnchanted()) {
        return 0;
    }

    ItemEnchants const               enchants = item.constructItemEnchantsFromUserData();
    std::vector<EnchantmentInstance> all      = enchants.getAllEnchants();
    if (all.empty()) {
        return 0;
    }

    std::vector<uint32_t> entries;
    entries.reserve(all.size());
    for (EnchantmentInstance const& inst : all) {
        uint32_t const typeBits  = static_cast<uint32_t>(static_cast<uint8_t>(inst.mEnchantType));
        uint32_t const levelBits = static_cast<uint32_t>(inst.mLevel) & 0x00FFFFFFU;
        entries.push_back((typeBits << 24) | levelBits);
    }
    std::sort(entries.begin(), entries.end());

    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t entry : entries) {
        hash = splitMix64(hash ^ static_cast<uint64_t>(entry));
    }
    return hash == 0 ? 1 : hash;
}

[[nodiscard]] bool matchesToolIdentityImpl(
    ItemStack const&             cur,
    ToolFingerprint const&       expected,
    ItemStackNetIdVariant const& expectedNetId,
    bool                         checkDamage
) {
    if (expected.itemTypeName.empty()) {
        return cur.isNull() && expected.count == 0;
    }
    if (cur.isNull()) {
        return false;
    }
    if (cur.getTypeName() != expected.itemTypeName) {
        return false;
    }
    if (cur.getAuxValue() != expected.auxValue) {
        return false;
    }
    if (static_cast<int32_t>(cur.mCount) != expected.count) {
        return false;
    }
    if (!(cur.mNetIdVariant == expectedNetId)) {
        return false;
    }
    if (computeEnchantHash(cur) != expected.enchantHash) {
        return false;
    }
    if (checkDamage) {
        int16_t const curDamage = cur.getDamageValue();
        if (expected.hasMending) {
            if (curDamage > expected.expectedDamage) {
                return false;
            }
        } else if (curDamage != expected.expectedDamage) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool isMultiBlockTypeName(std::string_view typeName) noexcept {
    if (typeName == "minecraft:bed" || typeName.ends_with("_bed")) {
        return true;
    }
    constexpr std::array<std::string_view, 11> kMultiBlockTokens = {
        "tallgrass",
        "tall_grass",
        "double_plant",
        "sunflower",
        "lilac",
        "rose_bush",
        "peony",
        "pitcher_plant",
        "large_fern",
        "tall_seagrass",
        "small_dripleaf_block",
    };
    for (std::string_view token : kMultiBlockTokens) {
        if (typeName.find(token) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] AABB makeDropBox(GridPos pos) noexcept {
    return AABB{
        Vec3{static_cast<float>(pos.x) - 0.5f, static_cast<float>(pos.y) - 0.5f, static_cast<float>(pos.z) - 0.5f},
        Vec3{static_cast<float>(pos.x) + 1.5f, static_cast<float>(pos.y) + 1.5f, static_cast<float>(pos.z) + 1.5f},
    };
}

void collectNewDropsToAnchor(
    BlockSource&                bs,
    AABB const&                 dropBox,
    std::vector<int64_t> const& beforeIds,
    Vec3 const&                 anchorCenter,
    int32_t                     dimId
) noexcept {
    try {
        std::vector<Actor*> const afterActors = bs.getEntities(dropBox, 0.0f, ActorType::ItemEntity, false);
        DimensionType const       dim{dimId};
        for (Actor* actor : afterActors) {
            if (actor == nullptr) {
                continue;
            }
            int64_t const rawId = actor->getOrCreateUniqueID().rawID;
            if (std::find(beforeIds.begin(), beforeIds.end(), rawId) != beforeIds.end()) {
                continue;
            }
            ItemActor* item = ItemActor::tryGetFromEntity(actor->getEntityContext(), false);
            if (item != nullptr && !item->isDead() && !item->isInItemFrame() && item->age() <= 1) {
                item->teleport(anchorCenter, dim);
            }
        }
    } catch (...) {}
}

} // namespace

float readPlayerHunger(Player const& player) noexcept {
    AttributeInstanceConstRef const hungerRef = player.getAttribute(Player::HUNGER());
    AttributeInstance const* const  instance  = hungerRef.mPtr;
    if (instance == nullptr) {
        return 20.0f;
    }
    return instance->mCurrentValue;
}

int32_t extractItemStackNetIdRaw(ItemStackNetIdVariant const& variant) noexcept {
    return std::visit(
        [](auto const& typedId) noexcept -> int32_t { return static_cast<int32_t>(typedId.mRawId); },
        *variant.mVariant
    );
}

ToolFingerprint
captureToolFingerprint(ItemStack const& item, ItemStackNetIdVariant& outNetIdVariant, int32_t& outNetIdRaw) {
    ToolFingerprint fp{};
    outNetIdVariant = item.mNetIdVariant;
    outNetIdRaw     = extractItemStackNetIdRaw(outNetIdVariant);

    if (item.isNull()) {
        fp.count = 0;
        return fp;
    }

    fp.itemTypeName   = item.getTypeName();
    fp.auxValue       = item.getAuxValue();
    fp.expectedDamage = item.getDamageValue();
    fp.count          = static_cast<int32_t>(item.mCount);
    fp.isDamageable   = item.isDamageableItem();
    fp.maxDamage      = item.mItem ? static_cast<int32_t>(item.mItem->getMaxDamage()) : 0;

    if (item.mUserData && item.mUserData->contains(kTagUnbreakable)) {
        CompoundTagVariant const& tag = (*item.mUserData)[kTagUnbreakable];
        if (tag.is_number_integer() && static_cast<int64_t>(tag) != 0) {
            fp.isUnbreakable = true;
        }
    }

    fp.unbreakingLvl = EnchantUtils::getEnchantLevel(Enchant::Type::Unbreaking, item);
    fp.hasSilkTouch  = EnchantUtils::getEnchantLevel(Enchant::Type::SilkTouch, item) > 0;
    fp.hasMending    = EnchantUtils::getEnchantLevel(Enchant::Type::Mending, item) > 0;
    fp.enchantHash   = computeEnchantHash(item);
    return fp;
}

bool matchesToolIdentity(
    ItemStack const&             cur,
    ToolFingerprint const&       expected,
    ItemStackNetIdVariant const& expectedNetId
) {
    return matchesToolIdentityImpl(cur, expected, expectedNetId, true);
}

bool matchesToolIdentityIgnoreDamage(
    ItemStack const&             cur,
    ToolFingerprint const&       expected,
    ItemStackNetIdVariant const& expectedNetId
) {
    return matchesToolIdentityImpl(cur, expected, expectedNetId, false);
}

bool isBlockSafeToMine(
    Player&           player,
    BlockSource&      bs,
    LandBridge const& landBridge,
    std::string_view  playerXuid,
    int32_t           dimId,
    GridPos           pos,
    bool              geometricMode
) {
    // 1. Height bounds and loaded chunk.
    if (pos.y < bs.getMinHeight() || pos.y >= bs.getMaxHeight()) {
        return false;
    }
    BlockPos const bp{pos.x, pos.y, pos.z};
    if (bs.getChunkAt(bp) == nullptr) {
        return false;
    }

    // 2. Breakability via player destroy progress and operator-block check.
    Block const& block = bs.getBlock(bp);
    if (block.isAir()) {
        return false;
    }
    if (player.getDestroyProgress(block) <= 0.0f || block.hasProperty(BlockProperty::OperatorBlock)) {
        return false;
    }

    // 3. Reject liquid on both main and extra (waterlogged) layers.
    if (block.hasProperty(BlockProperty::Liquid) || bs.getExtraBlock(bp).hasProperty(BlockProperty::Liquid)) {
        return false;
    }

    // 4. Reject all BlockActors.
    if (bs.getBlockEntity(bp) != nullptr) {
        return false;
    }

    // 5. In geometric modes, skip multi-block doors, beds, and double plants.
    if (geometricMode) {
        if (block.hasProperty(BlockProperty::Door) || isMultiBlockTypeName(block.getTypeName())) {
            return false;
        }
    }

    // 6. Land permission check.
    return landBridge.canEditBlock(playerXuid, dimId, pos.x, pos.y, pos.z);
}

UltimineTask::UltimineTask(
    UltimineLaunchSnapshot              snapshot,
    UltimineConfigManager const&        config,
    BlockRuleRegistry const&            blockRules,
    std::shared_ptr<UltimineRepository> repository,
    BlockBreakAdapter&                  breakAdapter,
    LandBridge const&                   landBridge,
    int                                 cooldownSeconds
)
: mSnap(std::move(snapshot)),
  mConfig(config),
  mBlockRules(blockRules),
  mRepository(std::move(repository)),
  mBreakAdapter(breakAdapter),
  mLandBridge(landBridge),
  mCooldownSeconds(std::max(0, cooldownSeconds)),
  mRngState(hashBlockPos(mSnap.dimId, mSnap.anchorPos) ^ mSnap.tool.enchantHash) {
    int const safeMax = std::max(0, mSnap.maxBlocks);
    if (mSnap.mode == UltimineMode::Shapeless) {
        mBfs.reset(mSnap.dimId, mSnap.anchorPos, mSnap.destroyMode, static_cast<size_t>(safeMax));
    } else {
        mShapeTargets =
            generateShapeOffsets(mSnap.mode, mSnap.anchorPos, mSnap.feetY, mSnap.yawDeg, mSnap.pitchDeg, safeMax);
    }
}

uint64_t UltimineTask::nextRngSeed() noexcept {
    mRngState = splitMix64(mRngState);
    return mRngState;
}

TaskStepResult UltimineTask::step(int grant) {
    // 1. Re-lookup player by UUID; never hold raw Player* across ticks.
    auto level = ll::service::getLevel();
    if (!level) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::PlayerOfflineOrDead};
    }

    Player* player = level->getPlayer(mSnap.playerUuid);
    if (player == nullptr || player->isDead() || !player->isAlive()) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::PlayerOfflineOrDead};
    }
    if (!player->isSurvival()) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::NotSurvival};
    }
    if (static_cast<int32_t>(player->getDimensionId()) != mSnap.dimId) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::DimensionChanged};
    }
    if (player->getSelectedItemSlot() != mSnap.selectedSlot) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::ToolOrSlotChanged};
    }

    // 2. Verify held tool identity (with Mending damage-recovery tolerance).
    ItemStack const& cur = player->getSelectedItem();
    if (!matchesToolIdentity(cur, mSnap.tool, mSnap.netIdVariant)) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::ToolOrSlotChanged};
    }
    int const curDamage = cur.isNull() ? 0 : static_cast<int>(cur.getDamageValue());

    // 3. Hunger threshold check.
    UltimineConfig const cfg = mConfig.get();
    if (readPlayerHunger(*player) <= static_cast<float>(cfg.limits.minFoodLevel)) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::LowHunger};
    }

    // 4. Compute safe batch grant respecting durability reserve and maxBlocks.
    int const remainingBlocks = mSnap.maxBlocks - mTotalBroken;
    if (remainingBlocks <= 0) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::Completed};
    }

    int const requestedGrant = std::min(std::max(0, grant), remainingBlocks);
    if (requestedGrant <= 0) {
        return TaskStepResult{.actualBroken = 0, .finished = false, .reason = UltimineAbortReason::Completed};
    }

    int const safeGrant = computeSafeBatchGrant(
        requestedGrant,
        curDamage,
        mSnap.tool.maxDamage,
        mSnap.tool.unbreakingLvl,
        mSnap.tool.isDamageable,
        mSnap.tool.isUnbreakable
    );
    if (safeGrant <= 0) {
        return TaskStepResult{.actualBroken = 0, .finished = true, .reason = UltimineAbortReason::DurabilityReserveHit};
    }

    // 5. Step targets up to safeGrant broken blocks within a bounded per-tick scan budget.
    BlockSource& bs           = player->getDimensionBlockSource();
    bool const   isGeometric  = (mSnap.mode != UltimineMode::Shapeless);
    bool const   collectDrops = cfg.gameplay.collectDropsToAnchor;
    Vec3 const   anchorCenter{
        static_cast<float>(mSnap.anchorPos.x) + 0.5f,
        static_cast<float>(mSnap.anchorPos.y) + 0.5f,
        static_cast<float>(mSnap.anchorPos.z) + 0.5f,
    };
    int const            scanBudget      = std::max(safeGrant * 4, 64);
    int                  scanned         = 0;
    int                  brokenThisBatch = 0;
    bool                 exhausted       = false;
    bool                 abortedMidBatch = false;
    auto                 midBatchReason  = UltimineAbortReason::Completed;
    std::vector<int64_t> beforeIds;

    while (brokenThisBatch < safeGrant && scanned < scanBudget) {
        std::optional<GridPos> candidate;
        std::optional<GridPos> justValidated;
        if (!isGeometric) {
            candidate = mBfs.next([&](GridPos adj) {
                if (adj.y < bs.getMinHeight() || adj.y >= bs.getMaxHeight()) {
                    return false;
                }
                BlockPos const adjBp{adj.x, adj.y, adj.z};
                if (bs.getChunkAt(adjBp) == nullptr) {
                    return false;
                }
                Block const& adjBlock = bs.getBlock(adjBp);
                if (adjBlock.isAir()) {
                    return false;
                }
                std::string_view const adjName = adjBlock.getTypeName();
                if (adjName != mSnap.anchorBlockName && !mBlockRules.areBlocksSimilar(mSnap.anchorBlockName, adjName)) {
                    return false;
                }
                if (!isBlockSafeToMine(*player, bs, mLandBridge, mSnap.playerXuid, mSnap.dimId, adj, false)) {
                    return false;
                }
                if (!justValidated.has_value()) {
                    justValidated = adj;
                }
                return true;
            });
            if (!candidate.has_value()) {
                exhausted = true;
                break;
            }
            ++scanned;
        } else {
            if (mShapeIndex >= mShapeTargets.size()) {
                exhausted = true;
                break;
            }
            candidate = mShapeTargets[mShapeIndex++];
            ++scanned;
        }

        if (!(justValidated.has_value() && *justValidated == *candidate)
            && !isBlockSafeToMine(*player, bs, mLandBridge, mSnap.playerXuid, mSnap.dimId, *candidate, isGeometric)) {
            continue;
        }

        bool const shouldCollectDrops = collectDrops && (*candidate != mSnap.anchorPos);
        bool       beforeScanOk       = false;
        AABB       dropBox{};
        if (shouldCollectDrops) {
            dropBox = makeDropBox(*candidate);
            beforeIds.clear();
            try {
                std::vector<Actor*> const beforeActors = bs.getEntities(dropBox, 0.0f, ActorType::ItemEntity, false);
                beforeIds.reserve(beforeActors.size());
                for (Actor* actor : beforeActors) {
                    if (actor != nullptr) {
                        beforeIds.push_back(actor->getOrCreateUniqueID().rawID);
                    }
                }
                beforeScanOk = true;
            } catch (...) {}
        }

        BreakBlockOutcome const outcome =
            mBreakAdapter.breakBlock(*player, bs, mSnap.dimId, *candidate, cfg.dispatcher.useBatchedNeighborUpdate);
        if (outcome == BreakBlockOutcome::Broken) {
            ++brokenThisBatch;
            ++mTotalBroken;
            if (beforeScanOk) {
                collectNewDropsToAnchor(bs, dropBox, beforeIds, anchorCenter, mSnap.dimId);
            }
        }

        if (player->isDead() || !player->isAlive()) {
            abortedMidBatch = true;
            midBatchReason  = UltimineAbortReason::PlayerOfflineOrDead;
            break;
        }
        if (static_cast<int32_t>(player->getDimensionId()) != mSnap.dimId) {
            abortedMidBatch = true;
            midBatchReason  = UltimineAbortReason::DimensionChanged;
            break;
        }
        if (player->getSelectedItemSlot() != mSnap.selectedSlot
            || !matchesToolIdentity(player->getSelectedItem(), mSnap.tool, mSnap.netIdVariant)) {
            abortedMidBatch = true;
            midBatchReason  = UltimineAbortReason::ToolOrSlotChanged;
            break;
        }
    }

    // 6. Apply food exhaustion and copy-on-write durability update.
    if (brokenThisBatch > 0 && !player->isDead() && player->isAlive()) {
        player->causeFoodExhaustion(cfg.limits.exhaustionPerBlock * static_cast<float>(brokenThisBatch));

        bool const toolStillMatches = player->getSelectedItemSlot() == mSnap.selectedSlot
                                   && matchesToolIdentity(player->getSelectedItem(), mSnap.tool, mSnap.netIdVariant);
        if (mSnap.tool.isDamageable && !mSnap.tool.isUnbreakable && toolStillMatches) {
            int const liveDamage = static_cast<int>(player->getSelectedItem().getDamageValue());
            int const newDamage  = computeClampedNewDamage(
                liveDamage,
                mSnap.tool.maxDamage,
                brokenThisBatch,
                mSnap.tool.unbreakingLvl,
                nextRngSeed(),
                true,
                false
            );
            if (newDamage != liveDamage) {
                ItemStack copy{player->getSelectedItem()};
                copy.setDamageValue(static_cast<short>(newDamage));
                player->setSelectedItem(copy);
                player->sendInventory(false);
                mSnap.netIdVariant = player->getSelectedItem().mNetIdVariant;
                mSnap.netIdRaw     = extractItemStackNetIdRaw(mSnap.netIdVariant);
            }
            mSnap.tool.expectedDamage = static_cast<int16_t>(newDamage);
        }
    }

    // 7. Determine completion / abort state.
    if (abortedMidBatch) {
        return TaskStepResult{.actualBroken = brokenThisBatch, .finished = true, .reason = midBatchReason};
    }
    if (mTotalBroken >= mSnap.maxBlocks) {
        return TaskStepResult{
            .actualBroken = brokenThisBatch,
            .finished     = true,
            .reason       = UltimineAbortReason::Completed
        };
    }
    if (!exhausted) {
        exhausted = isGeometric ? (mShapeIndex >= mShapeTargets.size()) : mBfs.isExhausted();
    }
    if (exhausted) {
        return TaskStepResult{
            .actualBroken = brokenThisBatch,
            .finished     = true,
            .reason       = UltimineAbortReason::Completed
        };
    }
    if (mSnap.tool.isDamageable && !mSnap.tool.isUnbreakable && mSnap.tool.maxDamage > 1
        && static_cast<int>(mSnap.tool.expectedDamage) >= mSnap.tool.maxDamage - 1) {
        return TaskStepResult{
            .actualBroken = brokenThisBatch,
            .finished     = true,
            .reason       = UltimineAbortReason::DurabilityReserveHit
        };
    }

    return TaskStepResult{.actualBroken = brokenThisBatch, .finished = false, .reason = UltimineAbortReason::Completed};
}

void UltimineTask::onFinish(UltimineAbortReason reason) {
    if (mTotalBroken <= 0) {
        return;
    }

    if (mRepository) {
        mRepository->setCooldown(mSnap.playerXuid, mCooldownSeconds);
    }

    if (!mConfig.get().gameplay.showActionBarSummary) {
        return;
    }

    try {
        auto level = ll::service::getLevel();
        if (!level) {
            return;
        }
        Player* player = level->getPlayer(mSnap.playerUuid);
        if (player == nullptr) {
            return;
        }

        auto const        locale   = player->getLocaleCode();
        std::string const countStr = std::to_string(mTotalBroken);
        std::string const tmpl     = mConfig.translate("sks.ultimine.actionbar.summary", locale);
        std::string       text;
        try {
            text = fmt::vformat(tmpl, fmt::make_format_args(countStr));
        } catch (...) {
            text = tmpl;
        }
        if (reason != UltimineAbortReason::Completed) {
            text.append(" (");
            text.append(localizedAbortReason(reason, locale));
            text.push_back(')');
        }

        sendUltimineActionBar(*player, text);
    } catch (...) {}
}

} // namespace sks::ultimine
