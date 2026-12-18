
#include "playerbot/GroupMembers.h"
#include "playerbot/playerbot.h"
#include "PartyMemberToHeal.h"
#include "AttackersValue.h"
#include "playerbot/strategy/actions/FankrissRaidActions.h"
#include "playerbot/policy/raid/FankrissRaidPolicy.h"
#include "playerbot/strategy/actions/PatchwerkSafety.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/SeekAuraPolicy.h"
#include "HealerCoverage.h"
#include "playerbot/HealTargetPolicy.h"
#include "playerbot/HealReachPolicy.h"
#include "playerbot/policy/combat/LeaderFightJoinPolicy.h"
#include "playerbot/HealerManaPolicy.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/RaidTankRolePolicy.h"
#include "playerbot/policy/class/BopTargetPolicy.h"
#include "playerbot/strategy/actions/VictimEscapeActions.h"
#include "../../../runtime/CommandedGroupQuery.h"
#include "ObjectAccessor.h"
#include <algorithm>
#include "playerbot/HealingTriagePolicy.h"
#include <map>
#include "Spell.h"
#include "SpellInfo.h"
#include "host/TbGuidKey.h"

using namespace ai;

// The guid of the player this one duels, empty when there is no duel.
static ObjectGuid DuelOpponentGuid(Player const* player)
{
    return player->duel && player->duel->Opponent ? player->duel->Opponent->GetGUID() : ObjectGuid::Empty;
}

// The member holding a raid flag (main tank / main assist): ForeverCore keeps them as member flags, set on one
// slot at a time, so the first slot that carries the flag is the holder. Empty when nobody holds it.
static ObjectGuid GroupFlagHolder(Group const* group, uint8 flag)
{
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (slot.flags & flag)
            return slot.guid;
    return ObjectGuid::Empty;
}

// What one effect of a cast would do to a target, 0 when the effect is past the spell's own effects.
static int32 SpellCalculateDamage(Spell* spell, uint32 effect, Unit* target)
{
    SpellInfo const* info = spell->GetSpellInfo();
    if (!info || effect >= info->GetEffects().size())
        return 0;
    return static_cast<int32>(spell->CalculateDamage(info->GetEffect(static_cast<SpellEffIndex>(effect)), target));
}

class IsTargetOfHealingSpell : public SpellEntryPredicate
{
public:
    virtual bool Check(SpellInfo const* spell)
    {
        return PlayerbotAI::IsHealSpell(spell);
    }
};

uint32 getIncomingdamage(Unit const* pTarget)
{
    uint32 damage = 0;
    for (auto const& pAttacker : pTarget->getAttackers())
        if (pAttacker->IsWithinMeleeRange(pTarget))
            damage += uint32((pAttacker->GetWeaponDamageRange(BASE_ATTACK, MINDAMAGE) + pAttacker->GetWeaponDamageRange(BASE_ATTACK, MAXDAMAGE)) / 2);

    return damage;
}

// A tank is engaged with a boss while a boss is its target or attacks it: an
// ai_dungeon_boss row or a plan's boss step on its map, or a world boss. A
// quiet seat never leaves a tank on a boss.
static bool EngagedWithBoss(Unit* tank)
{
    auto boss = [](Unit* unit)
    {
        if (!unit || !unit->IsCreature())
            return false;
        Creature* creature = static_cast<Creature*>(unit);
        return creature->isWorldBoss() ||
            ai::DungeonPlanSnapshot()->IsBossEntry(creature->GetMapId(), creature->GetEntry());
    };
    if (boss(tank->GetVictim()))
        return true;
    for (Unit* attacker : tank->getAttackers())
        if (boss(attacker))
            return true;
    return false;
}

bool compareByHealth(const Unit *u1, const Unit *u2)
{
    return u1->GetHealthPct() < u2->GetHealthPct();
}

