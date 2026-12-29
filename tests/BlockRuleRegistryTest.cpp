#include "config/BlockRuleRegistry.h"

#include <Windows.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using sks::ultimine::BlockRuleConfig;
using sks::ultimine::BlockRuleParseResult;
using sks::ultimine::BlockRuleRegistry;
using sks::ultimine::DestroyMode;
using sks::ultimine::SilkTouchMode;

int gFailures = 0;

void check(bool condition, std::string_view message, int line) {
    if (!condition) {
        std::cerr << "[FAIL] line " << line << ": " << message << '\n';
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

struct TempDirGuard {
    std::filesystem::path path;

    explicit TempDirGuard(std::string_view tag) {
        auto const base = std::filesystem::temp_directory_path();
        path = base / ("sks_ultimine_test_" + std::string{tag} + "_" + std::to_string(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDirGuard(TempDirGuard const&)            = delete;
    TempDirGuard(TempDirGuard&&)                 = delete;
    TempDirGuard& operator=(TempDirGuard const&) = delete;
    TempDirGuard& operator=(TempDirGuard&&)      = delete;
};

void testPartialAndMissingFields() {
    std::string_view constexpr kJson = R"({
        "minecraft:coal_ore": { "limit": 32 },
        "minecraft:stone": {}
    })";

    BlockRuleParseResult const parsed = BlockRuleRegistry::parseJson(kJson);
    CHECK(parsed.ok);
    CHECK(parsed.rules.size() == 2);

    auto const coalIt = parsed.rules.find("minecraft:coal_ore");
    CHECK(coalIt != parsed.rules.end());
    if (coalIt != parsed.rules.end()) {
        CHECK(coalIt->second.limit == 32);
        CHECK(coalIt->second.destroyMode == DestroyMode::Face6);
        CHECK(coalIt->second.silkTouchMode == SilkTouchMode::Unlimited);
        CHECK(coalIt->second.tools.empty());
        CHECK(coalIt->second.similarBlock.empty());
    }

    auto const stoneIt = parsed.rules.find("minecraft:stone");
    CHECK(stoneIt != parsed.rules.end());
    if (stoneIt != parsed.rules.end()) {
        CHECK(stoneIt->second.limit == 64);
        CHECK(stoneIt->second.destroyMode == DestroyMode::Face6);
        CHECK(stoneIt->second.silkTouchMode == SilkTouchMode::Unlimited);
    }
}

void testDirectAndWrappedFormats() {
    std::string_view constexpr kWrapped = R"({
        "version": 1,
        "blocks": {
            "minecraft:oak_log": {
                "limit": 128,
                "destroyMode": "cube26",
                "silkTouchMode": "forbid"
            }
        }
    })";

    BlockRuleParseResult const wrapped = BlockRuleRegistry::parseJson(kWrapped);
    CHECK(wrapped.ok);
    CHECK(wrapped.rules.size() == 1);
    auto const oakIt = wrapped.rules.find("minecraft:oak_log");
    CHECK(oakIt != wrapped.rules.end());
    if (oakIt != wrapped.rules.end()) {
        CHECK(oakIt->second.limit == 128);
        CHECK(oakIt->second.destroyMode == DestroyMode::Cube26);
        CHECK(oakIt->second.silkTouchMode == SilkTouchMode::Forbid);
    }

    std::string_view constexpr kDirect = R"({
        "minecraft:diamond_ore": {
            "limit": 16,
            "destroyMode": "Cube",
            "silkTouchMode": "NEED"
        }
    })";

    BlockRuleParseResult const direct = BlockRuleRegistry::parseJson(kDirect);
    CHECK(direct.ok);
    CHECK(direct.rules.size() == 1);
    auto const diamondIt = direct.rules.find("minecraft:diamond_ore");
    CHECK(diamondIt != direct.rules.end());
    if (diamondIt != direct.rules.end()) {
        CHECK(diamondIt->second.limit == 16);
        CHECK(diamondIt->second.destroyMode == DestroyMode::Cube26);
        CHECK(diamondIt->second.silkTouchMode == SilkTouchMode::Need);
    }
}

