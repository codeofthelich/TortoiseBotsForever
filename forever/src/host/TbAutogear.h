#pragma once

#include <cstdint>
#include <string_view>

class Player;

namespace TortoiseBots
{
namespace player { struct OwnerScope; }
namespace autogear
{

bool IsEnabled();
bool HandleBotAutogear(Player* caller, bool callerGm, player::OwnerScope const& scope, std::string_view tail);
// `.bot regear <bot|all>`: a fresh varied draw over the companion's kit, with the same strength guards.
bool HandleBotRegear(Player* caller, bool callerGm, player::OwnerScope const& scope, std::string_view tail);
// An explicit spec or talent change refits the mode the bot was last geared in (see GearRefitPolicy). Safe to call from
// a command path: a bot with no record, or one that is dead or in combat, is left alone.
void RefitRecordedGearMode(Player* bot);
void AddScripts();

} // namespace autogear
} // namespace TortoiseBots
