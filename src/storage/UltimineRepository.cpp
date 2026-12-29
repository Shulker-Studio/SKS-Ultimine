#include "storage/UltimineRepository.h"

#include "sks/core/Core.h"
#include "sks/core/DbService.h"
#include "sks/core/Types.h"

#include "ll/api/io/Logger.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <mutex>
#include <utility>
#include <variant>
#include <vector>

namespace sks::ultimine {

namespace {

constexpr std::string_view kModOwner         = "SKS-Ultimine";
constexpr std::string_view kMigrationModule  = "sks-ultimine";
constexpr int32_t          kMigrationVersion = 1;
constexpr std::string_view kCreatePrefsSql   = R"(
CREATE TABLE IF NOT EXISTS sks_ultimine_prefs (
    xuid          TEXT    PRIMARY KEY,
    enabled       INTEGER NOT NULL DEFAULT 1,
    require_sneak INTEGER NOT NULL DEFAULT 1,
    mode          INTEGER NOT NULL DEFAULT 0,
    updated_at    INTEGER NOT NULL
);
)";
constexpr std::string_view kSelectAllPrefsSql =
    "SELECT xuid, enabled, require_sneak, mode, updated_at FROM sks_ultimine_prefs";
constexpr std::string_view kUpsertPrefSql =
    "INSERT INTO sks_ultimine_prefs (xuid, enabled, require_sneak, mode, updated_at) "
    "VALUES (?, ?, ?, ?, ?) "
    "ON CONFLICT(xuid) DO UPDATE SET "
    "enabled = excluded.enabled, "
    "require_sneak = excluded.require_sneak, "
    "mode = excluded.mode, "
    "updated_at = excluded.updated_at";

constexpr int64_t kMinModeValue = 0;
constexpr int64_t kMaxModeValue = 5;

[[nodiscard]] UltimineMode sanitizeMode(int64_t rawMode) noexcept {
    if (rawMode < kMinModeValue || rawMode > kMaxModeValue) {
        return UltimineMode::Shapeless;
    }
    return static_cast<UltimineMode>(rawMode);
}

[[nodiscard]] UltimineMode sanitizeMode(UltimineMode mode) noexcept {
    return sanitizeMode(static_cast<int64_t>(static_cast<uint8_t>(mode)));
}

[[nodiscard]] int64_t readInt64Or(sks::core::DbValue const& value, int64_t fallback) noexcept {
    if (auto const* ptr = std::get_if<int64_t>(&value)) {
        return *ptr;
    }
    return fallback;
}

} // namespace

UltimineRepository::UltimineRepository(ll::io::Logger* logger) noexcept : mLogger(logger) {}

