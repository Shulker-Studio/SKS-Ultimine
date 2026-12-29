#include "ui/UltimineForms.h"

#include "bridge/RankBridge.h"
#include "config/BlockRuleRegistry.h"
#include "config/UltimineConfig.h"
#include "mod/SksUltimine.h"
#include "sks/core/Core.h"
#include "sks/core/UiHubService.h"
#include "sks/ui/FormHelper.hpp"
#include "storage/UltimineRepository.h"

#include "ll/api/form/CustomForm.h"
#include "ll/api/service/Bedrock.h"
#include "mc/network/packet/SetTitlePacket.h"
#include "mc/network/packet/SetTitlePacketPayload.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace sks::ultimine {

namespace {

constexpr std::string_view kOwnerMod = "SKS-Ultimine";

constexpr std::array<UltimineMode, 6> kAllModes = {
    UltimineMode::Shapeless,
    UltimineMode::SmallTunnel,
    UltimineMode::LargeTunnel,
    UltimineMode::SmallSquare,
    UltimineMode::MiningTunnel,
    UltimineMode::EscapeTunnel,
};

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

[[nodiscard]] std::string
fmt4(std::string_view tmpl, std::string const& a, std::string const& b, std::string const& c, std::string const& d) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d));
    } catch (...) {
        return std::string{tmpl};
    }
}

[[nodiscard]] std::string fmt5(
    std::string_view   tmpl,
    std::string const& a,
    std::string const& b,
    std::string const& c,
    std::string const& d,
    std::string const& e
) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d, e));
    } catch (...) {
        return std::string{tmpl};
    }
}

[[nodiscard]] std::string trimAscii(std::string_view raw) {
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start])) != 0) {
        ++start;
    }
    size_t end = raw.size();
    while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1])) != 0) {
        --end;
    }
    return std::string{raw.substr(start, end - start)};
}

[[nodiscard]] bool hasAnyWhitespace(std::string_view value) noexcept {
    for (char ch : value) {
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::string joinCsv(std::vector<std::string> const& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            out.append(", ");
        }
        out.append(items[i]);
    }
    return out;
}