// Direct heals other group members are casting at each target right now
// (HealComm-style): base spell amounts of cast-time heals still in their cast
// bar, keyed by target. Healers that ignored these all started big heals on
// the same tank; Patchwerk measured ~63% overheal on the tanks.
// Runs ONCE per value refresh (1 s TTL) over the bot's own group slots —
// at most 40 members, never the spatial grid — so the dozen heal-action
// checks per tick share one bounded scan. Ungrouped bots return an empty
// map without touching the grid. Only live group casters count; dead
// targets collect nothing (a corpse needs no heal credit).
std::map<ObjectGuid, uint32> IncomingHealsValue::Calculate()
{
    std::map<ObjectGuid, uint32> incoming;
    Group* group = bot->GetGroup();
    if (!group)
        return incoming;
    for (Player* caster : LiveGroupMembers(group))
    {
        if (!caster || caster == bot || !caster->IsAlive())
            continue;
        Spell* spell = caster->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        if (!spell || spell->getState() != SPELL_STATE_PREPARING || !PlayerbotAI::IsHealSpell(spell->m_spellInfo))
            continue;
        Unit* target = ai->GetUnit(spell->m_targets.GetUnitTargetGUID());
        if (!target || !target->IsAlive())
            continue;
        for (size_t effect = 0, n = std::min<size_t>(3, spell->m_spellInfo->GetEffects().size()); effect < n; ++effect)
        {
            if (spell->m_spellInfo->GetEffects()[effect].Effect != SPELL_EFFECT_HEAL)
                continue;
            int32 const amount = SpellCalculateDamage(spell, effect, target);
            if (amount > 0)
                incoming[target->GetGUID()] += uint32(amount);
        }
    }
    return incoming;
}

uint32 ai::GetIncomingHeal(PlayerbotAI* ai, Unit* target)
{
    if (!target)
        return 0;
    std::map<ObjectGuid, uint32> const incoming =
        ai->GetAiObjectContext()->GetValue<std::map<ObjectGuid, uint32>>("incoming heals")->Get();
    auto const it = incoming.find(target->GetGUID());
    return it == incoming.end() ? 0 : it->second;
}

// The heal pick's effective health for one unit: incoming heals credited and predicted damage applied exactly as the
// pick's candidate carries them (damage only under preheal). Every top-up gate classifies this, never raw health.
float ai::EffectiveHealHealthPct(PlayerbotAI* ai, Unit* target)
{
    if (!ai || !target)
        return 100.0f;
    uint32 const incomingDamage =
        ai->HasStrategy("preheal", BotState::BOT_STATE_COMBAT) ? getIncomingdamage(target) : 0;
    return HealEffectiveHealthPct(target->GetHealth(), target->GetMaxHealth(), GetIncomingHeal(ai, target),
        incomingDamage, sPlayerbotAIConfig.lowHealth);
}

float ai::HealReachLimit(PlayerbotAI* ai)
{
    return HealReachLimitFor(ai->GetBot()->InBattleground(), ai->GetRange("heal"), sPlayerbotAIConfig.healDistanceBg,
        sPlayerbotAIConfig.contactDistance);
}

bool ai::AnotherHealerCoversAlly(PlayerbotAI* ai, Unit* ally, float maxDistance)
{
    Player* bot = ai->GetBot();
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group || !ally)
        return false;

    // A critical ally is never "covered": every healer may walk to it.
    if (!CoverApplies(ally->GetHealthPct(), float(sPlayerbotAIConfig.criticalHealth)))
        return false;

    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || member == ally)
            continue;
        uint8 const cls = member->GetClass();
        bool const classCanHeal = cls == CLASS_PRIEST || cls == CLASS_PALADIN || cls == CLASS_DRUID || cls == CLASS_SHAMAN;
        bool const sameMap = member->GetMap() == bot->GetMap();
        if (HealerCoversAlly(member->IsAlive(), sameMap, sameMap ? member->GetDistance(ally) : 0.0f,
                maxDistance, classCanHeal,
                [member]()
                {
                    uint32 const maxMana = member->GetMaxPower(POWER_MANA);
                    float const manaPct = maxMana ? member->GetPower(POWER_MANA) * 100.0f / maxMana : 100.0f;
                    return HealerFitToCover(member->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL),
                        member->IsSilenced(SPELL_SCHOOL_MASK_ALL) || member->HasUnitFlag(static_cast<UnitFlags>(UNIT_FLAG_PACIFIED)), manaPct);
                },
                [member]() { return PlayerbotAI::IsHeal(member); },
                [member, ally]() { return member->IsWithinLOSInMap(ally, LINEOFSIGHT_ALL_CHECKS); }))
            return true;
    }
    return false;
}

