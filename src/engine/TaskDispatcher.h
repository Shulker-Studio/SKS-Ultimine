#pragma once

#include "engine/DurabilityMath.h"
#include "engine/GridPos.h"
#include "sks/ultimine/UltimineTypes.h"

#include "mc/platform/UUID.h"
#include "mc/world/inventory/network/ItemStackNetIdVariant.h"

#include "parallel_hashmap/phmap.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace sks::ultimine {

class UltimineConfigManager;
struct TaskLoopState;

struct UltimineLaunchSnapshot {
    mce::UUID             playerUuid;
    std::string           playerXuid;
    int32_t               dimId = 0;
    GridPos               anchorPos{};
    std::string           anchorBlockName;
    int32_t               selectedSlot = 0;
    int32_t               feetY        = 0;
    float                 yawDeg       = 0.0f;
    float                 pitchDeg     = 0.0f;
    UltimineMode          mode         = UltimineMode::Shapeless;
    DestroyMode           destroyMode  = DestroyMode::Face6;
    int                   maxBlocks    = 64;
    ToolFingerprint       tool{};
    ItemStackNetIdVariant netIdVariant{};
    int32_t               netIdRaw = 0;
};

struct TaskStepResult {
    int                 actualBroken = 0;
    bool                finished     = true;
    UltimineAbortReason reason       = UltimineAbortReason::Completed;
};

class IUltimineTask {
public:
    virtual ~IUltimineTask() = default;

    [[nodiscard]] virtual std::string_view playerXuid() const noexcept          = 0;
    [[nodiscard]] virtual int              totalBroken() const noexcept         = 0;
    [[nodiscard]] virtual UltimineMode     mode() const noexcept                = 0;
    virtual TaskStepResult                 step(int grant)                      = 0;
    virtual void                           onFinish(UltimineAbortReason reason) = 0;
};

using ConfirmLaunchFn = std::function<std::unique_ptr<IUltimineTask>(UltimineLaunchSnapshot&)>;

class TaskDispatcher {
public:
    explicit TaskDispatcher(UltimineConfigManager const& config);
    // @mainthread
    ~TaskDispatcher();

    TaskDispatcher(TaskDispatcher const&)            = delete;
    TaskDispatcher(TaskDispatcher&&)                 = delete;
    TaskDispatcher& operator=(TaskDispatcher const&) = delete;
    TaskDispatcher& operator=(TaskDispatcher&&)      = delete;

    // @mainthread
    void start();
    // @mainthread
    void shutdown();

    // @mainthread
    void setConfirmHandler(ConfirmLaunchFn handler);
    // @mainthread
    bool enqueuePendingConfirm(UltimineLaunchSnapshot snapshot);
    // @mainthread
    void tick();
    // @mainthread
    void
    interruptPlayer(std::string_view playerXuid, UltimineAbortReason reason = UltimineAbortReason::CancelledByPlugin);

    // @mainthread
    [[nodiscard]] bool isPendingConfirm(std::string_view playerXuid) const;
    // @mainthread
    [[nodiscard]] bool isChainMining(std::string_view playerXuid) const;
    // @mainthread
    [[nodiscard]] bool isBusy(std::string_view playerXuid) const;
    // @mainthread
    [[nodiscard]] size_t pendingConfirmCount() const noexcept;
    // @mainthread
    [[nodiscard]] size_t activeTaskCount() const noexcept;

private:
    struct StringViewHash {
        using is_transparent = void;

        [[nodiscard]] size_t operator()(std::string_view value) const noexcept {
            return phmap::Hash<std::string_view>{}(value);
        }

        [[nodiscard]] size_t operator()(std::string const& value) const noexcept {
            return (*this)(std::string_view{value});
        }

        [[nodiscard]] size_t operator()(char const* value) const noexcept { return (*this)(std::string_view{value}); }
    };

    struct StringViewEqual {
        using is_transparent = void;

        [[nodiscard]] bool operator()(std::string_view lhs, std::string_view rhs) const noexcept { return lhs == rhs; }
    };

    struct PendingEntry {
        uint64_t               seq = 0;
        UltimineLaunchSnapshot snapshot{};
    };

    using PlayerSet = phmap::flat_hash_set<std::string, StringViewHash, StringViewEqual>;

    UltimineConfigManager const& mConfig;
    // TaskLoopState::owner is accessed strictly on the server main thread (@mainthread invariant).
    std::shared_ptr<TaskLoopState>             mLoopState;
    bool                                       mRunning = false;
    ConfirmLaunchFn                            mConfirmLaunchFn;
    uint64_t                                   mLastEnqueuedSeq = 0;
    std::deque<PendingEntry>                   mPendingConfirm;
    PlayerSet                                  mPendingConfirmPlayers;
    std::deque<std::unique_ptr<IUltimineTask>> mActiveTasks;
    PlayerSet                                  mActivePlayers;
};

} // namespace sks::ultimine
