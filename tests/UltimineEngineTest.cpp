#include "engine/BlockBfs.h"
#include "engine/BlockPosHash.h"
#include "engine/DurabilityMath.h"
#include "engine/GridPos.h"
#include "engine/ShapeGenerator.h"
#include "sks/ultimine/UltimineTypes.h"

#include "parallel_hashmap/phmap.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using sks::ultimine::BlockBfs;
using sks::ultimine::checkedAdd;
using sks::ultimine::computeBatchDurabilityLoss;
using sks::ultimine::computeClampedBatchDurabilityLoss;
using sks::ultimine::computeClampedNewDamage;
using sks::ultimine::computeSafeBatchGrant;
using sks::ultimine::computeShapeBasis;
using sks::ultimine::DestroyMode;
using sks::ultimine::generateShapeOffsets;
using sks::ultimine::GridPos;
using sks::ultimine::hashBlockPos;
using sks::ultimine::ShapeBasis;
using sks::ultimine::splitmix64;
using sks::ultimine::ToolFingerprint;
using sks::ultimine::UltimineMode;

// Compile-time constexpr verification for pure engine helpers.
static_assert(GridPos{1, 2, 3} + GridPos{4, -2, 1} == GridPos{5, 0, 4});
static_assert(GridPos{5, 2, 3} - GridPos{1, 4, 3} == GridPos{4, -2, 0});
static_assert(GridPos{1, -2, 3} * 3 == GridPos{3, -6, 9});
static_assert(3 * GridPos{1, -2, 3} == GridPos{3, -6, 9});
static_assert(checkedAdd(GridPos{1, 2, 3}, GridPos{4, 5, 6}) == GridPos{5, 7, 9});
static_assert(!checkedAdd(GridPos{std::numeric_limits<int32_t>::max(), 0, 0}, GridPos{1, 0, 0}).has_value());
static_assert(splitmix64(0) != splitmix64(1));
static_assert(hashBlockPos(0, GridPos{0, 0, 0}) != hashBlockPos(1, GridPos{0, 0, 0}));
static_assert(computeSafeBatchGrant(64, 98, 100, 3, true, false) == 4);
static_assert(computeSafeBatchGrant(64, 99, 100, 0, true, false) == 0);
static_assert(computeSafeBatchGrant(64, 99, 100, 0, false, false) == 64);

int gFailures = 0;