Unit* PartyMemberToHeal::Calculate()
{
    // A Patchwerk healer keeps its fixed tank seat while assigned tanks fight him.
    if (bot->GetMapId() == 533)
        if (Player* assigned = PatchwerkHealingTarget(ai))
            if (Check(assigned))
                return assigned;

    // AiPlayerbot.DungeonRunTankPostHealers: a healer held on a post's tank heals that tank or nobody. Dispels, buffs
    // and resurrections keep their own picks, and a healer with no duty keeps today's.
    if (Player* held = FindTankPostHealDuty(ai, bot).holder)
        return TankPostHealPickOf(true, Check(held)) == TankPostHealPick::Holder ? held : nullptr;

    HealingBands const bands{float(sPlayerbotAIConfig.criticalHealth), float(sPlayerbotAIConfig.lowHealth),
        float(sPlayerbotAIConfig.mediumHealth), float(sPlayerbotAIConfig.almostFullHealth)};
    bool const preHealing = ai->HasStrategy("preheal", BotState::BOT_STATE_COMBAT);
    bool const focused = ai->HasStrategy("focus heal targets", BotState::BOT_STATE_COMBAT);
    // The layout seat this healer took (a mid-raid joiner's focus list is not
    // one) and whether its tank is quiet: only a quiet second seat on the tank
    // may help the raid, so the tank keeps its first healer. A player who
    // edits the focus list keeps the tank healer but loses the raid assist.
    bool quietSeat = false;
    if (focused && sPlayerbotAIConfig.raidTankHealerAssist)
    {
        TortoiseBots::BotCommands::RaidTankSeat const seat =
            TortoiseBots::BotCommands::RaidTankHealerSeat(bot);
        std::list<ObjectGuid> const focus =
            ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("focus heal targets")->Get();
        std::vector<uint64_t> focusRaw;
        focusRaw.reserve(focus.size());
        for (ObjectGuid const& guid : focus)
            focusRaw.push_back(TortoiseBots::guid::Key(guid));
        std::vector<uint64_t> assignedRaw;
        assignedRaw.reserve(seat.assigned.size());
        for (ObjectGuid const& guid : seat.assigned)
            assignedRaw.push_back(TortoiseBots::guid::Key(guid));
        Unit* tank = seat.seated && FocusListIsLayoutAssignment(focusRaw, assignedRaw)
            ? ai->GetUnit(seat.tank)
            : nullptr;
        if (tank)
        {
            uint32 const incoming = getIncomingdamage(tank);
            float const effective = tank->GetMaxHealth()
                ? 100.0f * (tank->GetHealth() > incoming ? tank->GetHealth() - incoming : 0) /
                    tank->GetMaxHealth()
                : 100.0f;
            quietSeat = TankSeatQuiet(seat.seated, seat.seat, true, tank->IsAlive(),
                EngagedWithBoss(tank), effective);
        }
    }
    std::map<ObjectGuid, uint32> const incomingHeals =
        ai->GetAiObjectContext()->GetValue<std::map<ObjectGuid, uint32>>("incoming heals")->Get();
    std::size_t healerOrdinal = 0;
    std::size_t totalHealers = 1;

    // One bounded raid-roster pass, including human healers. No nearby-world scan
    // per candidate. Focused healers own their assignment rather than a raid slot.
    for (Player* player : LiveGroupMembers(bot->GetGroup()))
    {
        if (!Check(player))
            continue;
        PlayerbotAI* peer = PlayerbotAIStorage::Instance().GetAI(player);
        if (!focused && peer && ai->IsHeal(player) &&
            !peer->HasStrategy("focus heal targets", BotState::BOT_STATE_COMBAT) &&
            !player->HasUnitState(UNIT_STAT_CAN_NOT_REACT) && !player->IsNonMeleeSpellCast(true) &&
            player->GetMaxPower(POWER_MANA) &&
            100.0f * player->GetPower(POWER_MANA) / player->GetMaxPower(POWER_MANA) > sPlayerbotAIConfig.lowMana)
        {
            ++totalHealers;
            if (player->GetGUID() < bot->GetGUID())
                ++healerOrdinal;
        }
    }

    // t1105h J1: a member a needs_aura unit attacks (a Shade of Jin'do, only in his fight) is weighted up. Only on a
    // map with such a row and with AiPlayerbot.DungeonRunAuraGatedTargets on, so every other heal pick is unchanged.
    bool const huntOn = sPlayerbotAIConfig.dungeonRunAuraGatedTargets &&
        GetBossTactics().HasRequiredAuraMap(bot->GetMapId());
    auto const HuntedByGatedUnit = [this](Unit* target)
    {
        for (Unit* attacker : target->getAttackers())
            if (attacker && attacker->IsAlive() && attacker->GetVictim() == target && attacker->IsCreature() &&
                GetBossTactics().RequiredAura(bot->GetMapId(), attacker->GetEntry()) != 0)
                return true;
        return false;
    };
    // DungeonRunSeekMeetNoHeal: the open meet's puller, read once per pick (0: the key is off or no meet is open), so
    // a candidate costs one guid compare. Only the puller itself pays for the incoming-damage scan.
    std::uint64_t const meetPuller = SeekMeetHealPuller(bot->GetInstanceId());
    auto const meetHealHeld = [&](Unit* target)
    {
        if (!SeekMeetHealWalker(TortoiseBots::guid::Key(target->GetGUID()), meetPuller))
            return false;
        return SeekMeetHealHeld(sPlayerbotAIConfig.dungeonRunSeekMeetNoHeal, true, true,
            SeekMeetHealHpAfterIncoming(target->GetHealthPct(), getIncomingdamage(target), target->GetMaxHealth()));
    };
    std::vector<HealingCandidate> candidates;
    std::map<uint64, Unit*> targets;
    auto addTarget = [&](Unit* target, bool tank, bool pet)
    {
        if (!Check(target))
            return;
        // DungeonRunSeekMeetNoHeal: while the pulled Son's meet is open, its puller is not a heal target (a heal on it
        // adds threat on the Son and peels it onto the healer) unless its hp after the incoming hits is under 40 %.
        // One check for every pick through this value (HoTs and Power Word: Shield included).
        if (meetHealHeld(target))
            return;
        // Issue #904: in combat an ally this healer cannot reach from where it
        // stands and another healer covers is that healer's to heal. Dropping it
        // here (not just refusing the walk) lets this healer fall back to somebody
        // it can reach, instead of picking the far ally and then standing idle.
        // The covering healer is in reach of the ally, so it keeps the ally in its
        // own list: nobody drops an ally nobody else can heal. Out-of-reach is
        // tested distance first, line of sight only inside the range.
        if (ai->IsStateActive(BotState::BOT_STATE_COMBAT))
        {
            float const reachLimit = HealReachLimit(ai);
            if (DropCoveredCandidate(target->GetHealthPct(), float(sPlayerbotAIConfig.criticalHealth),
                [&]() { return bot->GetDistance(target) > reachLimit ||
                    !bot->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS); },
                [&]() { return AnotherHealerCoversAlly(ai, target, reachLimit); }))
                return;
        }
        auto const incoming = incomingHeals.find(target->GetGUID());
        uint32 const creditedHealth = HealthWithIncoming(target->GetHealth(), target->GetMaxHealth(),
            incoming == incomingHeals.end() ? 0 : incoming->second, sPlayerbotAIConfig.lowHealth);
        HealingCandidate candidate{TortoiseBots::guid::Key(target->GetGUID()), creditedHealth,
            target->GetMaxHealth(), preHealing ? getIncomingdamage(target) : 0,
            tank, pet, false,
            sServerFacade.IsWithinLOSInMap(bot, target)};
        candidate.hunted = huntOn && HuntedByGatedUnit(target);
        if (!NeedsPartyHealing(candidate, bands))
            return;
        // D2: with the reserve key on, a top-up candidate the live row refuses is not a pick: the heal falls to a
        // tank, the boss's victim or a member in a lower tier rather than every healer idling on a refused band. The
        // reserve classifies the candidate on the same effective health triage does, never on raw health.
        if (HealReserveRefusesTopUp(ai, bot, target, PredictedHealHealth(candidate)))
            return;
        if (targets.emplace(candidate.guid, target).second)
            candidates.push_back(candidate);
    };

    // A focus-heal list must not leak into opportunistic NPC, pet or selection healing.
    if (!focused)
    {
        Unit* selected = ai->GetUnit(bot->GetTarget());
        addTarget(selected, selected && selected->IsPlayer() && ai->IsTank(static_cast<Player*>(selected)),
            selected && selected->IsPet());
        if (GuidPosition rpgTarget = AI_VALUE(GuidPosition, "rpg target"))
            addTarget(rpgTarget.GetCreature(bot->GetInstanceId()), false, false);
    }

    for (Player* player : GetPartyMembers())
    {
        addTarget(player, ai->IsTank(player), false);
        Pet* pet = player->GetPet();
        if (!focused && sServerFacade.IsAlive(player) && pet && CanHealPet(pet))
            addTarget(pet, false, true);
    }

    // A quiet tank seat helps the raid: an injured group member in sight and
    // inside heal range, below 70%. The seat keeps its own targets' line of
    // sight exemption; these helpers get none, and no walk into sight.
    if (quietSeat)
    {
        float const reach = HealReachLimit(ai);
        for (Player* player : LiveGroupMembers(bot->GetGroup()))
            if (player != bot &&
                RaidAssistCandidate(true, sServerFacade.IsWithinLOSInMap(bot, player),
                    bot->GetDistance(player) <= reach,
                    player->GetHealthPct()))
                addTarget(player, ai->IsTank(player), false);
    }

    // An out-of-LOS candidate is only a fallback: a visible one at the same
    // urgency wins, and with nobody visible the healer may walk into LOS only
    // when it can move. HealingAssignment spreads the healers across the most
    // urgent band, never onto somebody at full health.
    // Entangle can relocate a "fankriss healing" healer. Keep the triage, but
    // use a reachable injured ally before walking back across the room.
    if (FankrissHealingActive(ai))
    {
        auto reachable = [&](HealingCandidate const& candidate)
            { return FankrissHealReachable(ai, targets.at(candidate.guid)); };
        if (std::any_of(candidates.begin(), candidates.end(), reachable))
            candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                [&](HealingCandidate const& candidate) { return !reachable(candidate); }), candidates.end());
    }

    bool const canReach = ai->CanMove() && !ai->HasStrategy("stay", ai->GetState()) &&
        !bot->IsNonMeleeSpellCast(true, false, true);
    FilterHealingLineOfSight(candidates, focused, canReach);

    if (candidates.empty())
        return nullptr;
    // The Shade-victim boost never lifts a non-tank over a tank in a more urgent band (t1105h review).
    CapHuntedBoost(candidates, bands);
    std::sort(candidates.begin(), candidates.end(), [&](HealingCandidate const& left, HealingCandidate const& right)
        { return HealingPriority(left, right, bands); });
    return targets.at(candidates[HealingAssignment(candidates, bands, healerOrdinal, totalHealers)].guid);
}

