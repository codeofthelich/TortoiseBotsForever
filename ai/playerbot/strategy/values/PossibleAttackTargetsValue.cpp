
#include "playerbot/playerbot.h"
#include "playerbot/FankrissGauntletPolicy.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "PossibleAttackTargetsValue.h"
#include "playerbot/strategy/actions/ViscidusActions.h"
#include "PossibleTargetsValue.h"

#include "playerbot/ServerFacade.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"
#include "AttackersValue.h"
#include "EnemyPlayerValue.h"
#include "playerbot/policy/combat/IgnoreMobPolicy.h"
#include "host/TbIgnore.h"

using namespace ai;
using namespace MaNGOS;

std::list<ObjectGuid> PossibleAttackTargetsValue::Calculate()
{
    std::list<ObjectGuid> result;
    if (ai->AllowActivity(ALL_ACTIVITY))
    {
        if (bot->IsInWorld() && !bot->IsBeingTeleported())
        {
            // Check if we only need one possible attack target
            bool getOne = false;
            if (!qualifier.empty())
            {
                getOne = stoi(qualifier);
            }

            if (getOne)
            {
                // Try to get one possible attack target
                result = AI_VALUE2(std::list<ObjectGuid>, "attackers", 1);
                RemoveNonThreating(result, getOne);
            }

            // If the one possible attack target failed, retry with multiple attackers
            if (result.empty())
            {
                result = AI_VALUE(std::list<ObjectGuid>, "attackers");
                RemoveNonThreating(result, getOne);
            }
        }
    }

	return result;
}

void PossibleAttackTargetsValue::RemoveNonThreating(std::list<ObjectGuid>& targets, bool getOne)
{
    std::list<ObjectGuid> breakableCC;
    std::list<ObjectGuid> unBreakableCC;

    for(std::list<ObjectGuid>::iterator tIter = targets.begin(); tIter != targets.end();)
    {
        Unit* target = ai->GetUnit(*tIter);
        if (!IsValid(target, bot, sPlayerbotAIConfig.sightDistance, true, false))
        {
            std::list<ObjectGuid>::iterator tIter2 = tIter;
            ++tIter;
            targets.erase(tIter2);
        }
        else if (!HasIgnoreCCRti(target, bot) && HasBreakableCC(target, bot))
        {
            breakableCC.push_back(*tIter);
            std::list<ObjectGuid>::iterator tIter2 = tIter;
            ++tIter;
            targets.erase(tIter2);
        }
        else if (!HasIgnoreCCRti(target, bot) && HasUnBreakableCC(target, bot))
        {
            unBreakableCC.push_back(*tIter);
            std::list<ObjectGuid>::iterator tIter2 = tIter;
            ++tIter;
            targets.erase(tIter2);
        }
        else
        {
            if (getOne)
            {
                // If the target is valid return it straight away
                std::list<ObjectGuid> result = { *tIter };
                targets = result;
                break;
            }
            else
            {
                ++tIter;
            }
        }
    }

    if (targets.empty())
    {
        if (!unBreakableCC.empty())
        {
            targets = unBreakableCC;
        }
        else if(!breakableCC.empty())
        {
            targets = breakableCC;
        }
    }
}

bool PossibleAttackTargetsValue::HasIgnoreCCRti(Unit* target, Player* player)
{
    Group* group = player->GetGroup();
    return group && (group->GetTargetIcon(7) == target->GetGUID());
}

bool PossibleAttackTargetsValue::HoldsBreakableCc(PlayerbotAI* ai, Unit* unit, Player* bot)
{
    if (!unit || HasIgnoreCCRti(unit, bot))
        return false;

    static char const* const breakableCc[] = { "sap", "gouge", "shackle undead", "hibernate",
        "freezing trap effect", "seduction", "repentance", "wyvern sting" };
    if (unit->IsPolymorphed())
        return true;
    for (char const* spell : breakableCc)
        if (ai->HasAura(spell, unit))
            return true;
    return false;
}

