#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace sks::ultimine {

struct BlockRuleConfig {
    int                      limit         = 64;
    DestroyMode              destroyMode   = DestroyMode::Face6;
    SilkTouchMode            silkTouchMode = SilkTouchMode::Unlimited;
    std::vector<std::string> tools;
    std::vector<std::string> similarBlock;
};

struct BlockRuleParseResult {
    bool                                                ok = false;
    std::map<std::string, BlockRuleConfig, std::less<>> rules;
    std::vector<std::string>                            warnings;
    std::string                                         error;
};

class BlockRuleRegistry {
public:
    BlockRuleRegistry()  = default;
    ~BlockRuleRegistry() = default;

    BlockRuleRegistry(BlockRuleRegistry const&)            = delete;
    BlockRuleRegistry(BlockRuleRegistry&&)                 = delete;
    BlockRuleRegistry& operator=(BlockRuleRegistry const&) = delete;
    BlockRuleRegistry& operator=(BlockRuleRegistry&&)      = delete;

    bool loadOrCreate(
        std::filesystem::path const& path,
        std::string&                 outError,
        std::vector<std::string>*    outWarnings = nullptr
    );
    bool
    reload(std::filesystem::path const& path, std::string& outError, std::vector<std::string>* outWarnings = nullptr);
    bool saveAtomic(std::filesystem::path const& path, std::string& outError) const;

    [[nodiscard]] std::optional<BlockRuleConfig> findRule(std::string_view blockId) const;
    [[nodiscard]] bool                           areBlocksSimilar(std::string_view a, std::string_view b) const;
    [[nodiscard]] std::map<std::string, BlockRuleConfig, std::less<>> rules() const;

    void upsertRule(std::string blockId, BlockRuleConfig rule);
    bool removeRule(std::string_view blockId);

    [[nodiscard]] static BlockRuleParseResult parseJson(std::string_view jsonText);
    [[nodiscard]] static std::string serializeJson(std::map<std::string, BlockRuleConfig, std::less<>> const& rules);
    [[nodiscard]] static std::map<std::string, BlockRuleConfig, std::less<>> createDefaultRules();

    static bool saveAtomic(
        std::filesystem::path const&                               path,
        std::map<std::string, BlockRuleConfig, std::less<>> const& rules,
        std::string&                                               outError
    );

private:
    mutable std::shared_mutex                           mMutex;
    std::map<std::string, BlockRuleConfig, std::less<>> mRules;
};

} // namespace sks::ultimine