bool PartyMemberToHeal::CanHealPet(Pet* pet)
{
    return HealablePet(false, sServerFacade.IsAlive(pet));
}

bool PartyMemberToHeal::Check(Unit* player)
{
    bool isBg = bot->InBattleground();

    // The cast action owns the exact range check and its reach prerequisite owns
    // movement. Keep an injured member in the candidate set until that
    // prerequisite has had a chance to close the gap; filtering at cast range
    // here makes the reach action unreachable. The donor uses the same two-times
    // heal envelope for this value.
    float maxDist = isBg ? sPlayerbotAIConfig.healDistanceBg : ai->GetRange("heal");
    maxDist *= 2.0f;
    maxDist = FankrissHealingSearchRange(maxDist, FankrissHealingActive(ai));

    if (!player || player == bot || !player->IsInWorld() || !sServerFacade.IsAlive(player) ||
        player->GetMap() != bot->GetMap() || !sServerFacade.IsFriendlyTo(bot, player))
        return false;

    if (player->IsPlayer())
    {
        Player* member = static_cast<Player*>(player);
        if (member->IsBeingTeleported() || !DuelOpponentGuid(member).IsEmpty())
            return false;
        // A member possessed by a damage-break charm (Baroness Anastari's Possess 17244) is the party's damage
        // target, not a heal target: the boss restores its health itself when it lets go below the break line.
        if (AttackersValue::CharmedAllyDamageBreakCharmed(member, bot))
            return false;
    }

    // A hidden GM is never a spell target (see PartyMemberValue::Check).
    if (player->IsPlayer() && !player->IsVisible())
        return false;

    Group* const group = bot->GetGroup();
    Player* const master = ai->GetMaster();
    bool const joinAllowed = ai::LeaderFightJoinAllowed(
        ai->HasStrategy("stay", ai->GetState()), ai->HasStrategy("passive", ai->GetState()));
    bool const leaderMasterOrTank = player == master ||
        (group && group->GetLeaderGUID() == player->GetGUID()) ||
        (player->IsPlayer() && ai->IsTank(static_cast<Player*>(player)));
    bool const sameMapAndInstance = player->GetMapId() == bot->GetMapId() &&
        player->GetInstanceId() == bot->GetInstanceId();
    bool const inCombat = player->IsInCombat() || ai->IsStateActive(BotState::BOT_STATE_COMBAT);
    maxDist = ai::HealTargetPickRange(maxDist, sPlayerbotAIConfig.reactDistance, sameMapAndInstance,
        leaderMasterOrTank, inCombat, joinAllowed);

    if (sServerFacade.GetDistance2d(bot, player) > maxDist)
        return false;

    return true;
}

