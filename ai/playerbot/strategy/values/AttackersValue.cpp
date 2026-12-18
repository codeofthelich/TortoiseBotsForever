
#include "playerbot/playerbot.h"
#include "AttackersValue.h"
#include "PossibleTargetsValue.h"
#include "EnemyPlayerValue.h"
#include "WorldPvpSeekChecks.h"
#include "playerbot/policy/combat/AttackersAoeDensityPolicy.h"
#include "playerbot/policy/combat/LeaderFightJoinPolicy.h"
#include "MoveSpline.h"
#include "playerbot/policy/combat/RunnerFinishPolicy.h"
#include "playerbot/policy/combat/TrainingDummyPolicy.h"
#include "playerbot/CharmYieldPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/strategy/hunter/HunterActions.h"
#include "PathGenerator.h"
#include "runtime/RunReleaseHold.h"
#include "host/TbGridHelpers.h"
#include "host/TbGuidKey.h"
#include "host/TbSpellTargetingPure.h"
#include <algorithm>
#include <mutex>
#include <unordered_map>

using namespace ai;
using namespace MaNGOS;

// The guid of the player this one duels, empty when there is no duel.
static ObjectGuid DuelOpponentGuid(Player const* player)
{
    return player->duel && player->duel->Opponent ? player->duel->Opponent->GetGUID() : ObjectGuid::Empty;
}

