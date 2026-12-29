#include "config/UltimineConfig.h"

#include "ll/api/Config.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/io/FileUtils.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <mutex>
#include <string>
#include <utility>

namespace sks::ultimine {

namespace {

using Json = nlohmann::ordered_json;

constexpr std::size_t kMaxConfigJsonNestingDepth = 16;
constexpr int         kMinGlobalBlockLimit       = 1;
constexpr int         kMaxGlobalBlockLimit       = 4096;
constexpr int         kMinResumeTasksPerTick     = 1;
constexpr int         kMaxResumeTasksPerTick     = 1024;
constexpr int         kMinSafetyCap              = 1;
constexpr int         kMaxSafetyCap              = 4096;
constexpr int         kMinFoodLevel              = 0;
constexpr int         kMaxFoodLevel              = 20;
constexpr float       kDefaultExhaustion         = 0.005f;

std::string pathToUtf8(std::filesystem::path const& path) noexcept {
    try {
        auto const u8 = path.u8string();
        return std::string{reinterpret_cast<char const*>(u8.data()), u8.size()};
    } catch (...) {
        return "<invalid-path>";
    }
}

class ConfigDepthGuardSax final : public nlohmann::json_sax<Json> {
public:
    explicit ConfigDepthGuardSax(std::size_t maxDepth) : mMaxDepth(maxDepth) {}

    [[nodiscard]] bool               exceeded() const noexcept { return mExceeded; }
    [[nodiscard]] std::string const& errorMessage() const noexcept { return mError; }

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, string_t const&) override { return true; }
    bool string(string_t&) override { return true; }
    bool binary(binary_t&) override { return true; }
    bool key(string_t&) override { return true; }

    bool start_object(std::size_t) override { return enter(); }
    bool end_object() override { return leave(); }
    bool start_array(std::size_t) override { return enter(); }
    bool end_array() override { return leave(); }

    bool parse_error(std::size_t, std::string const&, nlohmann::detail::exception const& ex) override {
        mError = ex.what();
        return false;
    }

private:
    bool enter() {
        ++mDepth;
        if (mDepth > mMaxDepth) {
            mExceeded = true;
            mError    = "JSON nesting depth exceeds maximum allowed limit of 16";
            return false;
        }
        return true;
    }

    bool leave() noexcept {
        if (mDepth > 0) {
            --mDepth;
        }
        return true;
    }