std::vector<Player*> PartyMemberToHeal::GetPartyMembers()
{
    std::vector<Player*> partyMembers;
    if (ai->HasStrategy("focus heal targets", BotState::BOT_STATE_COMBAT))
    {
        Unit* player = nullptr;
        const std::list<ObjectGuid> focusHealTargets = AI_VALUE(std::list<ObjectGuid>, "focus heal targets");
        for(const ObjectGuid& focusHealTarget : focusHealTargets)
        {
            Player* player = (Player*)ai->GetUnit(focusHealTarget);
            if (player && IsInGroup_Helper(player, bot) && ai->IsSafe(player))
            {
                partyMembers.push_back(player);
            }
        }
    }
    else
    {
        Group* group = bot->GetGroup();
        if (group)
        {
            for (Player* player : LiveGroupMembers(group))
            {
                if (player && ai->IsSafe(player))
                {
                    partyMembers.push_back(player);
                }
            }
        }
    }

    return partyMembers;
}

// #1118: walk the group's members and read each member's own attackers instead of the "possible attack targets" list, so
// an ally beaten by a creature that list leaves out (an aura-gated or otherwise unattackable mob) is still seen. The
// health gate runs first: a member above the protect threshold costs no attacker, LOS or veto read.
Unit* BlessingOfProtectionTarget::Calculate()
{
    Group* group = bot->GetGroup();
    if (!group)
        return NULL;

    std::vector<Unit*> victims;
    std::vector<BopCandidate> candidates;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        Player* const victim = ObjectAccessor::FindPlayer(slot.guid);
        if (!victim || !victim->IsInWorld() || victim->GetMap() != bot->GetMap() || !sServerFacade.IsAlive(victim))
            continue;
        if (victim->GetHealthPct() > kBopProtectHealthPct)
            continue;

        // Under attack: one live attacker whose current victim is this member (the same test as ImmuneBossOnVictim).
        bool underAttack = false;
        for (Unit* attacker : victim->getAttackers())
        {
            if (attacker && attacker->IsInWorld() && sServerFacade.IsAlive(attacker) && attacker->GetVictim() == victim)
            {
                underAttack = true;
                break;
            }
        }
        if (!underAttack)
            continue;

        Player* const victimPlayer = victim;
        BopCandidate candidate;
        // The same tank predicate and encounter vetoes as the boss-escape protection (VictimEscapeActions.h): a marked
        // Main Tank / Main Assist or the run's lead tank is never picked, nor a boss's duty-holding or only-target victim.
        candidate.isTank = IsProtectedTankMember(ai, victimPlayer);
        candidate.forbearance = ai->HasAura("forbearance", victim);
        candidate.alreadyProtected = ai->HasAura("blessing of protection", victim);
        candidate.encounterVeto = ProtectionVetoedByEncounter(ai, victimPlayer);
        candidate.healthPct = victim->GetHealthPct();
        candidate.distance = victim == bot ? 0.0f : bot->GetDistance(victim);
        candidate.zDelta = bot->GetPositionZ() - victim->GetPositionZ();
        candidate.lineOfSight = victim == bot || sServerFacade.IsWithinLOSInMap(bot, victim);
        victims.push_back(victim);
        candidates.push_back(candidate);
    }

    int chosen = PickBopTarget(candidates);
    return chosen < 0 ? NULL : victims[chosen];
}

