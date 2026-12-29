#include "engine/TaskDispatcher.h"

#include "config/UltimineConfig.h"

#include "ll/api/coro/ConditionVariable.h"
#include "ll/api/coro/CoroTask.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

namespace sks::ultimine {

struct TaskLoopState {
    std::atomic_bool            stop{false};
    std::atomic_bool            detached{false};
    ll::coro::ConditionVariable cv{};
    // @mainthread: read and cleared strictly on the server main thread.
    TaskDispatcher*                    owner           = nullptr;
    size_t                             confirmingCount = 0;
    size_t                             inFlightActive  = 0;
    std::string                        inFlightXuid;
    std::optional<UltimineAbortReason> inFlightInterruptReason;
};

namespace {

constexpr auto kTickPollInterval = std::chrono::milliseconds{50};

struct ScopedCounter {
    size_t& counter;

    explicit ScopedCounter(size_t& target) noexcept : counter(target) { ++counter; }
    ~ScopedCounter() noexcept { --counter; }

    ScopedCounter(ScopedCounter const&)            = delete;
    ScopedCounter(ScopedCounter&&)                 = delete;
    ScopedCounter& operator=(ScopedCounter const&) = delete;
    ScopedCounter& operator=(ScopedCounter&&)      = delete;
};

struct ScopedInFlight {
    TaskLoopState& state;

    ScopedInFlight(TaskLoopState& target, std::string const& xuid) : state(target) {
        state.inFlightXuid = xuid;
        state.inFlightInterruptReason.reset();
        ++state.inFlightActive;
    }
    ~ScopedInFlight() noexcept {
        state.inFlightInterruptReason.reset();
        state.inFlightXuid.clear();
        --state.inFlightActive;
    }

