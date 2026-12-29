#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include "ll/api/Expected.h"

#include "parallel_hashmap/phmap.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace ll::io {
class Logger;
}

namespace sks::ultimine {

struct PlayerUltiminePref {
    bool         enabled      = true;
    bool         requireSneak = true;
    UltimineMode mode         = UltimineMode::Shapeless;
    int64_t      updatedAt    = 0;
};

struct TransparentStringHash {
    using is_transparent = void;

    [[nodiscard]] size_t operator()(std::string_view value) const noexcept {
        return phmap::Hash<std::string_view>{}(value);
    }

    [[nodiscard]] size_t operator()(std::string const& value) const noexcept {
        return (*this)(std::string_view{value});
    }

    [[nodiscard]] size_t operator()(char const* value) const noexcept { return (*this)(std::string_view{value}); }
};

struct TransparentStringEqual {
    using is_transparent = void;

    [[nodiscard]] bool operator()(std::string_view lhs, std::string_view rhs) const noexcept { return lhs == rhs; }
};

class UltimineRepository {
public:
    explicit UltimineRepository(ll::io::Logger* logger = nullptr) noexcept;

    UltimineRepository(UltimineRepository const&)            = delete;
    UltimineRepository(UltimineRepository&&)                 = delete;
    UltimineRepository& operator=(UltimineRepository const&) = delete;
    UltimineRepository& operator=(UltimineRepository&&)      = delete;

    ll::Expected<> initialize();
    void           clear();

    [[nodiscard]] std::optional<PlayerUltiminePref> findPref(std::string_view xuid) const;
    [[nodiscard]] PlayerUltiminePref
    getOrDefault(std::string_view xuid, bool defaultEnabled, bool defaultRequireSneak) const;

    // Returns sanitized input pref with updatedAt = 0 without touching cache or DB when xuid is empty.
    PlayerUltiminePref upsertPref(std::string_view xuid, bool enabled, bool requireSneak, UltimineMode mode);
    PlayerUltiminePref setEnabled(std::string_view xuid, bool enabled, bool defaultEnabled, bool defaultRequireSneak);
    PlayerUltiminePref
    setRequireSneak(std::string_view xuid, bool requireSneak, bool defaultEnabled, bool defaultRequireSneak);
    PlayerUltiminePref setMode(std::string_view xuid, UltimineMode mode, bool defaultEnabled, bool defaultRequireSneak);

    [[nodiscard]] int getRemainingCooldownSeconds(std::string_view xuid) const;
    void              setCooldown(std::string_view xuid, int seconds);
    void              cleanupExpiredCooldowns();
    void              onPlayerDisconnect(std::string_view xuid);

    [[nodiscard]] static int64_t nowUnixSeconds() noexcept;

private:
    using PrefMap =
        phmap::flat_hash_map<std::string, PlayerUltiminePref, TransparentStringHash, TransparentStringEqual>;
    using CooldownMap = phmap::flat_hash_map<
        std::string,
        std::chrono::steady_clock::time_point,
        TransparentStringHash,
        TransparentStringEqual>;

    void persistPrefAsync(std::string_view xuid, PlayerUltiminePref const& pref) const noexcept;

    ll::io::Logger*           mLogger = nullptr;
    mutable std::shared_mutex mMutex;
    PrefMap                   mPrefs;
    CooldownMap               mCooldowns;
};

} // namespace sks::ultimine
