#include "config/BlockRuleRegistry.h"

#include "nlohmann/json.hpp"

#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <exception>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace sks::ultimine {

namespace {

using Json = nlohmann::ordered_json;

constexpr std::size_t kMaxJsonNestingDepth = 16;
constexpr int         kConfigVersion       = 1;
constexpr int         kDefaultBlockLimit   = 64;
constexpr int         kDefaultLogLimit     = 128;

std::atomic<uint64_t> gTempFileCounter{0};

class DepthGuardSax final : public nlohmann::json_sax<Json> {
public:
    explicit DepthGuardSax(std::size_t maxDepth) : mMaxDepth(maxDepth) {}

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

std::string toLowerAscii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string formatWinError(DWORD errCode) {
    LPWSTR      msgBuf = nullptr;
    DWORD const flags  = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD const size   = FormatMessageW(
        flags,
        nullptr,
        errCode,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr
    );
    if (size == 0 || msgBuf == nullptr) {
        return "Win32 error " + std::to_string(errCode);
    }

    std::string message;
    if (size <= static_cast<DWORD>(std::numeric_limits<int>::max())) {
        int const wideLen = static_cast<int>(size);
        int const utf8Len = WideCharToMultiByte(CP_UTF8, 0, msgBuf, wideLen, nullptr, 0, nullptr, nullptr);
        if (utf8Len > 0) {
            message.resize(static_cast<std::size_t>(utf8Len));
            WideCharToMultiByte(CP_UTF8, 0, msgBuf, wideLen, message.data(), utf8Len, nullptr, nullptr);
        }
    }
    LocalFree(msgBuf);

    if (message.empty()) {
        return "Win32 error " + std::to_string(errCode);
    }
    while (!message.empty() && (message.back() == '\r' || message.back() == '\n')) {
        message.pop_back();
    }
    return message;
}

std::string_view destroyModeToString(DestroyMode mode) noexcept {
    switch (mode) {
    case DestroyMode::Cube26:
        return "Cube";
    case DestroyMode::Face6:
    default:
        return "Default";
    }
}

std::string_view silkTouchModeToString(SilkTouchMode mode) noexcept {
    switch (mode) {
    case SilkTouchMode::Forbid:
        return "Forbid";
    case SilkTouchMode::Need:
        return "Need";
    case SilkTouchMode::Unlimited:
    default:
        return "Unlimited";
    }
}

DestroyMode parseDestroyMode(Json const& value, std::string const& blockId, std::vector<std::string>& warnings) {
    if (!value.is_string()) {
        warnings.push_back("rule '" + blockId + "': destroyMode must be a string; defaulting to Default");
        return DestroyMode::Face6;
    }
    std::string const lowered = toLowerAscii(value.get_ref<std::string const&>());
    if (lowered == "default" || lowered == "face6") {
        return DestroyMode::Face6;
    }
    if (lowered == "cube" || lowered == "cube26") {
        return DestroyMode::Cube26;
    }
    warnings.push_back(
        "rule '" + blockId + "': unknown destroyMode '" + value.get<std::string>() + "'; defaulting to Default"
    );
    return DestroyMode::Face6;
}

SilkTouchMode parseSilkTouchMode(Json const& value, std::string const& blockId, std::vector<std::string>& warnings) {
    if (!value.is_string()) {
        warnings.push_back("rule '" + blockId + "': silkTouchMode must be a string; defaulting to Unlimited");
        return SilkTouchMode::Unlimited;
    }
    std::string const lowered = toLowerAscii(value.get_ref<std::string const&>());
    if (lowered == "unlimited") {
        return SilkTouchMode::Unlimited;
    }
    if (lowered == "forbid") {
        return SilkTouchMode::Forbid;
    }
    if (lowered == "need") {
        return SilkTouchMode::Need;
    }
    warnings.push_back(
        "rule '" + blockId + "': unknown silkTouchMode '" + value.get<std::string>() + "'; defaulting to Unlimited"
    );
    return SilkTouchMode::Unlimited;
}

int parseLimit(Json const& value, std::string const& blockId, std::vector<std::string>& warnings) {
    if (value.is_number_unsigned()) {
        auto const raw = value.get<uint64_t>();
        if (raw == 0 || raw > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
            warnings.push_back("rule '" + blockId + "': invalid limit; defaulting to 64");
            return kDefaultBlockLimit;
        }
        return static_cast<int>(raw);
    }
    if (value.is_number_integer()) {
        auto const raw = value.get<int64_t>();
        if (raw <= 0 || raw > static_cast<int64_t>(std::numeric_limits<int>::max())) {
            warnings.push_back("rule '" + blockId + "': limit must be > 0; defaulting to 64");
            return kDefaultBlockLimit;
        }
        return static_cast<int>(raw);
    }
    warnings.push_back("rule '" + blockId + "': limit must be an integer; defaulting to 64");
    return kDefaultBlockLimit;
}

std::vector<std::string> parseStringArray(
    Json const&               value,
    std::string const&        blockId,
    char const*               fieldName,
    std::vector<std::string>& warnings
) {
    std::vector<std::string> result;
    if (!value.is_array()) {
        warnings.push_back("rule '" + blockId + "': " + fieldName + " must be an array; ignoring");
        return result;
    }
    result.reserve(value.size());
    for (auto const& elem : value) {
        if (!elem.is_string()) {
            warnings.push_back("rule '" + blockId + "': non-string entry in " + fieldName + " ignored");
            continue;
        }
        std::string const& str = elem.get_ref<std::string const&>();
        if (str.empty()) {
            warnings.push_back("rule '" + blockId + "': empty entry in " + fieldName + " ignored");
            continue;
        }
        if (std::find(result.begin(), result.end(), str) == result.end()) {
            result.push_back(str);
        }
    }
    return result;
}

BlockRuleConfig parseRuleObject(std::string const& blockId, Json const& obj, std::vector<std::string>& warnings) {
    BlockRuleConfig rule{};
    if (auto it = obj.find("limit"); it != obj.end()) {
        rule.limit = parseLimit(*it, blockId, warnings);
    }
    if (auto it = obj.find("destroyMode"); it != obj.end()) {
        rule.destroyMode = parseDestroyMode(*it, blockId, warnings);
    }
    if (auto it = obj.find("silkTouchMode"); it != obj.end()) {
        rule.silkTouchMode = parseSilkTouchMode(*it, blockId, warnings);
    }
    if (auto it = obj.find("tools"); it != obj.end()) {
        rule.tools = parseStringArray(*it, blockId, "tools", warnings);
    }
    if (auto it = obj.find("similarBlock"); it != obj.end()) {
        rule.similarBlock = parseStringArray(*it, blockId, "similarBlock", warnings);
    }
    return rule;
}

bool containsString(std::vector<std::string> const& list, std::string_view target) noexcept {
    for (std::string const& item : list) {
        if (item == target) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> defaultAxes() {
    return {
        "minecraft:wooden_axe",
        "minecraft:stone_axe",
        "minecraft:iron_axe",
        "minecraft:golden_axe",
        "minecraft:diamond_axe",
        "minecraft:netherite_axe",
    };
}

std::vector<std::string> defaultPickaxes() {
    return {
        "minecraft:wooden_pickaxe",
        "minecraft:stone_pickaxe",
        "minecraft:iron_pickaxe",
        "minecraft:golden_pickaxe",
        "minecraft:diamond_pickaxe",
        "minecraft:netherite_pickaxe",
    };
}

bool readFileText(std::filesystem::path const& path, std::string& outContent, std::string& outError) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        outError = "failed to open file for reading";
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (!ifs.good() && !ifs.eof()) {
        outError = "failed to read file contents";
        return false;
    }
    outContent = oss.str();
    return true;
}

} // namespace

bool BlockRuleRegistry::loadOrCreate(
    std::filesystem::path const& path,
    std::string&                 outError,
    std::vector<std::string>*    outWarnings
) {
    try {
        outError.clear();
        if (outWarnings != nullptr) {
            outWarnings->clear();
        }

        if (!std::filesystem::exists(path)) {
            auto defaults = createDefaultRules();
            if (!saveAtomic(path, defaults, outError)) {
                return false;
            }
            std::unique_lock lock{mMutex};
            mRules = std::move(defaults);
            return true;
        }

        std::string content;
        if (!readFileText(path, content, outError)) {
            return false;
        }

        BlockRuleParseResult parsed = parseJson(content);
        if (!parsed.ok) {
            outError = std::move(parsed.error);
            if (outWarnings != nullptr) {
                *outWarnings = std::move(parsed.warnings);
            }
            return false;
        }

        if (outWarnings != nullptr) {
            *outWarnings = std::move(parsed.warnings);
        }
        std::unique_lock lock{mMutex};
        mRules = std::move(parsed.rules);
        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown error while loading blocks.json";
        return false;
    }
}

bool BlockRuleRegistry::reload(
    std::filesystem::path const& path,
    std::string&                 outError,
    std::vector<std::string>*    outWarnings
) {
    return loadOrCreate(path, outError, outWarnings);
}

bool BlockRuleRegistry::saveAtomic(std::filesystem::path const& path, std::string& outError) const {
    try {
        std::map<std::string, BlockRuleConfig, std::less<>> snapshot;
        {
            std::shared_lock lock{mMutex};
            snapshot = mRules;
        }
        return saveAtomic(path, snapshot, outError);
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown error while saving blocks.json";
        return false;
    }
}

std::optional<BlockRuleConfig> BlockRuleRegistry::findRule(std::string_view blockId) const {
    try {
        std::shared_lock lock{mMutex};
        auto             it = mRules.find(blockId);
        if (it == mRules.end()) {
            return std::nullopt;
        }
        return it->second;
    } catch (...) {
        return std::nullopt;
    }
}

bool BlockRuleRegistry::areBlocksSimilar(std::string_view a, std::string_view b) const {
    if (a.empty() || b.empty()) {
        return false;
    }
    if (a == b) {
        return true;
    }
    try {
        std::shared_lock lock{mMutex};
        if (auto itA = mRules.find(a); itA != mRules.end()) {
            if (containsString(itA->second.similarBlock, b)) {
                return true;
            }
        }
        if (auto itB = mRules.find(b); itB != mRules.end()) {
            if (containsString(itB->second.similarBlock, a)) {
                return true;
            }
        }
        return false;
    } catch (...) {
        return false;
    }
}

std::map<std::string, BlockRuleConfig, std::less<>> BlockRuleRegistry::rules() const {
    try {
        std::shared_lock lock{mMutex};
        return mRules;
    } catch (...) {
        return {};
    }
}

void BlockRuleRegistry::upsertRule(std::string blockId, BlockRuleConfig rule) {
    if (blockId.empty()) {
        return;
    }
    if (rule.limit <= 0) {
        rule.limit = kDefaultBlockLimit;
    }
    std::unique_lock lock{mMutex};
    mRules.insert_or_assign(std::move(blockId), std::move(rule));
}

bool BlockRuleRegistry::removeRule(std::string_view blockId) {
    std::unique_lock lock{mMutex};
    auto             it = mRules.find(blockId);
    if (it == mRules.end()) {
        return false;
    }
    mRules.erase(it);
    return true;
}

BlockRuleParseResult BlockRuleRegistry::parseJson(std::string_view jsonText) {
    BlockRuleParseResult result{};
    try {
        if (jsonText.empty()) {
            result.error = "JSON content is empty";
            return result;
        }

        DepthGuardSax sax{kMaxJsonNestingDepth};
        bool const    saxOk = Json::sax_parse(jsonText.begin(), jsonText.end(), &sax);
        if (sax.exceeded()) {
            result.error = sax.errorMessage();
            return result;
        }
        if (!saxOk) {
            result.error = sax.errorMessage().empty() ? "invalid JSON syntax" : sax.errorMessage();
            return result;
        }

        Json root = Json::parse(jsonText.begin(), jsonText.end(), nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            result.error = "root JSON value must be an object";
            return result;
        }

        Json const* blocksObj     = &root;
        bool        wrapperFormat = false;
        if (auto it = root.find("blocks"); it != root.end()) {
            if (!it->is_object()) {
                result.error = "field 'blocks' must be an object";
                return result;
            }
            blocksObj     = &(*it);
            wrapperFormat = true;
        }

        for (auto const& [key, val] : blocksObj->items()) {
            if (!wrapperFormat && key == "version" && val.is_number()) {
                continue;
            }
            if (key.empty()) {
                result.warnings.push_back("empty block ID key ignored");
                continue;
            }
            if (!val.is_object()) {
                result.warnings.push_back("rule '" + key + "' must be an object; skipping");
                continue;
            }
            result.rules.insert_or_assign(key, parseRuleObject(key, val, result.warnings));
        }

        result.ok = true;
        return result;
    } catch (std::exception const& e) {
        result.error = e.what();
        return result;
    } catch (...) {
        result.error = "unknown error while parsing blocks.json";
        return result;
    }
}

std::string BlockRuleRegistry::serializeJson(std::map<std::string, BlockRuleConfig, std::less<>> const& rules) {
    Json blocks = Json::object();
    for (auto const& [blockId, rule] : rules) {
        Json entry             = Json::object();
        entry["limit"]         = rule.limit;
        entry["destroyMode"]   = destroyModeToString(rule.destroyMode);
        entry["silkTouchMode"] = silkTouchModeToString(rule.silkTouchMode);
        entry["tools"]         = rule.tools;
        entry["similarBlock"]  = rule.similarBlock;
        blocks[blockId]        = std::move(entry);
    }

    Json root       = Json::object();
    root["version"] = kConfigVersion;
    root["blocks"]  = std::move(blocks);
    return root.dump(4) + '\n';
}

std::map<std::string, BlockRuleConfig, std::less<>> BlockRuleRegistry::createDefaultRules() {
    std::map<std::string, BlockRuleConfig, std::less<>> rules;

    auto const axes     = defaultAxes();
    auto const pickaxes = defaultPickaxes();

    constexpr std::array<std::string_view, 11> kLogs = {
        "minecraft:oak_log",
        "minecraft:spruce_log",
        "minecraft:birch_log",
        "minecraft:jungle_log",
        "minecraft:acacia_log",
        "minecraft:dark_oak_log",
        "minecraft:mangrove_log",
        "minecraft:cherry_log",
        "minecraft:pale_oak_log",
        "minecraft:crimson_stem",
        "minecraft:warped_stem",
    };

    for (std::string_view logId : kLogs) {
        BlockRuleConfig rule{};
        rule.limit         = kDefaultLogLimit;
        rule.destroyMode   = DestroyMode::Cube26;
        rule.silkTouchMode = SilkTouchMode::Unlimited;
        rule.tools         = axes;
        rules.emplace(std::string{logId}, std::move(rule));
    }

    constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kOrePairs = {
        std::pair{"minecraft:coal_ore",    "minecraft:deepslate_coal_ore"   },
        std::pair{"minecraft:iron_ore",    "minecraft:deepslate_iron_ore"   },
        std::pair{"minecraft:copper_ore",  "minecraft:deepslate_copper_ore" },
        std::pair{"minecraft:gold_ore",    "minecraft:deepslate_gold_ore"   },
        std::pair{"minecraft:lapis_ore",   "minecraft:deepslate_lapis_ore"  },
        std::pair{"minecraft:diamond_ore", "minecraft:deepslate_diamond_ore"},
        std::pair{"minecraft:emerald_ore", "minecraft:deepslate_emerald_ore"},
    };

    for (auto const& [normalOre, deepslateOre] : kOrePairs) {
        BlockRuleConfig normalRule{};
        normalRule.limit         = kDefaultBlockLimit;
        normalRule.destroyMode   = DestroyMode::Cube26;
        normalRule.silkTouchMode = SilkTouchMode::Unlimited;
        normalRule.tools         = pickaxes;
        normalRule.similarBlock  = {std::string{deepslateOre}};
        rules.emplace(std::string{normalOre}, std::move(normalRule));

        BlockRuleConfig deepslateRule{};
        deepslateRule.limit         = kDefaultBlockLimit;
        deepslateRule.destroyMode   = DestroyMode::Cube26;
        deepslateRule.silkTouchMode = SilkTouchMode::Unlimited;
        deepslateRule.tools         = pickaxes;
        deepslateRule.similarBlock  = {std::string{normalOre}};
        rules.emplace(std::string{deepslateOre}, std::move(deepslateRule));
    }

    constexpr std::array<std::string_view, 4> kRedstoneStates = {
        "minecraft:redstone_ore",
        "minecraft:lit_redstone_ore",
        "minecraft:deepslate_redstone_ore",
        "minecraft:lit_deepslate_redstone_ore",
    };

    for (std::string_view state : kRedstoneStates) {
        BlockRuleConfig rule{};
        rule.limit         = kDefaultBlockLimit;
        rule.destroyMode   = DestroyMode::Cube26;
        rule.silkTouchMode = SilkTouchMode::Unlimited;
        rule.tools         = pickaxes;
        for (std::string_view other : kRedstoneStates) {
            if (other != state) {
                rule.similarBlock.emplace_back(other);
            }
        }
        rules.emplace(std::string{state}, std::move(rule));
    }

    constexpr std::array<std::string_view, 3> kStandaloneOres = {
        "minecraft:nether_gold_ore",
        "minecraft:quartz_ore",
        "minecraft:ancient_debris",
    };

    for (std::string_view oreId : kStandaloneOres) {
        BlockRuleConfig rule{};
        rule.limit         = kDefaultBlockLimit;
        rule.destroyMode   = DestroyMode::Cube26;
        rule.silkTouchMode = SilkTouchMode::Unlimited;
        rule.tools         = pickaxes;
        rules.emplace(std::string{oreId}, std::move(rule));
    }

    return rules;
}

bool BlockRuleRegistry::saveAtomic(
    std::filesystem::path const&                               path,
    std::map<std::string, BlockRuleConfig, std::less<>> const& rules,
    std::string&                                               outError
) {
    try {
        outError.clear();
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
            if (ec) {
                outError = "failed to create parent directory: " + ec.message();
                return false;
            }
        }

        std::string const serialized = serializeJson(rules);
        auto const        tmpSuffix  = ".tmp." + std::to_string(GetCurrentProcessId()) + "."
                             + std::to_string(gTempFileCounter.fetch_add(1, std::memory_order_relaxed));
        auto const tmpPath = std::filesystem::path{
            path.native() + std::wstring{tmpSuffix.begin(), tmpSuffix.end()}
        };

        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                outError = "failed to open temporary file for writing";
                return false;
            }
            ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
            ofs.flush();
            bool const writeOk = !ofs.fail();
            ofs.close();
            if (!writeOk || ofs.fail()) {
                std::error_code removeEc;
                std::filesystem::remove(tmpPath, removeEc);
                outError = "failed to write temporary file";
                return false;
            }
        }

        if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DWORD const     err = GetLastError();
            std::error_code removeEc;
            std::filesystem::remove(tmpPath, removeEc);
            outError = "atomic replace failed: " + formatWinError(err);
            return false;
        }

        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown error while saving blocks.json";
        return false;
    }
}

} // namespace sks::ultimine
