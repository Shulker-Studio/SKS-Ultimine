#pragma once

#include "config/BlockRuleRegistry.h"
#include "config/UltimineConfig.h"

#include "ll/api/mod/NativeMod.h"

namespace sks::ultimine {

class SksUltimine {
public:
    static SksUltimine& getInstance();

    SksUltimine() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod&          getSelf() const noexcept { return mSelf; }
    [[nodiscard]] UltimineConfigManager&       config() noexcept { return mConfig; }
    [[nodiscard]] UltimineConfigManager const& config() const noexcept { return mConfig; }
    [[nodiscard]] BlockRuleRegistry&           blockRules() noexcept { return mBlockRules; }
    [[nodiscard]] BlockRuleRegistry const&     blockRules() const noexcept { return mBlockRules; }

    bool load();
    bool enable();
    bool disable();

private:
    ll::mod::NativeMod&   mSelf;
    UltimineConfigManager mConfig;
    BlockRuleRegistry     mBlockRules;
};

} // namespace sks::ultimine
