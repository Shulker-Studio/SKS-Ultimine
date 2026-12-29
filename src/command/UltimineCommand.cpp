#include "command/UltimineCommand.h"

#include "bridge/RankBridge.h"
#include "config/UltimineConfig.h"
#include "mod/SksUltimine.h"
#include "sks/ultimine/UltimineTypes.h"
#include "storage/UltimineRepository.h"
#include "ui/UltimineForms.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <string>
#include <string_view>
#include <vector>

namespace sks::ultimine {

enum class UltimineModeParam : int {
    shapeless     = 0,
    small_tunnel  = 1,
    large_tunnel  = 2,
    small_square  = 3,
    mining_tunnel = 4,
    escape_tunnel = 5,
};

struct SetModeParam {
    UltimineModeParam mode{};
};

namespace {

[[nodiscard]] std::string tr(std::string_view key, std::string_view locale) {
    return SksUltimine::getInstance().config().translate(key, locale);
}

[[nodiscard]] std::string fmt1(std::string_view tmpl, std::string const& a) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a));
    } catch (...) {
        return std::string{tmpl};
    }
}

[[nodiscard]] UltimineMode toUltimineMode(UltimineModeParam param) noexcept {
    switch (param) {
    case UltimineModeParam::shapeless:
        return UltimineMode::Shapeless;
    case UltimineModeParam::small_tunnel:
        return UltimineMode::SmallTunnel;
    case UltimineModeParam::large_tunnel:
        return UltimineMode::LargeTunnel;
    case UltimineModeParam::small_square:
        return UltimineMode::SmallSquare;
    case UltimineModeParam::mining_tunnel:
        return UltimineMode::MiningTunnel;
    case UltimineModeParam::escape_tunnel:
        return UltimineMode::EscapeTunnel;
    default:
        return UltimineMode::Shapeless;
    }
}

[[nodiscard]] std::string stateLabel(bool enabled, std::string_view locale) {
    return tr(enabled ? "sks.ultimine.common.state_on" : "sks.ultimine.common.state_off", locale);
}

[[nodiscard]] Player* requirePlayer(CommandOrigin const& origin, CommandOutput& output) {
    auto const locale = origin.getLocaleCode();
    if (origin.getOriginType() != CommandOriginType::Player) {
        output.error(tr("sks.ultimine.common.player_only", locale));
        return nullptr;
    }
    auto* entity = origin.getEntity();
    if (entity == nullptr) {
        output.error(tr("sks.ultimine.common.player_only", locale));
        return nullptr;
    }
    auto* player = static_cast<Player*>(entity);
    if (player->isSimulated()) {
        output.error(tr("sks.ultimine.common.player_only", locale));
        return nullptr;
    }
    return player;
}

} // namespace

