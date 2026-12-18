#pragma once

#include "Define.h"

namespace TortoiseBots
{
namespace gear
{
// Source gate for generated pool-bot gear on the Forever host: an item passes when it has a known, ordinary
// source (world/dungeon drop below the configured source tier, vendor, quest, craft) and is not raid, PvP,
// reputation or blacklisted gear. Items with no known source fail (custom/unobtainable rows).
// The index is built once at startup from the world tables. Seasonal and holiday quests are not a source, a holiday
// item is retired, and a quest-only reward carries the lowest quest level that awards it.
void InitGearSourceIndex();
bool SourceGateAllows(uint32 itemId);
// SourceGateAllows plus the quest-only level rule: a reward whose only source is a quest more than a couple of levels
// above the bot is gear the bot's own level could not realistically have earned.
bool SourceGateAllowsAtLevel(uint32 itemId, uint32 botLevel);
// Offer classification for the auction buyer: PvP items (flag, a PvP set sibling, an honor/mark vendor row or a
// battleground-faction requirement) and raid-only gear
// (the source index's only known source is a raid), independent of the source gate's whitelist rules.
bool GearItemIsPvp(uint32 itemId);
bool GearItemIsRaid(uint32 itemId);
} // namespace gear
} // namespace TortoiseBots
