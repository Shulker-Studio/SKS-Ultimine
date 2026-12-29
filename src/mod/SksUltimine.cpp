#include "mod/SksUltimine.h"

#include "command/UltimineCommand.h"
#include "engine/UltimineTask.h"
#include "event/PreUltimineEventEmitter.h"
#include "service/UltimineApiProvider.h"
#include "sks/core/Core.h"
#include "sks/core/CoreReloadEvent.h"
#include "sks/core/DbService.h"
#include "sks/core/PlaceholderService.h"
#include "sks/core/UiHubService.h"
#include "sks/ultimine/PreUltimineEvent.h"
#include "ui/UltimineForms.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDestroyBlockEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/service/ServiceManager.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sks::ultimine {

namespace {

constexpr std::string_view kOwnerMod = "SKS-Ultimine";

std::string pathToUtf8(std::filesystem::path const& path) noexcept {
    try {
        auto const u8 = path.u8string();
        return std::string{reinterpret_cast<char const*>(u8.data()), u8.size()};
    } catch (...) {
        return "<invalid-path>";
    }
}

void removeListenerSafe(ll::event::ListenerPtr& listener, ll::io::Logger& logger, char const* name) noexcept {
    if (!listener) {
        return;
    }
    try {
        ll::event::EventBus::getInstance().removeListener(listener);
    } catch (std::exception const& e) {
        logger.error("Exception while removing {} listener: {}", name, e.what());
    } catch (...) {
        logger.error("Unknown exception while removing {} listener.", name);
    }
    listener.reset();
}

[[nodiscard]] bool matchesToolWhitelist(BlockRuleConfig const& rule, std::string_view toolTypeName) noexcept {
    if (rule.tools.empty()) {
        return true;
    }
    if (toolTypeName.empty()) {
        return false;
    }
    for (std::string const& allowed : rule.tools) {
        if (allowed == toolTypeName) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool matchesSilkTouchRule(BlockRuleConfig const& rule, bool hasSilkTouch) noexcept {
    switch (rule.silkTouchMode) {
    case SilkTouchMode::Forbid:
        return !hasSilkTouch;
    case SilkTouchMode::Need:
        return hasSilkTouch;
    case SilkTouchMode::Unlimited:
    default:
        return true;
    }
}

} // namespace

SksUltimine& SksUltimine::getInstance() {
    static SksUltimine instance;
    return instance;
}

bool SksUltimine::load() {
    auto& logger = getSelf().getLogger();
    try {
        registerPreUltimineEventEmitter();

        auto const configDir = getSelf().getConfigDir();
        if (!mConfig.load(configDir / "config.json", logger)) {
            logger.warn("Proceeding with default config values after config.json load failure.");
        }

        std::string              blockErr;
        std::vector<std::string> blockWarnings;
        if (!mBlockRules.loadOrCreate(configDir / "blocks.json", blockErr, &blockWarnings)) {
            logger.error("Failed to load blocks.json: {}", blockErr);
        }
        for (std::string const& warning : blockWarnings) {
            logger.warn("blocks.json: {}", warning);
        }

        auto const langDir = getSelf().getModDir() / "lang";
        if (!mConfig.loadLang(langDir, logger)) {
            logger.warn("Failed to load language files from '{}'.", pathToUtf8(langDir));
        }

        logger.info("SKS-Ultimine loaded.");
        return true;
    } catch (std::exception const& e) {
        logger.error("Exception while loading SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        logger.error("Unknown exception while loading SKS-Ultimine.");
        return false;
    }
}

bool SksUltimine::reloadAll(std::string* outError, std::vector<std::string>* outWarnings) {
    auto&       logger = getSelf().getLogger();
    bool        ok     = true;
    std::string combinedError;
    if (outError != nullptr) {
        outError->clear();
    }
    if (outWarnings != nullptr) {
        outWarnings->clear();
    }

    auto appendError = [&](std::string_view part) {
        if (!combinedError.empty()) {
            combinedError.append("; ");
        }
        combinedError.append(part);
    };

    try {
        auto const configDir = getSelf().getConfigDir();
        if (!mConfig.reload(configDir / "config.json", logger)) {
            ok = false;
            logger.warn("Failed to reload config.json; keeping previous values.");
            appendError("config.json");
        }

        std::string              blockErr;
        std::vector<std::string> blockWarnings;
        if (!mBlockRules.reload(configDir / "blocks.json", blockErr, &blockWarnings)) {
            ok = false;
            logger.error("Failed to reload blocks.json: {}", blockErr);
            appendError(blockErr.empty() ? "blocks.json" : ("blocks.json: " + blockErr));
        }
        for (std::string const& warning : blockWarnings) {
            logger.warn("blocks.json: {}", warning);
            if (outWarnings != nullptr) {
                outWarnings->push_back(warning);
            }
        }

        auto const langDir = getSelf().getModDir() / "lang";
        if (!mConfig.loadLang(langDir, logger)) {
            ok = false;
            logger.warn("Failed to reload language files from '{}'.", pathToUtf8(langDir));
            appendError("lang");
        }

        if (mRepository) {
            registerHubEntry();
        }
    } catch (std::exception const& e) {
        ok = false;
        logger.error("Exception while reloading SKS-Ultimine configs: {}", e.what());
        appendError(e.what());
    } catch (...) {
        ok = false;
        logger.error("Unknown exception while reloading SKS-Ultimine configs.");
        appendError("unknown error");
    }

    if (outError != nullptr && !ok) {
        *outError = std::move(combinedError);
    }
    return ok;
}

void SksUltimine::registerHubEntry() {
    std::weak_ptr<UltimineRepository> weakRepo = mRepository;
    sks::core::HubEntry               entry{};
    entry.ownerMod = std::string{kOwnerMod};
    entry.id       = "ultimine.main";
    // Pre-translate using SKS-Ultimine's lang files because SKS-Core does not load child mod locales.
    entry.labelKey = mConfig.translate("sks.ultimine.hub.entry");
    entry.order    = 50;
    entry.onClick  = [weakRepo](std::string_view playerXuid) {
        try {
            if (!weakRepo.lock()) {
                return;
            }
            if (auto* player = findOnlinePlayerByXuid(playerXuid); player != nullptr) {
                openUltimineMainMenu(*player, true);
            }
        } catch (...) {}
    };
    static_cast<void>(sks::core::uiHub().registerEntry(std::move(entry)));
}

std::unique_ptr<IUltimineTask> SksUltimine::handlePendingConfirm(UltimineLaunchSnapshot& snap) {
    if (!mRepository) {
        return nullptr;
    }

    auto level = ll::service::getLevel();
    if (!level) {
        return nullptr;
    }

    Player* player = level->getPlayer(snap.playerUuid);
    if (player == nullptr || player->isDead() || !player->isAlive() || !player->isSurvival()) {
        return nullptr;
    }
    if (static_cast<int32_t>(player->getDimensionId()) != snap.dimId) {
        return nullptr;
    }
    if (player->getSelectedItemSlot() != snap.selectedSlot) {
        return nullptr;
    }

    UltimineConfig const     cfg = mConfig.get();
    PlayerUltiminePref const pref =
        mRepository->getOrDefault(snap.playerXuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
    if (!pref.enabled || (pref.requireSneak && !player->isSneaking())) {
        return nullptr;
    }

    if (readPlayerHunger(*player) <= static_cast<float>(cfg.limits.minFoodLevel)) {
        return nullptr;
    }

    // Confirm tool identity without strict damage equality because vanilla just broke the anchor (+1 damage).
    ItemStack const& cur = player->getSelectedItem();
    if (!matchesToolIdentityIgnoreDamage(cur, snap.tool, snap.netIdVariant)) {
        return nullptr;
    }

    // Calibrate expected damage and refresh netId after vanilla break mutated the held tool.
    snap.tool.expectedDamage = cur.isNull() ? 0 : cur.getDamageValue();
    snap.netIdVariant        = cur.mNetIdVariant;
    snap.netIdRaw            = extractItemStackNetIdRaw(snap.netIdVariant);

    if (snap.tool.isDamageable && !snap.tool.isUnbreakable && snap.tool.maxDamage > 1
        && static_cast<int>(snap.tool.expectedDamage) >= snap.tool.maxDamage - 1) {
        return nullptr;
    }

    BlockSource&   bs = player->getDimensionBlockSource();
    BlockPos const bp{snap.anchorPos.x, snap.anchorPos.y, snap.anchorPos.z};
    if (snap.anchorPos.y < bs.getMinHeight() || snap.anchorPos.y >= bs.getMaxHeight() || bs.getChunkAt(bp) == nullptr) {
        return nullptr;
    }
    if (!bs.getBlock(bp).isAir()) {
        return nullptr;
    }

    if (mRepository->getRemainingCooldownSeconds(snap.playerXuid) > 0) {
        return nullptr;
    }
    if (!mRankBridge.canUse(*player) || !mRankBridge.canUseMode(*player, snap.mode)) {
        return nullptr;
    }
    if (!mLandBridge.canEditBlock(snap.playerXuid, snap.dimId, snap.anchorPos.x, snap.anchorPos.y, snap.anchorPos.z)) {
        return nullptr;
    }

    if (snap.mode == UltimineMode::Shapeless) {
        auto const rule = mBlockRules.findRule(snap.anchorBlockName);
        if (!rule.has_value()) {
            return nullptr;
        }
        if (!matchesToolWhitelist(*rule, snap.tool.itemTypeName)
            || !matchesSilkTouchRule(*rule, snap.tool.hasSilkTouch)) {
            return nullptr;
        }
    }

    PreUltimineEvent preEvent{*player, bp, snap.dimId, snap.mode, snap.maxBlocks};
    ll::event::EventBus::getInstance().publish(preEvent);
    if (preEvent.isCancelled()) {
        return nullptr;
    }

    int const cooldownSeconds = mRankBridge.getCooldownSeconds(snap.playerXuid);
    return std::make_unique<
        UltimineTask>(std::move(snap), mConfig, mBlockRules, mRepository, mBreakAdapter, mLandBridge, cooldownSeconds);
}

void SksUltimine::handleDestroyBlock(ll::event::player::PlayerDestroyBlockEvent& event) {
    if (event.isCancelled() || !mRepository || !mDispatcher) {
        return;
    }

    Player& player = event.self();
    if (player.isClientSide() || player.isDead() || !player.isAlive() || !player.isSurvival()) {
        return;
    }

    BlockPos const& bp    = event.pos();
    int32_t const   dimId = static_cast<int32_t>(player.getDimensionId());
    GridPos const   anchorPos{bp.x, bp.y, bp.z};
    if (mBreakAdapter.isProcessingBlock(dimId, anchorPos)) {
        return;
    }

    std::string const xuid = player.getXuid();
    if (xuid.empty()) {
        return;
    }

    UltimineConfig const     cfg = mConfig.get();
    PlayerUltiminePref const pref =
        mRepository->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
    if (!pref.enabled) {
        return;
    }
    if (pref.requireSneak && !player.isSneaking()) {
        return;
    }
    if (mDispatcher->isBusy(xuid)) {
        return;
    }
    if (mRepository->getRemainingCooldownSeconds(xuid) > 0) {
        return;
    }
    if (!mRankBridge.canUse(player) || !mRankBridge.canUseMode(player, pref.mode)) {
        return;
    }
    if (!mLandBridge.canEditBlock(xuid, dimId, bp.x, bp.y, bp.z)) {
        return;
    }

    BlockSource& bs = player.getDimensionBlockSource();
    if (bp.y < bs.getMinHeight() || bp.y >= bs.getMaxHeight() || bs.getChunkAt(bp) == nullptr) {
        return;
    }
    Block const& block = bs.getBlock(bp);
    if (block.isAir()) {
        return;
    }

    std::string const     anchorBlockName = block.getTypeName();
    ItemStack const&      toolItem        = player.getSelectedItem();
    ItemStackNetIdVariant netIdVariant{};
    int32_t               netIdRaw = 0;
    ToolFingerprint       fp       = captureToolFingerprint(toolItem, netIdVariant, netIdRaw);

    int const   safetyCap   = std::max(1, cfg.limits.safetyCap);
    int         maxBlocks   = mRankBridge.getMaxBlocks(xuid);
    DestroyMode destroyMode = DestroyMode::Face6;

    if (pref.mode == UltimineMode::Shapeless) {
        auto const rule = mBlockRules.findRule(anchorBlockName);
        if (!rule.has_value()) {
            return;
        }
        if (!matchesToolWhitelist(*rule, fp.itemTypeName) || !matchesSilkTouchRule(*rule, fp.hasSilkTouch)) {
            return;
        }
        destroyMode = rule->destroyMode;
        maxBlocks   = std::min(maxBlocks, std::max(1, rule->limit));
    }

    maxBlocks = std::clamp(maxBlocks, 1, safetyCap);

    Vec2 const& rot = player.getRotation();

    UltimineLaunchSnapshot snap{};
    snap.playerUuid      = player.getUuid();
    snap.playerXuid      = xuid;
    snap.dimId           = dimId;
    snap.anchorPos       = anchorPos;
    snap.anchorBlockName = anchorBlockName;
    snap.selectedSlot    = player.getSelectedItemSlot();
    snap.feetY           = player.getFeetBlockPos().y;
    snap.yawDeg          = rot.y;
    snap.pitchDeg        = rot.x;
    snap.mode            = pref.mode;
    snap.destroyMode     = destroyMode;
    snap.maxBlocks       = maxBlocks;
    snap.tool            = std::move(fp);
    snap.netIdVariant    = std::move(netIdVariant);
    snap.netIdRaw        = netIdRaw;

    static_cast<void>(mDispatcher->enqueuePendingConfirm(std::move(snap)));
}

void SksUltimine::handlePlayerDisconnect(ll::event::player::PlayerDisconnectEvent& event) {
    std::string const xuid = event.self().getXuid();
    if (xuid.empty()) {
        return;
    }
    if (mDispatcher) {
        mDispatcher->interruptPlayer(xuid, UltimineAbortReason::PlayerOfflineOrDead);
    }
    if (mRepository) {
        mRepository->onPlayerDisconnect(xuid);
    }
}

void SksUltimine::shutdownRuntime() {
    auto& logger = getSelf().getLogger();

    // 1. Unregister service provider before tearing down dependencies.
    try {
        ll::service::ServiceManager::getInstance().unregisterService(getSelf());
    } catch (std::exception const& e) {
        logger.error("Exception while unregistering IUltimineService: {}", e.what());
    } catch (...) {
        logger.error("Unknown exception while unregistering IUltimineService.");
    }
    mApiProvider.reset();

    // 2. Shut down dispatcher and clear in-flight block guards.
    if (mDispatcher) {
        try {
            mDispatcher->shutdown();
        } catch (std::exception const& e) {
            logger.error("Exception while shutting down TaskDispatcher: {}", e.what());
        } catch (...) {
            logger.error("Unknown exception while shutting down TaskDispatcher.");
        }
        mDispatcher.reset();
    }
    mBreakAdapter.clearProcessing();

    // 3. Remove event listeners.
    removeListenerSafe(mDestroyBlockListener, logger, "PlayerDestroyBlockEvent");
    removeListenerSafe(mDisconnectListener, logger, "PlayerDisconnectEvent");
    removeListenerSafe(mCoreReloadListener, logger, "CoreReloadEvent");

    // 4. Unsubscribe soft-dependency bridges.
    mRankBridge.unsubscribe();
    mLandBridge.unsubscribe();

    // 5. Unregister placeholders and UI Hub entries owned by SKS-Ultimine.
    try {
        sks::core::placeholder().unregisterByOwner(kOwnerMod);
    } catch (std::exception const& e) {
        logger.error("Exception while unregistering placeholders: {}", e.what());
    } catch (...) {
        logger.error("Unknown exception while unregistering placeholders.");
    }
    try {
        sks::core::uiHub().unregisterByOwner(kOwnerMod);
    } catch (std::exception const& e) {
        logger.error("Exception while unregistering UI Hub entries: {}", e.what());
    } catch (...) {
        logger.error("Unknown exception while unregistering UI Hub entries.");
    }

    // 6. Release repository and cancel pending DB callbacks.
    mRepository.reset();
    try {
        sks::core::db().cancelByOwner(kOwnerMod);
    } catch (std::exception const& e) {
        logger.error("Exception while cancelling DB callbacks: {}", e.what());
    } catch (...) {
        logger.error("Unknown exception while cancelling DB callbacks.");
    }
}

bool SksUltimine::enable() {
    auto& logger = getSelf().getLogger();
    try {
        auto repo    = std::make_shared<UltimineRepository>(&logger);
        auto initRes = repo->initialize();
        if (!initRes) {
            logger.error("Failed to initialize UltimineRepository: {}", initRes.error().message());
            return false;
        }
        mRepository = std::move(repo);

        mRankBridge.subscribe();
        mLandBridge.subscribe();

        mDispatcher = std::make_unique<TaskDispatcher>(mConfig);
        mDispatcher->setConfirmHandler([this](UltimineLaunchSnapshot& snap) { return handlePendingConfirm(snap); });
        mDispatcher->start();

        auto& bus             = ll::event::EventBus::getInstance();
        mDestroyBlockListener = bus.emplaceListener<ll::event::player::PlayerDestroyBlockEvent>(
            [this](ll::event::player::PlayerDestroyBlockEvent& ev) {
                try {
                    handleDestroyBlock(ev);
                } catch (...) {}
            },
            ll::event::EventPriority::Low
        );
        mDisconnectListener = bus.emplaceListener<ll::event::player::PlayerDisconnectEvent>(
            [this](ll::event::player::PlayerDisconnectEvent& ev) {
                try {
                    handlePlayerDisconnect(ev);
                } catch (...) {}
            }
        );
        mCoreReloadListener = bus.emplaceListener<sks::core::CoreReloadEvent>([this](sks::core::CoreReloadEvent&) {
            static_cast<void>(reloadAll());
        });

        mApiProvider = std::make_shared<UltimineApiProvider>(mRepository, mConfig, mDispatcher.get());
        ll::service::ServiceManager::getInstance().registerService(mApiProvider);

        std::weak_ptr<UltimineRepository> weakRepo = mRepository;
        sks::core::placeholder().registerPlaceholder(
            kOwnerMod,
            "sks_ultimine_enabled",
            [weakRepo](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
                if (playerXuid.empty()) {
                    return std::nullopt;
                }
                auto const repoLocked = weakRepo.lock();
                if (!repoLocked) {
                    return std::nullopt;
                }
                auto const pref = repoLocked->findPref(playerXuid);
                if (!pref.has_value()) {
                    return std::nullopt;
                }
                return pref->enabled ? std::string{"true"} : std::string{"false"};
            }
        );
        sks::core::placeholder().registerPlaceholder(
            kOwnerMod,
            "sks_ultimine_mode",
            [weakRepo](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
                if (playerXuid.empty()) {
                    return std::nullopt;
                }
                auto const repoLocked = weakRepo.lock();
                if (!repoLocked) {
                    return std::nullopt;
                }
                auto const pref = repoLocked->findPref(playerXuid);
                if (!pref.has_value()) {
                    return std::nullopt;
                }
                return std::string{RankBridge::modeToString(pref->mode)};
            }
        );

        registerUltimineCommand();
        registerHubEntry();

        logger.info("SKS-Ultimine enabled.");
        return true;
    } catch (std::exception const& e) {
        shutdownRuntime();
        logger.error("Exception while enabling SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        shutdownRuntime();
        logger.error("Unknown exception while enabling SKS-Ultimine.");
        return false;
    }
}

bool SksUltimine::disable() {
    auto& logger = getSelf().getLogger();
    try {
        shutdownRuntime();
        logger.info("SKS-Ultimine disabled.");
        return true;
    } catch (std::exception const& e) {
        logger.error("Exception while disabling SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        logger.error("Unknown exception while disabling SKS-Ultimine.");
        return false;
    }
}

} // namespace sks::ultimine

LL_REGISTER_MOD(sks::ultimine::SksUltimine, sks::ultimine::SksUltimine::getInstance());