std::list<ObjectGuid> AttackersValue::Calculate()
{
    std::list<ObjectGuid> result;
    if (!ai->AllowActivity(ALL_ACTIVITY))
        return result;

    if (!bot->IsInWorld())
        return result;

    if (bot->IsBeingTeleported())
        return result;

    if (bot->IsFlying() && WorldPosition(bot).currentHeight() > 10.0f)
        return result;

    // Lost control, e.g. a battleground ended.
    if (bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
        return result;

    if (ai->HasStrategy("focus rti targets", BotState::BOT_STATE_COMBAT))
    {
        Unit* rtiTarget = AI_VALUE(Unit*, "rti target");

        // A mark on a training dummy nobody ordered this bot onto is no focus: fall through to the normal scan, so the
        // real enemies that attack the group stay in the list.
        if (!(rtiTarget && IgnoresTrainingDummy(rtiTarget, bot)))
        {
            // A mark the aura keep-out set aside is no attacker here either:
            // this list skips IgnoreTarget, so the tournament would hand the
            // ringed mark straight back (hold, set aside, re-pick).
            if (rtiTarget && rtiTarget->IsInWorld() && rtiTarget->GetMapId() == bot->GetMapId() &&
                !IsKeepoutSetAside(rtiTarget, bot))
            {
                return { rtiTarget->GetGUID() };
            }

            return result;
        }
    }

    // Check if we only need one attacker
    bool getOne = false;
    if (!qualifier.empty())
    {
        getOne = atoi(qualifier.c_str()) != 0;
    }

    if (sPlayerbotAIConfig.shareTargets)
    {
        // Try to get the value from nearby friendly bots.
        std::list<ObjectGuid> nearGuids = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get();
        for (auto& i : nearGuids)
        {
            Player* player = ObjectAccessor::FindPlayer(i);

            if (!player)
                continue;

            if (player == bot)
                continue;

            if (!ai->IsSafe(player))
                continue;

            if (sServerFacade.GetDistance2d(bot, player) > 10.0f)
                continue;

            PlayerbotAI* botAi = PlayerbotAIStorage::Instance().GetAI(player);

            if (!botAi)
                continue;

            std::string valueName = "attackers" + (!qualifier.empty() ? "::" + qualifier : "");

            // Ignore bots without the value.
            if (!PHAS_AI_VALUE(valueName))
                continue;

            UntypedValue* pValue = botAi->GetAiObjectContext()->GetUntypedValue(valueName);

            AttackersValue* pAttackersValue = dynamic_cast<AttackersValue*>(pValue);

            if (!pAttackersValue)
                continue;

            // Ignore expired values.
            if (pAttackersValue->Expired())
                continue;

            // Never copy an empty list: the source simply had nothing at scan
            // time, which says nothing about us (#549). Scanning fresh here is
            // still cheaper than staying blind and re-resetting every 2 s.
            if (PAI_VALUE(std::list<ObjectGuid>, valueName).empty())
                continue;

            if (pAttackersValue->calculatePos.sqDistance2d(bot) > 100.0f)
                continue;

            // Make the value expire at the same time as the copied value.
            lastCheckTime = pAttackersValue->lastCheckTime;

            calculatePos = pAttackersValue->calculatePos;

            result = PAI_VALUE(std::list<ObjectGuid>, valueName);

            std::vector<std::string> specificTargetNames = { "current target","old target","attack target","pull target" };
            Unit* target;

            // The other bot's own targets stay in the copied list. Its current
            // target is usually the mob the party is fighting; dropping it left
            // a tank or healer standing next to the mage with no attackers, so
            // they left combat and followed the master while the rogue fought
            // on. The validation below already drops any of them that does not
            // threaten us or a groupmate, which is what a fresh scan keeps.

            // Append bot specific targets of this bot in natural priority order.
            for (auto& targetName : specificTargetNames)
            {
                target = (targetName == "attack target") ? ai->GetUnit(AI_VALUE(ObjectGuid, targetName)) : AI_VALUE(Unit*, targetName);
                if (target)
                    result.push_back(target->GetGUID());
            }

            // A neighbour's list can never stand in for the bot's own: its entries
            // are validated against this bot, so a fight that threatens only the
            // neighbour is dropped and the bot is left with no "attackers" - the
            // state a spirit-healer camp died in, several bots on one spot sharing
            // each other's lists. Union own damage memory and own attackers first,
            // so a single-target read returns the unit hitting us.
            std::list<ObjectGuid> own;
            if (Unit* attacker = ai->SelfDefenceTarget())
                own.push_back(attacker->GetGUID());
            for (Unit* attacker : bot->getAttackers())
                if (attacker)
                    own.push_back(attacker->GetGUID());
            result.insert(result.begin(), own.begin(), own.end());

            // Validate these targets and enforce the invariant of distinct hostile units,
            // preserving original sequence (first-seen stable deduplication).
            // A copied target counts when it threatens us or anyone we fight for
            // (group, master) - the same rule a fresh scan applies. Validating
            // against ourselves only dropped every threat aimed at a groupmate,
            // so grouped bots never engaged (#549). The dedup/first-seen/getOne
            // loop is the shared DistinctValidTargets policy rule.
            return DistinctValidTargets(result,
                [this](const ObjectGuid& guid)
                {
                    return IsValidForGroup(ai->GetUnit(guid));
                },
                getOne);
        }
    }

    calculatePos = bot;

    std::set<Unit*> targets;
    std::set<ObjectGuid> invalidTargets;

    // Add the targets of the bot
    AddTargetsOf(bot, targets, invalidTargets, getOne);

    // Don't check for group member targets if we only need one
    if (targets.empty() || !getOne)
    {
        // Add the targets of the members of the group
        Group* group = bot->GetGroup();
        if (group && !bot->InBattleground())
        {
            AddTargetsOf(group, targets, invalidTargets, getOne);
        }

        Player* master = GetMaster();
        if (master && !bot->InBattleground() && (!group || master->GetGroup() != group))
            AddTargetsOf(master, targets, invalidTargets, getOne);
    }

    // Convert the targets to guids, ensuring distinctness
    std::list<ObjectGuid> distinctResult;
    std::set<ObjectGuid> seen;
    for (Unit* target : targets)
    {
        if (target && seen.insert(target->GetGUID()).second)
        {
            distinctResult.push_back(target->GetGUID());
        }
    }

    return distinctResult;
}

void AttackersValue::AddTargetsOf(Group* group, std::set<Unit*>& targets, std::set<ObjectGuid>& invalidTargets, bool getOne)
{
    Player* const master = GetMaster();
    ObjectGuid const leaderGuid = group->GetLeaderGUID();
    bool const joinAllowed = ai::LeaderFightJoinAllowed(
        ai->HasStrategy("stay", ai->GetState()), ai->HasStrategy("passive", ai->GetState()));
    Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
    for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
    {
        // Only add group member targets that are alive and near the player
        Player* member = ObjectAccessor::FindPlayer(itr->guid);
        bool const sameMapAndInstance = member &&
            member->GetMapId() == bot->GetMapId() && member->GetInstanceId() == bot->GetInstanceId();
        bool const leaderMasterOrTank = member && (member == master || member->GetGUID() == leaderGuid || PlayerbotAI::IsTank(member));
        if (member && (member != bot) &&
           sServerFacade.IsAlive(member) &&
           member->IsInWorld() &&
           !member->IsBeingTeleported() &&
           ai::GroupMemberAttackersInRange(sameMapAndInstance, sServerFacade.GetDistance2d(bot, member),
               leaderMasterOrTank, member->IsInCombat(), joinAllowed, GetRange(),
               sPlayerbotAIConfig.reactDistance))
        {
            AddTargetsOf(member, targets, invalidTargets, getOne);

            // Finish early if we only need one target
            if (getOne && !targets.empty())
            {
                break;
            }
        }
    }
}

bool AttackersValue::IsValidForGroup(Unit* target)
{
    if (IsValid(target, bot, bot))
        return true;

    // Same membership rule as the fresh scan in AddTargetsOf(Group*): only
    // alive, nearby members (or the leader/master/tank in combat, out to
    // ReactDistance) on our map and instance fight for each other.
    Group* group = bot->GetGroup();
    if (group && !bot->InBattleground())
    {
        Player* const master = GetMaster();
        ObjectGuid const leaderGuid = group->GetLeaderGUID();
        bool const joinAllowed = ai::LeaderFightJoinAllowed(
            ai->HasStrategy("stay", ai->GetState()), ai->HasStrategy("passive", ai->GetState()));
        Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
        for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
        {
            Player* member = ObjectAccessor::FindPlayer(itr->guid);
            bool const sameMapAndInstance = member &&
                member->GetMapId() == bot->GetMapId() && member->GetInstanceId() == bot->GetInstanceId();
            bool const leaderMasterOrTank = member && (member == master || member->GetGUID() == leaderGuid || PlayerbotAI::IsTank(member));
            if (member && (member != bot) &&
               sServerFacade.IsAlive(member) &&
               member->IsInWorld() &&
               !member->IsBeingTeleported() &&
               ai::GroupMemberAttackersInRange(sameMapAndInstance, sServerFacade.GetDistance2d(bot, member),
                   leaderMasterOrTank, member->IsInCombat(), joinAllowed, GetRange(),
                   sPlayerbotAIConfig.reactDistance))
            {
                if (IsValid(target, member, bot))
                    return true;
            }
        }
    }

    Player* master = GetMaster();
    if (master && !bot->InBattleground() && (!group || master->GetGroup() != group))
    {
        if (IsValid(target, master, bot))
            return true;
    }

    return false;
}

void AttackersValue::AddTargetsOf(Player* player, std::set<Unit*>& targets, std::set<ObjectGuid>& invalidTargets, bool getOne)
{
    // If the player is available
    if (ai->IsSafe(player))
    {
        std::set<Unit*> units;

        // If the player is a bot
        PlayerbotAI* playerBot = PlayerbotAIStorage::Instance().GetAI(player);
        if (playerBot)
        {
            // Get all the units around the player
            // NOTE: We don't validate the value here because it will be validated later on
            const std::string ignoreValidate = std::to_string(true);
            const std::string range = std::to_string((int32)GetRange());
            const std::vector<std::string> qualifiers = { range, ignoreValidate };
            const std::list<ObjectGuid> possibleTargets = PAI_VALUE2(std::list<ObjectGuid>, "possible targets", Qualified::MultiQualify(qualifiers, ":"));
            for (const ObjectGuid& guid : possibleTargets)
            {
                if (Unit* unit = ai->GetUnit(guid))
                {
                    units.insert(unit);
                }
            }

            // Add the current target
            Unit* currentTarget = PAI_VALUE(Unit*, "current target");
            if (currentTarget)
            {
                units.insert(currentTarget);
            }

            // Add the previous target
            Unit* oldTarget = PAI_VALUE(Unit*, "old target");
            if (oldTarget)
            {
                units.insert(oldTarget);
            }

            // Add the pull and attack targets (Only consider the owner bot)
            if (bot == player)
            {
                Unit* attackTarget = playerBot->GetUnit(PAI_VALUE(ObjectGuid, "attack target"));
                if (attackTarget)
                {
                    units.insert(attackTarget);
                }

                Unit* pullTarget = PAI_VALUE(Unit*, "pull target");
                if (pullTarget)
                {
                    units.insert(pullTarget);
                }
            }
        }

        // Get the current attackers of the player
        for (Unit* attacker : player->getAttackers())
        {
            units.insert(attacker);
        }

        // Self-defence: the damage memory outlives the attacker set. The core drops
        // an evading/unreachable creature from getAttackers() (combat stop) before
        // the bot stops taking its hits; without this the fresh scan came back
        // empty and nothing answered.
        if (player == bot)
            if (Unit* attacker = ai->SelfDefenceTarget())
                units.insert(attacker);

        // Add the duel opponent (Only consider the owner bot)
        if (bot == player && !DuelOpponentGuid(bot).IsEmpty())
        {
            if (Unit* opp = ObjectAccessor::GetUnit(*bot, DuelOpponentGuid(bot)))
                units.insert(opp);
        }

        // Add the pet attackers (if nearby)
        Pet* pet = player->GetPet();
        if (pet && sServerFacade.GetDistance2d(bot, pet) <= GetRange())
        {
            for (Unit* attacker : pet->getAttackers())
            {
                units.insert(attacker);
            }
        }

        // Filter the units that are valid
        for (Unit* unit : units)
        {
            if (!ai->IsSafe(unit))
                continue;

            // Prevent checking a target that has already been validated
            if((targets.find(unit) == targets.end()))
            {
                // Prevent checking a target that has already been invalidated
                if(InCombat(unit, player) || (invalidTargets.find(unit->GetGUID()) == invalidTargets.end()))
                {
                    if (IsValid(unit, player, bot))
                    {
                        // Add the target to the list of combat targets
                        targets.insert(unit);

                        // Add the target's pet/guardian too
                        TortoiseBots::units::ForEachControlledUnit(unit, AddGuardiansHelper(targets));

                        if (getOne)
                        {
                            break;
                        }
                    }
                    else
                    {
                        invalidTargets.insert(unit->GetGUID());
                    }
                }
            }
        }
    }
}

bool AttackersValue::InCombat(Unit* target, Player* player, bool checkPullTargets)
{
    // Check if the the target is attacking the player
    bool inCombat = (target->GetThreatManager().GetThreat(player) > 0.0f) ||
                    (target->GetVictim() && (target->GetVictim() == player));

    // Check if the target is attacking the player's pet
    if(!inCombat)
    {
        Pet* pet = player->GetPet();
        if (pet)
        {
            inCombat = (target->GetThreatManager().GetThreat(pet) > 0.0f) ||
                       (target->GetVictim() && (target->GetVictim() == pet));
        }
    }

    if(!inCombat && checkPullTargets && PlayerbotAIStorage::Instance().GetAI(player))
    {
        inCombat = (PAI_VALUE(ObjectGuid, "attack target") == target->GetGUID()) ||
                   (PAI_VALUE(Unit*, "pull target") == target);
    }

    return inCombat;
}

namespace
{
std::uint32_t CharmerAuraBreakBelowPct(Player* ally)
{
    return ally ? ai::HeldCharmBreakBelowPct([ally](std::uint32_t spellId) { return ally->HasAura(spellId); }) : 0;
}

std::uint32_t UnitHealthPct(Unit* unit)
{
    return unit && unit->GetMaxHealth()
        ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(unit->GetHealth()) * 100u / unit->GetMaxHealth())
        : 100u;
}

bool DamageDealerRole(Player* player)
{
    return player && !PlayerbotAI::IsTank(player) && !PlayerbotAI::IsHeal(player);
}

bool WieldsWand(Player* member)
{
    Item* const ranged = member->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    return ranged && ranged->GetTemplate() && ranged->GetTemplate()->GetSubClass() == ITEM_SUBCLASS_WEAPON_WAND;
}

std::mutex g_charmBreakRecoveryMutex;
std::unordered_map<std::uint64_t, ai::CharmBreakRecoveryState> g_charmBreakRecovery;
std::unordered_map<std::uint64_t, ai::CharmBreakSoleTrackerState> g_charmBreakSoleTracker;
std::unordered_map<std::uint64_t, ai::CharmBreakPendingHitsState> g_charmBreakPendingHits;

std::uint32_t CountExpectedDamageDealers(Group* group, Player* ally)
{
    if (!group || !ally)
        return 1u;
    std::uint32_t count = 0u;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == ally || !member->IsAlive() || !member->IsInWorld() ||
            member->GetMap() != ally->GetMap())
            continue;
        if (PlayerbotAI::IsTank(member) || PlayerbotAI::IsHeal(member) || !member->GetCharmerGUID().IsEmpty())
            continue;
        ++count;
    }
    return count > 0u ? count : 1u;
}