ll::Expected<> UltimineRepository::initialize() {
    try {
        auto& db = sks::core::db();

        auto migRes = db.runMigration(kMigrationModule, kMigrationVersion, kCreatePrefsSql);
        if (!migRes) {
            return ll::forwardError(migRes.error());
        }

        auto rowsRes = db.query(kSelectAllPrefsSql);
        if (!rowsRes) {
            return ll::forwardError(rowsRes.error());
        }

        PrefMap loaded;
        loaded.reserve(rowsRes->size());

        for (auto const& row : *rowsRes) {
            if (row.size() < 5) {
                continue;
            }
            auto const* xuid = std::get_if<std::string>(&row[0]);
            if (xuid == nullptr || xuid->empty()) {
                continue;
            }

            PlayerUltiminePref pref{};
            pref.enabled      = readInt64Or(row[1], 1) != 0;
            pref.requireSneak = readInt64Or(row[2], 1) != 0;
            pref.mode         = sanitizeMode(readInt64Or(row[3], 0));
            pref.updatedAt    = readInt64Or(row[4], 0);
            loaded.insert_or_assign(*xuid, pref);
        }

        {
            std::unique_lock lock(mMutex);
            mPrefs.swap(loaded);
        }
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

void UltimineRepository::clear() {
    std::unique_lock lock(mMutex);
    mPrefs.clear();
    mCooldowns.clear();
}

std::optional<PlayerUltiminePref> UltimineRepository::findPref(std::string_view xuid) const {
    if (xuid.empty()) {
        return std::nullopt;
    }
    std::shared_lock lock(mMutex);
    auto const       it = mPrefs.find(xuid);
    if (it == mPrefs.end()) {
        return std::nullopt;
    }
    return it->second;
}

PlayerUltiminePref
UltimineRepository::getOrDefault(std::string_view xuid, bool defaultEnabled, bool defaultRequireSneak) const {
    if (auto existing = findPref(xuid)) {
        return *existing;
    }
    return PlayerUltiminePref{
        .enabled      = defaultEnabled,
        .requireSneak = defaultRequireSneak,
        .mode         = UltimineMode::Shapeless,
        .updatedAt    = 0,
    };
}

PlayerUltiminePref
UltimineRepository::upsertPref(std::string_view xuid, bool enabled, bool requireSneak, UltimineMode mode) {
    if (xuid.empty()) {
        // Reject empty XUID without mutating cache or scheduling a DB write.
        return PlayerUltiminePref{
            .enabled      = enabled,
            .requireSneak = requireSneak,
            .mode         = sanitizeMode(mode),
            .updatedAt    = 0,
        };
    }

    PlayerUltiminePref const pref{
        .enabled      = enabled,
        .requireSneak = requireSneak,
        .mode         = sanitizeMode(mode),
        .updatedAt    = nowUnixSeconds(),
    };

    {
        std::unique_lock lock(mMutex);
        auto             it = mPrefs.find(xuid);
        if (it != mPrefs.end()) {
            it->second = pref;
        } else {
            mPrefs.emplace(std::string{xuid}, pref);
        }
    }

    persistPrefAsync(xuid, pref);
    return pref;
}

PlayerUltiminePref
UltimineRepository::setEnabled(std::string_view xuid, bool enabled, bool defaultEnabled, bool defaultRequireSneak) {
    if (xuid.empty()) {
        return PlayerUltiminePref{
            .enabled      = defaultEnabled,
            .requireSneak = defaultRequireSneak,
            .mode         = UltimineMode::Shapeless,
            .updatedAt    = 0,
        };
    }

    PlayerUltiminePref pref{};
    {
        std::unique_lock lock(mMutex);
        auto             it = mPrefs.find(xuid);
        if (it != mPrefs.end()) {
            pref = it->second;
        } else {
            pref.enabled      = defaultEnabled;
            pref.requireSneak = defaultRequireSneak;
            pref.mode         = UltimineMode::Shapeless;
        }
        pref.enabled   = enabled;
        pref.updatedAt = nowUnixSeconds();
        if (it != mPrefs.end()) {
            it->second = pref;
        } else {
            mPrefs.emplace(std::string{xuid}, pref);
        }
    }

    persistPrefAsync(xuid, pref);
    return pref;
}

PlayerUltiminePref UltimineRepository::setRequireSneak(
    std::string_view xuid,
    bool             requireSneak,
    bool             defaultEnabled,
    bool             defaultRequireSneak
) {
    if (xuid.empty()) {
        return PlayerUltiminePref{
            .enabled      = defaultEnabled,
            .requireSneak = defaultRequireSneak,
            .mode         = UltimineMode::Shapeless,
            .updatedAt    = 0,
        };
    }

    PlayerUltiminePref pref{};
    {
        std::unique_lock lock(mMutex);
        auto             it = mPrefs.find(xuid);
        if (it != mPrefs.end()) {
            pref = it->second;
        } else {
            pref.enabled      = defaultEnabled;
            pref.requireSneak = defaultRequireSneak;
            pref.mode         = UltimineMode::Shapeless;
        }
        pref.requireSneak = requireSneak;
        pref.updatedAt    = nowUnixSeconds();
        if (it != mPrefs.end()) {
            it->second = pref;
        } else {
            mPrefs.emplace(std::string{xuid}, pref);
        }
    }

    persistPrefAsync(xuid, pref);
    return pref;
}

PlayerUltiminePref
UltimineRepository::setMode(std::string_view xuid, UltimineMode mode, bool defaultEnabled, bool defaultRequireSneak) {
    if (xuid.empty()) {
        return PlayerUltiminePref{
            .enabled      = defaultEnabled,
            .requireSneak = defaultRequireSneak,
            .mode         = UltimineMode::Shapeless,
            .updatedAt    = 0,
        };
    }

    PlayerUltiminePref pref{};
    {
        std::unique_lock lock(mMutex);
        auto             it = mPrefs.find(xuid);
        if (it != mPrefs.end()) {
            pref = it->second;
        } else {
            pref.enabled      = defaultEnabled;
            pref.requireSneak = defaultRequireSneak;
            pref.mode         = UltimineMode::Shapeless;
        }
        pref.mode      = sanitizeMode(mode);
        pref.updatedAt = nowUnixSeconds();
        if (it != mPrefs.end()) {
            it->second = pref;
        } else {
            mPrefs.emplace(std::string{xuid}, pref);
        }
    }

    persistPrefAsync(xuid, pref);
    return pref;
}

int UltimineRepository::getRemainingCooldownSeconds(std::string_view xuid) const {
    if (xuid.empty()) {
        return 0;
    }

    auto const       now = std::chrono::steady_clock::now();
    std::shared_lock lock(mMutex);
    auto const       it = mCooldowns.find(xuid);
    if (it == mCooldowns.end() || it->second <= now) {
        return 0;
    }

    auto const remaining = it->second - now;
    auto const seconds   = std::chrono::duration_cast<std::chrono::seconds>(remaining + std::chrono::milliseconds{999});
    auto const count     = std::clamp<int64_t>(seconds.count(), 0, std::numeric_limits<int>::max());
    return static_cast<int>(count);
}

void UltimineRepository::setCooldown(std::string_view xuid, int seconds) {
    if (xuid.empty()) {
        return;
    }

    std::unique_lock lock(mMutex);
    if (seconds <= 0) {
        auto const it = mCooldowns.find(xuid);
        if (it != mCooldowns.end()) {
            mCooldowns.erase(it);
        }
        return;
    }

    auto const expiry = std::chrono::steady_clock::now() + std::chrono::seconds{seconds};
    auto       it     = mCooldowns.find(xuid);
    if (it != mCooldowns.end()) {
        it->second = expiry;
    } else {
        mCooldowns.emplace(std::string{xuid}, expiry);
    }
}

void UltimineRepository::cleanupExpiredCooldowns() {
    auto const       now = std::chrono::steady_clock::now();
    std::unique_lock lock(mMutex);
    phmap::erase_if(mCooldowns, [now](auto const& entry) { return entry.second <= now; });
}

void UltimineRepository::onPlayerDisconnect(std::string_view xuid) {
    (void)xuid;
    cleanupExpiredCooldowns();
}

int64_t UltimineRepository::nowUnixSeconds() noexcept {
    auto const now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

void UltimineRepository::persistPrefAsync(std::string_view xuid, PlayerUltiminePref const& pref) const noexcept {
    try {
        std::vector<sks::core::DbValue> params;
        params.reserve(5);
        params.emplace_back(std::string{xuid});
        params.emplace_back(int64_t{pref.enabled ? 1 : 0});
        params.emplace_back(int64_t{pref.requireSneak ? 1 : 0});
        params.emplace_back(int64_t{static_cast<uint8_t>(pref.mode)});
        params.emplace_back(pref.updatedAt);

        sks::core::db().executeAsync(kModOwner, std::string{kUpsertPrefSql}, std::move(params));
    } catch (std::exception const& e) {
        if (mLogger != nullptr) {
            mLogger->error("Failed to enqueue Ultimine preference upsert: {}", e.what());
        }
    } catch (...) {
        if (mLogger != nullptr) {
            mLogger->error("Failed to enqueue Ultimine preference upsert due to an unknown exception.");
        }
    }
}

} // namespace sks::ultimine