[[nodiscard]] std::vector<std::string> parseCsvUnique(std::string_view raw) {
    std::vector<std::string>        result;
    std::unordered_set<std::string> seen;

    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t const comma  = raw.find(',', pos);
        size_t const length = (comma == std::string_view::npos) ? (raw.size() - pos) : (comma - pos);
        std::string  token  = trimAscii(raw.substr(pos, length));
        if (!token.empty() && seen.insert(token).second) {
            result.push_back(std::move(token));
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return result;
}

[[nodiscard]] std::optional<int32_t> parsePositiveInt32(std::string_view raw, int32_t maxVal) noexcept {
    std::string const trimmed = trimAscii(raw);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    int32_t           value = 0;
    char const* const begin = trimmed.data();
    char const* const end   = begin + trimmed.size();
    auto const [ptr, ec]    = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    if (value < 1 || value > maxVal) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::string extractString(ll::form::CustomFormResult const& res, std::string const& name) {
    if (!res.has_value()) {
        return {};
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return {};
    }
    if (auto const* str = std::get_if<std::string>(&it->second); str != nullptr) {
        return *str;
    }
    return {};
}

[[nodiscard]] bool extractBool(ll::form::CustomFormResult const& res, std::string const& name, bool fallback) {
    if (!res.has_value()) {
        return fallback;
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return fallback;
    }
    if (auto const* val = std::get_if<uint64>(&it->second); val != nullptr) {
        return *val != 0;
    }
    if (auto const* d = std::get_if<double>(&it->second); d != nullptr) {
        return *d != 0.0;
    }
    return fallback;
}

[[nodiscard]] size_t extractDropdownIndex(
    ll::form::CustomFormResult const& res,
    std::string const&                name,
    std::vector<std::string> const&   options,
    size_t                            fallbackIndex = 0
) {
    if (!res.has_value() || options.empty()) {
        return fallbackIndex;
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return fallbackIndex;
    }
    if (auto const* str = std::get_if<std::string>(&it->second); str != nullptr) {
        auto const match = std::find(options.begin(), options.end(), *str);
        if (match != options.end()) {
            return static_cast<size_t>(match - options.begin());
        }
        return fallbackIndex;
    }
    if (auto const* val = std::get_if<uint64>(&it->second); val != nullptr) {
        if (*val < options.size()) {
            return static_cast<size_t>(*val);
        }
        return fallbackIndex;
    }
    if (auto const* d = std::get_if<double>(&it->second); d != nullptr) {
        if (std::isfinite(*d) && std::trunc(*d) == *d && *d >= 0.0 && *d < static_cast<double>(options.size())) {
            return static_cast<size_t>(*d);
        }
        return fallbackIndex;
    }
    return fallbackIndex;
}

[[nodiscard]] std::string stateLabel(bool enabled, std::string_view locale) {
    return tr(enabled ? "sks.ultimine.common.state_on" : "sks.ultimine.common.state_off", locale);
}

[[nodiscard]] std::string destroyModeLabel(DestroyMode mode, std::string_view locale) {
    if (mode == DestroyMode::Cube26) {
        return tr("sks.ultimine.ui.block_edit.destroy_mode.cube26", locale);
    }
    return tr("sks.ultimine.ui.block_edit.destroy_mode.face6", locale);
}

[[nodiscard]] std::string silkTouchModeLabel(SilkTouchMode mode, std::string_view locale) {
    switch (mode) {
    case SilkTouchMode::Forbid:
        return tr("sks.ultimine.ui.block_edit.silk_touch.forbid", locale);
    case SilkTouchMode::Need:
        return tr("sks.ultimine.ui.block_edit.silk_touch.need", locale);
    case SilkTouchMode::Unlimited:
    default:
        return tr("sks.ultimine.ui.block_edit.silk_touch.unlimited", locale);
    }
}

void pushMainMenuNav(std::weak_ptr<UltimineRepository> weakRepo, std::string_view xuid, bool showBack) {
    sks::core::uiHub().pushNav(kOwnerMod, xuid, [weakRepo = std::move(weakRepo), showBack](std::string_view px) {
        try {
            if (!weakRepo.lock()) {
                return;
            }
            if (auto* p = findOnlinePlayerByXuid(px); p != nullptr) {
                openUltimineMainMenu(*p, showBack);
            }
        } catch (...) {}
    });
}

} // namespace

void sendUltimineActionBar(Player const& player, std::string_view text) noexcept {
    try {
        SetTitlePacket pkt{
            SetTitlePacketPayload::TitleType::Actionbar,
            std::string{text},
            std::optional<std::string>{}
        };
        player.sendNetworkPacket(pkt);
    } catch (...) {}
}

Player* findOnlinePlayerByXuid(std::string_view xuid) noexcept {
    if (xuid.empty()) {
        return nullptr;
    }
    try {
        auto level = ll::service::getLevel();
        if (!level) {
            return nullptr;
        }
        return level->findPlayer([xuid](Player const& candidate) {
            return !candidate.isSimulated() && candidate.getXuid() == xuid;
        });
    } catch (...) {
        return nullptr;
    }
}

std::string localizedModeName(UltimineMode mode, std::string_view locale) {
    switch (mode) {
    case UltimineMode::Shapeless:
        return tr("sks.ultimine.mode.shapeless", locale);
    case UltimineMode::SmallTunnel:
        return tr("sks.ultimine.mode.small_tunnel", locale);
    case UltimineMode::LargeTunnel:
        return tr("sks.ultimine.mode.large_tunnel", locale);
    case UltimineMode::SmallSquare:
        return tr("sks.ultimine.mode.small_square", locale);
    case UltimineMode::MiningTunnel:
        return tr("sks.ultimine.mode.mining_tunnel", locale);
    case UltimineMode::EscapeTunnel:
        return tr("sks.ultimine.mode.escape_tunnel", locale);
    default:
        return tr("sks.ultimine.mode.shapeless", locale);
    }
}

std::string localizedAbortReason(UltimineAbortReason reason, std::string_view locale) {
    switch (reason) {
    case UltimineAbortReason::Completed:
        return tr("sks.ultimine.abort.completed", locale);
    case UltimineAbortReason::PlayerOfflineOrDead:
        return tr("sks.ultimine.abort.player_offline_or_dead", locale);
    case UltimineAbortReason::DimensionChanged:
        return tr("sks.ultimine.abort.dimension_changed", locale);
    case UltimineAbortReason::NotSurvival:
        return tr("sks.ultimine.abort.not_survival", locale);
    case UltimineAbortReason::ToolOrSlotChanged:
        return tr("sks.ultimine.abort.tool_or_slot_changed", locale);
    case UltimineAbortReason::DurabilityReserveHit:
        return tr("sks.ultimine.abort.durability_reserve_hit", locale);
    case UltimineAbortReason::LowHunger:
        return tr("sks.ultimine.abort.low_hunger", locale);
    case UltimineAbortReason::CancelledByPlugin:
        return tr("sks.ultimine.abort.cancelled_by_plugin", locale);
    case UltimineAbortReason::Shutdown:
        return tr("sks.ultimine.abort.shutdown", locale);
    default:
        return tr("sks.ultimine.abort.completed", locale);
    }
}

void openUltimineMainMenu(Player& player, bool showBack) {
    auto& app  = SksUltimine::getInstance();
    auto  repo = app.repository();
    if (!repo) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const xuid   = player.getXuid();
    if (!app.rankBridge().canUse(player)) {
        player.sendMessage(tr("sks.ultimine.common.no_permission", locale));
        return;
    }

    UltimineConfig const     cfg = app.config().get();
    PlayerUltiminePref const pref =
        repo->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);
    int const         maxBlocks  = app.rankBridge().getMaxBlocks(xuid);
    int const         cooldown   = app.rankBridge().getCooldownSeconds(xuid);
    std::string const enabledStr = stateLabel(pref.enabled, locale);
    std::string const sneakStr   = stateLabel(pref.requireSneak, locale);
    std::string const modeStr    = localizedModeName(pref.mode, locale);

    std::string const content = fmt5(
        tr("sks.ultimine.ui.main.content", locale),
        enabledStr,
        sneakStr,
        modeStr,
        std::to_string(maxBlocks),
        std::to_string(cooldown)
    );

    sks::ui::PagedSimpleForm form{"sks.ultimine.main", tr("sks.ultimine.ui.main.title", locale), content};
    form.setPrevLabel(tr("sks.ultimine.common.prev", locale))
        .setNextLabel(tr("sks.ultimine.common.next", locale))
        .setBackLabel(tr("sks.ultimine.common.back", locale))
        .setShowBack(showBack);

    std::weak_ptr<UltimineRepository> weakRepo = repo;

    form.addItem(fmt1(tr("sks.ultimine.ui.main.btn_toggle", locale), enabledStr), [weakRepo, showBack](Player& p) {
        try {
            auto const lockedRepo = weakRepo.lock();
            if (!lockedRepo) {
                return;
            }
            auto&      mod = SksUltimine::getInstance();
            auto const loc = p.getLocaleCode();
            auto const px  = p.getXuid();
            if (!mod.rankBridge().canUse(p)) {
                p.sendMessage(tr("sks.ultimine.common.no_permission", loc));
                return;
            }
            UltimineConfig const     c = mod.config().get();
            PlayerUltiminePref const cur =
                lockedRepo->getOrDefault(px, c.gameplay.defaultEnabled, c.gameplay.defaultRequireSneak);
            PlayerUltiminePref const next =
                lockedRepo->setEnabled(px, !cur.enabled, c.gameplay.defaultEnabled, c.gameplay.defaultRequireSneak);
            std::string const msg = fmt1(tr("sks.ultimine.cmd.toggle_ok", loc), stateLabel(next.enabled, loc));
            sendUltimineActionBar(p, msg);
            openUltimineMainMenu(p, showBack);
        } catch (...) {}
    });

    form.addItem(fmt1(tr("sks.ultimine.ui.main.btn_sneak", locale), sneakStr), [weakRepo, showBack](Player& p) {
        try {
            auto const lockedRepo = weakRepo.lock();
            if (!lockedRepo) {
                return;
            }
            auto&      mod = SksUltimine::getInstance();
            auto const loc = p.getLocaleCode();
            auto const px  = p.getXuid();
            if (!mod.rankBridge().canUse(p)) {
                p.sendMessage(tr("sks.ultimine.common.no_permission", loc));
                return;
            }
            UltimineConfig const     c = mod.config().get();
            PlayerUltiminePref const cur =
                lockedRepo->getOrDefault(px, c.gameplay.defaultEnabled, c.gameplay.defaultRequireSneak);
            PlayerUltiminePref const next =
                lockedRepo
                    ->setRequireSneak(px, !cur.requireSneak, c.gameplay.defaultEnabled, c.gameplay.defaultRequireSneak);
            std::string const msg = fmt1(tr("sks.ultimine.cmd.sneak_ok", loc), stateLabel(next.requireSneak, loc));
            sendUltimineActionBar(p, msg);
            openUltimineMainMenu(p, showBack);
        } catch (...) {}
    });

    form.addItem(fmt1(tr("sks.ultimine.ui.main.btn_mode", locale), modeStr), [weakRepo, showBack](Player& p) {
        try {
            if (!weakRepo.lock()) {
                return;
            }
            pushMainMenuNav(weakRepo, p.getXuid(), showBack);
            openModeSelectForm(p, true);
        } catch (...) {}
    });

    if (app.rankBridge().isAdmin(player)) {
        form.addItem(tr("sks.ultimine.ui.main.btn_blocks", locale), [weakRepo, showBack](Player& p) {
            try {
                if (!weakRepo.lock()) {
                    return;
                }
                if (!SksUltimine::getInstance().rankBridge().isAdmin(p)) {
                    p.sendMessage(tr("sks.ultimine.common.admin_only", p.getLocaleCode()));
                    return;
                }
                pushMainMenuNav(weakRepo, p.getXuid(), showBack);
                openBlockRulesForm(p, true);
            } catch (...) {}
        });
    }

    form.sendTo(player);
}