void check(bool condition, std::string_view message, int line) {
    if (!condition) {
        std::cerr << "[FAIL] line " << line << ": " << message << '\n';
        ++gFailures;
    }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

[[nodiscard]] constexpr int32_t dot(GridPos a, GridPos b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

[[nodiscard]] constexpr int32_t manhattan(GridPos a, GridPos b) noexcept {
    int32_t const dx = (a.x >= b.x) ? (a.x - b.x) : (b.x - a.x);
    int32_t const dy = (a.y >= b.y) ? (a.y - b.y) : (b.y - a.y);
    int32_t const dz = (a.z >= b.z) ? (a.z - b.z) : (b.z - a.z);
    return dx + dy + dz;
}

[[nodiscard]] bool containsPos(std::vector<GridPos> const& list, GridPos target) noexcept {
    return std::find(list.begin(), list.end(), target) != list.end();
}

void testBlockPosHash() {
    // Same coordinate across dimensions must produce distinct hashes.
    GridPos const origin{0, 0, 0};
    CHECK(hashBlockPos(0, origin) != hashBlockPos(1, origin));
    CHECK(hashBlockPos(0, origin) != hashBlockPos(2, origin));
    CHECK(hashBlockPos(1, origin) != hashBlockPos(2, origin));
    CHECK(hashBlockPos(-1, origin) != hashBlockPos(0, origin));

    // Adjacent and negative coordinates must differ.
    CHECK(hashBlockPos(0, GridPos{0, 0, 0}) != hashBlockPos(0, GridPos{1, 0, 0}));
    CHECK(hashBlockPos(0, GridPos{0, 0, 0}) != hashBlockPos(0, GridPos{-1, 0, 0}));
    CHECK(hashBlockPos(0, GridPos{1, 2, 3}) != hashBlockPos(0, GridPos{-1, 2, 3}));
    CHECK(hashBlockPos(0, GridPos{1, 2, 3}) != hashBlockPos(0, GridPos{3, 2, 1}));

    // Extreme Minecraft world border coordinates (+/-29,000,000) across dims.
    constexpr int32_t kEdge                   = 29000000;
    std::array<int32_t, 3> constexpr kDims    = {0, 1, 2};
    std::array<GridPos, 8> constexpr kCorners = {
        {
         {kEdge, 0, kEdge},
         {-kEdge, 0, kEdge},
         {kEdge, 0, -kEdge},
         {-kEdge, 0, -kEdge},
         {kEdge, 319, kEdge},
         {-kEdge, -64, -kEdge},
         {kEdge - 1, 0, kEdge},
         {kEdge, 0, kEdge - 1},
         }
    };
    phmap::flat_hash_set<uint64_t> edgeHashes;
    for (int32_t dim : kDims) {
        for (GridPos const& pos : kCorners) {
            CHECK(edgeHashes.insert(hashBlockPos(dim, pos)).second);
        }
    }

    // 21 x 21 x 21 x 3 = 27,783 entries -> zero collisions.
    phmap::flat_hash_set<uint64_t> gridHashes;
    gridHashes.reserve(21 * 21 * 21 * 3);
    size_t collisions = 0;
    for (int32_t dim = 0; dim < 3; ++dim) {
        for (int32_t x = -10; x <= 10; ++x) {
            for (int32_t y = -10; y <= 10; ++y) {
                for (int32_t z = -10; z <= 10; ++z) {
                    uint64_t const h = hashBlockPos(dim, GridPos{x, y, z});
                    if (!gridHashes.insert(h).second) {
                        ++collisions;
                    }
                }
            }
        }
    }
    CHECK(collisions == 0);
    CHECK(gridHashes.size() == 21 * 21 * 21 * 3);
}

void testBlockBfs() {
    // Default-constructed state.
    BlockBfs bfs;
    CHECK(bfs.isExhausted());
    CHECK(bfs.yieldedCount() == 0);
    CHECK(bfs.visitedCount() == 0);
    CHECK(!bfs.next([](GridPos) { return true; }).has_value());

    // Face6 vs Cube26 diagonal connectivity.
    GridPos const anchor{0, 0, 0};
    GridPos const diag1{1, 1, 0};
    GridPos const diag2{2, 2, 1};
    auto const    diagonalSet = [&](GridPos p) { return p == anchor || p == diag1 || p == diag2; };

    bfs.reset(0, anchor, DestroyMode::Face6, 16);
    auto const faceResults = bfs.collectAll(diagonalSet);
    CHECK(faceResults.empty());
    CHECK(bfs.isExhausted());

    bfs.reset(0, anchor, DestroyMode::Cube26, 16);
    auto const cubeResults = bfs.collectAll(diagonalSet);
    CHECK(cubeResults.size() == 2);
    CHECK(containsPos(cubeResults, diag1));
    CHECK(containsPos(cubeResults, diag2));
    CHECK(!containsPos(cubeResults, anchor));
    CHECK(bfs.yieldedCount() == 2);

    // Exact limit truncation (0, 1, smaller than component).
    auto const box3x3 = [](GridPos p) {
        return p.x >= -1 && p.x <= 1 && p.y >= -1 && p.y <= 1 && p.z >= -1 && p.z <= 1;
    };

    size_t matchCalls = 0;
    bfs.reset(0, anchor, DestroyMode::Face6, 0);
    auto const lim0 = bfs.collectAll([&](GridPos p) {
        ++matchCalls;
        return box3x3(p);
    });
    CHECK(lim0.empty());
    CHECK(matchCalls == 0);
    CHECK(bfs.isExhausted());

    bfs.reset(0, anchor, DestroyMode::Face6, 1);
    auto const lim1 = bfs.collectAll(box3x3);
    CHECK(lim1.size() == 1);
    CHECK(lim1[0] != anchor);
    CHECK(bfs.yieldedCount() == 1);
    CHECK(bfs.isExhausted());

    bfs.reset(0, anchor, DestroyMode::Face6, 10);
    auto const lim10 = bfs.collectAll(box3x3);
    CHECK(lim10.size() == 10);
    CHECK(!containsPos(lim10, anchor));
    CHECK(bfs.isExhausted());

    // Nearest-layer ordering in Face6 on an open 2D plane (z == 0).
    bfs.reset(0, anchor, DestroyMode::Face6, 20);
    auto const planeResults = bfs.collectAll([](GridPos p) { return p.z == 0; });
    CHECK(planeResults.size() == 20);
    int32_t prevDist = 0;
    for (GridPos const& p : planeResults) {
        CHECK(p != anchor);
        int32_t const d = manhattan(anchor, p);
        CHECK(d >= prevDist);
        prevDist = d;
    }

    // Barrier non-piercing & single match() call per position.
    std::unordered_map<uint64_t, int> callCounts;
    auto const                        walledMatch = [&](GridPos p) {
        ++callCounts[hashBlockPos(0, p)];
        if (p.y != 0 || p.z != 0) {
            return false;
        }
        // Wall at x == 2 blocks access to x == 3, 4.
        return p.x >= 0 && p.x <= 4 && p.x != 2;
    };
    bfs.reset(0, anchor, DestroyMode::Face6, 32);
    auto const walled = bfs.collectAll(walledMatch);
    CHECK(walled.size() == 1);
    CHECK(walled[0] == GridPos{1, 0, 0});
    CHECK(!containsPos(walled, GridPos{2, 0, 0}));
    CHECK(!containsPos(walled, GridPos{3, 0, 0}));
    CHECK(!callCounts.contains(hashBlockPos(0, anchor)));
    for (auto const& [key, count] : callCounts) {
        (void)key;
        CHECK(count == 1);
    }

    // Reuse via reset() with different dimension and mode.
    bfs.reset(1, GridPos{10, 20, 30}, DestroyMode::Face6, 5);
    auto const reused = bfs.collectAll([](GridPos p) { return p.y == 20 && p.z == 30 && p.x >= 10 && p.x <= 13; });
    CHECK(reused.size() == 3);
    CHECK(containsPos(reused, GridPos{11, 20, 30}));
    CHECK(containsPos(reused, GridPos{12, 20, 30}));
    CHECK(containsPos(reused, GridPos{13, 20, 30}));

    // Extreme coordinate overflow safety (no signed overflow UB, skips out-of-range neighbors).
    constexpr int32_t kMax = std::numeric_limits<int32_t>::max();
    constexpr int32_t kMin = std::numeric_limits<int32_t>::min();
    CHECK(!checkedAdd(GridPos{kMax, 0, 0}, GridPos{1, 0, 0}).has_value());
    CHECK(!checkedAdd(GridPos{kMin, 0, 0}, GridPos{-1, 0, 0}).has_value());
    CHECK(checkedAdd(GridPos{kMax - 1, 0, 0}, GridPos{1, 0, 0}).value() == GridPos{kMax, 0, 0});

    GridPos const corner{kMax, kMax, kMax};
    bfs.reset(0, corner, DestroyMode::Cube26, 20);
    auto const cornerResults =
        bfs.collectAll([](GridPos p) { return p.x >= kMax - 1 && p.y >= kMax - 1 && p.z >= kMax - 1; });
    CHECK(cornerResults.size() == 7);
    CHECK(!containsPos(cornerResults, corner));
}

void checkBasisOrthogonal(ShapeBasis const& b) {
    CHECK(dot(b.hForward, b.hForward) == 1);
    CHECK(dot(b.right, b.right) == 1);
    CHECK(dot(b.forward, b.forward) == 1);
    CHECK(dot(b.uAxis, b.uAxis) == 1);
    CHECK(dot(b.vAxis, b.vAxis) == 1);
    CHECK(dot(b.hForward, b.right) == 0);
    CHECK(dot(b.forward, b.uAxis) == 0);
    CHECK(dot(b.forward, b.vAxis) == 0);
    CHECK(dot(b.uAxis, b.vAxis) == 0);
}

void testShapeGenerator() {
    // 4 cardinal yaw orientations.
    ShapeBasis const b0   = computeShapeBasis(0.0f, 0.0f);
    ShapeBasis const b90  = computeShapeBasis(90.0f, 0.0f);
    ShapeBasis const b180 = computeShapeBasis(180.0f, 0.0f);
    ShapeBasis const b270 = computeShapeBasis(270.0f, 0.0f);

    CHECK(b0.hForward == GridPos{0, 0, 1});
    CHECK(b0.right == GridPos{-1, 0, 0});
    CHECK(!b0.isVertical);
    checkBasisOrthogonal(b0);

    CHECK(b90.hForward == GridPos{-1, 0, 0});
    CHECK(b90.right == GridPos{0, 0, -1});
    checkBasisOrthogonal(b90);

    CHECK(b180.hForward == GridPos{0, 0, -1});
    CHECK(b180.right == GridPos{1, 0, 0});
    checkBasisOrthogonal(b180);

    CHECK(b270.hForward == GridPos{1, 0, 0});
    CHECK(b270.right == GridPos{0, 0, 1});
    checkBasisOrthogonal(b270);

    // Negative, wrapped, and non-finite yaw handling.
    CHECK(computeShapeBasis(-90.0f, 0.0f).hForward == GridPos{1, 0, 0});
    CHECK(computeShapeBasis(-180.0f, 0.0f).hForward == GridPos{0, 0, -1});
    CHECK(computeShapeBasis(450.0f, 0.0f).hForward == GridPos{-1, 0, 0});
    CHECK(computeShapeBasis(720.0f, 0.0f).hForward == GridPos{0, 0, 1});
    CHECK(computeShapeBasis(std::numeric_limits<float>::quiet_NaN(), 0.0f).hForward == GridPos{0, 0, 1});
    CHECK(computeShapeBasis(std::numeric_limits<float>::infinity(), 0.0f).hForward == GridPos{0, 0, 1});

    // Vertical pitch boundaries: +/-55 is horizontal; +/-56 and +/-70 are vertical.
    CHECK(!computeShapeBasis(0.0f, 55.0f).isVertical);
    CHECK(!computeShapeBasis(0.0f, -55.0f).isVertical);
    CHECK(!computeShapeBasis(0.0f, std::numeric_limits<float>::quiet_NaN()).isVertical);

    ShapeBasis const down56 = computeShapeBasis(0.0f, 56.0f);
    ShapeBasis const up56   = computeShapeBasis(0.0f, -56.0f);
    ShapeBasis const down70 = computeShapeBasis(90.0f, 70.0f);
    ShapeBasis const up70   = computeShapeBasis(180.0f, -70.0f);

    CHECK(down56.isVertical && down56.forward == GridPos{0, -1, 0});
    CHECK(up56.isVertical && up56.forward == GridPos{0, 1, 0});
    CHECK(down70.isVertical && down70.forward == GridPos{0, -1, 0});
    CHECK(up70.isVertical && up70.forward == GridPos{0, 1, 0});
    checkBasisOrthogonal(down56);
    checkBasisOrthogonal(up56);
    checkBasisOrthogonal(down70);
    checkBasisOrthogonal(up70);

    GridPos const anchor{10, 64, 20};

    // Shapeless and non-positive limits return empty.
    CHECK(generateShapeOffsets(UltimineMode::Shapeless, anchor, 64, 0.0f, 0.0f, 64).empty());
    CHECK(generateShapeOffsets(UltimineMode::SmallTunnel, anchor, 64, 0.0f, 0.0f, 0).empty());
    CHECK(generateShapeOffsets(UltimineMode::LargeTunnel, anchor, 64, 0.0f, 0.0f, -5).empty());

    // SmallTunnel: anchor.y <= feetY -> dy = +1.
    auto const stFeet = generateShapeOffsets(UltimineMode::SmallTunnel, anchor, 64, 0.0f, 0.0f, 5);
    CHECK(stFeet.size() == 5);
    CHECK(stFeet[0] == GridPos{10, 65, 20});
    CHECK(stFeet[1] == GridPos{10, 64, 21});
    CHECK(stFeet[2] == GridPos{10, 65, 21});
    CHECK(stFeet[3] == GridPos{10, 64, 22});
    CHECK(stFeet[4] == GridPos{10, 65, 22});
    CHECK(!containsPos(stFeet, anchor));

    // SmallTunnel: anchor.y > feetY -> dy = -1.
    auto const stHead = generateShapeOffsets(UltimineMode::SmallTunnel, anchor, 63, 180.0f, 0.0f, 3);
    CHECK(stHead.size() == 3);
    CHECK(stHead[0] == GridPos{10, 63, 20});
    CHECK(stHead[1] == GridPos{10, 64, 19});
    CHECK(stHead[2] == GridPos{10, 63, 19});
    CHECK(!containsPos(stHead, anchor));

    // LargeTunnel horizontal (3x3 - anchor = 8 in slice 0, then slice 1 starts at step 1).
    auto const ltHoriz = generateShapeOffsets(UltimineMode::LargeTunnel, anchor, 64, 0.0f, 0.0f, 9);
    CHECK(ltHoriz.size() == 9);
    CHECK(!containsPos(ltHoriz, anchor));
    for (size_t i = 0; i < 8; ++i) {
        CHECK(ltHoriz[i].z == anchor.z);
        CHECK(ltHoriz[i].x >= anchor.x - 1 && ltHoriz[i].x <= anchor.x + 1);
        CHECK(ltHoriz[i].y >= anchor.y - 1 && ltHoriz[i].y <= anchor.y + 1);
    }
    CHECK(ltHoriz[8].z == anchor.z + 1);

    // LargeTunnel vertical looking down (pitch = +70, yaw = 0): slice 0 has constant y == anchor.y.
    auto const ltDown = generateShapeOffsets(UltimineMode::LargeTunnel, anchor, 64, 0.0f, 70.0f, 10);
    CHECK(ltDown.size() == 10);
    CHECK(!containsPos(ltDown, anchor));
    for (size_t i = 0; i < 8; ++i) {
        CHECK(ltDown[i].y == anchor.y);
        CHECK(ltDown[i].x >= anchor.x - 1 && ltDown[i].x <= anchor.x + 1);
        CHECK(ltDown[i].z >= anchor.z - 1 && ltDown[i].z <= anchor.z + 1);
    }
    CHECK(ltDown[8].y == anchor.y - 1);

    // SmallSquare horizontal (2x2 - anchor = 3 in slice 0, then slice 1).
    auto const ssHoriz = generateShapeOffsets(UltimineMode::SmallSquare, anchor, 64, 270.0f, 0.0f, 4);
    CHECK(ssHoriz.size() == 4);
    CHECK(ssHoriz[0] == GridPos{10, 65, 20}); // u=0, v=1
    CHECK(ssHoriz[1] == GridPos{10, 64, 21}); // u=1, v=0 (right=(0,0,1))
    CHECK(ssHoriz[2] == GridPos{10, 65, 21}); // u=1, v=1
    CHECK(ssHoriz[3] == GridPos{11, 64, 20}); // step=1, u=0, v=0 (forward=(1,0,0))
    CHECK(!containsPos(ssHoriz, anchor));

    // SmallSquare vertical looking up (pitch = -70, yaw = 0): step=1 advances +Y.
    auto const ssUp = generateShapeOffsets(UltimineMode::SmallSquare, anchor, 64, 0.0f, -70.0f, 4);
    CHECK(ssUp.size() == 4);
    CHECK(ssUp[0] == GridPos{10, 64, 21}); // u=0, v=1 (vAxis=hForward=(0,0,1))
    CHECK(ssUp[1] == GridPos{9, 64, 20});  // u=1, v=0 (uAxis=right=(-1,0,0))
    CHECK(ssUp[2] == GridPos{9, 64, 21});  // u=1, v=1
    CHECK(ssUp[3] == GridPos{10, 65, 20}); // step=1, forward=(0,1,0)

    // MiningTunnel (step >= 1, descending 1x2 along hForward + (0,-1,0)).
    auto const mt = generateShapeOffsets(UltimineMode::MiningTunnel, anchor, 64, 0.0f, 0.0f, 4);
    CHECK(mt.size() == 4);
    CHECK(mt[0] == GridPos{10, 63, 21});
    CHECK(mt[1] == GridPos{10, 64, 21});
    CHECK(mt[2] == GridPos{10, 62, 22});
    CHECK(mt[3] == GridPos{10, 63, 22});
    CHECK(!containsPos(mt, anchor));

    // EscapeTunnel (step >= 1, ascending 1x2 along hForward + (0,+1,0)).
    auto const et = generateShapeOffsets(UltimineMode::EscapeTunnel, anchor, 64, 90.0f, 0.0f, 4);
    CHECK(et.size() == 4);
    CHECK(et[0] == GridPos{9, 65, 20});
    CHECK(et[1] == GridPos{9, 66, 20});
    CHECK(et[2] == GridPos{8, 66, 20});
    CHECK(et[3] == GridPos{8, 67, 20});
    CHECK(!containsPos(et, anchor));

    // Overflow safety near INT32_MAX: must terminate cleanly without UB or emitting out-of-bounds.
    constexpr int32_t kMax = std::numeric_limits<int32_t>::max();
    auto const edge = generateShapeOffsets(UltimineMode::SmallTunnel, GridPos{kMax, 64, 0}, 64, 270.0f, 0.0f, 100);
    CHECK(edge.size() == 1);
    CHECK(edge[0] == GridPos{kMax, 65, 0});
}

void testDurabilityMath() {
    ToolFingerprint fp{};
    CHECK(fp.expectedDamage == 0);
    CHECK(fp.count == 1);
    CHECK(!fp.isDamageable);
    CHECK(!fp.isUnbreakable);

    // Non-positive grant.
    CHECK(computeSafeBatchGrant(0, 0, 100, 0, true, false) == 0);
    CHECK(computeSafeBatchGrant(-5, 0, 100, 0, true, false) == 0);

    // Non-damageable or unbreakable tools always grant full request.
    CHECK(computeSafeBatchGrant(64, 99, 100, 0, false, false) == 64);
    CHECK(computeSafeBatchGrant(64, 99, 100, 0, true, true) == 64);
    CHECK(computeSafeBatchGrant(64, 0, 0, 0, true, true) == 64);

    // Degenerate maxDamage <= 1.
    CHECK(computeSafeBatchGrant(64, 0, 1, 0, true, false) == 0);
    CHECK(computeSafeBatchGrant(64, 0, 0, 0, true, false) == 0);

    // Remaining durability: 0, 1, 2 (reserves 1 durability, cap = maxDamage - 1).
    CHECK(computeSafeBatchGrant(64, 99, 100, 0, true, false) == 0);
    CHECK(computeSafeBatchGrant(64, 100, 100, 0, true, false) == 0);
    CHECK(computeSafeBatchGrant(64, 98, 100, 0, true, false) == 1);
    CHECK(computeSafeBatchGrant(64, 97, 100, 0, true, false) == 2);
    CHECK(computeSafeBatchGrant(64, 0, 100, 0, true, false) == 64);

    // Unbreaking 3 scales cap by (3 + 1) = 4.
    CHECK(computeSafeBatchGrant(64, 99, 100, 3, true, false) == 0);
    CHECK(computeSafeBatchGrant(64, 98, 100, 3, true, false) == 4);
    CHECK(computeSafeBatchGrant(64, 97, 100, 3, true, false) == 8);
    CHECK(computeSafeBatchGrant(64, 50, 100, 3, true, false) == 64);

    // Extreme int overflow safety.
    constexpr int kMax = std::numeric_limits<int>::max();
    constexpr int kMin = std::numeric_limits<int>::min();
    CHECK(computeSafeBatchGrant(kMax, kMin, kMax, kMax, true, false) == kMax);
    CHECK(computeSafeBatchGrant(kMax, 0, kMax, kMax, true, false) == kMax);
    CHECK(computeSafeBatchGrant(64, kMax - 2, kMax, kMax, true, false) == 64);

    // computeBatchDurabilityLoss edge cases & determinism.
    CHECK(computeBatchDurabilityLoss(0, 0, 123) == 0);
    CHECK(computeBatchDurabilityLoss(-3, 2, 123) == 0);
    CHECK(computeBatchDurabilityLoss(25, 0, 123) == 25);
    int const det1 = computeBatchDurabilityLoss(64, 3, 0xdeadbeefULL);
    int const det2 = computeBatchDurabilityLoss(64, 3, 0xdeadbeefULL);
    CHECK(det1 == det2);
    CHECK(det1 >= 0 && det1 <= 64);

    // Statistical mean check for Unbreaking 3 (p = 0.25).
    constexpr int kTrials    = 400;
    constexpr int kBatchSize = 64;
    int64_t       totalLoss  = 0;
    for (int i = 0; i < kTrials; ++i) {
        int const loss = computeBatchDurabilityLoss(kBatchSize, 3, 1000ULL + static_cast<uint64_t>(i));
        CHECK(loss >= 0 && loss <= kBatchSize);
        totalLoss += loss;
    }
    double const meanLoss = static_cast<double>(totalLoss) / static_cast<double>(kTrials);
    CHECK(std::abs(meanLoss - 16.0) < 2.0);

    // computeClampedNewDamage clamps <= maxDamage - 1 and preserves already-critical tools.
    CHECK(computeClampedNewDamage(95, 100, 10, 0, 1, true, false) == 99);
    CHECK(computeClampedNewDamage(99, 100, 10, 0, 1, true, false) == 99);
    CHECK(computeClampedNewDamage(105, 100, 10, 0, 1, true, false) == 105);
    CHECK(computeClampedNewDamage(50, 100, 10, 0, 1, false, false) == 50);
    CHECK(computeClampedNewDamage(50, 100, 10, 0, 1, true, true) == 50);
    CHECK(computeClampedBatchDurabilityLoss(95, 100, 10, 0, 1, true, false) == 4);
    CHECK(computeClampedBatchDurabilityLoss(105, 100, 10, 0, 1, true, false) == 0);
}

void runEngineBenchmark() {
    constexpr int                         kRounds         = 100;
    constexpr int                         kBfsLimit       = 256;
    constexpr int                         kShapeLimit     = 64;
    constexpr std::array<UltimineMode, 5> kGeometricModes = {
        UltimineMode::SmallTunnel,
        UltimineMode::LargeTunnel,
        UltimineMode::SmallSquare,
        UltimineMode::MiningTunnel,
        UltimineMode::EscapeTunnel,
    };

    BlockBfs      bfs;
    GridPos const anchor{0, 64, 0};
    uint64_t      checksum = 0;

    auto const start = std::chrono::steady_clock::now();
    for (int round = 0; round < kRounds; ++round) {
        // 1. Full 256-block Cube26 BFS inside an 8x8x8 solid cube (512 matching blocks).
        bfs.reset(0, anchor, DestroyMode::Cube26, static_cast<size_t>(kBfsLimit));
        auto const bfsPositions = bfs.collectAll([](GridPos p) noexcept {
            return p.x >= 0 && p.x < 8 && p.y >= 64 && p.y < 72 && p.z >= 0 && p.z < 8;
        });
        for (GridPos const& p : bfsPositions) {
            checksum ^= hashBlockPos(0, p);
        }

        // 2. All 5 geometric shape generators at 64 blocks each.
        float const yaw   = static_cast<float>((round % 4) * 90);
        float const pitch = (round % 3 == 0) ? 70.0f : ((round % 3 == 1) ? -70.0f : 0.0f);
        for (UltimineMode mode : kGeometricModes) {
            auto const offsets  = generateShapeOffsets(mode, anchor, 64, yaw, pitch, kShapeLimit);
            checksum           += static_cast<uint64_t>(offsets.size());
            if (!offsets.empty()) {
                checksum ^= hashBlockPos(0, offsets.back());
            }
        }

        // 3. Batch durability grant clamping and binomial loss calculation.
        int const curDamage = (round * 13) % 1500;
        int const grant     = computeSafeBatchGrant(64, curDamage, 1561, 3, true, false);
        int const loss  = computeBatchDurabilityLoss(grant, 3, 0x9E3779B97F4A7C15ULL + static_cast<uint64_t>(round));
        checksum       += static_cast<uint64_t>(grant + loss);
    }
    auto const end = std::chrono::steady_clock::now();

    double const totalMs = std::chrono::duration<double, std::milli>(end - start).count();
    double const avgUs = std::chrono::duration<double, std::micro>(end - start).count() / static_cast<double>(kRounds);
    std::cout << "[BENCH] " << kRounds << " rounds (256-block Cube26 BFS + 5x64 shapes + durability): " << totalMs
              << " ms total, " << avgUs << " us/tick (checksum=" << checksum << ")\n";
}

} // namespace

int main() {
    testBlockPosHash();
    testBlockBfs();
    testShapeGenerator();
    testDurabilityMath();

    if (gFailures > 0) {
        std::cerr << "[SUMMARY] " << gFailures << " check(s) failed.\n";
        return 1;
    }
    runEngineBenchmark();
    std::cout << "[SUMMARY] All ultimine engine checks passed.\n";
    return 0;
}
