#pragma once
#include "playerbot/strategy/Trigger.h"
#include "playerbot/policy/travel/LongStuckRescuePolicy.h"
#include "../../runtime/PlayerbotAIStorage.h" // Headless storage shim
#include "playerbot/strategy/actions/CombatStuckGiveUp.h"
#include "playerbot/policy/combat/CombatStuckPolicy.h"
#include "playerbot/policy/combat/TrainingDummyPolicy.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "Unit.h"
#include "Map.h"
#include "MMapManager.h"

namespace ai
{
    template< typename... Args >
    std::string string_sprintf(const char* format, Args... args) {
        int length = std::snprintf(nullptr, 0, format, args...);
        assert(length >= 0);

        char* buf = new char[length + 1];
        std::snprintf(buf, length + 1, format, args...);

        std::string str(buf);
        delete[] buf;
        return str;
    }

    class MoveStuckTrigger : public Trigger
    {
    public:
        MoveStuckTrigger(PlayerbotAI* ai) : Trigger(ai, "move stuck", 5) {}

        virtual bool IsActive() override
        {
            if (ai->HasActivePlayerMaster())
                return false;

            // A human group master has no PlayerbotAI entry, so the bot-AI lookup
            // below cannot see it: exempt a real-player group master directly.
            // Covers a bot grouped with a human while its own master binding is
            // transient (relogin window) or the bot itself leads the party.
            if (Player* groupMaster = ai->GetGroupMaster())
            {
                if (ai->IsRealPlayer(groupMaster))
                    return false;
                if (PlayerbotAI* masterAi = PlayerbotAIStorage::Instance().GetAI(groupMaster))
                    if (masterAi->HasActivePlayerMaster())
                        return false;
            }

            if (!ai->AllowActivity(ALL_ACTIVITY))
            {
                RESET_AI_VALUE(WorldPosition, "current position");
                return false;
            }

            // Stays true for up to 10 min after the bot last moved little, and
            // every 5 s poll ran a full reset that stops movement and clears the
            // target - so a flagged bot was halted again seconds after it set
            // off and never escaped the flag (196 of 2000 live bots stalled 75%+
            // of the time, 79 of them in this loop, 2026-10-09). mod-playerbots
            // maps "move stuck" to an unregistered "reset" action, a no-op.
            // One reset, then two minutes to walk away.
            if (time(0) - AI_VALUE2(time_t, "manual time", "move stuck reset at") < 2 * MINUTE)
                return false;

            WorldPosition botPos(bot);

            uint32 timeSinceLastMove = AI_VALUE2(uint32, "time since last change", "current position");

            if(timeSinceLastMove > 5 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Position did not change for " + std::to_string(timeSinceLastMove) + " seconds.", "debug stuck");

                return true;
            }

            uint32 distanceMoved = AI_VALUE2(uint32, "distance moved since", 10 * MINUTE);

            if (distanceMoved > 0 && distanceMoved < 50.0f)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Only moved " + std::to_string(distanceMoved) + " yards in the last 10 minutes.", "debug stuck");

                return true;
            }