void testDepthGuardRejectsDeepNesting() {
    auto makeNestedJson = [](int depth) {
        std::string json;
        for (int i = 0; i < depth; ++i) {
            json += "{\"a\":";
        }
        json += "1";
        for (int i = 0; i < depth; ++i) {
            json += "}";
        }
        return json;
    };

    BlockRuleParseResult const atLimit = BlockRuleRegistry::parseJson(makeNestedJson(16));
    CHECK(atLimit.ok);
    CHECK(atLimit.error.empty());

    BlockRuleParseResult const overLimit = BlockRuleRegistry::parseJson(makeNestedJson(17));
    CHECK(!overLimit.ok);
    CHECK(!overLimit.error.empty());
}

void testEmptyAndMalformedJsonFailCleanly() {
    BlockRuleParseResult const emptyRes = BlockRuleRegistry::parseJson("");
    CHECK(!emptyRes.ok);
    CHECK(!emptyRes.error.empty());

    BlockRuleParseResult const malformedRes = BlockRuleRegistry::parseJson("{invalid");
    CHECK(!malformedRes.ok);
    CHECK(!malformedRes.error.empty());

    BlockRuleParseResult const arrayRootRes = BlockRuleRegistry::parseJson("[]");
    CHECK(!arrayRootRes.ok);
    CHECK(!arrayRootRes.error.empty());
}

void testLimitOverflowAndSimilarBlockDedup() {
    std::string_view constexpr kJson = R"({
        "minecraft:iron_ore": {
            "limit": 9999999999,
            "similarBlock": [
                "minecraft:deepslate_iron_ore",
                "minecraft:deepslate_iron_ore",
                "minecraft:stone",
                "minecraft:deepslate_iron_ore"
            ]
        },
        "minecraft:coal_ore": {
            "limit": 2147483647
        }
    })";

    BlockRuleParseResult const parsed = BlockRuleRegistry::parseJson(kJson);
    CHECK(parsed.ok);
    CHECK(!parsed.warnings.empty());

    auto const ironIt = parsed.rules.find("minecraft:iron_ore");
    CHECK(ironIt != parsed.rules.end());
    if (ironIt != parsed.rules.end()) {
        CHECK(ironIt->second.limit == 64);
        CHECK(ironIt->second.similarBlock.size() == 2);
        if (ironIt->second.similarBlock.size() == 2) {
            CHECK(ironIt->second.similarBlock[0] == "minecraft:deepslate_iron_ore");
            CHECK(ironIt->second.similarBlock[1] == "minecraft:stone");
        }
    }

    auto const coalIt = parsed.rules.find("minecraft:coal_ore");
    CHECK(coalIt != parsed.rules.end());
    if (coalIt != parsed.rules.end()) {
        CHECK(coalIt->second.limit == 2147483647);
    }
}

void testUnicodePathRoundTrip() {
    TempDirGuard tmp{"unicode"};
    auto const   unicodeDir  = tmp.path / L"配置_日本語_テスト";
    auto const   unicodeFile = unicodeDir / L"方块规则_blocks.json";

    BlockRuleRegistry registry;
    std::string       err;
    CHECK(registry.loadOrCreate(unicodeFile, err));
    CHECK(err.empty());
    CHECK(std::filesystem::exists(unicodeFile));

    registry.upsertRule(
        "minecraft:obsidian",
        BlockRuleConfig{12, DestroyMode::Face6, SilkTouchMode::Need, {"minecraft:netherite_pickaxe"}, {}}
    );
    CHECK(registry.saveAtomic(unicodeFile, err));
    CHECK(err.empty());

    BlockRuleRegistry reloaded;
    CHECK(reloaded.reload(unicodeFile, err));
    CHECK(err.empty());

    auto const obsidianRule = reloaded.findRule("minecraft:obsidian");
    CHECK(obsidianRule.has_value());
    if (obsidianRule.has_value()) {
        CHECK(obsidianRule->limit == 12);
        CHECK(obsidianRule->destroyMode == DestroyMode::Face6);
        CHECK(obsidianRule->silkTouchMode == SilkTouchMode::Need);
    }

    bool hasTempLeftover = false;
    for (auto const& entry : std::filesystem::directory_iterator(unicodeDir)) {
        auto const name = entry.path().filename().wstring();
        if (name.find(L".tmp.") != std::wstring::npos) {
            hasTempLeftover = true;
        }
    }
    CHECK(!hasTempLeftover);
}

