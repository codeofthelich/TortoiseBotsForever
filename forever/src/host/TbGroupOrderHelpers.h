// ForeverCore side of the both-core helpers and names of slice 3 (group fight on orders: threat/tank, pull, orders).
// Owned by the slice-3 porting worker: no other package edits this file. Turtle side: ai/cmangos-compat-s3.h.
// Notes: forever/docs/SLICE3-P-NOTES.md (every helper below, with the file:line of the core call it makes).
#pragma once

#include <shared_mutex>

// ===============================================================================================================
// THREAT AND TANK (ThreatStrategy.cpp)
// Already there and reused (no second helper): GuidKeyCompat (the one uint64 key of a guid, TbCompat_Unit.h:396: the `uint64`-keyed log
// tables and the seek-cycle snapshot of ThreatStrategy.cpp), CurrentThreatVictimCompat, ForEachThreatenerCompat and
// ForEachThreatenerThreatCompat (slice 1). The `getThreat` spelling is the shim's `#define getThreat GetThreat` (forever-compat-shim.h:148).
//
// THREAT CALLS OF THIS PACKAGE: every one is a pure READ of the core's ThreatManager (the engine runs on the world thread before the maps
// update, World.cpp:2526-2536, and must not change the core's own choice of victim). See SLICE3-P-NOTES.md section 3 for the table.
// ===============================================================================================================

// The flat threat a spell adds on top of its damage or healing (the spell threat table). T `SpellThreatEntry::threat` (SpellMgr.h:108,
// uint16, the `spell_threat` row's flat value); F `SpellThreatEntry::flatMod` (SpellMgr.h:366, int32, "flat threat-value for this Spell",
// the same row). Only the field name and the sign range differ: the ThreatCap interrupt rule adds it to the bot's own threat as a float.
template <class ThreatEntry>
inline float SpellFlatThreatCompat(ThreatEntry const& entry) { return static_cast<float>(entry.flatMod); }

// A visual the `debug threat` strategy plays on the bot to show its threat band (high / medium). T `Unit::SendPlaySpellVisual(id)`
// (Unit.cpp:11625: SMSG_PLAY_SPELL_VISUAL, the unit's guid + a SpellVisualKit.dbc index of the 1.12 client). F's
// `SendPlaySpellVisual(target, ...)` (Unit.cpp:13303) names a spell visual id of the new client and a target;
// `SendPlaySpellVisualKit(id, type, duration)` (Unit.cpp:13340) is the packet of the same shape, a kit id for this unit, so it takes
// T's kit numbers. A number the 1.60 client does not know draws nothing, as before (a debug aid; the bot does less, never more).
inline void DebugSpellVisualCompat(Unit* unit, uint32 kitId) { unit->SendPlaySpellVisualKit(kitId, 0, 0); }

// ===============================================================================================================
// PULL (PullTriggers.cpp)
// ===============================================================================================================

// The online player whose guid key (GuidKeyCompat) is `key`; null when there is none. T: the key IS the guid (GetRawValue), so the
// lookup is the original `sObjectMgr.GetPlayer(ObjectGuid(key))`. F: the key is a hash of the 128-bit guid and cannot be turned back
// into a guid (TbCompat_Unit.h:391-395), so the online players are walked and the one with that key is returned, under the container's
// own shared lock (ObjectAccessor.h:84-91: "when using this, you must use the hashmapholder's lock"). Only reached while an engage
// window runs (`PullHoldExpiredTrigger`, PullTriggers.cpp:182), which is opened by the command layer (commands/Action.cpp:1519), not
// in this slice: one scan per tick per held bot at most. Same player, same answer as T (in the world, else null).
inline Player* PlayerOfGuidKeyCompat(uint64 key)
{
    if (!key)
        return nullptr;
    std::shared_lock<std::shared_mutex> lock(*HashMapHolder<Player>::GetLock());
    for (auto const& entry : ObjectAccessor::GetPlayers())
    {
        Player* player = entry.second;
        if (player && player->IsInWorld() && GuidKeyCompat(entry.first) == key)
            return player;
    }
    return nullptr;
}

// ===============================================================================================================
// MASTER (PlayerbotAI.cpp, the master adoption step of DoNextAction)
// ===============================================================================================================

// Does a commanded bot (BotCommands::IsInCommandedGroup) keep the master it was bound to instead of adopting the group leader? F: yes. The commander of
// a console or GM-less setup is a bot session, which HasActivePlayerMaster() does not count, so the adoption step (PlayerbotAI.cpp: `!master ||
// !HasActivePlayerMaster()`) runs and, for a leader that is a bot, hands the master over to the leader (M package, live: four of five bots of the party
// led by the tank lost the commander on the first tick). The strip rule is already skipped for a commanded bot; the adoption must be too.
// "Different answer": T keeps the original expression (always false here), so Turtle behaviour is unchanged.
inline bool CommandedBotKeepsMasterCompat(bool commanded) { return commanded; }

// L1 (package L): the unit a bot follows and measures "distance to master" from (the value `master target`, which `follow target` reads).
// T: GetGroupMaster(), which is the group LEADER when no real player is in the group. For a COMMANDED bot (bound by `.tb master`, the commander
// stands outside the party and is a bot session or a GM player) the leader is the tank, so the tank followed itself and nobody walked to the
// commander (M package, observation b). F: a commanded bot follows its master, the commander, when the commander is in the world on the bot's
// map; otherwise the original answer (the group master). The bot walks to a player that it already treats as its master (BindBotMaster).
namespace TortoiseBots { namespace BotCommands { bool IsInCommandedGroup(Player* bot); } }
template <class AI>
inline Unit* MasterTargetCompat(AI* ai)
{
    Player* const bot = ai->GetBot();
    if (bot && TortoiseBots::BotCommands::IsInCommandedGroup(bot))
    {
        Player* const commander = ai->GetMaster();
        if (commander && commander != bot && commander->IsInWorld() && commander->GetMapId() == bot->GetMapId())
            return commander;
    }
    return ai->GetGroupMaster();
}

// Does the landing of a BODY pull (the `reach pull` branch of PullAction) restamp the held party bots' clock, so a lead-keyed hold counts as landed?
// F: yes, for a bot of a commanded party (the host's `pull` order places that hold); every other pull is as it was. T: never (ai/cmangos-compat-s3.h).
template <class B>
inline bool BodyPullRestampCompat(B* bot) { return bot && TortoiseBots::BotCommands::IsInCommandedGroup(bot); }

// The items a keyword like `food` / `drink` resolves to in the bags, as the ids `UseAction::Execute` uses (the first is the item, a SECOND one is the item
// it is used ON). F: only the FIRST: a bot with two stacks of the same bread (or two kinds of food) otherwise asked to use the bread ON the bread, which the
// core refuses (package N, N9: `A:food - FAILED` for a tank with two stacks, one stack worked). Turtle: every stack (ai/cmangos-compat-s3.h).
template <class Items, class ItemIds>
inline void AppendInventoryUseItemsCompat(ItemIds& ids, Items const& inventoryItems)
{
    for (auto* inventoryItem : inventoryItems)
        if (inventoryItem)
        {
            ids.push_back(inventoryItem->GetEntry());
            return;
        }
}
