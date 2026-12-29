#include "mod/SksUltimine.h"

#include "event/PreUltimineEventEmitter.h"
#include "sks/core/Core.h"
#include "sks/core/DbService.h"

#include "ll/api/mod/RegisterHelper.h"

#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sks::ultimine {

namespace {

std::string pathToUtf8(std::filesystem::path const& path) noexcept {
    try {
        auto const u8 = path.u8string();
        return std::string{reinterpret_cast<char const*>(u8.data()), u8.size()};
    } catch (...) {
        return "<invalid-path>";
    }
}

} // namespace

SksUltimine& SksUltimine::getInstance() {
    static SksUltimine instance;
    return instance;
}

bool SksUltimine::load() {
    auto& logger = getSelf().getLogger();
    try {
        registerPreUltimineEventEmitter();

        auto const configDir = getSelf().getConfigDir();
        if (!mConfig.load(configDir / "config.json", logger)) {
            logger.warn("Proceeding with default config values after config.json load failure.");
        }

        std::string              blockErr;
        std::vector<std::string> blockWarnings;
        if (!mBlockRules.loadOrCreate(configDir / "blocks.json", blockErr, &blockWarnings)) {
            logger.error("Failed to load blocks.json: {}", blockErr);
        }
        for (std::string const& warning : blockWarnings) {
            logger.warn("blocks.json: {}", warning);
        }

        auto const langDir = getSelf().getModDir() / "lang";
        if (!mConfig.loadLang(langDir, logger)) {
            logger.warn("Failed to load language files from '{}'.", pathToUtf8(langDir));
        }

        logger.info("SKS-Ultimine loaded.");
        return true;
    } catch (std::exception const& e) {
        logger.error("Exception while loading SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        logger.error("Unknown exception while loading SKS-Ultimine.");
        return false;
    }
}

bool SksUltimine::enable() {
    auto& logger = getSelf().getLogger();
    try {
        auto repo    = std::make_shared<UltimineRepository>(&logger);
        auto initRes = repo->initialize();
        if (!initRes) {
            logger.error("Failed to initialize UltimineRepository: {}", initRes.error().message());
            return false;
        }
        mRepository = std::move(repo);

        mDispatcher = std::make_unique<TaskDispatcher>(mConfig);
        mDispatcher->start();

        logger.info("SKS-Ultimine enabled.");
        return true;
    } catch (std::exception const& e) {
        if (mDispatcher) {
            try {
                mDispatcher->shutdown();
            } catch (...) {}
            mDispatcher.reset();
        }
        mRepository.reset();
        logger.error("Exception while enabling SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        if (mDispatcher) {
            try {
                mDispatcher->shutdown();
            } catch (...) {}
            mDispatcher.reset();
        }
        mRepository.reset();
        logger.error("Unknown exception while enabling SKS-Ultimine.");
        return false;
    }
}

bool SksUltimine::disable() {
    auto& logger = getSelf().getLogger();
    try {
        if (mDispatcher) {
            try {
                mDispatcher->shutdown();
            } catch (std::exception const& e) {
                logger.error("Exception while shutting down TaskDispatcher: {}", e.what());
            } catch (...) {
                logger.error("Unknown exception while shutting down TaskDispatcher.");
            }
            mDispatcher.reset();
        }

        mBreakAdapter.clearProcessing();

        mRepository.reset();

        try {
            sks::core::db().cancelByOwner("SKS-Ultimine");
        } catch (std::exception const& e) {
            logger.error("Exception while cancelling DB callbacks: {}", e.what());
        } catch (...) {
            logger.error("Unknown exception while cancelling DB callbacks.");
        }

        logger.info("SKS-Ultimine disabled.");
        return true;
    } catch (std::exception const& e) {
        logger.error("Exception while disabling SKS-Ultimine: {}", e.what());
        return false;
    } catch (...) {
        logger.error("Unknown exception while disabling SKS-Ultimine.");
        return false;
    }
}

} // namespace sks::ultimine

LL_REGISTER_MOD(sks::ultimine::SksUltimine, sks::ultimine::SksUltimine::getInstance());
