#pragma once

#include "sks/ultimine/UltimineTypes.h"

#include <string>
#include <string_view>

class Player;

namespace sks::ultimine {

void                      sendUltimineActionBar(Player const& player, std::string_view text) noexcept;
[[nodiscard]] Player*     findOnlinePlayerByXuid(std::string_view xuid) noexcept;
[[nodiscard]] std::string localizedModeName(UltimineMode mode, std::string_view locale);
[[nodiscard]] std::string localizedAbortReason(UltimineAbortReason reason, std::string_view locale);

void openUltimineMainMenu(Player& player, bool showBack = true);
void openModeSelectForm(Player& player, bool showBack = true);
void openBlockRulesForm(Player& player, bool showBack = true);
void openBlockRuleEditForm(Player& player, std::string blockId, bool isNew, bool showBack = true);

} // namespace sks::ultimine
