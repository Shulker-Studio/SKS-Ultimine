#pragma once

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>

namespace sks::ultimine {

struct ToolFingerprint {
    std::string itemTypeName;
    int16_t     auxValue       = 0;
    int16_t     expectedDamage = 0;
    int32_t     count          = 1;
    int32_t     unbreakingLvl  = 0;
    int32_t     maxDamage      = 0;
    bool        isDamageable   = false;
    bool        isUnbreakable  = false;
    bool        hasSilkTouch   = false;
    bool        hasMending     = false;
    uint64_t    enchantHash    = 0;
};

[[nodiscard]] constexpr int computeSafeBatchGrant(
    int  requestedGrant,
    int  curDamage,
    int  maxDamage,
    int  unbreakingLvl,
    bool isDamageable,
    bool isUnbreakable
) noexcept {
    if (requestedGrant <= 0) {
        return 0;
    }
    if (!isDamageable || isUnbreakable) {
        return requestedGrant;
    }
    if (maxDamage <= 1) {
        return 0;
    }

    int64_t const cap       = static_cast<int64_t>(maxDamage) - 1;
    int64_t const remaining = std::max<int64_t>(0, cap - static_cast<int64_t>(curDamage));
    if (remaining == 0) {
        return 0;
    }

    int64_t const req = requestedGrant;
    if (unbreakingLvl <= 0) {
        return static_cast<int>(std::min<int64_t>(req, remaining));
    }

    int64_t const factor = static_cast<int64_t>(unbreakingLvl) + 1;
    if (remaining >= req || remaining > req / factor) {
        return requestedGrant;
    }
    return static_cast<int>(remaining * factor);
}

[[nodiscard]] inline int computeBatchDurabilityLoss(int batchCount, int unbreakingLvl, uint64_t rngSeed) {
    if (batchCount <= 0) {
        return 0;
    }
    if (unbreakingLvl <= 0) {
        return batchCount;
    }

    std::mt19937_64                 rng(rngSeed);
    double const                    prob = 1.0 / (static_cast<double>(unbreakingLvl) + 1.0);
    std::binomial_distribution<int> dist(batchCount, prob);
    return std::clamp(dist(rng), 0, batchCount);
}

[[nodiscard]] inline int computeClampedNewDamage(
    int      curDamage,
    int      maxDamage,
    int      batchCount,
    int      unbreakingLvl,
    uint64_t rngSeed,
    bool     isDamageable,
    bool     isUnbreakable
) {
    if (!isDamageable || isUnbreakable || batchCount <= 0 || maxDamage <= 1) {
        return curDamage;
    }

    int64_t const cap = static_cast<int64_t>(maxDamage) - 1;
    if (static_cast<int64_t>(curDamage) >= cap) {
        return curDamage;
    }

    int const     loss = computeBatchDurabilityLoss(batchCount, unbreakingLvl, rngSeed);
    int64_t const sum  = static_cast<int64_t>(curDamage) + static_cast<int64_t>(loss);
    return static_cast<int>(std::min<int64_t>(sum, cap));
}

[[nodiscard]] inline int computeClampedBatchDurabilityLoss(
    int      curDamage,
    int      maxDamage,
    int      batchCount,
    int      unbreakingLvl,
    uint64_t rngSeed,
    bool     isDamageable,
    bool     isUnbreakable
) {
    int const newDamage =
        computeClampedNewDamage(curDamage, maxDamage, batchCount, unbreakingLvl, rngSeed, isDamageable, isUnbreakable);
    return static_cast<int>(std::max<int64_t>(0, static_cast<int64_t>(newDamage) - static_cast<int64_t>(curDamage)));
}

} // namespace sks::ultimine
