// Seeds pool bots, free bots, hired companions and owned companions with a real-player master with level-fitting
// vendor food (and water for mana users) on login and level-up, and tops them up while they play.
#pragma once

#include <cstdint>

class Player;

namespace TortoiseBots
{
namespace autofood
{

void LoadConfig();
bool Enabled();
void Sync(Player* bot, char const* why);
void TickTopUp(Player* bot);

// The vendor ladder itself, without the switch or the pool/free/hire gate: stocks level-fitting food and (for mana
// users) drink, replaces lower tiers, and tops the stack up to the ration target. Returns the items added. Used by
// the field kit when a companion is provisioned and by `.bot maintenance`. `food` and `drink` choose the lines to
// stock; `replaceStale` false keeps the lower tiers the bot already carries (nothing is destroyed before the new
// stack is stored).
std::uint32_t StockRations(Player* bot, bool onlyWhenLow, char const* why, bool food = true, bool drink = true,
    bool replaceStale = true);

} // namespace autofood
} // namespace TortoiseBots
