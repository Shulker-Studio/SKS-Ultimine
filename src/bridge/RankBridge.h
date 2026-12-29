#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include "ll/api/event/ListenerBase.h"

#include <memory>
#include <mutex>
#include <string_view>

class Player;

#if __has_include("sks/ranks/IRankService.h")
#define SKS_ULTIMINE_HAS_RANKS_API 1
namespace sks::ranks {
class IRankService;
}
#else
#define SKS_ULTIMINE_HAS_RANKS_API 0
#endif

namespace sks::ultimine {

class UltimineConfigManager;

class RankBridge {
public:
    static constexpr bool isApiHeaderAvailable() noexcept { return SKS_ULTIMINE_HAS_RANKS_API != 0; }

    explicit RankBridge(UltimineConfigManager const& config);
    ~RankBridge() = default;

    RankBridge(RankBridge const&)            = delete;
    RankBridge(RankBridge&&)                 = delete;
    RankBridge& operator=(RankBridge const&) = delete;
    RankBridge& operator=(RankBridge&&)      = delete;

    void subscribe();
    void unsubscribe();

    [[nodiscard]] bool isConnected() const;

    [[nodiscard]] bool
    hasPermission(Player const& player, std::string_view node, bool defaultForPlayer, bool opDefault = true) const;
    [[nodiscard]] int getInt(std::string_view xuid, std::string_view node, int fallback, int minValue = 0) const;

    [[nodiscard]] bool canUse(Player const& player) const;
    [[nodiscard]] bool isAdmin(Player const& player) const;
    [[nodiscard]] bool canUseMode(Player const& player, UltimineMode mode) const;
    [[nodiscard]] int  getMaxBlocks(std::string_view xuid) const;
    [[nodiscard]] int  getCooldownSeconds(std::string_view xuid) const;

    [[nodiscard]] static std::string_view modeToString(UltimineMode mode) noexcept;

private:
    UltimineConfigManager const& mConfig;
#if SKS_ULTIMINE_HAS_RANKS_API
    mutable std::mutex                        mMutex;
    std::shared_ptr<sks::ranks::IRankService> mRankService;
    ll::event::ListenerPtr                    mSubscription;
#endif
};

} // namespace sks::ultimine
