#include "bridge/LandBridge.h"

#if SKS_ULTIMINE_HAS_LANDS_API
#include "sks/lands/ILandService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"
#endif

namespace sks::ultimine {

void LandBridge::subscribe() {
#if SKS_ULTIMINE_HAS_LANDS_API
    try {
        auto listener = ll::service::ServiceManager::getInstance().subscribeService<sks::lands::ILandService>(
            [this](std::shared_ptr<sks::lands::ILandService> const& service) {
                std::shared_ptr<sks::lands::ILandService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mLandService);
                    mLandService = service;
                }
                oldService.reset();
            }
        );
        std::lock_guard lock{mMutex};
        mSubscription = std::move(listener);
    } catch (...) {}
#endif
}

void LandBridge::unsubscribe() {
#if SKS_ULTIMINE_HAS_LANDS_API
    ll::event::ListenerPtr                    listener;
    std::shared_ptr<sks::lands::ILandService> oldService;
    {
        std::lock_guard lock{mMutex};
        listener   = std::move(mSubscription);
        oldService = std::move(mLandService);
    }
    oldService.reset();
    if (listener) {
        try {
            ll::event::EventBus::getInstance().removeListener(listener);
        } catch (...) {}
    }
#endif
}

bool LandBridge::isConnected() const {
#if SKS_ULTIMINE_HAS_LANDS_API
    std::lock_guard lock{mMutex};
    return mLandService != nullptr;
#else
    return false;
#endif
}

bool LandBridge::canEditBlock(std::string_view playerXuid, int32_t dimId, int32_t x, int32_t y, int32_t z) const {
#if SKS_ULTIMINE_HAS_LANDS_API
    std::shared_ptr<sks::lands::ILandService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mLandService;
    }
    if (!svc) {
        return true;
    }
    try {
        return svc->canEditBlock(playerXuid, dimId, x, y, z);
    } catch (...) {
        return false;
    }
#else
    static_cast<void>(playerXuid);
    static_cast<void>(dimId);
    static_cast<void>(x);
    static_cast<void>(y);
    static_cast<void>(z);
    return true;
#endif
}

} // namespace sks::ultimine