bool PossibleAttackTargetsValue::HasBreakableCC(Unit* target, Player* player)
{
    if (IsViscidusShatterTarget(player, target)) return false;
    if (target->IsPolymorphed())
    {
        return true;
    }

    if (sServerFacade.IsFrozen(target))
    {
        return true;
    }

    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player);
    if (ai)
    {
        // The same auras the AoE/DoT guards treat as a hold: sleep, trap and
        // repentance are as breakable by a hit as sheep, sap and shackle.
        static char const* const breakableCc[] = { "sap", "gouge", "shackle undead", "hibernate",
            "freezing trap effect", "seduction", "repentance", "wyvern sting" };
        for (char const* spell : breakableCc)
            if (ai->HasAura(spell, target))
                return true;
    }

    return false;
}

bool PossibleAttackTargetsValue::HasUnBreakableCC(Unit* target, Player* player)
{
    if (IsViscidusShatterTarget(player, target)) return false;
    if (target->HasUnitState(UNIT_STATE_STUNNED))
    {
        return true;
    }

    if (sServerFacade.IsFeared(target))
    {
        return true;
    }

    if (sServerFacade.IsInRoots(target))
    {
        return true;
    }

    return false;
}

bool PossibleAttackTargetsValue::IsImmuneToDamage(Unit* target, Player* player)
{
    // Charmed
    if (sServerFacade.IsCharmed(target) && sServerFacade.IsFriendlyTo(target, player))
    {
        return true;
    }

    // Immune to damage
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player);
    if (!ai)
        return false;

    for (const Aura* aura : ai->GetAuras(target))
    {
        SpellInfo const* spellInfo = aura->GetSpellInfo();
        if (!spellInfo)
            continue;

        if (spellInfo->Mechanic == MECHANIC_BANISH)
            return true;

        if (!aura->GetSpellInfo()->IsPositive())
            continue;

        if (spellInfo->Mechanic == MECHANIC_INVULNERABILITY ||
            spellInfo->Mechanic == MECHANIC_IMMUNE_SHIELD)
        {
            return true;
        }
    }

    return false;
}

std::string PossibleAttackTargetsValue::Format()
{
    std::ostringstream out;

    for (auto& target : value)
    {
        if (target != value.front())
            out << ",";

        WorldObject* wo = ai->GetWorldObject(target);

        if (wo)
            out << wo->GetName();
        else
            out << target.ToString();
    }

    return out.str();
}

bool PossibleAttackTargetsValue::IsTapped(Unit* target, Player* player)
{
    if (player)
    {
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player);

        if (ai && ai->HasAura("tame beast", target))
            return false;

        const Creature* creature = dynamic_cast<Creature*>(target);
        if (creature)
        {
            Unit* victim = creature->GetVictim();
            Player* master = ai ? ai->GetMaster() : nullptr;

             if (!victim) //Target is not attacking anything.
                return true;

            // The tap list is a loot rule, not a reason to stand in a mob's
            // melee: a creature attacking this player is answerable whoever
            // tagged it first. A grouped victim passes the group test below
            // either way; a solo bot was refused here, and the self-defence
            // order on such a mob was dropped by "invalid target" on the next
            // tick - the bot stood still and died without a swing.
            if (victim == player) //Target is attacking this player.
                return true;

            if (master && victim == master) //Target is attacking master.
                return true;

            Player* victimPlayer = dynamic_cast<Player*>(victim);
            if (victimPlayer && IsInGroup_Helper(player, victimPlayer)) //Target is attacking groupmember.
                return true;

            if (!creature->hasLootRecipient()) //Target is untapped.
                return true;

            if (creature->isTappedBy(player)) //Target is tapped by player.
                return true;

            if (master && target->GetThreatManager().GetThreat(master)) //Master as threat
                return true;

            if (ai && ai->HasStrategy("attack tagged", BotState::BOT_STATE_NON_COMBAT)) //Can attack tagged.
                if(ai->HasActivePlayerMaster() || !player->GetGroup() || player->GetGroup()->IsLeader(player->GetGUID())) //Playing with a player or not in a group or master of group.
                    return true;
        }
    }

    return false;
}