std::uint32_t PendingDamagePctLocked(Player* ally, Player* viewer, std::uint32_t breakBelowPct, std::uint32_t nowMs)
{
    if (!ally || !ally->IsAlive())
        return 0u;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    bool const activePossession = !charmer.IsEmpty() && !charmer.IsPlayer() && breakBelowPct != 0;
    std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
    std::uint32_t total = 0u;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> seenAttackers;
    auto it = g_charmBreakPendingHits.find(key);
    if (it != g_charmBreakPendingHits.end())
    {
        total = ai::CharmBreakPendingDamagePct(it->second, activePossession, nowMs);
        for (ai::CharmBreakPendingHit const& hit : it->second.hits)
            seenAttackers.emplace_back(hit.attackerGuidLo, hit.attackerGuidHi);
        if (it->second.hits.empty())
            g_charmBreakPendingHits.erase(it);
    }
    if (!activePossession)
        return 0u;
    Group* const group = ally->GetGroup();
    if (!group)
        return total;
    auto alreadyCounted = [&](std::uint64_t lo, std::uint64_t hi)
    {
        for (auto const& pair : seenAttackers)
            if (pair.first == lo && pair.second == hi)
                return true;
        return false;
    };
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == ally || !member->IsAlive() || !member->IsInWorld() ||
            member->GetMap() != ally->GetMap())
            continue;
        std::uint64_t const lo = member->GetGUID().GetRawValue(0);
        std::uint64_t const hi = member->GetGUID().GetRawValue(1);
        if (alreadyCounted(lo, hi))
            continue;
        bool hasSpellPending = false;
        for (CurrentSpellTypes const slot :
            {CURRENT_GENERIC_SPELL, CURRENT_MELEE_SPELL, CURRENT_CHANNELED_SPELL, CURRENT_AUTOREPEAT_SPELL})
        {
            Spell* const spell = member->GetCurrentSpell(slot);
            if (!spell || !spell->m_spellInfo || spell->getState() == SPELL_STATE_FINISHED)
                continue;
            if (spell->m_targets.GetUnitTargetGUID() != ally->GetGUID())
                continue;
            if (!TortoiseBots::spelltarget::TargetsEnemy(spell->m_spellInfo->Id, spell->m_spellInfo->IsPositive()))
                continue;
            if (member == viewer && spell->getState() != SPELL_STATE_LAUNCHED)
                continue;
            hasSpellPending = true;
            break;
        }
        if (hasSpellPending)
        {
            seenAttackers.emplace_back(lo, hi);
            total = total > 100u - ai::kCharmBreakExpectedHitPct ? 100u : total + ai::kCharmBreakExpectedHitPct;
            if (total >= 100u)
                break;
        }
    }
    return total;
}

bool RecoveryOpenLocked(Player* ally, std::uint32_t breakBelowPct, std::uint32_t healthPct,
    std::uint32_t pendingDamagePct, std::uint32_t nowMs)
{
    std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
    auto it = g_charmBreakRecovery.find(key);
    if (breakBelowPct == 0 || healthPct >= ai::CharmedAllyStopBelowPct(breakBelowPct, 0u, 1u) ||
        healthPct < breakBelowPct)
    {
        if (it != g_charmBreakRecovery.end())
            g_charmBreakRecovery.erase(it);
        return false;
    }
    if (it == g_charmBreakRecovery.end())
    {
        if (g_charmBreakRecovery.size() >= 128)
            g_charmBreakRecovery.clear();
        it = g_charmBreakRecovery.emplace(key, ai::CharmBreakRecoveryState{}).first;
    }
    bool const open = ai::CharmBreakRecoveryTick(it->second, true, breakBelowPct, healthPct, ally->GetHealth(),
        nowMs, pendingDamagePct);
    if (!it->second.active)
        g_charmBreakRecovery.erase(it);
    return open;
}
}