void openModeSelectForm(Player& player, bool showBack) {
    auto& app  = SksUltimine::getInstance();
    auto  repo = app.repository();
    if (!repo) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const xuid   = player.getXuid();
    if (!app.rankBridge().canUse(player)) {
        player.sendMessage(tr("sks.ultimine.common.no_permission", locale));
        return;
    }

    UltimineConfig const     cfg = app.config().get();
    PlayerUltiminePref const pref =
        repo->getOrDefault(xuid, cfg.gameplay.defaultEnabled, cfg.gameplay.defaultRequireSneak);

    std::string const content = fmt1(tr("sks.ultimine.ui.modes.content", locale), localizedModeName(pref.mode, locale));

    sks::ui::PagedSimpleForm form{"sks.ultimine.modes", tr("sks.ultimine.ui.modes.title", locale), content};
    form.setPrevLabel(tr("sks.ultimine.common.prev", locale))
        .setNextLabel(tr("sks.ultimine.common.next", locale))
        .setBackLabel(tr("sks.ultimine.common.back", locale))
        .setShowBack(showBack);

    std::weak_ptr<UltimineRepository> weakRepo = repo;
    for (UltimineMode mode : kAllModes) {
        std::string label = localizedModeName(mode, locale);
        if (mode == pref.mode) {
            label.append(tr("sks.ultimine.ui.modes.tag_current", locale));
        }
        if (!app.rankBridge().canUseMode(player, mode)) {
            label.append(tr("sks.ultimine.ui.modes.tag_locked", locale));
        }

        form.addItem(std::move(label), [weakRepo, mode](Player& p) {
            try {
                auto const lockedRepo = weakRepo.lock();
                if (!lockedRepo) {
                    return;
                }
                auto&      mod = SksUltimine::getInstance();
                auto const loc = p.getLocaleCode();
                auto const px  = p.getXuid();
                if (!mod.rankBridge().canUse(p)) {
                    p.sendMessage(tr("sks.ultimine.common.no_permission", loc));
                    return;
                }
                if (!mod.rankBridge().canUseMode(p, mode)) {
                    std::string const denied =
                        fmt1(tr("sks.ultimine.common.mode_locked", loc), localizedModeName(mode, loc));
                    p.sendMessage(denied);
                    sendUltimineActionBar(p, denied);
                    return;
                }
                UltimineConfig const c = mod.config().get();
                static_cast<void>(
                    lockedRepo->setMode(px, mode, c.gameplay.defaultEnabled, c.gameplay.defaultRequireSneak)
                );
                std::string const msg = fmt1(tr("sks.ultimine.cmd.mode_set", loc), localizedModeName(mode, loc));
                p.sendMessage(msg);
                sendUltimineActionBar(p, msg);
            } catch (...) {}
        });
    }

    form.sendTo(player);
}

