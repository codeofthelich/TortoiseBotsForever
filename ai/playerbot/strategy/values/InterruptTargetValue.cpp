
#include "playerbot/playerbot.h"
#include "InterruptTargetValue.h"

#include <algorithm>
#include "TargetValue.h"
#include "CcMarkHoldPolicy.h"
#include "playerbot/policy/combat/InterruptRotationPolicy.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/actions/GenericSpellActions.h"
#include "playerbot/BossTacticsMgr.h"
#include "host/TbGuidKey.h"
#include "host/run/TbRunPlan.h"
#include "GroupMembers.h"
#include "AttackersValue.h"

using namespace ai;

namespace
{
    // The interrupt spells a party member can rank with: every spell the
    // engine's interrupt rows cast. A member is ranked by the best one it knows,
    // whichever class it is, so the party's rotation covers hunters, warlocks,
    // paladins and the racial interrupts too, not just the order-setter's own
    // spell.
    char const* const kKickerSpells[] = {"shield bash", "pummel", "kick", "counterspell", "earth shock",
        "silence", "spell lock", "bash", "scatter shot", "death coil", "hammer of justice", "repentance",
        "arcane torrent", "intercept"};

    // Whether the member's active strategies carry the interrupt row for this
    // spell. A trigger handler's action name is the spell's, except the shaman
    // earth shock row, which is named after its target. A bot whose row is not
    // attached never casts the kick, so it must not hold the party's cast.
    bool InterruptRowActive(PlayerbotAI* memberAi, char const* spellName)
    {
        Engine* engine = memberAi->GetEngineByState(BotState::BOT_STATE_COMBAT);
        if (!engine)
            return false;
        if (engine->HasTriggerAction(spellName))
            return true;
        return engine->HasTriggerAction(std::string(spellName) + " on interrupt target");
    }

    // Whether the member can fire this interrupt at the cast right now. Off
    // cooldown is not enough: a form/stance requirement (Bash outside bear
    // form), a silence or stun, a cast already in progress or a row the bot's
    // strategy does not hold all refuse the cast, and the picked member would
    // only hold the party's cast until its claim ran out.
    bool InterruptKickerCanCast(PlayerbotAI* memberAi, uint32 spellId, char const* spellName, Unit* castUnit)
    {
        if (!InterruptRowActive(memberAi, spellName))
            return false;
        // Range and facing are the reach check's business; this probe asks only
        // whether the cast itself would be refused.
        SpellCastResult check = SPELL_CAST_OK;
        return memberAi->CanCastSpell(spellId, castUnit, 0, true, nullptr, true, false, false, &check);
    }

    // One member's best interrupt at the moment the order is latched: the
    // widest reach of its interrupt spells, whether any of them is off
    // cooldown, and the distance to the cast the order is about.
    InterruptKicker KickerOf(Player* member, Player* self, char const* ownSpell, Unit* reference)
    {
        InterruptKicker kicker;
        kicker.guid = tbhost::GuidKey(member->GetGUID());
        PlayerbotAI* memberAi = GET_PLAYERBOT_AI(member);
        if (!memberAi)
            return kicker;

        bool hasInterrupt = false;
        float reach = 0.0f;          // the widest interrupt the member knows
        float readyReach = 0.0f;     // the widest one that is off cooldown right now
        auto readSpell = [&](char const* name)
        {
            if (!name || !*name || !memberAi->HasSpell(name))
                return;
            uint32 const id = memberAi->GetAiObjectContext()->GetValue<uint32>("spell id", name)->Get();
            if (!id)
                return;
            hasInterrupt = true;
            float spellRange = 0.0f;
            memberAi->GetSpellRange(name, &spellRange);
            if (spellRange > reach)
                reach = spellRange;
            if (!sServerFacade.IsSpellReady(member, id))
                return;
            if (!InterruptKickerCanCast(memberAi, id, name, reference))
                return;
            kicker.ready = true;
            if (spellRange > readyReach)
                readyReach = spellRange;
        };
        if (member == self)
            readSpell(ownSpell);
        for (char const* name : kKickerSpells)
            readSpell(name);
        if (!hasInterrupt)
            return InterruptKicker();

        kicker.distance = sServerFacade.GetDistance2d(member, reference);
        // In reach means the spell that is actually ready can hit the caster:
        // a melee kick off cooldown does not make a member at 25 yards a pick.
        kicker.inRange = kicker.distance <= std::max(ATTACK_DISTANCE, kicker.ready ? readyReach : reach);
        return kicker;
    }