void testInvalidLimitsAndTypesHandledSafely() {
    std::string_view constexpr kJson = R"({
        "minecraft:iron_ore": {
            "limit": 0,
            "destroyMode": 123,
            "silkTouchMode": false,
            "tools": "not_an_array",
            "similarBlock": ["minecraft:deepslate_iron_ore", 42, ""]
        },
        "minecraft:gold_ore": {
            "limit": -5,
            "destroyMode": "InvalidMode",
            "silkTouchMode": "Maybe"
        },
        "minecraft:bad_entry": "not_an_object"
    })";

    BlockRuleParseResult const parsed = BlockRuleRegistry::parseJson(kJson);
    CHECK(parsed.ok);
    CHECK(!parsed.warnings.empty());
    CHECK(parsed.rules.size() == 2);

    auto const ironIt = parsed.rules.find("minecraft:iron_ore");
    CHECK(ironIt != parsed.rules.end());
    if (ironIt != parsed.rules.end()) {
        CHECK(ironIt->second.limit == 64);
        CHECK(ironIt->second.destroyMode == DestroyMode::Face6);
        CHECK(ironIt->second.silkTouchMode == SilkTouchMode::Unlimited);
        CHECK(ironIt->second.tools.empty());
        CHECK(ironIt->second.similarBlock.size() == 1);
        CHECK(ironIt->second.similarBlock.front() == "minecraft:deepslate_iron_ore");
    }

    auto const goldIt = parsed.rules.find("minecraft:gold_ore");
    CHECK(goldIt != parsed.rules.end());
    if (goldIt != parsed.rules.end()) {
        CHECK(goldIt->second.limit == 64);
        CHECK(goldIt->second.destroyMode == DestroyMode::Face6);
        CHECK(goldIt->second.silkTouchMode == SilkTouchMode::Unlimited);
    }
}

void testDefaultOreSymmetryAndAreBlocksSimilar() {
    auto const defaults = BlockRuleRegistry::createDefaultRules();

    constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kOrePairs = {
        std::pair{"minecraft:coal_ore",    "minecraft:deepslate_coal_ore"   },
        std::pair{"minecraft:iron_ore",    "minecraft:deepslate_iron_ore"   },
        std::pair{"minecraft:copper_ore",  "minecraft:deepslate_copper_ore" },
        std::pair{"minecraft:gold_ore",    "minecraft:deepslate_gold_ore"   },
        std::pair{"minecraft:lapis_ore",   "minecraft:deepslate_lapis_ore"  },
        std::pair{"minecraft:diamond_ore", "minecraft:deepslate_diamond_ore"},
        std::pair{"minecraft:emerald_ore", "minecraft:deepslate_emerald_ore"},
    };

    for (auto const& [a, b] : kOrePairs) {
        auto const itA = defaults.find(a);
        auto const itB = defaults.find(b);
        CHECK(itA != defaults.end());
        CHECK(itB != defaults.end());
        if (itA != defaults.end() && itB != defaults.end()) {
            CHECK(
                std::find(itA->second.similarBlock.begin(), itA->second.similarBlock.end(), b)
                != itA->second.similarBlock.end()
            );
            CHECK(
                std::find(itB->second.similarBlock.begin(), itB->second.similarBlock.end(), a)
                != itB->second.similarBlock.end()
            );
        }
    }

    constexpr std::array<std::string_view, 4> kRedstone = {
        "minecraft:redstone_ore",
        "minecraft:lit_redstone_ore",
        "minecraft:deepslate_redstone_ore",
        "minecraft:lit_deepslate_redstone_ore",
    };

    for (std::string_view state : kRedstone) {
        auto const it = defaults.find(state);
        CHECK(it != defaults.end());
        if (it != defaults.end()) {
            CHECK(it->second.similarBlock.size() == 3);
            for (std::string_view other : kRedstone) {
                if (other != state) {
                    CHECK(
                        std::find(it->second.similarBlock.begin(), it->second.similarBlock.end(), other)
                        != it->second.similarBlock.end()
                    );
                }
            }
        }
    }

    CHECK(defaults.find("minecraft:pale_oak_log") != defaults.end());
    CHECK(defaults.find("minecraft:crimson_stem") != defaults.end());
    CHECK(defaults.find("minecraft:warped_stem") != defaults.end());
    CHECK(defaults.find("minecraft:nether_gold_ore") != defaults.end());
    CHECK(defaults.find("minecraft:quartz_ore") != defaults.end());
    CHECK(defaults.find("minecraft:ancient_debris") != defaults.end());

    TempDirGuard      tmp{"similar"};
    auto const        filePath = tmp.path / "blocks.json";
    BlockRuleRegistry registry;
    std::string       err;
    CHECK(registry.loadOrCreate(filePath, err));
    CHECK(registry.areBlocksSimilar("minecraft:coal_ore", "minecraft:deepslate_coal_ore"));
    CHECK(registry.areBlocksSimilar("minecraft:deepslate_coal_ore", "minecraft:coal_ore"));
    CHECK(registry.areBlocksSimilar("minecraft:redstone_ore", "minecraft:lit_deepslate_redstone_ore"));
    CHECK(registry.areBlocksSimilar("minecraft:lit_deepslate_redstone_ore", "minecraft:redstone_ore"));
    CHECK(!registry.areBlocksSimilar("minecraft:coal_ore", "minecraft:iron_ore"));
}

