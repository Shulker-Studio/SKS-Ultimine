#pragma once

#include "ll/api/io/Logger.h"

#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace ll::i18n {
class I18n;
}

namespace sks::ultimine {

struct DispatcherConfig {
    int  globalBlockLimitPerTick  = 256;
    int  burstPerTick             = 64;
    int  maxResumeTasksPerTick    = 16;
    bool useBatchedNeighborUpdate = false;
};

struct LimitConfig {
    int   defaultMaxBlocks       = 64;
    int   defaultCooldownSeconds = 0;
    int   minFoodLevel           = 2;
    int   safetyCap              = 1024;
    float exhaustionPerBlock     = 0.005f;
};

struct GameplayConfig {
    bool defaultEnabled       = true;
    bool defaultRequireSneak  = true;
    bool collectDropsToAnchor = false;
    bool showActionBarSummary = true;
};

struct UltimineConfig {
    int              version = 1;
    DispatcherConfig dispatcher{};
    LimitConfig      limits{};
    GameplayConfig   gameplay{};
};

class UltimineConfigManager {
public:
    UltimineConfigManager();
    ~UltimineConfigManager();

    UltimineConfigManager(UltimineConfigManager const&)            = delete;
    UltimineConfigManager(UltimineConfigManager&&)                 = delete;
    UltimineConfigManager& operator=(UltimineConfigManager const&) = delete;
    UltimineConfigManager& operator=(UltimineConfigManager&&)      = delete;

    bool load(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool reload(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger);

    [[nodiscard]] UltimineConfig get() const;
    [[nodiscard]] std::string    translate(std::string_view key, std::string_view localeHint = {}) const;

private:
    mutable std::shared_mutex       mMutex;
    UltimineConfig                  mConfig;
    std::unique_ptr<ll::i18n::I18n> mI18n;
};

} // namespace sks::ultimine