void AttackersValue::CharmedAllyNoteSpellCast(Unit* target, Player* attacker, uint32 spellId)
{
    (void)spellId;
    Player* const ally = dynamic_cast<Player*>(target);
    if (!ally || !attacker || ally == attacker || !ally->IsAlive())
        return;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    if (charmer.IsEmpty() || charmer.IsPlayer())
        return;
    if (CharmerAuraBreakBelowPct(ally) == 0)
        return;
    std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
    std::uint32_t const nowMs = WorldTimer::getMSTime();
    std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
    if (g_charmBreakPendingHits.size() >= 128 && g_charmBreakPendingHits.find(key) == g_charmBreakPendingHits.end())
        g_charmBreakPendingHits.clear();
    ai::CharmBreakNotePendingHit(g_charmBreakPendingHits[key], attacker->GetGUID().GetRawValue(0),
        attacker->GetGUID().GetRawValue(1), nowMs, ai::kCharmBreakExpectedHitPct);
    if (auto it = g_charmBreakRecovery.find(key); it != g_charmBreakRecovery.end())
        ai::CharmBreakRecoveryCommit(it->second, nowMs);
}

void AttackersValue::CharmedAllyNoteHitOutcome(Unit* target, Unit* attacker, uint32 spellId)
{
    (void)spellId;
    Player* const ally = dynamic_cast<Player*>(target);
    if (!ally || !attacker || ally == attacker)
        return;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    if (charmer.IsEmpty() || charmer.IsPlayer())
        return;
    if (CharmerAuraBreakBelowPct(ally) == 0)
        return;
    std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
    std::uint32_t const nowMs = WorldTimer::getMSTime();
    std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
    if (auto it = g_charmBreakPendingHits.find(key); it != g_charmBreakPendingHits.end())
    {
        ai::CharmBreakResolvePendingHit(it->second, attacker->GetGUID().GetRawValue(0),
            attacker->GetGUID().GetRawValue(1));
        if (it->second.hits.empty())
            g_charmBreakPendingHits.erase(it);
    }
    if (auto it = g_charmBreakRecovery.find(key); it != g_charmBreakRecovery.end())
        ai::CharmBreakRecoveryCommit(it->second, nowMs);
}

std::uint32_t AttackersValue::CharmedAllyExpectedAttackerCount(Unit* target, Player* player)
{
    Player* const ally = dynamic_cast<Player*>(target);
    if (!ally || !player)
        return 1u;
    Group* const group = player->GetGroup();
    if (!group || ally->GetGroup() != group)
        return 1u;
    return CountExpectedDamageDealers(group, ally);
}

std::uint32_t AttackersValue::CharmedAllyPendingDamagePct(Unit* target, Player* viewer)
{
    Player* const ally = dynamic_cast<Player*>(target);
    if (!ally)
        return 0u;
    std::uint32_t const breakBelowPct = CharmerAuraBreakBelowPct(ally);
    std::uint32_t const nowMs = WorldTimer::getMSTime();
    std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
    return PendingDamagePctLocked(ally, viewer, breakBelowPct, nowMs);
}

bool AttackersValue::CharmedAllyDamageBreakRecoveryOpen(Unit* target, Player* viewer)
{
    Player* const ally = dynamic_cast<Player*>(target);
    if (!ally)
        return false;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    bool const activeCharm = ally->IsAlive() && !charmer.IsEmpty() && !charmer.IsPlayer();
    std::uint32_t const breakBelowPct = activeCharm ? CharmerAuraBreakBelowPct(ally) : 0;
    std::uint32_t const healthPct = UnitHealthPct(ally);
    std::uint32_t const nowMs = WorldTimer::getMSTime();
    std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
    if (!activeCharm)
    {
        std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
        g_charmBreakRecovery.erase(key);
        g_charmBreakPendingHits.erase(key);
        return false;
    }
    std::uint32_t const pendingDamagePct = PendingDamagePctLocked(ally, viewer, breakBelowPct, nowMs);
    return RecoveryOpenLocked(ally, breakBelowPct, healthPct, pendingDamagePct, nowMs);
}

bool AttackersValue::CharmedAllyOffLimits(Unit* target, Player* player)
{
    return CharmedAllyShouldStopAttack(target, player, true, true);
}

bool AttackersValue::CharmedAllyShouldStopAttack(Unit* target, Player* player, bool autoAttack, bool harmful)
{
    if (!target || !player)
        return false;
    Player* ally = dynamic_cast<Player*>(target);
    if (!ally || ally == player)
        return false;
    Group* group = player->GetGroup();
    if (!group || ally->GetGroup() != group)
        return false;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    if (charmer.IsEmpty() || charmer.IsPlayer())
        return false;
    std::uint32_t const breakBelowPct = CharmerAuraBreakBelowPct(ally);
    if (!ai::CharmedAllyNeedsRoleCheck(true, true, false, breakBelowPct))
        return ai::CharmedAllyIsOffLimits(sPlayerbotAIConfig.dungeonRunCharmYield, true, true, false);
    bool const damageDealer = DamageDealerRole(player);
    std::uint32_t const healthPct = UnitHealthPct(ally);
    std::uint32_t const expectedAttackers = CountExpectedDamageDealers(group, ally);
    std::uint32_t const pendingDamagePct = CharmedAllyPendingDamagePct(ally, player);
    bool const recoveryAllowed = healthPct < ai::CharmedAllyStopBelowPct(breakBelowPct, pendingDamagePct, 1u) &&
        healthPct >= breakBelowPct && CharmedAllyDamageBreakRecoveryOpen(ally, player);
    Player* const sole = ai::CharmedAllyNeedsSoleAttacker(true, true, false, breakBelowPct, healthPct,
        damageDealer, recoveryAllowed, expectedAttackers, pendingDamagePct)
        ? CharmedAllyDamageBreakSoleAttacker(target, player) : nullptr;
    return ai::CharmedAllyStopOngoingAttack(sPlayerbotAIConfig.dungeonRunCharmYield, true, true, false,
        breakBelowPct, healthPct, damageDealer, sole == player, autoAttack, harmful, recoveryAllowed,
        expectedAttackers, pendingDamagePct);
}

