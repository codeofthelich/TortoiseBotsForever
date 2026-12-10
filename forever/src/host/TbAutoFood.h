// Seeds pool bots, free bots and hired companions with level-fitting vendor food (and water for mana users) on
// login and level-up, and tops a hire up while it plays.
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
// the field kit when a companion is provisioned and by `.bot maintenance`.
std::uint32_t StockRations(Player* bot, bool onlyWhenLow, char const* why);

} // namespace autofood
} // namespace TortoiseBots
