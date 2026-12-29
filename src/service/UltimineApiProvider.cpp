#include "service/UltimineApiProvider.h"

#include "config/UltimineConfig.h"
#include "engine/TaskDispatcher.h"
#include "storage/UltimineRepository.h"

#include <cstdint>
#include <utility>

namespace sks::ultimine {

UltimineApiProvider::UltimineApiProvider(
    std::shared_ptr<UltimineRepository> repository,
    UltimineConfigManager const&        config,
    TaskDispatcher*                     dispatcher
) noexcept
: mRepository(std::move(repository)),
  mConfig(config),
  mDispatcher(dispatcher) {}

bool UltimineApiProvider::isEnabled(std::string_view playerXuid) const {
    try {
        if (playerXuid.empty() || !mRepository) {
            return false;
        }
        UltimineConfig const cfg = mConfig.get();
        return mRepository->getOrDefault(playerXuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak)
            .enabled;
    } catch (...) {
        return false;
    }
}

UltimineMode UltimineApiProvider::getMode(std::string_view playerXuid) const {
    try {
        if (playerXuid.empty() || !mRepository) {
            return UltimineMode::Shapeless;
        }
        UltimineConfig const cfg = mConfig.get();
        return mRepository->getOrDefault(playerXuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak)
            .mode;
    } catch (...) {
        return UltimineMode::Shapeless;
    }
}

bool UltimineApiProvider::setMode(std::string_view playerXuid, UltimineMode mode) {
    try {
        if (playerXuid.empty() || !mRepository) {
            return false;
        }
        if (static_cast<uint8_t>(mode) > static_cast<uint8_t>(UltimineMode::EscapeTunnel)) {
            return false;
        }
        UltimineConfig const cfg = mConfig.get();
        static_cast<void>(
            mRepository->setMode(playerXuid, mode, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak)
        );
        return true;
    } catch (...) {
        return false;
    }
}

bool UltimineApiProvider::isChainMining(std::string_view playerXuid) const {
    try {
        if (playerXuid.empty() || mDispatcher == nullptr) {
            return false;
        }
        return mDispatcher->isChainMining(playerXuid);
    } catch (...) {
        return false;
    }
}

void UltimineApiProvider::interruptPlayer(std::string_view playerXuid) {
    try {
        if (playerXuid.empty() || mDispatcher == nullptr) {
            return;
        }
        mDispatcher->interruptPlayer(playerXuid, UltimineAbortReason::CancelledByPlugin);
    } catch (...) {}
}

} // namespace sks::ultimine