Unit* PartyMemberToProtect::Calculate()
{
    Group* group = bot->GetGroup();
    if (!group)
        return NULL;

    std::vector<Unit*> needProtect;

    std::list<ObjectGuid> attackers = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit)
            continue;

        // Penqle's CreatureAI has no ranged-unit marker; use melee spacing.
        bool isRanged = false;

        Unit* pVictim = unit->GetVictim();
        if (!pVictim || !pVictim->IsPlayer())
            continue;

        if (pVictim == bot)
            continue;

        if (sServerFacade.GetDistance2d(pVictim, bot) > 30.0f)
            continue;

        float attackDistance = isRanged ? 30.0f : 10.0f;
        if (sServerFacade.GetDistance2d(pVictim, unit) > attackDistance)
            continue;

        if (ai->IsTank((Player*)pVictim) && pVictim->GetHealthPct() > 10)
            continue;
        else if (pVictim->GetHealthPct() > 30)
            continue;

        if (find(needProtect.begin(), needProtect.end(), pVictim) == needProtect.end())
        needProtect.push_back(pVictim);
    }

    if (needProtect.empty())
        return NULL;

    sort(needProtect.begin(), needProtect.end(), compareByHealth);

    return needProtect[0];
}

Unit* HealerLowMana::Calculate()
{
    Group* group = bot->GetGroup();
    if (!group)
        return nullptr;

    Unit* lowestHealer = nullptr;
    float lowestPct = 100.0f;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || !ai->IsSafe(member) || !ai->IsHeal(member))
            continue;
        if (member->GetMapId() != bot->GetMapId() || !sServerFacade.IsAlive(member))
            continue;
        uint32 maxMana = member->GetMaxPower(POWER_MANA);
        if (!maxMana)
            continue;
        float pct = (static_cast<float>(member->GetPower(POWER_MANA)) / maxMana) * 100.0f;
        if (pct < lowestPct)
        {
            lowestPct = pct;
            lowestHealer = member;
        }
    }

    return lowestHealer;
}