Player* AttackersValue::CharmedAllyDamageBreakSoleAttacker(Unit* target, Player* player)
{
    if (!target || !player)
        return nullptr;
    Player* ally = dynamic_cast<Player*>(target);
    if (!ally || ally == player)
        return nullptr;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    if (charmer.IsEmpty() || charmer.IsPlayer())
        return nullptr;
    Group* group = player->GetGroup();
    std::uint32_t const breakBelowPct = group && ally->GetGroup() == group ? CharmerAuraBreakBelowPct(ally) : 0;
    if (!group || ally->GetGroup() != group || breakBelowPct == 0)
        return nullptr;

    std::uint32_t const healthPct = UnitHealthPct(ally);
    std::uint32_t const expectedAttackers = CountExpectedDamageDealers(group, ally);
    std::uint32_t const pendingDamagePct = CharmedAllyPendingDamagePct(ally, player);
    bool const inSoleBand = healthPct < ai::CharmedAllySoleAttackerBelowPct(breakBelowPct, expectedAttackers,
        pendingDamagePct) && healthPct >= breakBelowPct;
    bool const attackAllowed = healthPct >= ai::CharmedAllyStopBelowPct(breakBelowPct, pendingDamagePct, 1u) ||
        CharmedAllyDamageBreakRecoveryOpen(ally, player);

    // Deterministic candidate ranking + bounded stall handoff (ai::CharmedAllySelectSoleAttacker), so every bot in the
    // group reads the same eligible attacker.
    constexpr std::size_t kMaxCandidates = 64;
    ai::CharmedAllyAttackerCandidate candidates[kMaxCandidates];
    Player* members[kMaxCandidates] = {};
    std::size_t count = 0;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == ally || count >= kMaxCandidates)
            continue;
        PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
        ai::CharmedAllyAttackerCandidate& candidate = candidates[count];
        candidate.alive = member->IsAlive();
        candidate.inWorld = member->IsInWorld();
        candidate.sameMap = member->GetMap() == ally->GetMap();
        candidate.bot = memberAi && !memberAi->IsRealPlayer();
        candidate.tank = PlayerbotAI::IsTank(member);
        candidate.healer = PlayerbotAI::IsHeal(member);
        candidate.charmed = !member->GetCharmerGUID().IsEmpty();
        candidate.wandUser = WieldsWand(member);
        candidate.melee = candidate.bot && memberAi->IsMelee(member);
        candidate.hunter = member->GetClass() == CLASS_HUNTER && HunterHasLoadedRangedWeapon(memberAi);
        candidate.rogue = member->GetClass() == CLASS_ROGUE;
        bool const rootedOutOfMelee = (member->HasAuraType(SPELL_AURA_MOD_ROOT) ||
            member->HasUnitState(UNIT_STATE_ROOT)) && !candidate.wandUser && !candidate.hunter &&
            !member->IsWithinMeleeRange(ally);
        candidate.canEngage = member->IsWithinDistInMap(ally, sPlayerbotAIConfig.sightDistance) &&
            !member->IsBeingTeleported() &&
            !member->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL) &&
            !member->HasUnitFlag(UNIT_FLAG_PACIFIED) &&
            member->IsValidAttackTarget(ally) && !rootedOutOfMelee;
        candidate.guidLo = member->GetGUID().GetRawValue(0);
        candidate.guidHi = member->GetGUID().GetRawValue(1);
        members[count] = member;
        ++count;
    }
    if (!inSoleBand)
    {
        {
            std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
            std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
            g_charmBreakSoleTracker.erase(key);
        }
        int const best = ai::CharmedAllySoleAttackerIndex(candidates, count);
        return best >= 0 ? members[best] : nullptr;
    }
    std::uint64_t const key = tbhost::GuidKey(ally->GetGUID());
    std::lock_guard<std::mutex> lock(g_charmBreakRecoveryMutex);
    if (g_charmBreakSoleTracker.size() >= 128 && g_charmBreakSoleTracker.find(key) == g_charmBreakSoleTracker.end())
        g_charmBreakSoleTracker.clear();
    ai::CharmBreakSoleTrackerState& tracker = g_charmBreakSoleTracker[key];
    int const best = ai::CharmedAllySelectSoleAttacker(tracker, true, attackAllowed, ally->GetHealth(),
        WorldTimer::getMSTime(), candidates, count);
    if (!tracker.active)
        g_charmBreakSoleTracker.erase(key);
    if (best < 0)
        return nullptr;
    return members[best];
}

bool AttackersValue::CharmedAllyDamageBreakOpen(Unit* target, Player* player)
{
    if (!target || !player)
        return false;
    Player* ally = dynamic_cast<Player*>(target);
    if (!ally || ally == player)
        return false;
    Group* group = player->GetGroup();
    if (!group || ally->GetGroup() != group)
        return false;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    if (charmer.IsEmpty() || charmer.IsPlayer())
        return false;
    std::uint32_t const breakBelowPct = CharmerAuraBreakBelowPct(ally);
    if (!ai::CharmedAllyNeedsRoleCheck(true, true, false, breakBelowPct))
        return false;
    if (!DamageDealerRole(player))
        return false;
    std::uint32_t const healthPct = UnitHealthPct(ally);
    std::uint32_t const expectedAttackers = CountExpectedDamageDealers(group, ally);
    std::uint32_t const pendingDamagePct = CharmedAllyPendingDamagePct(ally, player);
    bool const recoveryAllowed = healthPct < ai::CharmedAllyStopBelowPct(breakBelowPct, pendingDamagePct, 1u) &&
        healthPct >= breakBelowPct && CharmedAllyDamageBreakRecoveryOpen(ally, player);
    Player* const sole = ai::CharmedAllyNeedsSoleAttacker(true, true, false, breakBelowPct, healthPct, true,
        recoveryAllowed, expectedAttackers, pendingDamagePct) ? CharmedAllyDamageBreakSoleAttacker(target, player) : nullptr;
    return ai::CharmedAllyMayAttackWithBreak(true, true, false, true, sole == player, breakBelowPct, healthPct,
        recoveryAllowed, expectedAttackers, pendingDamagePct);
}

bool AttackersValue::CharmedAllyDamageBreakCharmed(Unit* target, Player* player)
{
    if (!target || !player)
        return false;
    Player* ally = dynamic_cast<Player*>(target);
    if (!ally || ally == player)
        return false;
    Group* group = player->GetGroup();
    bool const sameGroup = group && ally->GetGroup() == group;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    return sameGroup && !charmer.IsEmpty() && !charmer.IsPlayer() && CharmerAuraBreakBelowPct(ally) != 0;
}

bool AttackersValue::CharmedAllyForbidsHarmful(Unit* target, Player* player)
{
    if (!target || !player)
        return false;
    Player* ally = dynamic_cast<Player*>(target);
    if (!ally || ally == player)
        return false;
    Group* group = player->GetGroup();
    bool const sameGroup = group && ally->GetGroup() == group;
    ObjectGuid const charmer = ally->GetCharmerGUID();
    return ai::CharmedAllyForbidsHarmful(sPlayerbotAIConfig.dungeonRunCharmYield, sameGroup, !charmer.IsEmpty(),
        charmer.IsPlayer(), CharmerAuraBreakBelowPct(ally));
}

