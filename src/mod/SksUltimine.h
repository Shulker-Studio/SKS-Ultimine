#pragma once

#include "bridge/LandBridge.h"
#include "bridge/RankBridge.h"
#include "config/BlockRuleRegistry.h"
#include "config/UltimineConfig.h"
#include "engine/BlockBreakAdapter.h"
#include "engine/TaskDispatcher.h"
#include "storage/UltimineRepository.h"

#include "ll/api/event/ListenerBase.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>
#include <string>
#include <vector>

namespace ll::event::inline player {
class PlayerDestroyBlockEvent;
class PlayerDisconnectEvent;
} // namespace ll::event::inline player

namespace sks::ultimine {

class UltimineApiProvider;

class SksUltimine {
public:
    static SksUltimine& getInstance();

    SksUltimine() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod&                 getSelf() const noexcept { return mSelf; }
    [[nodiscard]] UltimineConfigManager&              config() noexcept { return mConfig; }
    [[nodiscard]] UltimineConfigManager const&        config() const noexcept { return mConfig; }
    [[nodiscard]] BlockRuleRegistry&                  blockRules() noexcept { return mBlockRules; }
    [[nodiscard]] BlockRuleRegistry const&            blockRules() const noexcept { return mBlockRules; }
    [[nodiscard]] std::shared_ptr<UltimineRepository> repository() const noexcept { return mRepository; }
    [[nodiscard]] BlockBreakAdapter&                  breakAdapter() noexcept { return mBreakAdapter; }
    [[nodiscard]] BlockBreakAdapter const&            breakAdapter() const noexcept { return mBreakAdapter; }
    [[nodiscard]] TaskDispatcher*                     dispatcher() noexcept { return mDispatcher.get(); }
    [[nodiscard]] TaskDispatcher const*               dispatcher() const noexcept { return mDispatcher.get(); }
    [[nodiscard]] RankBridge&                         rankBridge() noexcept { return mRankBridge; }
    [[nodiscard]] RankBridge const&                   rankBridge() const noexcept { return mRankBridge; }
    [[nodiscard]] LandBridge&                         landBridge() noexcept { return mLandBridge; }
    [[nodiscard]] LandBridge const&                   landBridge() const noexcept { return mLandBridge; }

    bool load();
    bool enable();
    bool disable();
    bool reloadAll(std::string* outError = nullptr, std::vector<std::string>* outWarnings = nullptr);

private:
    void                           registerHubEntry();
    void                           shutdownRuntime();
    std::unique_ptr<IUltimineTask> handlePendingConfirm(UltimineLaunchSnapshot& snap);
    void                           handleDestroyBlock(ll::event::player::PlayerDestroyBlockEvent& event);
    void                           handlePlayerDisconnect(ll::event::player::PlayerDisconnectEvent& event);

    ll::mod::NativeMod&                  mSelf;
    UltimineConfigManager                mConfig;
    BlockRuleRegistry                    mBlockRules;
    BlockBreakAdapter                    mBreakAdapter;
    RankBridge                           mRankBridge{mConfig};
    LandBridge                           mLandBridge;
    std::shared_ptr<UltimineRepository>  mRepository;
    std::unique_ptr<TaskDispatcher>      mDispatcher;
    std::shared_ptr<UltimineApiProvider> mApiProvider;
    ll::event::ListenerPtr               mDestroyBlockListener;
    ll::event::ListenerPtr               mDisconnectListener;
    ll::event::ListenerPtr               mCoreReloadListener;
};

} // namespace sks::ultimine
