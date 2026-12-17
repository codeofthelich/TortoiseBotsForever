#pragma once

class Player;
class PlayerbotAI;

namespace TortoiseBots
{
namespace autocc
{
// Shared auto CC default rule: used after the factory kit, after the saved
// strategy snapshot is replayed, and when the bot's master or group changes.
// It adds the default "auto cc" when AutoCcDefaultEnabled says so and the
// combat engine holds neither marker, and takes a default one back out when
// the default no longer applies. "auto cc off" is the player's explicit off.
void ApplyAutoCcDefault(Player* bot, PlayerbotAI* ai);
}
}