bool AttackersValue::IsValid(Unit* target, Player* player, Player* owner, bool checkInCombat, bool validatePossibleTarget)
{
    Player* playerToCheckAgainst = owner != nullptr ? owner : player;

    // AiPlayerbot.DungeonRunCharmYield: a group member a creature is charming is nobody's target, an explicit attack
    // order included (the order itself is refused on the attack path), except a damage-break charm above its line.
    if (target && CharmedAllyOffLimits(target, playerToCheckAgainst))
        return false;
    bool const damageBreakAlly = target && CharmedAllyDamageBreakOpen(target, playerToCheckAgainst);

    // An explicit attack order is the player's pull: the target is valid before either
    // side has threat, so it passes the combat-only gate below until the pull begins.
    // Every other check (friendly, evade, range, CC, immunity) still applies.
    bool explicitAttackTarget = false;
    PlayerbotAI* viewerAi = PlayerbotAIStorage::Instance().GetAI(playerToCheckAgainst);
    if (target)
    {
        if (viewerAi)
            explicitAttackTarget = viewerAi->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get() == target->GetGUID();
    }
    // Self-defence: a unit that holds this player as its victim, or that damaged it
    // inside the answer window, passes the combat/evade/ignore pick gates below.
    // The damage hook is the only record of an attacker the core has already
    // dropped from getAttackers() (the evade / not-reachable combat stop), and
    // answering it starts no new fight.
    bool const selfDefence = target && viewerAi &&
        (target->GetVictim() == playerToCheckAgainst || viewerAi->WasRecentlyDamagedBy(target));
    // Validate possible target
    if (validatePossibleTarget && !selfDefence && !PossibleTargetsValue::IsValid(target, playerToCheckAgainst))
    {
        return false;
    }

    // This will be used on both enemy player and npc checks
    const bool inPvPProhibitedZone = sPlayerbotAIConfig.IsInPvpProhibitedZone(sServerFacade.GetAreaId(target));

    // If the target is a player
    Player* enemyPlayer = dynamic_cast<Player*>(target);
    if (enemyPlayer && !damageBreakAlly)
    {
        // Don't consider enemy players if neither the battleground pvp
        // strategy nor the open-world seek role is set.
        if (PlayerbotAI* targetAi = PlayerbotAIStorage::Instance().GetAI(playerToCheckAgainst))
        {
            if (!targetAi->HasStrategy("pvp", BotState::BOT_STATE_COMBAT) &&
                !WorldPvpSeekChecks::IsSeeking(targetAi, playerToCheckAgainst))
            {
                return false;
            }
        }

        // A masterless random bot that died to this named player recently does not
        // INITIATE a fight with it again; the Ashenvale loop ran every ~60 s because
        // both sides kept re-selecting each other after each revive. Owned bots (real
        // master) are exempt. Same gate as EnemyPlayersValue: while the bot is out of
        // combat with no attackers the avoided killer is refused (duel/RTI paths below
        // still apply); once the bot is in combat, normal selection applies and
        // retaliation works against melee, ranged and casters with no new heuristics.
        if (PlayerbotAI* playerAi = PlayerbotAIStorage::Instance().GetAI(playerToCheckAgainst))
        {
            if (!playerAi->HasRealPlayerMaster() && playerAi->ShouldAvoidPlayerKiller(enemyPlayer->GetName()))
            {
                if (!player->IsInCombat() && player->getAttackers().empty())
                {
                    Unit* rtiTarget = nullptr;
                    if (!playerAi->HasActivePlayerMaster())
                        rtiTarget = PAI_VALUE(Unit*, "rti target");
                    if (target != rtiTarget)
                        return false;
                }
            }
        }
        // If the enemy player is in a PVP Prohibited zone
        if (inPvPProhibitedZone)
        {
            return false;
        }

        const bool isDuelOpponent = DuelOpponentGuid(player) == target->GetGUID();

        // Don't check distance on duel opponents
        if (!isDuelOpponent)
        {
            // If the enemy player is not within sight distance
            if (!enemyPlayer->IsWithinDist(playerToCheckAgainst, EnemyPlayerValue::GetMaxAttackDistance(playerToCheckAgainst), false))
            {
                return false;
            }
        }

        // Unlike the NPC branch below, this had no actual-combat check at all: a stale
        // "current target"/"old target" reference to a player who stopped fighting long ago
        // (or was never fighting to begin with) stayed "valid" forever just by being nearby
        // and PvP-flagged, keeping "has attackers" true and the bot latched into combat
        // state with nothing to do (see AttackersValue::AddTargetsOf and InCombat()).
        if (checkInCombat && !explicitAttackTarget && !isDuelOpponent && !selfDefence &&
            !InCombat(target, player, (player == owner)))
        {
            bool isRtiTarget = false;
            if (PlayerbotAIStorage::Instance().GetAI(player) && !PlayerbotAIStorage::Instance().GetAI(player)->HasActivePlayerMaster())
            {
                Unit* rtiTarget = PAI_VALUE(Unit*, "rti target");
                if (target == rtiTarget)
                    isRtiTarget = true;
            }

            if (!isRtiTarget)
                return false;
        }
    }
    // If the target is a NPC
    else if (!enemyPlayer)
    {
        // Some callers (GrindTargetValue::FindTargetForGrinding, PullRequestAction)
        // pass validatePossibleTarget=false to reuse this function purely for its
        // combat/evade checks, which skips the friendliness gate above entirely.
        // Re-check here so a friendly NPC referenced by a stale "current target"/
        // "attack target"/"pull target" (the same staleness this function already
        // guards against for players, above) is never treated as a valid attacker.
        if (sServerFacade.IsFriendlyTo(playerToCheckAgainst, target))
        {
            return false;
        }

        // If the target is not fighting the player (and if the owner bot is not pulling the target)
        if (checkInCombat && !explicitAttackTarget && !selfDefence &&
            !InCombat(target, player, (player == owner)))
        {
            bool isRtiTarget = false;
            if (PlayerbotAIStorage::Instance().GetAI(player) && !PlayerbotAIStorage::Instance().GetAI(player)->HasActivePlayerMaster())
            {
                Unit* rtiTarget = PAI_VALUE(Unit*, "rti target");
                if (target == rtiTarget)
                    isRtiTarget = true;
            }

            if(!isRtiTarget)
                return false;
        }

        // If the target is a player's pet and in a PvP prohibited zone
        if (target->GetGUID().IsPet() && inPvPProhibitedZone)
        {
            return false;
        }

        // If the target is evading - unless it is the unit that just hit the bot:
        // the core's own evade flag is no reason to leave a self-defence target.
        const Creature* creature = dynamic_cast<Creature*>(target);
        if (creature && !selfDefence)
        {
            if (creature->IsInEvadeMode())
            {
                return false;
            }
        }
    }

    if (!selfDefence && IgnoreTarget(target, playerToCheckAgainst))
        return false;

    return true;
}

bool AttackersValue::IsKeepoutSetAside(Unit* target, Player* bot)
{
    PlayerbotAI* ai = target && bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (!ai)
        return false;
    std::map<ObjectGuid, uint32>& setAside =
        ai->GetAiObjectContext()->GetValue<std::map<ObjectGuid, uint32>&>("keepout set aside")->Get();
    if (setAside.empty())
        return false;
    auto entry = setAside.find(target->GetGUID());
    if (entry == setAside.end())
        return false;
    bool const isKeepoutCreature = PossibleTriggersValue::KeepoutFor(target) != nullptr;
    bool const live = WorldTimer::getMSTime() < entry->second;
    bool const isTank = PlayerbotAI::IsTank(bot);
    // Line of sight and the ring test only for a mob that is no keep-out
    // creature, and only while the entry could still hold (no world scan: the
    // cached "possible triggers" list is the one the hold plans against).
    bool hitsBotInSight = false;
    bool stillRinged = false;
    if (live && !isTank && !isKeepoutCreature)
    {
        hitsBotInSight = target->GetVictim() == bot && bot->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS);
        if (!hitsBotInSight)
        {
            // Ringed means: a listed creature of the cached list stands within
            // its release ring of the mob. A mob with none counts as unringed
            // at any distance from the bot (dragged out far, or run to a
            // healer): a wrong lift costs one walk and one 3 s hold, and the
            // set-aside then sticks again.
            float const tx = target->GetPositionX(), ty = target->GetPositionY();
            std::list<ObjectGuid> const& triggers =
                ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible triggers")->Get();
            for (ObjectGuid const& guid : triggers)
            {
                Unit* unit = ai->GetUnit(guid);
                CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit);
                if (!row)
                    continue;
                float const dx = tx - unit->GetPositionX(), dy = ty - unit->GetPositionY();
                if (CreatureAuraSetAsideRinged(*row, std::sqrt(dx * dx + dy * dy)))
                {
                    stillRinged = true;
                    break;
                }
            }
        }
    }
    if (CreatureAuraSetAsideHolds(live, isKeepoutCreature, isTank, hitsBotInSight, stillRinged))
        return true;
    setAside.erase(entry);
    return false;
}