bool PossibleAttackTargetsValue::IgnoredMobAttacksParty(Unit* target, Player* player)
{
    if (!target || !player)
        return false;

    ObjectGuid const botGuid = player->GetGUID();
    Unit* victim = target->GetVictim();
    ObjectGuid const victimGuid = victim ? victim->GetGUID() : ObjectGuid();

    // The party as plain guids for the pure rule: the bot plus every member.
    std::vector<ObjectGuid> party;
    party.push_back(botGuid);
    bool threatOnBotOrParty = target->GetThreatManager().GetThreat(player) > 0.0f;
    if (Group* group = player->GetGroup())
    {
        Group::MemberSlotList const& slots = group->GetMemberSlots();
        for (Group::member_citerator itr = slots.begin(); itr != slots.end(); ++itr)
        {
            if (itr->guid == botGuid)
                continue;
            party.push_back(itr->guid);
            if (!threatOnBotOrParty)
                if (Player* member = ObjectAccessor::FindPlayer(itr->guid))
                    if (member->IsInWorld() && member->GetMapId() == target->GetMapId())
                        threatOnBotOrParty = target->GetThreatManager().GetThreat(member) > 0.0f;
        }
    }

    return ai::IgnoreMobYieldsToDefence(victimGuid, botGuid, party, threatOnBotOrParty);
}

bool PossibleAttackTargetsValue::IsValid(Unit* target, Player* player, float range, bool ignoreCC, bool checkAttackerValid)
{
    // Self-defence: a unit that holds this player as victim, or that damaged it
    // inside the answer window, is answered even while the core has it flagged
    // evading/unreachable. The damage memory outlives getAttackers(), which is
    // where an evading attacker disappears before it stops mattering.
    PlayerbotAI* viewerAi = player ? PlayerbotAIStorage::Instance().GetAI(player) : nullptr;
    bool const selfDefence = target && player && (target->GetVictim() == player ||
        (viewerAi && viewerAi->WasRecentlyDamagedBy(target)));

    // Nothing about an evading creature makes it attackable: the core absorbs every point
    // of damage aimed at it, so the early "it has a victim / a target guid / it is my
    // attack target" acceptances below must not vouch for one. Held as "attack target" it
    // would otherwise stay a possible target for as long as the creature is away from home.
    if (target && target->IsCreature() && static_cast<Creature*>(target)->IsInEvadeMode() && !selfDefence)
        return false;

    // AiPlayerbot.DungeonRunCharmYield: a group member a creature is charming is no target for any pick that bypasses
    // the attackers list either (the explicit order, the raid mark, the tank's victim).
    if (target && player && AttackersValue::CharmedAllyOffLimits(target, player))
        return false;

    // `.tb ignore`: a mob the bot's commander listed is no pick of any target tournament (dps, tank, assist, pull,
    // defence) - unless it is attacking the bot or any party member (it attacks -> the bots defend). An explicit
    // order on it takes it off the list before it runs, so this never refuses one.
    if (target && player && TortoiseBots::i13::IsIgnored(player, target->GetGUID()) &&
        !IgnoredMobAttacksParty(target, player))
        return false;

    // A needs_aura entry (BossTacticsPolicy.h) is for the carriers of the row's aura alone: a Shade of Jin'do takes no
    // damage from anyone else, and a taunt would only move its damage onto another tank. No explicit-order exception:
    // such a hit does nothing. With the key off, or no row, the target is as valid as before. Read once for both
    // gates (the refusal here, the combat-gated attackers check below): a null target or player yields 0 (no row),
    // which refuses nothing and trips no dereference via short-circuit below.
    std::uint32_t const requiredAura = (sPlayerbotAIConfig.dungeonRunAuraGatedTargets && target && player)
        ? GetBossTactics().RequiredAura(player->GetMapId(), target->GetEntry()) : 0;
    if (AuraGateRefuses(true, requiredAura, requiredAura != 0 && player->HasAura(requiredAura)))
        return false;

    // A tank_ignore entry (t1105h J2, Jin'do's Sacrificed Trolls 14826) is no tank's target while its boss fights: no tank
    // pick, no attacker-of-non-tank or snare taunt, so the tanks stay on the boss and the damage dealers kill it.
    if (target && player && !GetBossTactics().TankIgnoreBosses(player->GetMapId(), target->GetEntry()).empty())
    {
        PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(player);
        if (botAi && TankIgnoresTarget(botAi, player, target))
            return false;
    }

    // Chases stop at ledges (owner decision 2026-10-23): a bot of an active
    // dungeon run lets a runner below a cliff (or with no complete way to it)
    // go, whatever picked it (the tank's victim, a raid mark, the current
    // target); never an explicit attack order (RunnerLetGoAtLedge decides).
    if (AttackersValue::RunnerLetGoAtLedge(target, player))
        return false;

    // A training dummy nobody ordered this bot onto is no target, whatever picked it (the tank's victim and a human
    // tank's selection skip the attackers list below); an explicit attack order still passes.
    if (AttackersValue::IgnoresTrainingDummy(target, player))
        return false;

    // Check for the valid attackers value
    if (checkAttackerValid)
    {
        if (!AttackersValue::IsValid(target, player, nullptr,
                CombatGateApplies(sPlayerbotAIConfig.dungeonRunAuraGatedTargets, requiredAura,
                    target && player && requiredAura != 0 && player->HasAura(requiredAura))))
            return false;
    }

    if (!IsPossibleTarget(target, player, range, ignoreCC))
        return false;

    if (target->GetThreatManager().GetLastVictim())
        return true;

    if (!target->GetTarget().IsEmpty())
        return true;

    if (target->GetGUID().IsPlayer())
        return true;

    if (PlayerbotAIStorage::Instance().GetAI(player) && (target->GetGUID() == PAI_VALUE(ObjectGuid, "attack target")))
        return true;

    if(!HasIgnoreCCRti(target, player) && (HasBreakableCC(target, player) || HasUnBreakableCC(target, player)))
        return true;

    if (PlayerbotAIStorage::Instance().GetAI(player) && !PlayerbotAIStorage::Instance().GetAI(player)->HasActivePlayerMaster()&& PAI_VALUE(Unit*, "rti target") == target)
        return true;

    return false;
}