    ScopedInFlight(ScopedInFlight const&)            = delete;
    ScopedInFlight(ScopedInFlight&&)                 = delete;
    ScopedInFlight& operator=(ScopedInFlight const&) = delete;
    ScopedInFlight& operator=(ScopedInFlight&&)      = delete;
};

ll::coro::CoroTask<void> runMainLoop(std::shared_ptr<TaskLoopState> state) {
    while (!state->stop.load(std::memory_order_acquire)) {
        bool const stopped = co_await state->cv.waitFor(kTickPollInterval, [&state] {
            return state->stop.load(std::memory_order_acquire);
        });
        if (stopped || state->stop.load(std::memory_order_acquire) || state->detached.load(std::memory_order_acquire)) {
            break;
        }
        TaskDispatcher* owner = state->owner;
        if (owner == nullptr) {
            break;
        }
        try {
            owner->tick();
        } catch (...) {
            // Barrier: never allow an exception to escape the scheduler loop.
        }
    }
    co_return;
}

void safeFinishTask(std::unique_ptr<IUltimineTask>& task, UltimineAbortReason reason) noexcept {
    if (!task) {
        return;
    }
    try {
        task->onFinish(reason);
    } catch (...) {
        // Barrier: task cleanup must never throw across scheduler boundaries.
    }
}

} // namespace

TaskDispatcher::TaskDispatcher(UltimineConfigManager const& config) : mConfig(config) {}

TaskDispatcher::~TaskDispatcher() { shutdown(); }

void TaskDispatcher::start() {
    if (mRunning) {
        return;
    }

    auto state   = std::make_shared<TaskLoopState>();
    state->owner = this;
    mLoopState   = state;
    mRunning     = true;
    runMainLoop(std::move(state)).launch(ll::thread::ServerThreadExecutor::getDefault());
}

void TaskDispatcher::shutdown() {
    mRunning   = false;
    auto state = std::move(mLoopState);
    if (state) {
        state->stop.store(true, std::memory_order_release);
        state->detached.store(true, std::memory_order_release);
        state->owner = nullptr;
        state->cv.notifyAll(true);
    }

    mPendingConfirm.clear();
    mPendingConfirmPlayers.clear();

    std::deque<std::unique_ptr<IUltimineTask>> drained;
    drained.swap(mActiveTasks);
    mActivePlayers.clear();

    for (auto& task : drained) {
        safeFinishTask(task, UltimineAbortReason::Shutdown);
    }
}

void TaskDispatcher::setConfirmHandler(ConfirmLaunchFn handler) { mConfirmLaunchFn = std::move(handler); }

bool TaskDispatcher::enqueuePendingConfirm(UltimineLaunchSnapshot snapshot) {
    if (!mRunning || (mLoopState && mLoopState->stop.load(std::memory_order_acquire))) {
        return false;
    }
    if (snapshot.playerXuid.empty()) {
        return false;
    }
    if (mPendingConfirmPlayers.contains(snapshot.playerXuid) || mActivePlayers.contains(snapshot.playerXuid)) {
        return false;
    }

    mPendingConfirmPlayers.insert(snapshot.playerXuid);
    mPendingConfirm.push_back(PendingEntry{.seq = ++mLastEnqueuedSeq, .snapshot = std::move(snapshot)});
    return true;
}

void TaskDispatcher::tick() {
    auto const activeState   = mLoopState;
    auto const isLoopInvalid = [this, &activeState]() noexcept {
        return !mRunning || !activeState || activeState->stop.load(std::memory_order_acquire)
            || mLoopState != activeState;
    };

    if (isLoopInvalid()) {
        return;
    }

    ConfirmLaunchFn const confirmFn = mConfirmLaunchFn;
    uint64_t const        maxSeq    = mLastEnqueuedSeq;

    while (!mPendingConfirm.empty() && mPendingConfirm.front().seq <= maxSeq) {
        if (isLoopInvalid()) {
            return;
        }
        UltimineLaunchSnapshot snap = std::move(mPendingConfirm.front().snapshot);
        mPendingConfirm.pop_front();

        if (mPendingConfirmPlayers.erase(snap.playerXuid) == 0) {
            continue;
        }
        if (mActivePlayers.contains(snap.playerXuid) || !confirmFn) {
            continue;
        }

        std::unique_ptr<IUltimineTask> task;
        {
            ScopedCounter const confirmGuard{activeState->confirmingCount};
            try {
                task = confirmFn(snap);
            } catch (...) {
                continue;
            }
        }
        if (!task) {
            continue;
        }
        if (isLoopInvalid()) {
            safeFinishTask(task, UltimineAbortReason::Shutdown);
            return;
        }
        if (snap.playerXuid.empty() || task->playerXuid() != snap.playerXuid || mActivePlayers.contains(snap.playerXuid)
            || mPendingConfirmPlayers.contains(snap.playerXuid)) {
            safeFinishTask(task, UltimineAbortReason::CancelledByPlugin);
            continue;
        }

        mActivePlayers.insert(snap.playerXuid);
        mActiveTasks.push_back(std::move(task));
    }

    if (isLoopInvalid()) {
        return;
    }

    DispatcherConfig const dispCfg        = mConfig.get().dispatcher;
    int                    remainingQuota = std::max(1, dispCfg.globalBlockLimitPerTick);
    int const              burst          = std::max(1, dispCfg.burstPerTick);
    int const              maxResumes     = std::max(1, dispCfg.maxResumeTasksPerTick);
    int                    resumed        = 0;

    while (!mActiveTasks.empty() && remainingQuota > 0 && resumed < maxResumes) {
        if (isLoopInvalid()) {
            return;
        }
        std::unique_ptr<IUltimineTask> task = std::move(mActiveTasks.front());
        mActiveTasks.pop_front();
        if (!task) {
            continue;
        }

        std::string const xuid  = std::string{task->playerXuid()};
        int const         grant = std::min(remainingQuota, burst);
        ++resumed;

        TaskStepResult                     res{};
        std::optional<UltimineAbortReason> interruptReason;
        {
            ScopedInFlight const stepGuard{*activeState, xuid};
            try {
                res = task->step(grant);
            } catch (...) {
                res.actualBroken = 0;
                res.finished     = true;
                res.reason       = UltimineAbortReason::CancelledByPlugin;
            }
            interruptReason = activeState->inFlightInterruptReason;
        }

        if (isLoopInvalid()) {
            safeFinishTask(task, UltimineAbortReason::Shutdown);
            return;
        }

        int const consumed = std::max(1, res.actualBroken);
        remainingQuota     = (consumed >= remainingQuota) ? 0 : (remainingQuota - consumed);

        if (res.finished || !mActivePlayers.contains(xuid)) {
            mActivePlayers.erase(xuid);
            UltimineAbortReason const finishReason =
                res.finished ? res.reason : interruptReason.value_or(UltimineAbortReason::CancelledByPlugin);
            safeFinishTask(task, finishReason);
        } else {
            mActiveTasks.push_back(std::move(task));
        }
    }
}

void TaskDispatcher::interruptPlayer(std::string_view playerXuid, UltimineAbortReason reason) {
    if (playerXuid.empty()) {
        return;
    }

    mPendingConfirmPlayers.erase(playerXuid);
    for (auto it = mPendingConfirm.begin(); it != mPendingConfirm.end();) {
        if (it->snapshot.playerXuid == playerXuid) {
            it = mPendingConfirm.erase(it);
            continue;
        }
        ++it;
    }

    if (mLoopState && mLoopState->inFlightXuid == playerXuid) {
        mLoopState->inFlightInterruptReason = reason;
    }

    std::vector<std::unique_ptr<IUltimineTask>> interrupted;
    mActivePlayers.erase(playerXuid);
    for (auto it = mActiveTasks.begin(); it != mActiveTasks.end();) {
        if (*it && (*it)->playerXuid() == playerXuid) {
            interrupted.push_back(std::move(*it));
            it = mActiveTasks.erase(it);
            continue;
        }
        ++it;
    }

    for (auto& task : interrupted) {
        safeFinishTask(task, reason);
    }
}

bool TaskDispatcher::isPendingConfirm(std::string_view playerXuid) const {
    return !playerXuid.empty() && mPendingConfirmPlayers.contains(playerXuid);
}

bool TaskDispatcher::isChainMining(std::string_view playerXuid) const {
    return !playerXuid.empty() && mActivePlayers.contains(playerXuid);
}

bool TaskDispatcher::isBusy(std::string_view playerXuid) const {
    return isPendingConfirm(playerXuid) || isChainMining(playerXuid);
}

size_t TaskDispatcher::pendingConfirmCount() const noexcept {
    return mPendingConfirm.size() + (mLoopState ? mLoopState->confirmingCount : 0);
}

size_t TaskDispatcher::activeTaskCount() const noexcept {
    return mActiveTasks.size() + (mLoopState ? mLoopState->inFlightActive : 0);
}

} // namespace sks::ultimine
