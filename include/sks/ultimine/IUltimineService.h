#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include "ll/api/service/Service.h"

#include <string_view>

namespace sks::ultimine {

class IUltimineService : public ll::service::ServiceImpl<IUltimineService, 1> {
public:
    ~IUltimineService() override = default;

    // @mainthread
    [[nodiscard]] virtual bool         isEnabled(std::string_view playerXuid) const            = 0;
    [[nodiscard]] virtual UltimineMode getMode(std::string_view playerXuid) const              = 0;
    virtual bool                       setMode(std::string_view playerXuid, UltimineMode mode) = 0;
    [[nodiscard]] virtual bool         isChainMining(std::string_view playerXuid) const        = 0;
    virtual void                       interruptPlayer(std::string_view playerXuid)            = 0;
};

} // namespace sks::ultimine