bool PossibleAttackTargetsValue::IsPossibleTarget(Unit* target, Player* player, float range, bool ignoreCC)
{
    if (IgnoreFankrissGauntlet(player, target))
        return false;

    if(target)
    {
        // Defer to the same attackability check the real spell-cast validation uses
        // (Spell::CheckCast -> WorldObject::IsValidAttackTarget). This rejects targets
        // that have turned friendly (PvP flag drop, charm/MC ended, etc.) as well as
        // opposing-faction players who aren't actually PvP-flagged/in an FFA zone/duelling -
        // faction hostility alone isn't enough to legally attack another player, but the
        // bot target-selection logic only ever checked faction, so bots were picking
        // targets they could never actually hit and then never re-evaluating them.
        if (!player->IsValidAttackTarget(target))
        {
            return false;
        }

        // If the target is in an attackable distance
        if(!player->IsWithinDistInMap(target, range))
        {
            return false;
        }

        // If the target is immune to any damage
        if (IsImmuneToDamage(target, player))
        {
            return false;
        }

        // If the target is CC'ed
        if(!ignoreCC && !HasIgnoreCCRti(target, player) && (HasBreakableCC(target, player) || HasUnBreakableCC(target, player)))
        {
            return false;
        }

        // If the target is a NPC
        Player* enemyPlayer = dynamic_cast<Player*>(target);
        if (!enemyPlayer)
        {
            // If the target is not tapped (the player doesn't have the loot rights (gray name))
            if (!IsTapped(target, player))
            {
                return false;
            }
        }

        return true;
    }

    return false;
}

bool PossibleAddsValue::Calculate()
{
    PlayerbotAI *ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai || !ai->GetAiObjectContext())
        return false;

    std::list<ObjectGuid> possible = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets no los")->Get();
    std::list<ObjectGuid> attackers = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();

    for (std::list<ObjectGuid>::iterator i = possible.begin(); i != possible.end(); ++i)
    {
        ObjectGuid guid = *i;
        if (find(attackers.begin(), attackers.end(), guid) != attackers.end()) continue;

        Unit* add = ai->GetUnit(guid);
        if (add && add->GetTarget().IsEmpty() && !add->GetThreatManager().GetLastVictim() && sServerFacade.IsHostileTo(add, bot))
        {
            for (std::list<ObjectGuid>::iterator j = attackers.begin(); j != attackers.end(); ++j)
            {
                Unit* attacker = ai->GetUnit(*j);
                if (!attacker) continue;

                float dist = sServerFacade.GetDistance2d(attacker, add);
                if (sServerFacade.IsDistanceLessOrEqualThan(dist, sPlayerbotAIConfig.aoeRadius * 1.5f)) continue;
                if (sServerFacade.IsDistanceLessOrEqualThan(dist, sPlayerbotAIConfig.aggroDistance)) return true;
            }
        }
    }
    return false;
}
