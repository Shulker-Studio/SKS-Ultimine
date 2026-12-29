#include "bridge/RankBridge.h"

#include "config/UltimineConfig.h"

#include "mc/world/actor/player/Player.h"

#if SKS_ULTIMINE_HAS_RANKS_API
#include "sks/ranks/IRankService.h"
#include "sks/ranks/RankTypes.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"
#endif

#include <algorithm>
#include <array>
#include <string>

namespace sks::ultimine {

namespace {

#if SKS_ULTIMINE_HAS_RANKS_API
constexpr std::string_view kOwnerMod = "SKS-Ultimine";

constexpr std::array<UltimineMode, 6> kAllModes = {
    UltimineMode::Shapeless,
    UltimineMode::SmallTunnel,
    UltimineMode::LargeTunnel,
    UltimineMode::SmallSquare,
    UltimineMode::MiningTunnel,
    UltimineMode::EscapeTunnel,
};

void registerAllKnownNodes(sks::ranks::IRankService& svc, UltimineConfig const& cfg) {
    auto regBool = [&](std::string_view node, bool defaultVal) {
        svc.registerKnownNode(node, sks::ranks::NodeType::Bool, defaultVal ? "true" : "false", kOwnerMod);
    };
    auto regInt = [&](std::string_view node, int defaultVal) {
        svc.registerKnownNode(node, sks::ranks::NodeType::Int, std::to_string(defaultVal), kOwnerMod);
    };

    regBool("sks.ultimine.use", true);
    regBool("sks.ultimine.admin", false);
    regInt("sks.ultimine.max_blocks", cfg.limits.defaultMaxBlocks);
    regInt("sks.ultimine.cooldown", cfg.limits.defaultCooldownSeconds);

    for (UltimineMode mode : kAllModes) {
        std::string node = "sks.ultimine.mode.";
        node.append(RankBridge::modeToString(mode));
        regBool(node, true);
    }
}
#endif

} // namespace

RankBridge::RankBridge(UltimineConfigManager const& config) : mConfig(config) {}

void RankBridge::subscribe() {
#if SKS_ULTIMINE_HAS_RANKS_API
    try {
        auto listener = ll::service::ServiceManager::getInstance().subscribeService<sks::ranks::IRankService>(
            [this](std::shared_ptr<sks::ranks::IRankService> const& service) {
                std::shared_ptr<sks::ranks::IRankService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mRankService);
                    mRankService = service;
                }
                oldService.reset();
                if (!service) {
                    return;
                }
                try {
                    registerAllKnownNodes(*service, mConfig.get());
                } catch (...) {}
            }
        );
        std::lock_guard lock{mMutex};
        mSubscription = std::move(listener);
    } catch (...) {}
#endif
}

void RankBridge::unsubscribe() {
#if SKS_ULTIMINE_HAS_RANKS_API
    ll::event::ListenerPtr                    listener;
    std::shared_ptr<sks::ranks::IRankService> oldService;
    {
        std::lock_guard lock{mMutex};
        listener   = std::move(mSubscription);
        oldService = std::move(mRankService);
    }
    oldService.reset();
    if (listener) {
        try {
            ll::event::EventBus::getInstance().removeListener(listener);
        } catch (...) {}
    }
#endif
}

bool RankBridge::isConnected() const {
#if SKS_ULTIMINE_HAS_RANKS_API
    std::lock_guard lock{mMutex};
    return mRankService != nullptr;
#else
    return false;
#endif
}

bool RankBridge::hasPermission(
    Player const&    player,
    std::string_view node,
    bool             defaultForPlayer,
    bool             opDefault
) const {
    bool const fallback = defaultForPlayer || (opDefault && player.isOperator());
#if SKS_ULTIMINE_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return fallback;
    }
    try {
        if (auto val = svc->getBool(player.getXuid(), node); val.has_value()) {
            return *val;
        }
        return fallback;
    } catch (...) {
        return fallback;
    }
#else
    static_cast<void>(node);
    return fallback;
#endif
}

int RankBridge::getInt(std::string_view xuid, std::string_view node, int fallback, int minValue) const {
    int const safeFallback = std::max(minValue, fallback);
#if SKS_ULTIMINE_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return safeFallback;
    }
    try {
        if (auto val = svc->getInt(xuid, node); val.has_value()) {
            return std::max(minValue, *val);
        }
        return safeFallback;
    } catch (...) {
        return safeFallback;
    }
#else
    static_cast<void>(xuid);
    static_cast<void>(node);
    return safeFallback;
#endif
}

bool RankBridge::canUse(Player const& player) const { return hasPermission(player, "sks.ultimine.use", true, true); }

bool RankBridge::isAdmin(Player const& player) const {
    return hasPermission(player, "sks.ultimine.admin", false, true);
}

bool RankBridge::canUseMode(Player const& player, UltimineMode mode) const {
    std::string node = "sks.ultimine.mode.";
    node.append(modeToString(mode));
    return hasPermission(player, node, true, true);
}

int RankBridge::getMaxBlocks(std::string_view xuid) const {
    UltimineConfig const cfg       = mConfig.get();
    int const            safetyCap = std::max(1, cfg.limits.safetyCap);
    int const            fallback  = std::clamp(cfg.limits.defaultMaxBlocks, 1, safetyCap);
    int const            resolved  = getInt(xuid, "sks.ultimine.max_blocks", fallback, 1);
    return std::clamp(resolved, 1, safetyCap);
}

int RankBridge::getCooldownSeconds(std::string_view xuid) const {
    int const fallback = std::max(0, mConfig.get().limits.defaultCooldownSeconds);
    return getInt(xuid, "sks.ultimine.cooldown", fallback, 0);
}

std::string_view RankBridge::modeToString(UltimineMode mode) noexcept {
    switch (mode) {
    case UltimineMode::Shapeless:
        return "shapeless";
    case UltimineMode::SmallTunnel:
        return "small_tunnel";
    case UltimineMode::LargeTunnel:
        return "large_tunnel";
    case UltimineMode::SmallSquare:
        return "small_square";
    case UltimineMode::MiningTunnel:
        return "mining_tunnel";
    case UltimineMode::EscapeTunnel:
        return "escape_tunnel";
    default:
        return "shapeless";
    }
}

} // namespace sks::ultimine