void openBlockRulesForm(Player& player, bool showBack) {
    auto& app  = SksUltimine::getInstance();
    auto  repo = app.repository();
    if (!repo) {
        return;
    }

    auto const locale = player.getLocaleCode();
    if (!app.rankBridge().isAdmin(player)) {
        player.sendMessage(tr("sks.ultimine.common.admin_only", locale));
        return;
    }

    auto const        allRules = app.blockRules().rules();
    std::string const content  = fmt1(tr("sks.ultimine.ui.blocks.content", locale), std::to_string(allRules.size()));

    sks::ui::PagedSimpleForm form{"sks.ultimine.blocks", tr("sks.ultimine.ui.blocks.title", locale), content};
    form.setPrevLabel(tr("sks.ultimine.common.prev", locale))
        .setNextLabel(tr("sks.ultimine.common.next", locale))
        .setBackLabel(tr("sks.ultimine.common.back", locale))
        .setShowBack(showBack);

    std::weak_ptr<UltimineRepository> weakRepo = repo;
    form.addItem(tr("sks.ultimine.ui.blocks.btn_add", locale), [weakRepo, showBack](Player& p) {
        try {
            if (!weakRepo.lock()) {
                return;
            }
            if (!SksUltimine::getInstance().rankBridge().isAdmin(p)) {
                p.sendMessage(tr("sks.ultimine.common.admin_only", p.getLocaleCode()));
                return;
            }
            openBlockRuleEditForm(p, {}, true, showBack);
        } catch (...) {}
    });

    for (auto const& [blockId, rule] : allRules) {
        std::string const itemLabel = fmt4(
            tr("sks.ultimine.ui.blocks.item", locale),
            blockId,
            std::to_string(rule.limit),
            destroyModeLabel(rule.destroyMode, locale),
            silkTouchModeLabel(rule.silkTouchMode, locale)
        );
        form.addItem(itemLabel, [weakRepo, showBack, blockId](Player& p) {
            try {
                if (!weakRepo.lock()) {
                    return;
                }
                if (!SksUltimine::getInstance().rankBridge().isAdmin(p)) {
                    p.sendMessage(tr("sks.ultimine.common.admin_only", p.getLocaleCode()));
                    return;
                }
                openBlockRuleEditForm(p, blockId, false, showBack);
            } catch (...) {}
        });
    }

    form.sendTo(player);
}

