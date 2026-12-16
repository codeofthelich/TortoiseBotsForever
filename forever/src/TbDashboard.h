#pragma once

#include "Define.h"
#include <string>

class Creature;
class Item;
class SpellInfo;
class Unit;
class Player;

// Feeds the TortoiseBots dashboard (tools/observability) on ForeverCore in the dashboard's own datagram format, over UDP:
// HEARTBEAT + BOT_BATCH (the roster), BOT_APPEARANCE (saved looks), SERVER_INFO, BOT_EVENTS and the BOT_DEATH / STUCK anomalies. Runs on the world thread.
namespace TortoiseBots::Dashboard
{
void LoadConfig();
void Update(uint32 diff);
// The item table the dashboard reads instead of world.item_template (ForeverCore keeps items in the DB2 stores).
void WriteItemsFile();

void OnKill(Player* killer, Creature* killed);
void OnKilledByCreature(Creature* killer, Player* killed);
void OnQuestStatusChange(Player* player, uint32 questId);
void OnLootItem(Player* player, Item* item);
void OnMoneyChanged(Player* player, int64 amount);
void OnDamage(Unit* attacker, Unit* victim, uint32 damage, SpellInfo const* spell);
void OnHealOutcome(Unit* healer, uint32 raw, uint32 effective);
void OnSpellCast(Player* player, SpellInfo const* spell);
// The engine's bot_events rows (vendor, trainer, repair, auction, mail, revives, PvP, ...), filtered to the dashboard's activity feed.
void OnBotActivity(std::string const& event, std::string const& info1, std::string const& info2, Player* bot, uint32 targetLevel);
// The engine reports each failed action here; five failures of one action within 2 s become an ACTION_LOOP anomaly.
void OnActionFailed(Player* bot, std::string const& actionName, std::string const& targetName, std::string const& strategy);
}