Unit* PartyMemberToRemoveRoots::Calculate()
{
    Unit* target = nullptr;
    Group* group = bot->GetGroup();
    if(group)
    {
        for (Player* player : LiveGroupMembers(group))
        {
            if (sServerFacade.IsAlive(player))
            {
                if (!DuelOpponentGuid(player).IsEmpty())
                    continue;

                if (player->HasAuraType(SPELL_AURA_MOD_ROOT) || player->HasAuraType(SPELL_AURA_MOD_DECREASE_SPEED))
                {
                    if (!ai->HasAura("stealth", player) && !ai->HasAura("prowl", player))
                    {
                        target = player;
                        break;
                    }
                }
            }
        }
    }

    return target;
}

Unit* TankToRemoveRoots::Calculate()
{
    Group* group = bot->GetGroup();
    if (!group)
        return nullptr;
    for (Player* player : LiveGroupMembers(group))
    {
        if (!sServerFacade.IsAlive(player) || !ai->IsTank(player))
            continue;
        if (!DuelOpponentGuid(player).IsEmpty())
            continue;
        if (player->HasAuraType(SPELL_AURA_MOD_ROOT) || player->HasAuraType(SPELL_AURA_MOD_DECREASE_SPEED))
        {
            if (!ai->HasAura("stealth", player) && !ai->HasAura("prowl", player))
                return player;
        }
    }

    return nullptr;
}

RaidTankRoles ai::GetRaidTankRoles(PlayerbotAI* ai)
{
    RaidTankRoles roles;
    Player* bot = ai->GetBot();
    Group* group = bot->GetGroup();
    if (!group)
    {
        if (PlayerbotAI::IsTank(bot))
        {
            roles.tanks.push_back(bot);
            roles.botIndex = 0;
        }
        return roles;
    }

    // Explicit raid flags first (the core owns the Main Tank / Main Assist
    // flags on Group, raid-only by design), then promoted assistants among
    // the assist tanks, then live tanks by slot.
    ObjectGuid const mainTankGuid = GroupFlagHolder(group, MEMBER_FLAG_MAINTANK);
    ObjectGuid const mainAssistGuid = GroupFlagHolder(group, MEMBER_FLAG_MAINASSIST);

    std::vector<Player*> members;
    std::vector<RaidTankCandidate> slots;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member)
            continue;
        bool const usable = member->IsAlive() && ai->IsSafe(member);
        bool const isTank = usable && PlayerbotAI::IsTank(member);
        members.push_back(member);
        slots.push_back({usable,
                         isTank,
                         member->GetGUID() == mainTankGuid,
                         member->GetGUID() == mainAssistGuid,
                         isTank && group->IsAssistant(member->GetGUID())});
    }

    for (std::size_t index : OrderRaidTankRoles(slots))
    {
        if (members[index] == bot)
            roles.botIndex = static_cast<int>(roles.tanks.size());
        roles.tanks.push_back(members[index]);
    }
    return roles;
}

Unit* PartyMemberMainTankValue::Calculate()
{
    return GetRaidTankRoles(ai).MainTank();
}
