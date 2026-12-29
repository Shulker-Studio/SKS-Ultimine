#pragma once

#include "ll/api/event/ListenerBase.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>

#if __has_include("sks/lands/ILandService.h")
#define SKS_ULTIMINE_HAS_LANDS_API 1
namespace sks::lands {
class ILandService;
}
#else
#define SKS_ULTIMINE_HAS_LANDS_API 0
#endif

namespace sks::ultimine {

class LandBridge {
public:
    static constexpr bool isApiHeaderAvailable() noexcept { return SKS_ULTIMINE_HAS_LANDS_API != 0; }

    LandBridge()  = default;
    ~LandBridge() = default;

    LandBridge(LandBridge const&)            = delete;
    LandBridge(LandBridge&&)                 = delete;
    LandBridge& operator=(LandBridge const&) = delete;
    LandBridge& operator=(LandBridge&&)      = delete;

    void subscribe();
    void unsubscribe();

    [[nodiscard]] bool isConnected() const;

    // @mainthread
    [[nodiscard]] bool canEditBlock(std::string_view playerXuid, int32_t dimId, int32_t x, int32_t y, int32_t z) const;

private:
#if SKS_ULTIMINE_HAS_LANDS_API
    mutable std::mutex                        mMutex;
    std::shared_ptr<sks::lands::ILandService> mLandService;
    ll::event::ListenerPtr                    mSubscription;
#endif
};

} // namespace sks::ultimine