    // Every living party member that can interrupt, ranked against the cast
    // the rotation is about. Called once per fight, by the first bot to see a
    // listed cast. Only members of the same map instance are read: the ids of
    // two instances of one map are equal while their units live on different
    // update threads.
    std::vector<InterruptKicker> BuildKickers(Player* bot, char const* ownSpell, Unit* reference)
    {
        std::vector<InterruptKicker> kickers;
        Group* group = bot->GetGroup();
        if (!group || !reference)
            return kickers;
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || !member->IsInWorld() || !member->IsAlive() || member->GetMap() != bot->GetMap())
                continue;
            InterruptKicker const kicker = KickerOf(member, bot, ownSpell, reference);
            if (kicker.guid)
                kickers.push_back(kicker);
        }
        return kickers;
    }

    // The start clock of the unit's current cast bar, or kInterruptNoAge. A
    // channel counts its duration down while GetCastTime holds the pre-channel
    // cast time, so the channeled slot is timed by the spell's duration.
    uint32 CastStartOf(Unit* unit, uint32 nowMs)
    {
        Spell* cast = unit->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        if (!cast || !cast->m_spellInfo)
            cast = unit->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
        if (!cast || !cast->m_spellInfo)
            return kInterruptNoAge;
        uint32 const total = cast->getState() == SPELL_STATE_CHANNELING
            ? cast->m_spellInfo->CalcDuration(unit) : cast->GetCastTime();
        return InterruptCastStartMs(total, cast->GetTimer(), nowMs);
    }

    // Whether a hand-authored ai_boss_tactic interrupt row governs this caster,
    // and whether it names the current cast. A caster with any such row is the
    // hand's: the plan list is not consulted for it.
    void ReadHandInterruptRows(Player* bot, Unit* caster, uint32 castId, bool& handRowForCaster, bool& handRowListed)
    {
        handRowForCaster = false;
        handRowListed = false;
        BossTacticTable const& table = GetBossTactics();
        std::vector<BossTacticRow> const* rows = table.Rows(bot->GetMapId(), caster->GetEntry());
        if (!rows)
            return;
        for (BossTacticRow const& row : *rows)
        {
            if (row.kind != BossTacticKind::Interrupt || TacticSubjectEntry(row) != caster->GetEntry())
                continue;
            handRowForCaster = true;
            if (row.spellId == castId)
                handRowListed = true;
        }
    }
}