bool AttackersValue::IsRunningMob(Unit* unit)
{
    if (!unit)
        return false;
    if (unit->HasUnitState(UNIT_STATE_FLEEING))
        return true;
    switch (unit->GetMotionMaster()->GetCurrentMovementGeneratorType())
    {
        case FLEEING_MOTION_TYPE:
        case TIMED_FLEEING_MOTION_TYPE:
        case ASSISTANCE_MOTION_TYPE:
        case ASSISTANCE_DISTRACT_MOTION_TYPE:
            return true;
        default:
            return false;
    }
}

float AttackersValue::RunnerDropYd(Unit* target, Player* bot)
{
    // An uninitialized spline answers (0,0,0): never read as the end of a run.
    bool const runEndKnown = target->movespline->Initialized() && !target->movespline->Finalized();
    float const runEndZ = runEndKnown ? target->movespline->FinalDestination().z : 0.0f;
    return ai::RunnerDropYd(bot->GetPositionZ(), target->GetPositionZ(), runEndKnown, runEndZ);
}

// The way from `bot` to the lower of `target` and the end of its run: complete
// (PATHFIND_NORMAL) or not, and a cliff on it (ai::PathHasCliff). One navmesh
// path; the caller holds the verdict for kRunnerLedgeReadMs.
static void ReadRunnerWay(Unit* target, Player* bot, bool& complete, bool& cliff)
{
    float tx = target->GetPositionX(), ty = target->GetPositionY(), tz = target->GetPositionZ();
    if (target->movespline->Initialized() && !target->movespline->Finalized())
    {
        G3D::Vector3 const end = target->movespline->FinalDestination();
        if (end.z < tz)
        {
            tx = end.x;
            ty = end.y;
            tz = end.z;
        }
    }
    PathGenerator path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.CalculatePath(tx, ty, tz, false);
    complete = path.GetPathType() == PATHFIND_NORMAL;
    std::vector<ai::RunnerPathPoint> points;
    ai::RunnerPathPoint front;
    front.x = bot->GetPositionX();
    front.y = bot->GetPositionY();
    front.z = bot->GetPositionZ();
    points.push_back(front);
    for (G3D::Vector3 const& v : path.GetPath())
    {
        ai::RunnerPathPoint point;
        point.x = v.x;
        point.y = v.y;
        point.z = v.z;
        points.push_back(point);
    }
    cliff = ai::PathHasCliff(points);
}

bool AttackersValue::RunnerLetGoAtLedge(Unit* target, Player* bot)
{
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (!ai)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();
    std::map<ObjectGuid, ai::RunnerLedgeEntry>& book =
        context->GetValue<std::map<ObjectGuid, ai::RunnerLedgeEntry>&>("runners let go")->Get();
    uint32 const now = WorldTimer::getMSTime();
    // Every access: what ran out goes, and the book never grows past its cap.
    ai::PurgeRunnerBook(book, now);
    if (!target || target->IsPlayer() || !target->IsInWorld() || !bot->IsInWorld() ||
        target->GetMapId() != bot->GetMapId())
        return false;
    bool const running = IsRunningMob(target);
    if (!running && book.empty())
        return false; // the common case: nothing to read
    ObjectGuid const guid = target->GetGUID();
    // An explicit attack order (the player's or the commander's) is chased:
    // it clears any let-go of that target too.
    if (context->GetValue<ObjectGuid>("explicit attack target")->Get() == guid)
    {
        book.erase(guid);
        return false;
    }
    ai::RunnerFacts facts;
    facts.alive = target->IsAlive();
    facts.running = running;
    facts.dropYd = RunnerDropYd(target, bot);
    auto entry = book.find(guid);
    if (entry != book.end() && entry->second.letGoUntil > now)
    {
        if (facts.alive && ai::RunnerStaysLetGo(true, now, entry->second.letGoUntil, facts.dropYd))
            return true;
        entry->second.letGoUntil = 0; // back up on the bot's floor (or dead): a target again
    }
    // The cheap filters first: a ledge candidate of a bot bound to an active
    // dungeon run (random bots and normal groups are never touched).
    if (!ai::RunnerOverLedge(facts) || !TortoiseBots::RunReleaseHold::HeldByRun(bot))
        return false;
    bool complete = true, cliff = false;
    if (entry != book.end() && entry->second.readUntil > now)
    {
        cliff = entry->second.cliff; // the verdict below: an incomplete way is stored as a cliff
    }
    else
    {
        ReadRunnerWay(target, bot, complete, cliff);
        cliff = cliff || !complete;
        ai::RunnerLedgeEntry& read = book[guid];
        read.readUntil = now + ai::kRunnerLedgeReadMs;
        read.cliff = cliff;
        entry = book.find(guid);
    }
    if (!ai::LetRunnerGoAtLedge(true, false, facts, true, cliff))
        return false;
    entry->second.letGoUntil = now + ai::kRunnerLetGoMs;
    ai::PurgeRunnerBook(book, now);
    return true;
}

bool AttackersValue::IsTrainingDummyUnit(Unit* unit)
{
    Creature* creature = unit && unit->IsCreature() ? static_cast<Creature*>(unit) : nullptr;
    if (!creature)
        return false;
    // Per-tick path: the entry list, then the per-entry cached name verdict, and the movement facts only for a creature
    // whose name says dummy (TrainingDummyPolicy.h).
    return IsTrainingDummyCached(TrainingDummyNames(), creature->GetEntry(),
        [creature]() -> std::string_view
        {
            CreatureTemplate const* tpl = creature->GetCreatureTemplate();
            return tpl ? std::string_view(tpl->Name) : std::string_view(creature->GetName());
        },
        [creature]()
        {
            // Cannot move: stationary by default movement, or rooted.
            return creature->GetDefaultMovementType() == IDLE_MOTION_TYPE || creature->HasUnitState(UNIT_STATE_ROOT);
        });
}

