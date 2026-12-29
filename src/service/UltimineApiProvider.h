#pragma once

#include "sks/ultimine/IUltimineService.h"
#include "sks/ultimine/UltimineTypes.h"

#include <memory>
#include <string_view>

namespace sks::ultimine {

class TaskDispatcher;
class UltimineConfigManager;
class UltimineRepository;

class UltimineApiProvider final : public IUltimineService {
public:
    UltimineApiProvider(
        std::shared_ptr<UltimineRepository> repository,
        UltimineConfigManager const&        config,
        TaskDispatcher*                     dispatcher
    ) noexcept;
    ~UltimineApiProvider() override = default;

    UltimineApiProvider(UltimineApiProvider const&)            = delete;
    UltimineApiProvider(UltimineApiProvider&&)                 = delete;
    UltimineApiProvider& operator=(UltimineApiProvider const&) = delete;
    UltimineApiProvider& operator=(UltimineApiProvider&&)      = delete;

    [[nodiscard]] bool         isEnabled(std::string_view playerXuid) const override;
    [[nodiscard]] UltimineMode getMode(std::string_view playerXuid) const override;
    bool                       setMode(std::string_view playerXuid, UltimineMode mode) override;
    [[nodiscard]] bool         isChainMining(std::string_view playerXuid) const override;
    void                       interruptPlayer(std::string_view playerXuid) override;

private:
    std::shared_ptr<UltimineRepository> mRepository;
    UltimineConfigManager const&        mConfig;
    TaskDispatcher*                     mDispatcher = nullptr;
};

} // namespace sks::ultimine