Unit* InterruptTargetValue::Calculate()
{
    std::string const interruptSpell = qualifier;
    if (interruptSpell.empty())
        return NULL;

    // A bot whose interrupt is on cooldown must neither pick nor claim a
    // cast: the claim would sit for seconds and suppress the ready
    // teammate's priority pick.
    uint32 const interruptId = AI_VALUE2(uint32, "spell id", interruptSpell);
    if (!interruptId || !sServerFacade.IsSpellReady(bot, interruptId))
        return NULL;

    // Interrupt reach: the interrupt spell's own range, floored at melee
    // distance - combat-reach spells (Kick, Shield Bash, Pummel, Bash)
    // report a bare reach here, and their actions are melee ones at
    // ATTACK_DISTANCE. A self-cast AoE (Arcane Torrent) reports no range:
    // reach as far as its widest effect radius instead.
    float range = ATTACK_DISTANCE;
    float spellRange;
    if (ai->GetSpellRange(interruptSpell, &spellRange))
    {
        if (spellRange > range)
            range = spellRange;
        else if (spellRange <= 0)
        {
            if (SpellInfo const* info = sSpellMgr->GetSpellInfo(interruptId, DIFFICULTY_NONE))
            {
                for (size_t i = 0, n = std::min<size_t>(3, info->GetEffects().size()); i < n; ++i)
                {
                    if (SpellRadiusEntry const* radiusEntry = info->GetEffects()[i].TargetARadiusEntry)
                        if (radiusEntry->Radius > range)
                            range = radiusEntry->Radius;
                }
            }
        }
    }

    CcGuard ccGuard(ai);
    std::list<ObjectGuid> const& attackers =
        ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();

    bool const orderOn = sPlayerbotAIConfig.dungeonRunInterruptOrder;
    DungeonPlan const* plan = orderOn ? TortoiseBots::run::PlanOfMember(bot) : nullptr;
    Group* group = bot->GetGroup();
    uint64 const groupKey = group ? tbhost::GuidKey(group->GetGUID()) : 0;
    uint64 const selfKey = tbhost::GuidKey(bot->GetGUID());
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const inCombat = bot->IsInCombat();

    // Pass 1 (order on only): is a listed cast reachable, and which one the
    // rotation should act on? Claims are ignored here: the rotation decides
    // who may take it.
    Unit* listed = NULL;
    uint32 listedSpell = 0;
    uint32 listedStart = kInterruptNoAge;
    if (orderOn)
    {
        for (ObjectGuid const& guid : attackers)
        {
            Unit* unit = ai->GetUnit(guid);
            if (!unit || !unit->IsAlive() || sServerFacade.GetDistance2d(bot, unit) > range)
                continue;
            if (!ai->IsInterruptableSpellCasting(unit, interruptSpell, true))
                continue;
            if (!CcEnemyHealerPickAllowed(ccGuard.IsHeldCcMark(unit)))
                continue;
            // A charmed group member's cast is never interrupted, listed or not
            // (AiPlayerbot.DungeonRunCharmYield, and a damage-break Possess ally either way).
            if (AttackersValue::CharmedAllyForbidsHarmful(unit, bot))
                continue;
            Spell* cast = unit->GetCurrentSpell(CURRENT_GENERIC_SPELL);
            if (!cast || !cast->m_spellInfo)
                cast = unit->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
            uint32 const castId = cast && cast->m_spellInfo ? cast->m_spellInfo->Id : 0;
            bool handRowForCaster = false, handRowListed = false;
            ReadHandInterruptRows(bot, unit, castId, handRowForCaster, handRowListed);
            bool const planListed = plan && PlanInterruptListed(plan->interruptSpells, castId);
            if (!MustInterruptCast(handRowForCaster, handRowListed, planListed))
                continue;
            listed = unit;
            listedSpell = castId;
            listedStart = CastStartOf(unit, nowMs);
            break;
        }
    }

    // The run-level rotation: the first ALIVE member of the fight's order whose
    // kick is READY takes the listed cast at once; a dead or cooling-down one
    // passes it on. The other members leave the listed cast to that kicker and
    // keep their own kicks for a cast nobody lists (the pick below).
    bool rotationHandled = false;
    if (listed && groupKey)
    {
        std::vector<InterruptKicker> const kickers = BuildKickers(bot, interruptSpell.c_str(), listed);
        uint64 const targetKey = tbhost::GuidKey(listed->GetGUID());
        // The cast instance first: the pick skips the members whose claim on
        // THIS cast already ran out unconfirmed.
        InterruptRotationRegistry::ObserveListedCast(groupKey, targetKey, listedSpell, listedStart, nowMs);
        uint64 const designated = InterruptRotationRegistry::PickKicker(groupKey, targetKey, listedSpell,
            inCombat, nowMs, kickers);
        // The order needs a fight: out of combat the listed cast keeps the old
        // claim rule, as it did before the rotation.
        rotationHandled = inCombat;
        // The kick is recorded when the action's cast succeeds (the value is
        // recalculated many times per cast, most of them not a kick).
        if (designated == selfKey &&
            InterruptRotationRegistry::ClaimKick(groupKey, targetKey, listedSpell, selfKey, nowMs))
            return listed;
    }

    Unit* best = NULL;
    int bestTier = 0;
    for (std::list<ObjectGuid>::const_iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || !unit->IsAlive())
            continue;

        if (sServerFacade.GetDistance2d(bot, unit) > range)
            continue;

        if (!ai->IsInterruptableSpellCasting(unit, interruptSpell, true))
            continue;

        // A held CC mark (Moon or "rti cc", in its hold window or under a
        // CC cast bar) is the CC bot's: Kick and Shield Bash deal damage,
        // and the walk to it drags the bot onto the mark.
        if (!CcEnemyHealerPickAllowed(ccGuard.IsHeldCcMark(unit)))
            continue;

        // A cast that sleeps, fears, sheep-shackles or heals someone
        // outranks a plain damage cast.
        Spell* cast = unit->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        if (!cast || !cast->m_spellInfo)
            cast = unit->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
        uint32 const castId = cast && cast->m_spellInfo ? cast->m_spellInfo->Id : 0;
        bool const priority = cast && cast->m_spellInfo &&
            (PlayerbotAI::IsHealSpell(cast->m_spellInfo) ||
             FindNonCcTargetStrategy::IsCcSpell(cast->m_spellInfo));
        bool listedCast = false;
        if (orderOn)
        {
            bool handRowForCaster = false, handRowListed = false;
            ReadHandInterruptRows(bot, unit, castId, handRowForCaster, handRowListed);
            bool const planListed = plan && PlanInterruptListed(plan->interruptSpells, castId);
            listedCast = MustInterruptCast(handRowForCaster, handRowListed, planListed);
        }

        bool const claimed = bot->GetGroup() &&
            BuffClaimRegistry::IsClaimedByOther(bot->GetGUID(), unit->GetGUID(), InterruptClaimKey());
        // AiPlayerbot.DungeonRunCharmYield: a charmed group member's cast is never interrupted (Counterspell, Shield
        // Bash, Pummel on the ally are what killed four damage dealers in 109 s); a damage-break Possess ally counts
        // whichever way the key is set.
        bool const offLimits = AttackersValue::CharmedAllyForbidsHarmful(unit, bot);
        // The rotation's designated kicker owns every listed cast this tick:
        // another member keeps its ready kick for a cast nobody lists instead
        // of spending it on the way (or dropping it entirely).
        if (rotationHandled && listedCast)
            continue;
        int const tier = InterruptTargetTierFor(orderOn, priority, listedCast, claimed, offLimits);
        if (tier == kInterruptTargetRejected)
            continue;
        if (!best || tier < bestTier)
        {
            best = unit;
            bestTier = tier;
        }
        if (bestTier == 0)
            break; // a free priority cast cannot be beaten
    }

    // One interrupter per cast: claim the pick so the next interrupter that
    // recalculates (same tick or the next few seconds) skips this cast for
    // another one. Only written after the ready check above.
    if (best && bot->GetGroup())
        BuffClaimRegistry::Claim(bot->GetGUID(), best->GetGUID(), InterruptClaimKey());

    return best;
}
