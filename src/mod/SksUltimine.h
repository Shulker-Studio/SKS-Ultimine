#pragma once

#include "config/BlockRuleRegistry.h"
#include "config/UltimineConfig.h"
#include "engine/BlockBreakAdapter.h"
#include "engine/TaskDispatcher.h"
#include "storage/UltimineRepository.h"

#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::ultimine {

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

    bool load();
    bool enable();
    bool disable();

private:
    ll::mod::NativeMod&                 mSelf;
    UltimineConfigManager               mConfig;
    BlockRuleRegistry                   mBlockRules;
    BlockBreakAdapter                   mBreakAdapter;
    std::shared_ptr<UltimineRepository> mRepository;
    std::unique_ptr<TaskDispatcher>     mDispatcher;
};

} // namespace sks::ultimine