            return false;
        }
    };

    class MoveLongStuckTrigger : public Trigger
    {
    public:
        MoveLongStuckTrigger(PlayerbotAI* ai) : Trigger(ai, "move long stuck", 5) {}

        virtual bool IsActive() override
        {
            if (ai->HasActivePlayerMaster())
                return false;

            // See MoveStuckTrigger: a human group master has no PlayerbotAI entry.
            if (Player* groupMaster = ai->GetGroupMaster())
            {
                if (ai->IsRealPlayer(groupMaster))
                    return false;
                if (PlayerbotAI* masterAi = PlayerbotAIStorage::Instance().GetAI(groupMaster))
                    if (masterAi->HasActivePlayerMaster())
                        return false;
            }

            // The rescue this trigger starts leaves the map: inside a dungeon or raid the party's
            // run owns a LIVING bot's place, so a still bot there is not "long stuck". Dead bots
            // keep the trigger: DeadStrategy routes it to the repop that recovers them.
            if (bot && bot->IsAlive() && !StuckRescueMayRelocate(bot->GetMap() && bot->GetMap()->Instanceable()))
                return false;

            if (!ai->AllowActivity(ALL_ACTIVITY))
            {
                RESET_AI_VALUE(WorldPosition, "current position");
                RESET_AI_VALUE(uint32, "experience");
                return false;
            }

            WorldPosition botPos(bot);

            GridCoord grid = botPos.getGridPair();

            if (grid.x_coord < 0 || grid.x_coord >= MAX_NUMBER_OF_GRIDS)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: In invalid grid" + std::to_string(grid.x_coord) + "," + std::to_string(grid.y_coord), "debug stuck");

                return true;
            }

            if (grid.y_coord < 0 || grid.y_coord >= MAX_NUMBER_OF_GRIDS)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: In invalid grid" + std::to_string(grid.x_coord) + "," + std::to_string(grid.y_coord), "debug stuck");

                return true;
            }

            // A bot whose map has no navmesh cannot path out (Turtle: GetNavMesh(map) null and loadMap fails).
            // The map/instance probe is the core pair's (Turtle loads a mesh per map, F per instance; active maps
            // load theirs at creation), so it asks the same question the original did without loading anything.
            if (grid.x_coord > 0 && grid.y_coord > 0 && !MMAP::MMapManager::instance()->GetNavMesh(botPos.GetMapId(), bot->GetInstanceId()))
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: In unloaded grid" + std::to_string(grid.x_coord) + "," + std::to_string(grid.y_coord), "debug stuck");

                return true;
            }

            uint32 timeSinceLastXp = AI_VALUE2(uint32, "time since last change", "experience");
            uint32 timeSinceLastMoney = AI_VALUE2(uint32, "time since last change", "money");

            // Progress is XP or money: a level-60 bot never gains XP and a town
            // crafter/vendor barely moves, so either one changing in the last
            // 15 min means the bot is earning, not stuck.
            // This gate must come before the "no movement for 10 minutes" branch:
            // a bot camped on a mob spawn kills without moving, and flagging it
            // hearthing/repop every 10 minutes is exactly the false "stuck" class
            // #312 fixed for ExperienceValue::EqualToLast.
            // Dead bots are exempt: they cannot earn, and DeadStrategy routes this
            // same trigger to repop, so gating it would only delay a stuck ghost
            // whose XP clock stopped when it died.
            if (bot->IsAlive() && (timeSinceLastXp < 15 * MINUTE || timeSinceLastMoney < 15 * MINUTE))
                return false;

            uint32 timeSinceLastMove = AI_VALUE2(uint32, "time since last change", "current position");

            if (timeSinceLastMove > 10 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Position did not change for " + std::to_string(timeSinceLastMove) + " seconds.", "debug stuck");

                return true;
            }

            uint32 distanceMoved = AI_VALUE2(uint32, "distance moved since", 15 * MINUTE);

            if (distanceMoved > 0 && distanceMoved < 50.0f)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Only moved " + std::to_string(distanceMoved) + " yards in the last 10 minutes.", "debug stuck");

                return true;
            }

            return false;
        }
    };

    class CombatStuckTrigger : public Trigger
    {
    public:
        CombatStuckTrigger(PlayerbotAI* ai) : Trigger(ai, "combat stuck", 5) {}

        virtual bool IsActive() override
        {
            if (ai->GetState() != BotState::BOT_STATE_COMBAT)
                return false;

            if (ai->HasActivePlayerMaster())
                return false;

            // See MoveStuckTrigger: a human group master has no PlayerbotAI entry.
            if (Player* groupMaster = ai->GetGroupMaster())
            {
                if (ai->IsRealPlayer(groupMaster))
                    return false;
                if (PlayerbotAI* masterAi = PlayerbotAIStorage::Instance().GetAI(groupMaster))
                    if (masterAi->HasActivePlayerMaster())
                        return false;
            }

            if (!ai->AllowActivity(ALL_ACTIVITY))
                return false;

            WorldPosition botPos(bot);

            // No-damage stand-off: a fight the bot cannot hurt from where it stands (a refused cast behind a reach that
            // cannot close the last body radius, a locked school, an immune target). The give-up used to run only from
            // the unstuck action, which loses every tick to whatever wedged action owns the engine - a reach prerequisite
            // is pushed above its own cast, so it is always chosen first and the cast behind it never runs. The bot then
            // stood until it died (2026-12-03: 39 minutes on "reach spell", three attackers at 100 %, full mana, no
            // give-up row). Triggers are polled whether or not their action wins, so the decision is safe here. The clock
            // is independent of the engine's combat-start stamp, which Reset() clears mid-fight. PvE only: a duel or a
            // player fight is not a wedge.
            //
            // The clock follows the fight, not the creature: a healer that re-selects an equally untouched mob (or
            // clears its target for a tick) kept restarting a per-guid window and stood in combat for the whole session.
            // The victim is a fallback for the ticks where target selection has just cleared "current target".
            Unit* standoff = bot->duel ? nullptr : AI_VALUE(Unit*, "current target");
            if (!standoff)
                standoff = bot->GetVictim();
            if (standoff && ExemptOrderedTrainingDummyFromGiveUp(AttackersValue::IsTrainingDummyUnit(standoff),
                    AI_VALUE(ObjectGuid, "explicit attack target") == standoff->GetGUID()))
                return false;
            time_t const now = time(0);
            // #1153: the bot state, not the core's combat flag: a bot that picked a mob and never reached it is not in
            // the core's combat, and the no-damage clock then restarted every poll, leaving only the five-minute rule.
            bool const inCombat = true;
            bool const standoffCreature = standoff && standoff->IsCreature();
            bool const standoffUnhurt = standoffCreature && !sServerFacade.UnitIsDead(standoff) &&
                standoff->GetHealth() >= standoff->GetMaxHealth();
            time_t const seen = AI_VALUE2(time_t, "manual time", "combat no damage seen");
            time_t since = AI_VALUE2(time_t, "manual time", "combat no damage since");
            uint32 const msSincePoll = seen && now > seen ? uint32(now - seen) * 1000u : 0;
            if (!since || CombatStuckNoDamageClockRestarts(inCombat, standoff != nullptr, standoffCreature,
                    standoffUnhurt, msSincePoll))
                since = now;
            SET_AI_VALUE2(time_t, "manual time", "combat no damage seen", now);
            SET_AI_VALUE2(time_t, "manual time", "combat no damage since", since);
            if (standoffUnhurt)
            {
                uint32 const msUnhurt = now > since ? uint32(now - since) * 1000u : 0;
                // The short window is open-world only: a dungeon run holds a picked target on purpose (a stand pull's
                // patrol wait).
                bool const longWindow = standoff->GetVictim() == bot || bot->GetMap()->IsDungeon();
                if (CombatStuckNoDamageElapsed(!sServerFacade.UnitIsDead(standoff), standoff == bot, inCombat, true, msUnhurt,
                        longWindow) &&
                    GiveUpCombatStuckTarget(ai, bot, "|nodmg=" + std::to_string(msUnhurt / 1000u),
                        longWindow ? 0u : COMBAT_STUCK_PASSIVE_ENTRY_MS))
                {
                    SET_AI_VALUE2(time_t, "manual time", "combat no damage since", 0);
                    SET_AI_VALUE2(time_t, "manual time", "combat no damage seen", 0);
                    ai->TellDebug(ai->GetMaster(), "Stuck: no damage to the target for " +
                        std::to_string(msUnhurt / 1000u) + " s, giving up", "debug stuck");
                    return false;
                }
            }

            // Time in this fight, from the combat start stamp (set on combat start,
            // cleared on combat end). The old "time since last change" of the
            // "combat" value was only sampled here, inside combat, so it never
            // saw the gap between fights: after a bot's first fight every later
            // one counted as stuck within seconds and "unstuck" dropped the
            // target mid-fight (Oct 2026: in the 5 min before 45% of deaths).
            // A combat state without the stamp (a fight carried across a
            // rebuild, or a combat-start reaction missed) made this rule dead:
            // the bot then stood in a fight for as long as the fight lasted
            // (42-minute healer standoff, 2026-12-03). Stamp the first tick.
            time_t const combatStart = AI_VALUE(time_t, "combat start time");
            if (!combatStart)
            {
                SET_AI_VALUE(time_t, "combat start time", time(0));
                return false;
            }

            uint32 timeSinceCombatChange = uint32(time(0) - combatStart);

            if (timeSinceCombatChange > 5 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Combat did not change for " + std::to_string(timeSinceCombatChange) + " seconds.", "debug stuck");

                return true;
            }

            time_t const duelStart = bot && bot->duel ? bot->duel->StartTime : 0;
            if (duelStart && time(0) - duelStart > 15 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: In Duel for " + std::to_string(time(0) - duelStart) + " seconds.", "debug stuck");

                return true;
            }

            return false;
        }
    };

    class CombatLongStuckTrigger : public Trigger
    {
    public:
        CombatLongStuckTrigger(PlayerbotAI* ai) : Trigger(ai, "combat long stuck", 5) {}

        virtual bool IsActive() override
        {
            if (ai->GetState() != BotState::BOT_STATE_COMBAT)
                return false;

            if (ai->HasActivePlayerMaster())
                return false;

            // See MoveStuckTrigger: a human group master has no PlayerbotAI entry.
            if (Player* groupMaster = ai->GetGroupMaster())
            {
                if (ai->IsRealPlayer(groupMaster))
                    return false;
                if (PlayerbotAI* masterAi = PlayerbotAIStorage::Instance().GetAI(groupMaster))
                    if (masterAi->HasActivePlayerMaster())
                        return false;
            }

            if (!ai->AllowActivity(ALL_ACTIVITY))
                return false;

            // The rescue this trigger starts leaves the map: inside a dungeon or raid the party's
            // run owns the way out, so a long fight there is not "combat long stuck".
            if (bot && bot->IsAlive() && !StuckRescueMayRelocate(bot->GetMap() && bot->GetMap()->Instanceable()))
                return false;

            WorldPosition botPos(bot);

            time_t const combatStart = AI_VALUE(time_t, "combat start time");
            uint32 timeSinceCombatChange = combatStart ? uint32(time(0) - combatStart) : 0;

            // Same false "stuck" class as MoveLongStuckTrigger: 15 minutes of
            // uninterrupted combat is normal for a bot chaining pulls in a dense
            // camp. Only call the fight stuck when the bot also stopped earning:
            // XP or money changed in the last 15 min means it is winning
            // (dead bots are exempt, see MoveLongStuckTrigger).
            uint32 timeSinceLastXp = AI_VALUE2(uint32, "time since last change", "experience");
            uint32 timeSinceLastMoney = AI_VALUE2(uint32, "time since last change", "money");
            if (bot->IsAlive() && (timeSinceLastXp < 15 * MINUTE || timeSinceLastMoney < 15 * MINUTE))
                return false;

            if (timeSinceCombatChange > 15 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: Combat did not change for " + std::to_string(timeSinceCombatChange) + " seconds.", "debug stuck");

                return true;
            }

            time_t const duelStart = bot && bot->duel ? bot->duel->StartTime : 0;
            if (duelStart && time(0) - duelStart > 15 * MINUTE)
            {
                ai->TellDebug(ai->GetMaster(), "Stuck: In Duel for " + std::to_string(time(0) - duelStart) + " seconds.", "debug stuck");

                return true;
            }

            return false;
        }
    };

    class LeaderIsAfkTrigger : public Trigger
    {
    public:
        LeaderIsAfkTrigger(PlayerbotAI* ai) : Trigger(ai, "leader is afk", 10) {}

        virtual bool IsActive() override
        {
            if (ai->HasRealPlayerMaster())
                return false;

            if (Group* group = bot->GetGroup())
            {
                Player* leader = ObjectAccessor::FindPlayer(group->GetLeaderGUID());
                if (!leader)
                    return false;

                return leader->isAFK();
            }

            return false;
        }
    };
}