void registerUltimineCommand() {
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();
    auto& app       = SksUltimine::getInstance();

    auto& cmd = registrar.getOrCreateCommand(
        "ultimine",
        app.config().translate("sks.ultimine.cmd.desc"),
        CommandPermissionLevel::Any
    );
    cmd.alias("um");

    // /ultimine -> open personal settings form
    cmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        if (!SksUltimine::getInstance().rankBridge().canUse(*player)) {
            output.error(tr("sks.ultimine.common.no_permission", locale));
            return;
        }
        openUltimineMainMenu(*player, false);
    });

    // /ultimine toggle
    cmd.overload().text("toggle").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto&      mod    = SksUltimine::getInstance();
        auto const locale = player->getLocaleCode();
        if (!mod.rankBridge().canUse(*player)) {
            output.error(tr("sks.ultimine.common.no_permission", locale));
            return;
        }
        auto repo = mod.repository();
        if (!repo) {
            return;
        }
        UltimineConfig const     cfg  = mod.config().get();
        std::string const        xuid = player->getXuid();
        PlayerUltiminePref const cur =
            repo->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
        PlayerUltiminePref const next =
            repo->setEnabled(xuid, !cur.enabled, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
        std::string const msg = fmt1(tr("sks.ultimine.cmd.toggle_ok", locale), stateLabel(next.enabled, locale));
        output.success(msg);
        sendUltimineActionBar(*player, msg);
    });

    // /ultimine sneak
    cmd.overload().text("sneak").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto&      mod    = SksUltimine::getInstance();
        auto const locale = player->getLocaleCode();
        if (!mod.rankBridge().canUse(*player)) {
            output.error(tr("sks.ultimine.common.no_permission", locale));
            return;
        }
        auto repo = mod.repository();
        if (!repo) {
            return;
        }
        UltimineConfig const     cfg  = mod.config().get();
        std::string const        xuid = player->getXuid();
        PlayerUltiminePref const cur =
            repo->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
        PlayerUltiminePref const next = repo->setRequireSneak(
            xuid,
            !cur.requireSneak,
            cfg.gameplay.defaultEnabled,
            cfg.gameplay.defaultRequireSneak
        );
        std::string const msg = fmt1(tr("sks.ultimine.cmd.sneak_ok", locale), stateLabel(next.requireSneak, locale));
        output.success(msg);
        sendUltimineActionBar(*player, msg);
    });

    // /ultimine mode (VIEW ONLY - never mutates mode)
    cmd.overload().text("mode").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto&      mod    = SksUltimine::getInstance();
        auto const locale = player->getLocaleCode();
        if (!mod.rankBridge().canUse(*player)) {
            output.error(tr("sks.ultimine.common.no_permission", locale));
            return;
        }
        auto repo = mod.repository();
        if (!repo) {
            return;
        }
        UltimineConfig const     cfg  = mod.config().get();
        std::string const        xuid = player->getXuid();
        PlayerUltiminePref const cur =
            repo->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
        std::string const msg = fmt1(tr("sks.ultimine.cmd.mode_current", locale), localizedModeName(cur.mode, locale));
        output.success(msg);
        sendUltimineActionBar(*player, msg);
    });

    // /ultimine mode <mode>
    cmd.overload<SetModeParam>().text("mode").required("mode").execute([](CommandOrigin const& origin,
                                                                          CommandOutput&       output,
                                                                          SetModeParam const&  params) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto&      mod    = SksUltimine::getInstance();
        auto const locale = player->getLocaleCode();
        if (!mod.rankBridge().canUse(*player)) {
            output.error(tr("sks.ultimine.common.no_permission", locale));
            return;
        }
        UltimineMode const targetMode = toUltimineMode(params.mode);
        if (!mod.rankBridge().canUseMode(*player, targetMode)) {
            output.error(fmt1(tr("sks.ultimine.common.mode_locked", locale), localizedModeName(targetMode, locale)));
            return;
        }
        auto repo = mod.repository();
        if (!repo) {
            return;
        }
        UltimineConfig const cfg = mod.config().get();
        static_cast<void>(
            repo->setMode(player->getXuid(), targetMode, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak)
        );
        std::string const msg = fmt1(tr("sks.ultimine.cmd.mode_set", locale), localizedModeName(targetMode, locale));
        output.success(msg);
        sendUltimineActionBar(*player, msg);
    });

    // /ultimine blocks (player-only admin GUI)
    cmd.overload().text("blocks").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        if (!SksUltimine::getInstance().rankBridge().isAdmin(*player)) {
            output.error(tr("sks.ultimine.common.admin_only", locale));
            return;
        }
        openBlockRulesForm(*player, false);
    });

    // /ultimine reload (allows console and admin players)
    cmd.overload().text("reload").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        if (origin.getOriginType() == CommandOriginType::Player) {
            auto* entity = origin.getEntity();
            auto* player = entity != nullptr ? static_cast<Player*>(entity) : nullptr;
            if (player == nullptr || player->isSimulated()) {
                output.error(tr("sks.ultimine.common.admin_only", locale));
                return;
            }
            if (!SksUltimine::getInstance().rankBridge().isAdmin(*player)) {
                output.error(tr("sks.ultimine.common.admin_only", locale));
                return;
            }
        } else if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
            output.error(tr("sks.ultimine.common.admin_only", locale));
            return;
        }

        std::string              err;
        std::vector<std::string> warnings;
        if (!SksUltimine::getInstance().reloadAll(&err, &warnings)) {
            output.error(fmt1(tr("sks.ultimine.cmd.reload_fail", locale), err));
            return;
        }
        output.success(fmt1(tr("sks.ultimine.cmd.reload_ok", locale), std::to_string(warnings.size())));
    });
}

} // namespace sks::ultimine
