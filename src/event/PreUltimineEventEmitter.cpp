#include "event/PreUltimineEventEmitter.h"

#include "sks/ultimine/PreUltimineEvent.h"

#include "ll/api/event/Emitter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::ultimine {

namespace {

std::unique_ptr<ll::event::EmitterBase> preUltimineEmitterFactory();

class PreUltimineEventEmitter final : public ll::event::Emitter<preUltimineEmitterFactory, PreUltimineEvent> {};

std::unique_ptr<ll::event::EmitterBase> preUltimineEmitterFactory() {
    return std::make_unique<PreUltimineEventEmitter>();
}

} // namespace

void registerPreUltimineEventEmitter() {
    try {
        auto& bus = ll::event::EventBus::getInstance();
        if (!bus.hasEvent(ll::event::getEventId<PreUltimineEvent>)) {
            bus.setEventEmitter<PreUltimineEvent>(preUltimineEmitterFactory, ll::mod::NativeMod::current());
        }
    } catch (...) {}
}

} // namespace sks::ultimine