bool AttackersValue::IgnoresTrainingDummy(Unit* target, Player* bot)
{
    PlayerbotAI* botAi = target && bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (!botAi || !IsTrainingDummyUnit(target))
        return false;
    bool const orderedTarget = botAi->GetAiObjectContext()->GetValue<ObjectGuid>("explicit attack target")->Get() == target->GetGUID();
    return IgnoreTrainingDummy(true, orderedTarget);
}

bool AttackersValue::IgnoreTarget(Unit* target, Player* playerToCheckAgainst)
{
    if (!PlayerbotAIStorage::Instance().GetAI(playerToCheckAgainst))
        return false;

    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(playerToCheckAgainst);
    AiObjectContext* context = ai->GetAiObjectContext();

    // Chases stop at ledges: a runner more than 6 yd below the bot's floor
    // (or running there) is let go, and stays let go while it is down there.
    if (RunnerLetGoAtLedge(target, playerToCheckAgainst))
        return true;

    // A target the bot gave up on (out of line of sight with no way to close the
    // distance, see ReachTargetAction) is left alone for a while - unless it comes
    // after the bot itself, in which case it is plainly reachable. A creature that is
    // evading, or that the core has flagged as unable to reach the bot, is the
    // exception to that exception: it "attacks" the bot from a place it cannot be
    // reached from, so treating it as reachable erased the give-up on the next tick,
    // kept it in the bot's attacker list (combat never ended) and had the bot re-target
    // it forever (a Murloc Streamrunner held a bot for 15+ minutes at victim=1,
    // inLos=1, notreach=1, botmove=0).
    bool const cannotBeReached = target->IsCreature() &&
        (static_cast<Creature*>(target)->IsInEvadeMode() || static_cast<Creature*>(target)->CanNotReachTarget());

    std::map<ObjectGuid, uint32>& unreachable = context->GetValue<std::map<ObjectGuid, uint32>&>("unreachable targets")->Get();
    auto givenUp = unreachable.find(target->GetGUID());
    if (givenUp != unreachable.end())
    {
        if (WorldTimer::getMSTime() < givenUp->second &&
            (cannotBeReached || target->GetVictim() != playerToCheckAgainst || !playerToCheckAgainst->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)))
            return true;
        unreachable.erase(givenUp);
    }

    // A target the creature aura keep-out set aside (its own book, see
    // IsKeepoutSetAside).
    if (IsKeepoutSetAside(target, playerToCheckAgainst))
        return true;

    // The same for the kind of creature: after a give-up the bot leaves that kind alone for
    // a while, so a spot full of them is not given up on one creature at a time.
    if (target->IsCreature())
    {
        std::map<uint32, uint32>& unreachableKinds = context->GetValue<std::map<uint32, uint32>&>("unreachable entries")->Get();
        auto givenUpKind = unreachableKinds.find(target->GetEntry());
        if (givenUpKind != unreachableKinds.end())
        {
            if (WorldTimer::getMSTime() < givenUpKind->second &&
                (cannotBeReached || target->GetVictim() != playerToCheckAgainst || !playerToCheckAgainst->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)))
                return true;
            unreachableKinds.erase(givenUpKind);
        }
    }

    // A creature that stands in a capital city is no grind target. Gamon and his kind are
    // attackable on purpose and sit at the auction house, inside the level window of the
    // level-10 bots that come to sell or train - two of them died to him in one morning.
    // Unprompted only: a creature that attacks the bot is fought like any other.
    if (ai->GetState() == BotState::BOT_STATE_NON_COMBAT && target->GetTypeId() == TYPEID_UNIT)
    {
        uint32 const zone = target->GetZoneId();
        bool capital = zone == 1637 || zone == 1519 || zone == 1537 || zone == 1657 || zone == 1497 || zone == 1638;
        if (!capital)
            if (AreaTableEntry const* area = sAreaTableStore.LookupEntry(zone))
                capital = area && (area->Flags[0] & uint32(AreaFlags::LinkedChat)) != 0;
        if (capital)
            return true;
        // Hostile-town guard: target stands among guards hostile to this bot's team
        // (static spawn data, 60 yd around the target). Random masterless bots only;
        // retaliation preserved (NON_COMBAT gate above): a guard that attacks the bot
        // is fought like any other. Own-team guards never trigger the helper.
        if (sPlayerbotAIConfig.avoidHostileTowns && !ai->HasRealPlayerMaster() &&
            WorldPosition(target).IsGuardedHostileTownFor(playerToCheckAgainst))
            return true;
    }

    // Ignore hard hostiles while not already fighting - but never a mob that
    // is already fighting this bot. The old shape refused a +6 attacker on a
    // long trip outright, which kept it out of "attackers", "has attackers"
    // and the grind pick alike: no combat state, no revenge order, the bot
    // walked on while being hit. Answering pulls nothing new; flee and
    // outnumbered still decide whether the fight is winnable.
    bool const alreadyFightingBot = target->GetVictim() == playerToCheckAgainst ||
        target->GetThreatManager().GetThreat(playerToCheckAgainst) > 0.0f;
    if (ai::ShouldIgnoreHardHostile((int)target->GetLevel(), (int)playerToCheckAgainst->GetLevel(), alreadyFightingBot) && ai->GetState() == BotState::BOT_STATE_NON_COMBAT)
    {
        // When traveling a long distance.
        if (AI_VALUE(bool, "travel target traveling") && AI_VALUE2(float, "distance", "travel target") > sPlayerbotAIConfig.reactDistance)
            return true;

        //When moving to master far away.
        if ((ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
            ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)) &&
            AI_VALUE2(bool, "trigger active", "out of react range"))
            return true;

        if (ai->GetMaster() && !ai->HasActivePlayerMaster())
        {
            Player* player = ai->GetMaster();

            //When master is traveling a long distance.
            if (PAI_VALUE(bool, "travel target traveling") && PAI_VALUE2(float, "distance", "travel target") > sPlayerbotAIConfig.reactDistance)
                return true;
        }
    }

    Player* enemyPlayer = dynamic_cast<Player*>(target);

    if (!enemyPlayer)
    {
        // Training dummies are never picked on the bot's own: not as an attacker, a target or a grind target.
        // They never die, so a bot that took one stood in the capital and hit it for good. An explicit attack
        // order (a commander's `attack`, the bench's dummy trial) is the one way onto a dummy.
        if (IgnoresTrainingDummy(target, playerToCheckAgainst))
            return true;
    }

    return false;
}

std::string AttackersValue::Format()
{
    std::ostringstream out;

    for (auto& target : value)
    {
        if(target != value.front())
        out << ",";

        WorldObject* wo = ai->GetWorldObject(target);

        if (wo)
            out << wo->GetName();
        else
            out << target.ToString();
    }

    return out.str();
}

std::list<ObjectGuid> AttackersTargetingMeValue::Calculate()
{
    std::list<ObjectGuid> result;

    const std::list<ObjectGuid>& attackers = AI_VALUE(std::list<ObjectGuid>, "attackers");
    for (const ObjectGuid& attackerGuid : attackers)
    {
        Unit* attacker = ai->GetUnit(attackerGuid);
        if (attacker && (attacker->GetVictim() == bot || attacker->GetVictim() == bot))
        {
            result.push_back(attackerGuid);
        }
    }

    return result;
}