void openBlockRuleEditForm(Player& player, std::string blockId, bool isNew, bool showBack) {
    auto& app  = SksUltimine::getInstance();
    auto  repo = app.repository();
    if (!repo) {
        return;
    }

    auto const locale = player.getLocaleCode();
    if (!app.rankBridge().isAdmin(player)) {
        player.sendMessage(tr("sks.ultimine.common.admin_only", locale));
        return;
    }

    UltimineConfig const cfg       = app.config().get();
    int32_t const        safetyCap = std::max(1, cfg.limits.safetyCap);

    BlockRuleConfig existing{};
    if (!isNew) {
        if (auto found = app.blockRules().findRule(blockId); found.has_value()) {
            existing = *found;
        }
    }

    std::string const    rawTitle = isNew ? tr("sks.ultimine.ui.block_edit.title_new", locale)
                                          : fmt1(tr("sks.ultimine.ui.block_edit.title_edit", locale), blockId);
    ll::form::CustomForm form{sks::ui::formatTitle("sks.ultimine.block_edit", rawTitle)};

    form.appendInput(
        "block_id",
        tr("sks.ultimine.ui.block_edit.block_id.label", locale),
        tr("sks.ultimine.ui.block_edit.block_id.placeholder", locale),
        isNew ? std::string{} : blockId
    );
    form.appendInput(
        "limit",
        fmt1(tr("sks.ultimine.ui.block_edit.limit.label", locale), std::to_string(safetyCap)),
        tr("sks.ultimine.ui.block_edit.limit.placeholder", locale),
        std::to_string(std::clamp(existing.limit, 1, safetyCap))
    );
    std::vector<std::string> destroyOptions = {
        tr("sks.ultimine.ui.block_edit.destroy_mode.face6", locale),
        tr("sks.ultimine.ui.block_edit.destroy_mode.cube26", locale),
    };
    size_t const initialDestroyIdx = existing.destroyMode == DestroyMode::Cube26 ? 1 : 0;

    std::vector<std::string> silkOptions = {
        tr("sks.ultimine.ui.block_edit.silk_touch.unlimited", locale),
        tr("sks.ultimine.ui.block_edit.silk_touch.forbid", locale),
        tr("sks.ultimine.ui.block_edit.silk_touch.need", locale),
    };
    size_t const initialSilkIdx =
        static_cast<size_t>(existing.silkTouchMode) <= 2 ? static_cast<size_t>(existing.silkTouchMode) : 0;

    form.appendDropdown(
        "destroy_mode",
        tr("sks.ultimine.ui.block_edit.destroy_mode.label", locale),
        destroyOptions,
        initialDestroyIdx
    );
    form.appendDropdown(
        "silk_touch_mode",
        tr("sks.ultimine.ui.block_edit.silk_touch.label", locale),
        silkOptions,
        initialSilkIdx
    );
    form.appendInput(
        "tools",
        tr("sks.ultimine.ui.block_edit.tools.label", locale),
        tr("sks.ultimine.ui.block_edit.tools.placeholder", locale),
        joinCsv(existing.tools)
    );
    form.appendInput(
        "similar_block",
        tr("sks.ultimine.ui.block_edit.similar.label", locale),
        tr("sks.ultimine.ui.block_edit.similar.placeholder", locale),
        joinCsv(existing.similarBlock)
    );
    if (!isNew) {
        form.appendToggle("delete_rule", tr("sks.ultimine.ui.block_edit.delete.label", locale), false);
    }

    std::weak_ptr<UltimineRepository> weakRepo = repo;
    form.sendTo(
        player,
        [weakRepo,
         oldBlockId = std::move(blockId),
         isNew,
         showBack,
         destroyOptions = std::move(destroyOptions),
         silkOptions    = std::move(silkOptions),
         initialDestroyIdx,
         initialSilkIdx](Player& p, ll::form::CustomFormResult const& result, ll::form::FormCancelReason reason) {
            try {
                if (reason.has_value() || !result.has_value()) {
                    return;
                }
                if (!weakRepo.lock()) {
                    return;
                }
                auto&      mod = SksUltimine::getInstance();
                auto const loc = p.getLocaleCode();
                if (!mod.rankBridge().isAdmin(p)) {
                    p.sendMessage(tr("sks.ultimine.common.admin_only", loc));
                    return;
                }

                auto const blocksPath = mod.getSelf().getConfigDir() / "blocks.json";
                auto&      registry   = mod.blockRules();

                if (!isNew && extractBool(result, "delete_rule", false)) {
                    auto const backup = registry.findRule(oldBlockId);
                    if (!backup.has_value()) {
                        p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.delete_not_found", loc), oldBlockId));
                        openBlockRulesForm(p, showBack);
                        return;
                    }
                    static_cast<void>(registry.removeRule(oldBlockId));
                    std::string err;
                    if (!registry.saveAtomic(blocksPath, err)) {
                        registry.upsertRule(oldBlockId, *backup);
                        p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.err_save", loc), err));
                    } else {
                        p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.deleted", loc), oldBlockId));
                    }
                    openBlockRulesForm(p, showBack);
                    return;
                }

                std::string const newBlockId = trimAscii(extractString(result, "block_id"));
                if (newBlockId.empty() || hasAnyWhitespace(newBlockId)) {
                    p.sendMessage(tr("sks.ultimine.ui.block_edit.err_block_id", loc));
                    openBlockRulesForm(p, showBack);
                    return;
                }

                int32_t const cap       = std::max(1, mod.config().get().limits.safetyCap);
                auto const    parsedLim = parsePositiveInt32(extractString(result, "limit"), cap);
                if (!parsedLim.has_value()) {
                    p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.err_limit", loc), std::to_string(cap)));
                    openBlockRulesForm(p, showBack);
                    return;
                }

                size_t const destroyIdx =
                    extractDropdownIndex(result, "destroy_mode", destroyOptions, initialDestroyIdx);
                size_t const silkIdx = extractDropdownIndex(result, "silk_touch_mode", silkOptions, initialSilkIdx);

                BlockRuleConfig updated{};
                updated.limit         = *parsedLim;
                updated.destroyMode   = destroyIdx == 1 ? DestroyMode::Cube26 : DestroyMode::Face6;
                updated.silkTouchMode = silkIdx == 1 ? SilkTouchMode::Forbid
                                      : silkIdx == 2 ? SilkTouchMode::Need
                                                     : SilkTouchMode::Unlimited;
                updated.tools         = parseCsvUnique(extractString(result, "tools"));
                updated.similarBlock  = parseCsvUnique(extractString(result, "similar_block"));

                auto const prevNew = registry.findRule(newBlockId);
                auto const prevOld = (!isNew && newBlockId != oldBlockId) ? registry.findRule(oldBlockId)
                                                                          : std::optional<BlockRuleConfig>{};

                registry.upsertRule(newBlockId, std::move(updated));
                if (!isNew && newBlockId != oldBlockId) {
                    static_cast<void>(registry.removeRule(oldBlockId));
                }

                std::string err;
                if (!registry.saveAtomic(blocksPath, err)) {
                    if (prevNew.has_value()) {
                        registry.upsertRule(newBlockId, *prevNew);
                    } else {
                        static_cast<void>(registry.removeRule(newBlockId));
                    }
                    if (prevOld.has_value()) {
                        registry.upsertRule(oldBlockId, *prevOld);
                    }
                    p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.err_save", loc), err));
                } else {
                    p.sendMessage(fmt1(tr("sks.ultimine.ui.block_edit.saved", loc), newBlockId));
                }

                openBlockRulesForm(p, showBack);
            } catch (...) {}
        }
    );
}

} // namespace sks::ultimine