void testSerializedJsonKeysAreSorted() {
    std::map<std::string, BlockRuleConfig, std::less<>> rules;
    rules["minecraft:warped_stem"] = BlockRuleConfig{128, DestroyMode::Cube26, SilkTouchMode::Unlimited, {}, {}};
    rules["minecraft:acacia_log"]  = BlockRuleConfig{128, DestroyMode::Cube26, SilkTouchMode::Unlimited, {}, {}};
    rules["minecraft:oak_log"]     = BlockRuleConfig{128, DestroyMode::Cube26, SilkTouchMode::Unlimited, {}, {}};

    std::string const serialized = BlockRuleRegistry::serializeJson(rules);
    auto const        posAcacia  = serialized.find("\"minecraft:acacia_log\"");
    auto const        posOak     = serialized.find("\"minecraft:oak_log\"");
    auto const        posWarped  = serialized.find("\"minecraft:warped_stem\"");

    CHECK(posAcacia != std::string::npos);
    CHECK(posOak != std::string::npos);
    CHECK(posWarped != std::string::npos);
    CHECK(posAcacia < posOak);
    CHECK(posOak < posWarped);
}

void testLoadOrCreateAndDeletedRuleNotResurrected() {
    TempDirGuard      tmp{"persist"};
    auto const        filePath = tmp.path / "blocks.json";
    BlockRuleRegistry registry;
    std::string       err;

    CHECK(!std::filesystem::exists(filePath));
    CHECK(registry.loadOrCreate(filePath, err));
    CHECK(std::filesystem::exists(filePath));
    CHECK(registry.findRule("minecraft:oak_log").has_value());

    CHECK(registry.removeRule("minecraft:oak_log"));
    CHECK(registry.saveAtomic(filePath, err));

    BlockRuleRegistry reloaded;
    CHECK(reloaded.reload(filePath, err));
    CHECK(!reloaded.findRule("minecraft:oak_log").has_value());
    CHECK(reloaded.findRule("minecraft:coal_ore").has_value());
}

} // namespace

int main() {
    testPartialAndMissingFields();
    testDirectAndWrappedFormats();
    testDepthGuardRejectsDeepNesting();
    testEmptyAndMalformedJsonFailCleanly();
    testLimitOverflowAndSimilarBlockDedup();
    testInvalidLimitsAndTypesHandledSafely();
    testDefaultOreSymmetryAndAreBlocksSimilar();
    testSerializedJsonKeysAreSorted();
    testLoadOrCreateAndDeletedRuleNotResurrected();
    testUnicodePathRoundTrip();

    if (gFailures > 0) {
        std::cerr << gFailures << " check(s) failed.\n";
        return 1;
    }
    std::cout << "All BlockRuleRegistry tests passed.\n";
    return 0;
}