    std::size_t mMaxDepth = 0;
    std::size_t mDepth    = 0;
    bool        mExceeded = false;
    std::string mError;
};

bool validateJsonFile(std::filesystem::path const& path, std::string& outError) {
    auto content = ll::file_utils::readFile(path);
    if (!content) {
        outError = "failed to read file";
        return false;
    }
    if (content->empty()) {
        outError = "file is empty";
        return false;
    }

    try {
        ConfigDepthGuardSax sax{kMaxConfigJsonNestingDepth};
        bool const          saxOk =
            Json::sax_parse(content->begin(), content->end(), &sax, Json::input_format_t::json, true, true);
        if (sax.exceeded()) {
            outError = sax.errorMessage();
            return false;
        }
        if (!saxOk) {
            outError = sax.errorMessage().empty() ? "invalid JSON syntax" : sax.errorMessage();
            return false;
        }

        auto parsed = Json::parse(*content, nullptr, true, true);
        if (!parsed.is_object()) {
            outError = "root JSON value must be an object";
            return false;
        }
        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown JSON parse error";
        return false;
    }
}

void sanitizeConfig(UltimineConfig& config, ll::io::Logger& logger) {
    auto clampInt = [&logger](int& value, int minVal, int maxVal, char const* fieldName) {
        int const clamped = std::clamp(value, minVal, maxVal);
        if (clamped != value) {
            logger.warn("Clamping {} from {} to {} (valid range [{}, {}]).", fieldName, value, clamped, minVal, maxVal);
            value = clamped;
        }
    };

    clampInt(
        config.dispatcher.globalBlockLimitPerTick,
        kMinGlobalBlockLimit,
        kMaxGlobalBlockLimit,
        "dispatcher.globalBlockLimitPerTick"
    );
    clampInt(
        config.dispatcher.burstPerTick,
        kMinGlobalBlockLimit,
        config.dispatcher.globalBlockLimitPerTick,
        "dispatcher.burstPerTick"
    );
    clampInt(
        config.dispatcher.maxResumeTasksPerTick,
        kMinResumeTasksPerTick,
        kMaxResumeTasksPerTick,
        "dispatcher.maxResumeTasksPerTick"
    );

    clampInt(config.limits.safetyCap, kMinSafetyCap, kMaxSafetyCap, "limits.safetyCap");
    clampInt(config.limits.defaultMaxBlocks, 1, config.limits.safetyCap, "limits.defaultMaxBlocks");

    if (config.limits.defaultCooldownSeconds < 0) {
        logger.warn("Invalid limits.defaultCooldownSeconds ({}); clamping to 0.", config.limits.defaultCooldownSeconds);
        config.limits.defaultCooldownSeconds = 0;
    }

    clampInt(config.limits.minFoodLevel, kMinFoodLevel, kMaxFoodLevel, "limits.minFoodLevel");

    if (!std::isfinite(config.limits.exhaustionPerBlock) || config.limits.exhaustionPerBlock < 0.0f) {
        logger.warn(
            "Invalid limits.exhaustionPerBlock ({}); falling back to {}.",
            config.limits.exhaustionPerBlock,
            kDefaultExhaustion
        );
        config.limits.exhaustionPerBlock = kDefaultExhaustion;
    }
}

bool loadConfigFile(std::filesystem::path const& configPath, UltimineConfig& outConfig, ll::io::Logger& logger) {
    std::error_code ec;
    if (configPath.has_parent_path()) {
        std::filesystem::create_directories(configPath.parent_path(), ec);
        if (ec) {
            logger
                .warn("Failed to create config directory '{}': {}", pathToUtf8(configPath.parent_path()), ec.message());
        }
    }

    if (std::filesystem::exists(configPath)) {
        std::string parseErr;
        if (!validateJsonFile(configPath, parseErr)) {
            logger.error("Invalid JSON in config '{}' ({}); leaving file untouched.", pathToUtf8(configPath), parseErr);
            return false;
        }
    }

    UltimineConfig loaded{};
    bool const     upToDate = ll::config::loadConfig(loaded, configPath);
    if (!upToDate) {
        if (!ll::config::saveConfig(loaded, configPath)) {
            logger.warn("Failed to save migrated config to '{}'", pathToUtf8(configPath));
        }
    }

    sanitizeConfig(loaded, logger);
    outConfig = std::move(loaded);
    return true;
}

} // namespace

UltimineConfigManager::UltimineConfigManager() : mI18n(std::make_unique<ll::i18n::I18n>()) {}

UltimineConfigManager::~UltimineConfigManager() = default;

bool UltimineConfigManager::load(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        UltimineConfig loaded{};
        if (!loadConfigFile(configPath, loaded, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(loaded);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to load config '{}': {}", pathToUtf8(configPath), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to load config '{}': unknown error", pathToUtf8(configPath));
        return false;
    }
}

bool UltimineConfigManager::reload(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        UltimineConfig next{};
        if (!loadConfigFile(configPath, next, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to reload config '{}': {}", pathToUtf8(configPath), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to reload config '{}': unknown error", pathToUtf8(configPath));
        return false;
    }
}

bool UltimineConfigManager::loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger) {
    try {
        if (!std::filesystem::exists(langDir)) {
            return true;
        }
        auto next = std::make_unique<ll::i18n::I18n>();
        if (auto res = next->load(langDir); !res) {
            logger.warn("Failed to load i18n directory '{}': {}", pathToUtf8(langDir), res.error().message());
            return false;
        }
        std::unique_lock lock{mMutex};
        mI18n = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.warn("Exception while loading i18n directory '{}': {}", pathToUtf8(langDir), e.what());
        return false;
    } catch (...) {
        logger.warn("Unknown exception while loading i18n directory '{}'", pathToUtf8(langDir));
        return false;
    }
}

UltimineConfig UltimineConfigManager::get() const {
    try {
        std::shared_lock lock{mMutex};
        return mConfig;
    } catch (...) {
        return UltimineConfig{};
    }
}

std::string UltimineConfigManager::translate(std::string_view key, std::string_view localeHint) const {
    try {
        std::shared_lock lock{mMutex};
        std::string_view effectiveLocale = !localeHint.empty() ? localeHint : ll::i18n::getDefaultLocaleCode();
        if (!mI18n) {
            return std::string{key};
        }
        auto value = mI18n->get(key, effectiveLocale);
        if (value.empty()) {
            return std::string{key};
        }
        return std::string{value};
    } catch (...) {
        return std::string{key};
    }
}

} // namespace sks::ultimine
