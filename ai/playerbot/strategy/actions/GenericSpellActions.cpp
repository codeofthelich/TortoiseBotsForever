
#include "playerbot/playerbot.h"

#include <ctime>

#include "host/TbGuidKey.h"
#include "host/TbItemCast.h"
#include "host/TbSpellChains.h"
#include "host/TbSpellHelpers.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbUnitFacts.h"
#include "playerbot/CastCancelLog.h"
#include "FankrissFocusActions.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/policy/combat/InterruptRotationPolicy.h"
#include "host/run/TbRunPlan.h"
#include "playerbot/RaidTankHealing.h"
#include "playerbot/GroupBuffPolicy.h"
#include "playerbot/policy/item/MissingReagentPolicy.h"
#include "playerbot/policy/item/ConjureYieldPolicy.h"
#include "playerbot/ForceRebuffPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/WandPolicy.h"
#include "../../../../runtime/TotemSpellPolicy.h"
#include "../../../../runtime/SpellSchoolImmunePolicy.h"
    // Follow-first (owner report 2026-11-01): cast-time upkeep buffs stand
    // down while the bot should be catching up to its moving master.
#include "playerbot/FollowUrgencyPolicy.h"
#include "GenericActions.h"
#include "UseItemAction.h"
#include "playerbot/strategy/values/TargetValue.h"
#include "playerbot/strategy/actions/EnemyAreaSpell.h"
#include "playerbot/strategy/values/PeriodicDamageAura.h"
#include "playerbot/strategy/values/PartyMemberToHeal.h"
#include "playerbot/strategy/triggers/GenericTriggers.h"
#include "playerbot/strategy/values/MountValues.h"
#include "playerbot/MountDismountPolicy.h"
#include "DB2Stores.h"
#include "BotActionLog.h"
#include "playerbot/SchoolSwitchCast.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <utility>

using namespace ai;
using namespace TortoiseBots::MissingReagent;

namespace
{
// True when `info` hits enemies in an area that would reach crowd control:
// a mob in damage-breakable CC within the blast, the caster's own CC mark
// while it will still CC it, or a held CC mark (under a CC cast bar or in
// its hold window) - for instant, chained and lingering areas alike. The
// shape is EnemyAreaOf (EnemyAreaSpell.h), the same helper the running
// channel's cancel reads: caster-centred areas and cones use the caster (a
// cone is checked as a full circle), ground/dest areas and chains the spell
// target. CcGuard::AreaSpellBlocked then applies the one verdict every area
// guard shares (it reads "possible targets no los" too: a mob under CC
// carries no threat and is missing from "attackers", so the start guard must
// not see less than the cancel does).
bool BreaksCcInArea(PlayerbotAI* ai, Player* bot, SpellInfo const* info, Unit* spellTarget)
{
    if (!info || !spellTarget)
        return false;

    bool atTarget = false;
    float radius = 0.0f;
    if (!EnemyAreaOf(info, atTarget, radius) || radius <= 0.0f)
        return false;

    // Instant areas and chains spare a held mark too (CcAreaSpellBlocked):
    // build 13 had the tank on the Moon mob inside its hold.
    WorldObject* const center = atTarget ? static_cast<WorldObject*>(spellTarget) : bot;
    CcGuard ccGuard(ai);
    return ccGuard.AreaSpellBlocked(center, radius, info);
}

// The spell on a live cast bar (preparing or channeling), 0 when none. A
// finished spell left in the slot is not a cast, and a kick that stopped the
// bar is confirmed by this value changing or going to 0.
uint32 CastingSpellOf(Unit* unit)
{
    if (!unit)
        return 0;
    Spell* cast = unit->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (!cast || !cast->m_spellInfo ||
        (cast->getState() != SPELL_STATE_PREPARING && cast->getState() != SPELL_STATE_CHANNELING))
        cast = unit->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
    if (!cast || !cast->m_spellInfo ||
        (cast->getState() != SPELL_STATE_PREPARING && cast->getState() != SPELL_STATE_CHANNELING))
        return 0;
    return cast->m_spellInfo->Id;
}

bool CanInterruptCurrentSpell(Spell const* spell)
{
    // The core has no CanBeInterrupted() helper, but its spell state is the
    // same lifecycle contract used by the mature implementation: preparing,
    // casting, and delayed spells can still be interrupted. Finished/idle
    // spells are not current interrupt targets.
    return spell && spell->getState() <= SpellStateLastCompat;
}

// Seconds between two out-of-combat cast attempts of the same upkeep buff on the
// same target (issue #359).
uint32 const BUFF_RETRY_COOLDOWN = 3;
// Issue #378: a group buff covers the whole (sub)group from one cast and costs a
// reagent, so a target that cannot receive it (another raid subgroup, too low
// level for the rank) must not be re-tried every few seconds - each retry burned
// the reagent and mana and still left the target unbuffed. One attempt a minute.
uint32 const GREATER_BUFF_RETRY_COOLDOWN = 60;
// Seconds between two "SelfBuff" telemetry rows for the same bot and spell.
uint32 const SELF_BUFF_EVENT_INTERVAL = 10;

// Mana floors live in ai::BuffManaFloor (GroupBuffPolicy.h): 40/70 pool,
// 20/40 with a real player master.

// Issue #T7: how long a buff claim keeps the other buffers of the same spell
// away. Must cover the cast plus the delay before the aura lands (the longest
// upkeep cast is 1.5 s), with margin; a claim that outlives a failed cast only
// delays the retry of whoever sees the missing aura afterwards.
time_t const BUFF_CLAIM_TTL = 4;

// Group scope marker. HighGuid values are <= 0xF140, so no real object guid raw
// value has 0xFFFF in its top 16 bits - a group scope can never collide with a
// target scope.
uint64 const BUFF_CLAIM_GROUP_SCOPE_TAG = 0xFFFF000000000000ULL;

struct BuffClaim
{
    uint64 caster;
    time_t expiry;
};

// One registry for the whole process. Bots on one map are updated on that map's
// thread, but MapManager runs the continent/instance updates on concurrent
// thread pools, so the map is mutex guarded. The lock is only ever held around
// the map itself (no AI/aura/world call), so it cannot deadlock.
std::mutex& BuffClaimMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::map<std::pair<uint64, std::string>, BuffClaim>& BuffClaims()
{
    static std::map<std::pair<uint64, std::string>, BuffClaim> claims;
    return claims;
}
}

void BuffClaimRegistry::Claim(ObjectGuid const& caster, ObjectGuid const& scope, std::string const& spell)
{
    time_t const now = time(0);
    std::lock_guard<std::mutex> lock(BuffClaimMutex());
    std::map<std::pair<uint64, std::string>, BuffClaim>& claims = BuffClaims();

    // No cleanup thread: prune the expired entries on every write, so the map
    // only ever holds casts of the last few seconds.
    for (std::map<std::pair<uint64, std::string>, BuffClaim>::iterator it = claims.begin(); it != claims.end();)
    {
        if (it->second.expiry <= now)
            it = claims.erase(it);
        else
            ++it;
    }

    BuffClaim claim;
    claim.caster = tbhost::GuidKey(caster);
    claim.expiry = now + BUFF_CLAIM_TTL;
    claims[std::make_pair(tbhost::GuidKey(scope), spell)] = claim;
}

bool BuffClaimRegistry::IsClaimedByOther(ObjectGuid const& caster, ObjectGuid const& scope, std::string const& spell)
{
    time_t const now = time(0);
    std::lock_guard<std::mutex> lock(BuffClaimMutex());
    std::map<std::pair<uint64, std::string>, BuffClaim>& claims = BuffClaims();

    std::map<std::pair<uint64, std::string>, BuffClaim>::iterator it =
        claims.find(std::make_pair(tbhost::GuidKey(scope), spell));
    if (it == claims.end())
        return false;

    if (it->second.expiry <= now)
    {
        claims.erase(it);
        return false;
    }

    // The caster's own claim must never block it: consecutive casts of one bot
    // stay governed by the retry cooldowns alone.
    return it->second.caster != tbhost::GuidKey(caster);
}

ObjectGuid BuffClaimRegistry::GroupScope(Player* bot)
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return bot ? bot->GetGUID() : ObjectGuid();

    return group->GetGUID();
}

bool BuffClaimRegistry::IsTargetClaimedByOther(Player* caster, Unit* target, std::string const& spell)
{
    if (!caster || !target)
        return false;

    ObjectGuid const& casterGuid = caster->GetGUID();
    if (IsClaimedByOther(casterGuid, target->GetGUID(), spell))
        return true;

    // A greater (area) buff is claimed on the group, not on the member, so the
    // single-target fallback of the same family has to look there too.
    return IsClaimedByOther(casterGuid, GroupScope(caster), spell);
}

CastSpellAction::CastSpellAction(PlayerbotAI* ai, std::string spell)
: Action(ai, spell)
, range(ai->GetRange("spell"))
, mainSpellName(spell)
{
    SetSpellName(spell);

    float spellRange;
    if (ai->GetSpellRange(spell, &spellRange))
    {
        range = spellRange;
    }
}

bool CastSpellAction::RefreshSchoolSwitch()
{
    // Only the kit's filler row asks (a proc, debuff or cooldown row naming the same spell casts what it always cast: the switch
    // would keep it armed every GCD). Asked with the kit's own name, never with a name this action may itself have set
    // (blessings, aspects, stings and pets rename per target and rank): only the spec's main nuke is ever answered otherwise.
    if (!schoolFiller)
        return true;
    std::string fallback;
    SchoolCast const cast = SchoolSwitchCasts(ai, GetTarget(), schoolMainNuke, fallback);
    if (cast == kSchoolCastFallback)
    {
        SetSpellName(fallback);
        schoolSwitchSwapped = true;
        return true;
    }
    // Put the kit's own spell back after a pick: the swap is this action's alone and must not leak into the next tick. An
    // action that never borrowed the slot keeps whatever name its owner set.
    if (schoolSwitchSwapped)
    {
        SetSpellName(mainSpellName);
        schoolSwitchSwapped = false;
    }
    return cast != kSchoolStepAside;
}

bool CastSpellAction::Execute(Event& event)
{
    if (!RefreshSchoolSwitch())
        return false;
    if (bot->GetMapId() == 533 && (IsRaidHealerFiller(spellName) || IsRaidHealerFiller(getName())) &&
        RaidHealerShouldHoldDamage(ai))
        return false;

    bool executed = false;
    uint32 spellDuration = sPlayerbotAIConfig.globalCoolDown;
    if (spellName == "conjure food" || spellName == "conjure water")
    {
        // The rank is picked by what one cast makes for this bot's level, not by the highest id: the newest rank
        // makes 2 items on the level it is learned (ConjureYieldPolicy.h).
        std::vector<ai::ConjureCandidate> candidates;
        for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
        {
            uint32 spellId = itr->first;

            SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
            if (!pSpellInfo)
                continue;

            std::string namepart = TbSpellHelpers::SpellName(pSpellInfo);
            strToLower(namepart);

            if (namepart.find(spellName) == std::string::npos)
                continue;

            auto const& effects = pSpellInfo->GetEffects();
            if (effects.empty() || effects[0].Effect != SPELL_EFFECT_CREATE_ITEM)
                continue;

            uint32 itemId = effects[0].ItemType;
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
            if (!proto)
                continue;

            if (bot->CanUseItem(proto) != EQUIP_ERR_OK)
                continue;

            candidates.push_back({ pSpellInfo->Id,
                ai::ConjureItemsPerCast(effects[0].CalcValueAsInt(bot), proto->GetMaxStackSize()) });
        }

        uint32 const castId = ai::PickConjureSpell(candidates.data(), uint32(candidates.size()));
        executed = ai->CastSpell(castId, bot, nullptr, false, &spellDuration);
    }
    else
    {
        Unit* target = GetTarget();
        if (!target)
        {
            sLog.outDebug("%s: CastSpellAction::Execute aborting '%s' - target resolved to null at cast time", (bot->GetName()).c_str(), spellName.c_str());
            return false;
        }

        if (GetTargetName() == "current target" && (!bot->GetCurrentSpell(CURRENT_MELEE_SPELL) && !bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL)))
        {
            if (bot->GetClass() == CLASS_HUNTER && spellName != "auto shot" && sServerFacade.GetDistance2d(bot, target) > 5.0f)
                ai->CastSpell("auto shot", target);
        }

        // An explicit rank override (SetSpellId) casts that id: re-resolving
        // the spell name would always land the top rank and drop the pick.
        if (spellIdOverride)
        {
            executed = ai->CastSpell(spellIdOverride, target, nullptr, false, &spellDuration);
            if (executed)
                ai->GetAiObjectContext()->GetValue<time_t>("last spell cast time", spellName)->Set(time(0));
        }
        else
            executed = ai->CastSpell(spellName, target, nullptr, false, &spellDuration);
        ai->GetHealerDiagnostics().CastAttempt(ai, target, spellIdOverride ? spellIdOverride : spellId, executed);
    }

    if (executed)
    {
        if (ai->HasCheat(BotCheatMask::attackspeed))
            spellDuration = 1;

        SetDuration(spellDuration);
    }

    return executed;
}

bool CastInterruptSpellAction::Execute(Event& event)
{
    Unit* target = GetTarget();
    // The victim's live cast before the kick: the rotation keys its cast by
    // this spell, and the bar changing is the landing check below.
    uint32 const targetCast = CastingSpellOf(target);

    bool const executed = CastSpellAction::Execute(event);
    if (!executed || !target || !targetCast)
        return executed;

    Group* group = bot->GetGroup();
    if (!group)
        return true;
    std::uint64_t const groupKey = tbhost::GuidKey(group->GetGUID());
    std::uint64_t const selfKey = tbhost::GuidKey(bot->GetGUID());
    std::uint64_t const targetKey = tbhost::GuidKey(target->GetGUID());
    uint32 const nowMs = WorldTimer::getMSTime();

    // The core accepted the cast: the cast is spent for this instance even
    // when the landing check cannot confirm it, so no teammate kicks it again.
    if (!InterruptRotationRegistry::MarkKicked(groupKey, selfKey, targetKey, targetCast, nowMs))
        return true;
    // Prepare OK is the cast result, not the effect landing. A cast bar that is
    // gone or now casts another spell confirms the interrupt; a cast-time
    // interrupt still on the bar writes no event (the cast stays spent).
    if (CastingSpellOf(target) == targetCast)
        return true;

    // One event per kicked cast: the registry rate-limits a second note, so a
    // pick that is recalculated many times writes nothing.
    int const rank = InterruptRotationRegistry::NoteKick(groupKey, selfKey, targetKey, targetCast, nowMs);
    if (rank != kInterruptNoRank)
        TortoiseBots::run::NoteInterrupt(bot, GetSpellID(), target->GetEntry(), rank);
    return true;
}

bool CastSpellAction::isPossible()
{
    if (!RefreshSchoolSwitch())
        return false;
    if (spellName == "mount")
    {
        if (!bot->IsMounted() && !bot->IsInCombat())
        {
            return true;
        }
        if (bot->IsInCombat())
        {
            ai->Unmount();
            return false;
        }
    }

    Unit* spellTarget = GetTarget();
    if (!spellTarget)
    {
        ai->GetHealerDiagnostics().CheckFailed(ai, nullptr, spellId, SPELL_FAILED_BAD_TARGETS);
        ai->NoteCastCheckFail(SPELL_FAILED_BAD_TARGETS);
        return false;
    }

    bool canReach = false;
    if (spellTarget == bot)
    {
        canReach = true;
    }
    else if (range == ATTACK_DISTANCE)
    {
        canReach = bot->IsWithinMeleeRange(spellTarget);
    }
    else
    {
        if (!spellId)
            return false;

        SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!pSpellInfo)
            return false;

        // The same test the reach prerequisite asks (SpellInCastReach): when the two disagree, the prerequisite is
        // pushed above its own cast, so it wins the tick and the cast never runs.
        canReach = ai::SpellInCastReach(ai, bot, spellTarget, spellName, range, pSpellInfo);
    }

    if(!canReach)
    {
        botdiag::BotActionLog::Write(ai, "CAST_REFUSED", "spell=%s reason=out-of-reach", spellName.c_str());
        ai->GetHealerDiagnostics().CheckFailed(ai, spellTarget, spellId, SPELL_FAILED_OUT_OF_RANGE);
        ai->NoteCastCheckFail(SPELL_FAILED_OUT_OF_RANGE);
        return false;
    }

    // Check if the spell can be casted; log the core verdict so a bare
    // IMPOSSIBLE in the action log names its cause. A downrank override
    // (SetSpellId) is probed by id, so it is priced and has-spell-checked as
    // the rank Execute will cast, not as the line's top rank. Every other
    // action keeps the name probe: it resolves the current top rank on each
    // call and applies the CC-permission check.
    SpellCastResult result = SPELL_CAST_OK;
    bool const castable = spellIdOverride
        ? ai->CanCastSpell(spellId, spellTarget, 0, true, nullptr, true, false, false, &result)
        : ai->CanCastSpell(spellName, spellTarget, 0, nullptr, true, false, false, &result);
    if (!castable)
    {
        // NOT_READY (GCD / cast in flight) is every tick's normal answer
        // between casts; logging it would bury the real refusals.
        ai->GetHealerDiagnostics().CheckFailed(ai, spellTarget, spellId, result);
        ai->NoteCastCheckFail(result);
        if (result != SPELL_FAILED_NOT_READY)
            botdiag::BotActionLog::Write(ai, "CAST_REFUSED", "spell=%s result=%u target=%s", spellName.c_str(), (uint32)result,
                spellTarget ? (spellTarget->GetName()).c_str() : "none");
        return false;
    }
    return true;
}

bool CastSpellAction::isUseful()
{
    if (!RefreshSchoolSwitch())
        return false;
    if (FankrissBlocksAoe(ai, spellId))
        return false;
    // A Patchwerk healer spends no cast on damage filler while a Patchwerk tank is hurt.
    if (bot->GetMapId() == 533 && (IsRaidHealerFiller(spellName) || IsRaidHealerFiller(getName())) &&
        RaidHealerShouldHoldDamage(ai))
        return false;

    // A mounted travelling bot must not start an out-of-combat cast the core
    // would strip its mount for: without this every trigger family that does
    // not route through BuffTrigger (class armor rows, cure/dispel rows,
    // weapon-imbue upkeep, conjure/create rows, racials, sprint) queues a
    // doomed attempt every tick and CheckCanCastSpell refuses each one with
    // SPELL_FAILED_NOT_MOUNTED. Combat casts are untouched (the combat
    // engine owns that decision); mount spells and ride-safe spells pass at
    // cast time. Cheapest gate first: two O(1) flags and one bool value.
    if (bot && !bot->IsInCombat() && (bot->IsMounted() || bot->GetMountDisplayId()))
    {
        AiObjectContext* mountContext = ai ? ai->GetAiObjectContext() : nullptr;
        if (mountContext && !ai::MountedTravelCastAllowed(false, mountContext->GetValue<bool>("travel target traveling")->Get()))
        {
            if (SpellInfo const* mountInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
            {
                if (!(mountInfo->Attributes & SPELL_ATTR0_ALLOW_WHILE_MOUNTED) && !MountValue::IsMountSpell(spellId))
                    return false;
            }
            else if (spellId)
                return false;
        }
    }

    if(!AI_VALUE2(bool, "spell cast useful", spellName))
        return false;

    Unit* spellTarget = GetTarget();
    if (!spellTarget)
        return false;

    if (!spellTarget->IsInWorld() || spellTarget->GetMapId() != bot->GetMapId())
        return false;

    // A hostile totem (a healing ward too) is immune to every aura of a
    // non-positive spell, to heals, energize and taunts (the core's
    // Totem::IsImmuneToSpellEffect, Totem.cpp): a DoT, curse, sting, mark,
    // slow or CC cast at it does nothing. Only spells with an effect it takes
    // are cast at it; the bot falls through to its strikes, shots and wand
    // (runtime/TotemSpellPolicy.h).
    if (spellTarget != bot && spellTarget->IsCreature() && static_cast<Creature*>(spellTarget)->IsTotem() &&
        !sServerFacade.IsFriendlyTo(spellTarget, bot))
    {
        if (SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
        {
            uint32 effects[MAX_EFFECT_INDEX] = {};
            uint32 auras[MAX_EFFECT_INDEX] = {};
            uint32 targets[MAX_EFFECT_INDEX] = {};
            auto const& spellEffects = info->GetEffects();
            size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, spellEffects.size());
            for (size_t i = 0; i < effectCount; ++i)
            {
                effects[i] = spellEffects[i].Effect;
                auras[i] = spellEffects[i].ApplyAuraName;
                targets[i] = spellEffects[i].TargetA.GetTarget();
            }
            if (!TortoiseBots::SpellWorksOnTotem(effects, auras, targets, MAX_EFFECT_INDEX, info->IsPositive()))
                return false;
        }
    }

    // A creature's template can be immune to a whole spell school
    // (school_immune_mask), not just to mechanics. A non-positive spell of
    // that school takes nothing from it, so the rotation skips it and falls
    // through to a school the target takes (the core's
    // Creature::IsImmuneToSpell; runtime/SpellSchoolImmunePolicy.h).
    if (spellTarget != bot && spellTarget->IsCreature())
    {
        if (SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
        {
            CreatureTemplate const* creatureInfo = static_cast<Creature*>(spellTarget)->GetCreatureTemplate();
            if (creatureInfo && !info->IsPositive() &&
                TortoiseBots::SpellSchoolImmune(static_cast<uint32>(info->GetSchoolMask()),
                    tbhost::CreatureSchoolImmuneMask(creatureInfo)))
                return false;
        }
    }

    // Never splash crowd control: an enemy-area spell whose blast would reach
    // a sheeped/sapped mob, the caster's own CC mark (it sheeps that mob
    // next) or a held CC mark (being or about to be sheeped) is not cast.
    if (BreaksCcInArea(ai, bot, sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE), spellTarget))
        return false;

    return true;
}
NextAction** CastSpellAction::getPrerequisites()
{
    // Set the reach action as the cast spell prerequisite when needed
    const std::string reachAction = GetReachActionName();
    if (!reachAction.empty())
    {
        const std::string targetName = GetTargetName();

        // No need for a reach action when target is self
        if (targetName != "self target")
        {
            const std::string spellName = GetSpellName();
            const std::string targetQualifier = GetTargetQualifier();

            // Generate the reach action with qualifiers
            std::vector<std::string> qualifiers = { spellName, targetName };
            if (!targetQualifier.empty())
            {
                qualifiers.push_back(targetQualifier);
            }

            const std::string qualifiersStr = Qualified::MultiQualify(qualifiers, "::");
            return NextAction::merge(NextAction::array(0, new NextAction(reachAction + "::" + qualifiersStr), NULL), Action::getPrerequisites());
        }
    }

    return Action::getPrerequisites();
}

void CastSpellAction::SetSpellName(const std::string& name, std::string spellIDContextName /*= "spell id"*/, bool force)
{
    if (force || spellName != name)
    {
        spellName = name;
        spellId = ai->GetAiObjectContext()->GetValue<uint32>(spellIDContextName, name)->Get();
        resolvedSpellId = spellId;
        spellIdOverride = 0;

        float spellRange;
        if (ai->GetSpellRange(spellName, &spellRange))
        {
            range = spellRange;
        }
    }
}

void CastSpellAction::SetSpellId(uint32 id)
{
    if (id && id != spellId)
    {
        spellId = id;
        spellIdOverride = id;
        float spellRange;
        if (ai->GetSpellRange(spellName, &spellRange))
            range = spellRange;
    }
}

void CastSpellAction::ClearSpellIdOverride()
{
    if (!spellIdOverride)
        return;
    spellIdOverride = 0;
    spellId = resolvedSpellId;
}

Value<Unit*>* CastSpellAction::GetTargetValue()
{
    std::string targetName = GetTargetName();
    std::string targetNameQualifier = GetTargetQualifier();
    return targetNameQualifier.empty()
        ? context->GetValue<Unit*>(targetName)
        : context->GetValue<Unit*>(targetName, targetNameQualifier);
}

Unit* CastSpellAction::GetTarget()
{
    Value<Unit*>* targetValue = GetTargetValue();
    return targetValue ? targetValue->Get() : nullptr;
}

bool CastPetSpellAction::isPossible()
{
    Unit* spellTarget = GetTarget();
    if (!spellTarget)
        return false;

    Unit* pet = AI_VALUE(Unit*, "pet target");
    if (pet && ai->IsSafe(pet))
    {
        const uint32& spellId = GetSpellID();
        if (pet->HasSpell(spellId) && !pet->GetSpellHistory()->HasCooldown(spellId))
        {
            // Check if the pet is not too far from the owner
            if (bot->GetDistance(pet) <= sPlayerbotAIConfig.sightDistance)
            {
                bool canReach = false;
                SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
                if (pSpellInfo)
                {
                    const float dist = tbhost::Distance(pet, spellTarget, SizeFactor::CombatReach);
                    canReach = dist <= (range + sPlayerbotAIConfig.contactDistance);

                    uint32 const rangeIdx = pSpellInfo->RangeEntry ? pSpellInfo->RangeEntry->ID : 1;
                    if (rangeIdx != SPELL_RANGE_IDX_COMBAT && rangeIdx != SPELL_RANGE_IDX_SELF_ONLY && rangeIdx != SPELL_RANGE_IDX_ANYWHERE)
                    {
                        float max_range, min_range;
                        if (ai->GetSpellRange(GetSpellName(), &max_range, &min_range))
                        {
                            canReach = dist < max_range&& dist >= min_range;
                        }
                    }
                }

                if (canReach)
                {
                    return ai->CanCastSpell(spellId, spellTarget, 0, true);
                }
            }
        }
    }

    return false;
}

bool CastAuraSpellAction::isUseful()
{
    Unit* target = GetTarget();
    if (!target)
        return false;
    // Issue #468 (donor BuffBelowRefreshTarget): re-arm while a LONG aura is
    // still up but expiring, so the recast lands before the buff drops.
    // Short combat buffs (max < 5 min) only re-arm on fall-off, as before.
    Aura* aura = ai->GetAura(GetSpellName(), target, isOwner);
    // Force-rebuff pass (donor BuffBelowRefreshTarget action site): while a
    // rebuff window is pending OOC, a LONG buff below the margin rule counts
    // as useful so the expiring cast actually starts. Outside the window
    // the normal refresh rule applies.
    if (aura && !bot->IsInCombat())
    {
        AiObjectContext* rebuffContext = ai->GetAiObjectContext();
        uint32 beginMs = rebuffContext ? rebuffContext->GetValue<int32>("manual int", "force rebuff begin ms")->Get() : 0;
        uint32 nowMs = WorldTimer::getMSTime();
        if (beginMs && ai::ForceRebuffPending(beginMs, nowMs) &&
            ai::ForceRebuffBelowTarget(true, aura->GetDuration(),
                aura->GetMaxDuration(), beginMs, nowMs))
            return CastSpellAction::isUseful();
    }
    return CastSpellAction::isUseful() && ai::BuffNeedsRefresh(aura != nullptr,
        aura ? aura->GetDuration() : 0, aura ? aura->GetMaxDuration() : 0);
}

namespace
{
    // Whether the spell applies a periodic damage aura: only a DoT's ticks break a crowd control.
    bool SpellAppliesPeriodicDamage(uint32 spellId)
    {
        SpellInfo const* const info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!info)
            return false;
        auto const& effects = info->GetEffects();
        size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
        for (size_t i = 0; i < effectCount; ++i)
            if (effects[i].Effect == SPELL_EFFECT_APPLY_AURA && IsPeriodicDamageAura(effects[i].ApplyAuraName))
                return true;
        return false;
    }

    // A DoT cast at the bot's current target: no periodic damage while that target is a CC mark or under
    // damage-breakable CC, or the tick breaks the hold the moment it lands (CcDotCastAllowed). The caster's rotation
    // used to keep Corruption, Immolate or Serpent Sting on its target after the mark went out.
    bool DotCastAtTarget(PlayerbotAI* ai, Unit* target, uint32 spellId)
    {
        if (!ai || !target || !SpellAppliesPeriodicDamage(spellId))
            return true;
        // A needs_aura entry (a Shade of Jin'do) takes direct damage only, and only from a carrier: a DoT tick lands
        // only while the caster still carries the aura, so the cast spends the Shade's clock for nothing.
        if (AuraGatedDirectOnlyDamage(sPlayerbotAIConfig.dungeonRunAuraGatedTargets,
                GetBossTactics().RequiredAura(ai->GetBot()->GetMapId(), target->GetEntry())))
            return false;
        CcGuard ccGuard(ai);
        bool const autoCcRule = sPlayerbotAIConfig.dungeonRunAutoCc ||
            ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT);
        bool const ccMarkOrControlled = ccGuard.IsCcMarkedUnit(target) ||
            FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target);
        return CcDotCastAllowed(true, autoCcRule, ccGuard.IsHeldCcMark(target), ccMarkOrControlled);
    }
}

bool CastMeleeDebuffSpellAction::isUseful()
{
    return DotCastAtTarget(ai, GetTarget(), GetSpellID()) && CastAuraSpellAction::isUseful();
}

bool CastRangedDebuffSpellAction::isUseful()
{
    return DotCastAtTarget(ai, GetTarget(), GetSpellID()) && CastAuraSpellAction::isUseful();
}

bool CastBuffSpellAction::isUseful()
{
    Unit* target = GetTarget();

    // Issue #T7: another bot already has this spell in flight for the target (or
    // for its whole group, for the area buffs) - stand down this tick so the
    // queued basket is dropped instead of duplicating the cast.
    if (BuffClaimRegistry::IsTargetClaimedByOther(bot, target, GetSpellName()))
        return false;

    // Issue #378: the mana floor and the retry window are upkeep rules. Combat
    // casts of the same spells (seals, totems, Mana Shield, Earth Shield, an
    // Inner Fire re-apply) must never be held back by them. "Combat" means the
    // combat engine with the combat flag set: the non-combat engine runs the
    // upkeep rows while the flag can still be on, and must keep the floor.
    if (ai::UpkeepBuffRulesApply(bot->IsInCombat(), ai->IsStateActive(BotState::BOT_STATE_COMBAT)))
    {
        if (target && lastAttemptTime && target->GetGUID() == lastAttemptTarget &&
            time(0) - lastAttemptTime < (time_t)GetBuffRetryCooldown())
            return false;

        if (!HasManaForBuff())
            return false;

        // Follow-first: a cast-time upkeep buff stops the bot, so while the
        // bot should be catching up to its moving master the buff stands
        // down and the follow row owns the tick. Instant buffs still fire
        // (cast on the run, movement untouched); combat rows are untouched.
        Player* master = ai->GetMaster();
        if (master && (master && master->isMoving()) && bot->GetGroup() &&
            (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
                ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
        {
            SpellInfo const* buffInfo = sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE);
            bool const needsStandStill = !buffInfo || buffInfo->CalcCastTime() > 0 ||
                (buffInfo->IsChanneled() && buffInfo->GetDuration() > 0);
            if (needsStandStill &&
                ai::FollowOverridesDowntime(sServerFacade.GetDistance2d(bot, master), ai->GetRange("follow")))
                return false;
        }
    }

    return CastAuraSpellAction::isUseful();
}

void CastBuffSpellAction::ClaimBuffCast(Unit* target)
{
    if (target)
        BuffClaimRegistry::Claim(bot->GetGUID(), target->GetGUID(), GetSpellName());
}

bool CastBuffSpellAction::HasManaForBuff()
{
    SpellInfo const* const spellInfo = sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE);
    // Only mana upkeep buffs are held back. Spells on a recovery timer are
    // deliberate cooldown abilities (Ice Block, Feign Death, Dash...) that must
    // stay usable whatever the mana pool looks like.
    if (!spellInfo || TbSpellHelpers::PowerType(spellInfo) != POWER_MANA || spellInfo->GetRecoveryTime())
        return true;

    if (bot->GetPowerType() != POWER_MANA)
        return true;

    // Shapeshift forms are movement/combat modes, not upkeep buffs. They are
    // paid for with a percentage of base mana (Bear/Cat 35%, Travel/Aquatic 13%)
    // but must stay castable at any mana level, or the druid is stuck in caster
    // form until it regenerates.
    auto const& effects = spellInfo->GetEffects();
    size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
    for (size_t i = 0; i < effectCount; ++i)
        if (effects[i].ApplyAuraName == SPELL_AURA_MOD_SHAPESHIFT)
            return true;

    // Aspects are permanent, mutually exclusive mode toggles rather than upkeep
    // buffs - a hunter must stay able to switch them at any mana level.
    if (GetSpellName().find("aspect of ") == 0)
        return true;

    // Stances, stealth and the other zero-cost toggles are free. Percentage-cost
    // spells (Blessing of Salvation 8%, Dampen/Amplify Magic 6%) store manaCost 0
    // and their price in ManaCostPercentage; the core charges
    // ManaCostPercentage * GetCreateMana() / 100 for them (Spell::CalculateManaCost),
    // so they must not slip past the floor as "free".
    uint32 const rawManaCost = TbSpellHelpers::ManaCost(spellInfo);
    uint32 const manaCost = rawManaCost
        ? rawManaCost
        : TbSpellHelpers::ManaCostPct(spellInfo) * bot->GetCreateMana() / 100;
    if (!manaCost)
        return true;

    uint8 const minMana = ai::BuffManaFloor(spellInfo->ProcCharges != 0, ai->HasRealPlayerMaster());
    // A real player's party bot keeps the floor after the cast (it must drink
    // before the next pull); pool bots keep the plain floor check, so low-level
    // casters are not held back on their own armor and self buffs.
    if (!ai->HasRealPlayerMaster())
        return ai->GetManaPercent() >= minMana;
    return ai::ManaStaysAboveFloor(bot->GetPower(POWER_MANA), bot->GetMaxPower(POWER_MANA), manaCost, minMana);
}

uint32 CastBuffSpellAction::GetBuffRetryCooldown() const
{
    return BUFF_RETRY_COOLDOWN;
}

uint32 GreaterBuffOnPartyAction::GetBuffRetryCooldown() const
{
    return GREATER_BUFF_RETRY_COOLDOWN;
}

void GreaterBuffOnPartyAction::ClaimBuffCast(Unit* /*target*/)
{
    // Issue #T7: the area buff covers the whole (sub)group from one cast, so the
    // claim is on the group - and under the lower single-target name as well, so
    // another bot's Power Word: Fortitude fallback on a member stands down too.
    ObjectGuid const scope = BuffClaimRegistry::GroupScope(bot);
    BuffClaimRegistry::Claim(bot->GetGUID(), scope, GetSpellName());
    if (!lowerSpell.empty())
        BuffClaimRegistry::Claim(bot->GetGUID(), scope, lowerSpell);
}

uint32 BuffOnPartyAction::CountGroupMembersMissingBoth(std::string const& groupName) const
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return 0;
    uint32 missing = 0;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || !member->IsInWorld() || member->GetMapId() != bot->GetMapId() || !sServerFacade.IsAlive(member))
            continue;
        // A hidden GM never gets the buff (see PartyMemberValue::Check), so
        // counting them would keep the group version wanted forever.
        if (tbhost::PlayerIsHiddenGm(member))
            continue;
        // A rage or energy user never carries a mana buff, so it never counts as missing it.
        if (!ai::BuffTargetFits(GetSpellName(), member->GetPowerType() == POWER_MANA, member->GetMaxPower(POWER_MANA)))
            continue;
        Aura* single = ai->GetAura(GetSpellName(), member);
        if (!ai::BuffNeedsRefresh(single != nullptr, single ? single->GetDuration() : 0,
            single ? single->GetMaxDuration() : 0))
            continue;
        Aura* grouped = ai->GetAura(groupName, member);
        if (!ai::BuffNeedsRefresh(grouped != nullptr, grouped ? grouped->GetDuration() : 0,
            grouped ? grouped->GetMaxDuration() : 0))
            continue;
        ++missing;
    }
    return missing;
}

bool BuffOnPartyAction::isUseful()
{
    if (!CastBuffSpellAction::isUseful())
        return false;
    // Scoped to recognized upgrade pairs (IsGroupBuffUpgradePair): paladin
    // blessings are not in the variant map, so their single-target party
    // action keeps its existing behavior untouched.
    std::string const groupName = ai::GroupBuffVariantFor(GetSpellName());
    if (groupName.empty() || !ai::IsGroupBuffUpgradePair(groupName, GetSpellName()))
        return true;
    if (!ai->HasSpell(groupName))
        return true;
    if (AI_VALUE2(uint32, "has reagents for", AI_VALUE2(uint32, "spell id", groupName)) == 0)
        return true;
    return !ai::ShouldUpgradeToGroupBuff(true, true, CountGroupMembersMissingBoth(groupName));
}

bool CastBuffSpellAction::Execute(Event& event)
{
    Unit* const target = GetTarget();

    // A buff the bot can never pay for would retry forever without a word: name the first missing reagent to the
    // master out of combat, once per bot, spell and reagent, again after ten minutes or straight away when a
    // different reagent is the short one. In combat the buff just fails silently.
    if (!ai->HasCheat(BotCheatMask::item) && !bot->IsInCombat())
    {
        SpellInfo const* buffInfo = sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE);
        // The core waives the reagent cost for some casts (preparation, Reagent Economy perk): then the cast runs as usual.
        if (buffInfo && !bot->CanNoReagentCast(buffInfo))
        {
            ReagentNeed needs[MAX_SPELL_REAGENTS];
            std::size_t count = 0;
            for (uint8 i = 0; i < MAX_SPELL_REAGENTS; ++i)
            {
                if (buffInfo->ReagentCount[i] <= 0 || buffInfo->Reagent[i] <= 0)
                    continue;
                uint32 const itemId = uint32(buffInfo->Reagent[i]);
                needs[count++] = ReagentNeed{ itemId, uint32(buffInfo->ReagentCount[i]), bot->GetItemCount(itemId) };
            }
            ReagentNeed const missing = FirstMissing(needs, count);
            if (IsMissing(missing))
            {
                if (Player* master = ai->GetMaster())
                    if (SharedTellThrottle().Due(bot->GetGUID().GetCounter(), GetSpellID(), missing.itemId,
                            time(nullptr)))
                        if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(missing.itemId))
                        {
                            std::ostringstream out;
                            out << "I cannot keep up " << ChatHelper::formatSpell(buffInfo) << ": missing "
                                << DescribeNeed(missing, ChatHelper::formatItem(proto).c_str());
                            ai->TellPlayerNoFacing(master, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, true);
                        }
                return false;
            }
        }
    }

    if (!CastSpellAction::Execute(event))
        return false;

    // Force-rebuff pass (donor NoteBuffWork, window-gated like the donor):
    // a buff cast that actually starts marks work this cycle so the
    // ready-check gate holds the confirm while casts are still landing.
    // Failed casts mark nothing, and casts with no window open mark nothing
    // (chained instant OOC buffs must not delay a held confirm tick by tick
    // outside any pass).
    if (!bot->IsInCombat())
    {
        uint32 beginMs = context->GetValue<int32>("manual int", "force rebuff begin ms")->Get();
        if (beginMs && ai::ForceRebuffPending(beginMs, WorldTimer::getMSTime()))
            context->GetValue<bool>("manual bool", "force rebuff buff pending")->Set(true);
    }
    if (target)
    {
        lastAttemptTarget = target->GetGUID();
        ClaimBuffCast(target);
    }
    lastAttemptTime = time(0);

    if (target && target == bot)
    {
        time_t const now = time(0);
        if (now - lastSelfBuffEventTime >= (time_t)SELF_BUFF_EVENT_INTERVAL)
        {
            lastSelfBuffEventTime = now;
            sPlayerbotAIConfig.logEvent(ai, "SelfBuff", GetSpellName(), std::to_string(bot->GetLevel()));
        }
    }

    return true;
}

bool CastMeleeAoeSpellAction::isUseful()
{
    return CastSpellAction::isUseful() && sServerFacade.IsDistanceLessOrEqualThan(AI_VALUE2(float, "distance", GetTargetName()), radius);
}

bool CastEnchantItemAction::isPossible()
{
    if (!CastSpellAction::isPossible())
        return false;

    return GetSpellID() && AI_VALUE2(Item*, "item for spell", GetSpellID());
}

bool CastAoeHealSpellAction::isUseful()
{
    return CastSpellAction::isUseful();
}

// Night2 gaps 1+2 (donor HealerAutoSaveManaMultiplier): refuse to START a
// single-target direct heal whose expected amount dwarfs the target's
// missing health, and refuse mana-hungry heals while the healer runs low.
// Never vetoes a target in danger (at/below lowHealth): a vetoed big heal
// falls through to the cheaper alternative in the same trigger row
// (flash -> greater -> heal -> lesser via the action-node fallback chain).
bool HealPartyMemberAction::isUseful()
{
    Unit* target = GetTarget();
    if (!target)
        return false;
    // Skip the start gate while this cast is already downranked: Execute
    // runs after isUseful each tick and would re-swap the same id (the
    // cached actions live as long as the bot). Clear-then-gate keeps the
    // decision stateless across ticks: the gate always sees the top rank.
    ClearSpellIdOverride();
    HealerManaState heal{};
    heal.targetHealth = target->GetHealthPct() > 100.0f ? 100 : (std::uint8_t)target->GetHealthPct();
    // Count heals other healers are already casting at this target — but only
    // above lowHealth. A member in danger must read as wounded so every
    // healer keeps casting: one slow cast in flight (or one spike hit) must
    // never stand the whole roster down on a 25 % tank.
    if (heal.targetHealth > sPlayerbotAIConfig.lowHealth && target->GetMaxHealth())
    {
        uint32 const withIncoming = HealthWithIncoming(target->GetHealth(), target->GetMaxHealth(),
            GetIncomingHeal(ai, target), sPlayerbotAIConfig.lowHealth);
        heal.targetHealth = withIncoming >= target->GetMaxHealth() ? 100 : std::uint8_t(withIncoming * 100 / target->GetMaxHealth());
    }
    heal.healerMana = AI_VALUE2(uint8, "mana", "self target");
    heal.estAmount = estAmount;
    heal.efficiency = manaEfficiency;
    heal.targetIsTank = target->IsPlayer() && ai->IsTank((Player*)target, false);
    heal.lowHealth = sPlayerbotAIConfig.lowHealth;
    heal.mediumHealth = sPlayerbotAIConfig.mediumHealth;
    heal.mediumMana = sPlayerbotAIConfig.mediumMana;
    // The cast probe prices the rank this action is pointed at (the line's
    // top rank until the swap below). Left alone, a healer short of the top
    // rank's price has the whole line refused and falls through to a
    // lower-level line (the priest's Lesser Heal) while a cheaper rank of
    // this line was payable at once.
    uint32 rankId = 0;
    SpellInfo const* topInfo = sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE);
    if (topInfo && TbSpellHelpers::PowerCost(topInfo, bot) > bot->GetPower(POWER_MANA))
        rankId = DownrankSpellId(target);
    if (!ShouldStartHeal(heal))
    {
        // A downrankable line still gets its cast when a cheaper rank fits
        // the wound: the gate above vetoes on the TOP rank's estimate, so a
        // small wound would never reach Execute to pick the small rank. A
        // cheaper fitting rank means this is a waste-of-mana veto, not a
        // no-wound one — a full-health target must stay vetoed.
        if (!rankId)
            rankId = DownrankSpellId(target);
        if (!rankId || !target->GetMaxHealth() || target->GetHealth() >= target->GetMaxHealth())
            return false;
        SetSpellId(rankId);
        return CastHealingSpellAction::isUseful();
    }
    if (rankId)
        SetSpellId(rankId);
    return CastHealingSpellAction::isUseful();
}

uint32 HealPartyMemberAction::DownrankSpellId(Unit* target)
{
    // The action was built with the TOP rank's spell id (SpellIdValue always
    // picks max rank at save level 1), so a small wound still pays the
    // big-heal price. Return the cheapest known rank covering the wound
    // (missing minus heals already incoming); the top rank on emergency
    // (the policy says so). An explicit player save-mana level keeps the old
    // pick (the player asked for cheap ranks by hand). Only plain
    // single-target direct heals qualify: no HoT/shield/hybrid (their value
    // is not the direct amount), no AoE jumps, no cooldown spells. HoTs ride
    // HealHotPartyMemberAction::Execute below (no downrank: their ticks, not
    // the direct portion, are the point). 0 = do not downrank.
    if (!target || AI_VALUE(double, "mana save level") > 1.0)
        return 0;
    SpellInfo const* topInfo = sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE);
    if (!topInfo || !PlayerbotAI::IsHealSpell(topInfo))
        return 0;
    // Turtle's Healing Wave rows target TARGET_UNIT_FRIEND_CHAIN_HEAL (45)
    // with zero jumps — same id as Chain Heal, which really jumps
    // (EffectChainTarget 3). Accept the id, reject actual jumps below.
    bool directHeal = false;
    bool hybrid = false;
    auto const& topEffects = topInfo->GetEffects();
    size_t const topEffectCount = std::min<size_t>(MAX_EFFECT_INDEX, topEffects.size());
    for (size_t effect = 0; effect < topEffectCount; ++effect)
    {
        if (!topEffects[effect].Effect)
            continue;
        if (topEffects[effect].Effect == SPELL_EFFECT_HEAL ||
            topEffects[effect].Effect == SPELL_EFFECT_HEAL_MAX_HEALTH ||
            topEffects[effect].Effect == SPELL_EFFECT_HEAL_MECHANICAL)
            directHeal = true;
        else
            hybrid = true;
    }
    // Jump-less single-target lines only (HealTargetAllowsDownrank): Turtle's
    // Healing Wave rows carry the chain-heal target id with zero jumps, so
    // they qualify; Chain Heal really jumps and stays top rank.
    if (!directHeal || hybrid || topInfo->IsChanneled() ||
        topInfo->RecoveryTime != 0 || topInfo->CategoryRecoveryTime != 0 ||
        topEffects.empty() ||
        !HealTargetAllowsDownrank(topEffects[0].TargetA.GetTarget(), std::max<int32>(0, topEffects[0].ChainTargets)))
        return 0;
    std::string name = GetSpellName();
    strToLower(name);
    std::vector<HealRankOption> ranks;
    for (PlayerSpellMap::const_iterator itr = bot->GetSpellMap().begin();
         itr != bot->GetSpellMap().end(); ++itr)
    {
        if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled ||
            TbSpellHelpers::IsPassive(itr->first))
            continue;
        SpellInfo const* info = sSpellMgr->GetSpellInfo(itr->first, DIFFICULTY_NONE);
        // Same spell line: name match first (cheap), family/icon
        // confirm (ranks share both; different spells do not).
        if (!info)
            continue;
        std::string rankName = TbSpellHelpers::SpellName(info);
        strToLower(rankName);
        if (rankName != name || info->SpellFamilyName != topInfo->SpellFamilyName ||
            info->IconFileDataId != topInfo->IconFileDataId ||
            !TortoiseBots::spells::ShareChain(info->Id, topInfo->Id))
            continue;
        uint32 heal = 0;
        auto const& infoEffects = info->GetEffects();
        size_t const infoEffectCount = std::min<size_t>(MAX_EFFECT_INDEX, infoEffects.size());
        for (size_t effect = 0; effect < infoEffectCount; ++effect)
        {
            SpellEffectInfo const& effectInfo = infoEffects[effect];
            if (effectInfo.Effect != SPELL_EFFECT_HEAL &&
                effectInfo.Effect != SPELL_EFFECT_HEAL_MAX_HEALTH &&
                effectInfo.Effect != SPELL_EFFECT_HEAL_MECHANICAL)
                continue;
            // Same estimate shape as the server's EffectHeal:
            // base incl. level scaling, then the +healing bonus.
            float roll = 0.0f;
            double expected = double(effectInfo.CalcValue(bot, nullptr, target, &roll));
            if (roll != 0.0f && !effectInfo.ClassicRollsWholeAmount())
                expected -= double(effectInfo.CalcBaseValue(bot, target, 0, -1)) * double(roll);
            int32 const base = int32(std::lround(expected));
            if (base <= 0)
                continue;
            int32 const done = bot->SpellHealingBonusDone(target, info, base, HEAL, effectInfo);
            if (done <= 0)
                continue;
            int32 const taken = target->SpellHealingBonusTaken(bot, info, done, HEAL);
            if (taken > 0)
                heal += taken;
        }
        if (!heal)
            continue;
        // Price the rank the cast probe will charge (CalcPowerCost), so the
        // affordable cut below matches what CanCastSpell accepts.
        uint32 mana = TbSpellHelpers::PowerCost(info, bot);
        if (!mana)
        {
            uint32 const manaCost = TbSpellHelpers::ManaCost(info);
            mana = manaCost
                ? manaCost
                : TbSpellHelpers::ManaCostPct(info) * bot->GetCreateMana() / 100;
        }
        ranks.push_back({itr->first, heal, mana});
    }
    if (ranks.size() < 2)
        return 0;
    std::sort(ranks.begin(), ranks.end(),
        [](HealRankOption const& a, HealRankOption const& b) { return a.mana < b.mana; });
    uint32 const maxHealth = target->GetMaxHealth();
    uint32 missing = 0;
    if (maxHealth && target->GetHealth() < maxHealth)
        missing = maxHealth - target->GetHealth();
    uint32 const incoming = GetIncomingHeal(ai, target);
    missing = incoming >= missing ? 0 : missing - incoming;
    if (!missing)
        return 0;
    float const healthPct = maxHealth ? target->GetHealth() * 100.0f / maxHealth : 100.0f;
    // One melee swing of each attacker in reach, as % of the target's max
    // health (the same pace signal the party heal rows use): a target the
    // next swing pushes into the critical band keeps the top rank.
    uint32 const incomingDamage = AI_VALUE2(uint32, "incoming damage", GetTargetName());
    float const incomingPct = maxHealth
        ? float(incomingDamage) * 100.0f / float(maxHealth)
        : 0.0f;
    // The wound the cast must cover is the current one plus the damage the tank takes while the cast is in flight
    // (#1288): the same per-swing signal as the pace rows, scaled by this spell's cast time.
    double const expected = double(incomingDamage) * double(topInfo ? topInfo->CalcCastTime() : 0) / 1000.0;
    uint32 const expectedDamageDuringCast = expected <= 0.0 ? 0
        : expected >= double(UINT32_MAX) ? UINT32_MAX : uint32(std::lround(expected));
    HealDownrankState const state{missing,
        healthPct > 100.0f ? 100 : (std::uint8_t)healthPct,
        (std::uint8_t)sPlayerbotAIConfig.lowHealth,
        (std::uint8_t)sPlayerbotAIConfig.criticalHealth,
        incomingPct > 100.0f ? 100 : (std::uint8_t)incomingPct,
        expectedDamageDuringCast};
    return PickHealRank(ranks, state, bot->GetPower(POWER_MANA));
}

bool HealPartyMemberAction::Execute(Event& event)
{
    // Downrank at cast start when the wound does not need the top rank.
    // The base Execute casts whatever SetSpellId pointed at; without a swap
    // the override stays 0 and the spell name resolves as before.
    if (Unit* target = GetTarget())
        if (uint32 const rankId = DownrankSpellId(target))
            SetSpellId(rankId);
    return CastSpellAction::Execute(event);
}

bool HealHotPartyMemberAction::Execute(Event& event)
{
    // HoTs are never downranked here: their ticks are the point, not the
    // direct portion. Skip the rank swap, cast at the resolved rank.
    return CastSpellAction::Execute(event);
}


bool HealHotPartyMemberAction::isUseful()
{
    return HealPartyMemberAction::isUseful() && !ai->HasAura(GetSpellName(), GetTarget());
}

bool CastShootAction::isPossible()
{
    // Check if the bot has a ranged weapon equipped and has ammo
    UpdateWeaponInfo();
    if (rangedWeapon && !needsAmmo && !rangedWeapon->IsBroken())
    {
        // Check if the target exist and it can be shot
        Unit* target = GetTarget();
        if (target && target->IsAlive() && sServerFacade.IsWithinLOSInMap(bot, target))
        {
            return CastSpellAction::isPossible();
        }
    }

    return false;
}

bool CastShootAction::isUseful()
{
    if (!CastSpellAction::isUseful())
        return false;

    // ForeverCore wand shots place no GCD, but the CC trigger remains
    // available; leave the wand off while it says the CC is waiting. Only
    // the wand classes register "wand blocks cc"; for the others this is a miss.
    WandBlocksCcTrigger* wandBlocksCc = dynamic_cast<WandBlocksCcTrigger*>(context->GetTrigger("wand blocks cc"));
    if (wandBlocksCc && wandBlocksCc->CcCastWaiting())
        return false;

    // A grouped healer never starts a wand while somebody needs a heal, nor
    // on a mob the party is not fighting yet (HealerMayWand, WandPolicy.h).
    // Asked here and not only by the "healer should wand" row: a queued
    // "shoot" outlives that row by up to ExpireActionTime.
    return HealerWandAllowed(ai, GetTarget());
}
bool CastAirborneShootAction::isUseful()
{
    return CastShootAction::isUseful() && !AirborneWandYields(sPlayerbotAIConfig.airborneWandYieldsToNukes, IsWandCasterClass(bot->GetClass()), PlayerbotAI::IsHeal(bot));
}


bool CastShootAction::Execute(Event& event)
{
    if (bot->GetMapId() == 533 && RaidHealerShouldHoldDamage(ai))
        return false;

    bool succeeded = false;

    UpdateWeaponInfo();
    if (rangedWeapon && !needsAmmo && !rangedWeapon->IsBroken())
    {
        // Prevent calling the shoot spell when already active on the same target; cancel a mismatched repeat.
        Spell* autoRepeatSpell = ai->GetBot()->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
        Unit* const target = GetTarget();
        if (autoRepeatSpell && autoRepeatSpell->m_spellInfo && autoRepeatSpell->m_spellInfo->Id == GetSpellID() &&
            (!target || autoRepeatSpell->m_targets.GetUnitTargetGUID() == target->GetGUID()))
        {
            succeeded = true;
        }
        else
        {
            if (autoRepeatSpell)
                bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
            if (CastSpellAction::Execute(event))
            {
                succeeded = true;
            }
        }

        if (succeeded)
        {
            // A grouped healer wakes at the react delay (ShootSleepMs, WandPolicy.h).
            bool const wand = GetSpellName() == "shoot";
            SetDuration(ShootSleepMs(wand, IsGroupedHealer(ai), weaponDelay, sPlayerbotAIConfig.reactDelay));
        }
    }

    return succeeded;
}

void CastShootAction::UpdateWeaponInfo()
{
    // Check if we have a new ranged weapon equipped
    const Item* equippedWeapon = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    if (equippedWeapon)
    {
        if (equippedWeapon != rangedWeapon)
        {
            std::string spellName = "shoot";
            bool isRangedWeapon = false;

            needsAmmo = true;

            ItemTemplate const* itemPrototype = equippedWeapon->GetTemplate();
            switch (itemPrototype->GetSubClass())
            {
                case ITEM_SUBCLASS_WEAPON_GUN:
                {
                    isRangedWeapon = true;
                    spellName += " gun";
                    break;
                }
                case ITEM_SUBCLASS_WEAPON_BOW:
                {
                    isRangedWeapon = true;
                    spellName += " bow";
                    break;
                }
                case ITEM_SUBCLASS_WEAPON_CROSSBOW:
                {
                    isRangedWeapon = true;
                    spellName += " crossbow";
                    break;
                }
                case ITEM_SUBCLASS_WEAPON_WAND:
                {
                    isRangedWeapon = true;
                    needsAmmo = false;
                    break;
                }
                case ITEM_SUBCLASS_WEAPON_THROWN:
                {
                    isRangedWeapon = true;
                    spellName = "throw";
                    break;
                }

                default: break;
            }

            // Set the new weapon parameters
            if (isRangedWeapon)
            {
                SetSpellName(spellName);
                rangedWeapon = equippedWeapon;
                weaponDelay = itemPrototype->GetDelay() + sPlayerbotAIConfig.globalCoolDown;
            }
        }

        // Check the ammunition
        needsAmmo = (GetSpellName() != "shoot") ? (AI_VALUE2(uint32, "item count", "ammo") <= 0) : false;
        if (!needsAmmo && 0u == 0)
        {
            std::list<Item*> ammo = AI_VALUE2(std::list<Item*>, "inventory items", "ammo");
            if (!ammo.empty() && ammo.front())
                bot->SetAmmo(ammo.front()->GetEntry());
        }
    }
    else
    {
        rangedWeapon = nullptr;
    }
}

bool StopWandAction::isUseful()
{
    Spell* autoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
    return autoRepeat && autoRepeat->m_spellInfo && autoRepeat->m_spellInfo->Id == WAND_SHOOT_SPELL_ID;
}

bool StopWandAction::Execute(Event& event)
{
    // ForeverCore wand shots place no GCD; sleep only out the bot's own
    // spell GCD (if any) plus the react delay (WandPolicy.h).
    uint32 const wait = WandStopWaitMs(ai->SpellGlobalCooldownRemainingMs(), sPlayerbotAIConfig.reactDelay);
    ai::LogCastCancel(ai, "wand", CURRENT_AUTOREPEAT_SPELL);
    bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
    SetDuration(wait);
    return true;
}

bool RemoveBuffAction::isUseful()
{
    return ai->HasAura(name, bot);
}

bool RemoveBuffAction::Execute(Event& event)
{
    ai->RemoveAura(name);
    return !ai->HasAura(name, bot);
}

bool InterruptCurrentSpellAction::isUseful()
{
    for (int type = CURRENT_MELEE_SPELL; type < CURRENT_CHANNELED_SPELL; type++)
    {
        Spell* currentSpell = bot->GetCurrentSpell((CurrentSpellTypes)type);
        if (CanInterruptCurrentSpell(currentSpell))
            return true;
    }
    return false;
}

bool InterruptCurrentSpellAction::Execute(Event& event)
{
    bool interrupted = false;
    for (int type = CURRENT_MELEE_SPELL; type < CURRENT_CHANNELED_SPELL; type++)
    {
        Spell* currentSpell = bot->GetCurrentSpell((CurrentSpellTypes)type);
        if (CanInterruptCurrentSpell(currentSpell))
        {
            // The "heal target full health" trigger's cancel (HealInterruptStrategy): the heal was started on a
            // target that turned out full, so this is the interrupt that loses the mana and the cast.
            ai::LogCastCancel(ai, "heal_full", (CurrentSpellTypes)type);
            bot->InterruptSpell((CurrentSpellTypes)type);
            ai->SpellInterrupted(currentSpell->m_spellInfo->Id);
            interrupted = true;
        }
    }
    return interrupted;
}

Unit* CastSpellTargetAction::GetTarget()
{
    // Check for assigned targets
    const std::list<ObjectGuid>& possibleTargets = AI_VALUE(std::list<ObjectGuid>, targetsValue);
    if (!possibleTargets.empty())
    {
        for (const ObjectGuid& possibleTargetGuid : possibleTargets)
        {
            Unit* possibleTarget = ai->GetUnit(possibleTargetGuid);
            if (IsTargetValid(possibleTarget))
            {
                return possibleTarget;
            }
        }
    }
    else
    {
        // Check for the default target
        Unit* possibleTarget = CastSpellAction::GetTarget();
        if (IsTargetValid(possibleTarget))
        {
            return possibleTarget;
        }
    }

    return nullptr;
}

bool CastSpellTargetAction::IsTargetValid(Unit* target)
{
    Player* targetPlayer = dynamic_cast<Player*>(target);
    return target &&
           ai->IsSafe(target) &&
           (bot == target || sServerFacade.GetDistance2d(bot, target) < sPlayerbotAIConfig.sightDistance) &&
           (targetPlayer && (bot->GetGroup() && bot->GetGroup()->IsMember(targetPlayer->GetGUID()))) &&
           (!aliveCheck || !target->isDead()) &&
           (!auraCheck || !ai->HasAura(GetSpellID(), target));
}

bool CastItemTargetAction::IsTargetValid(Unit* target)
{
    if (CastSpellTargetAction::IsTargetValid(target))
    {
        if (itemAuraCheck)
        {
            const uint32 itemId = GetItemId();
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
            if (proto)
            {
                for (ItemEffectEntry const* effect : proto->Effects)
                {
                    if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE || effect->TriggerType == ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
                    {
                        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
                        if (spellId > 0 && ai->HasAura(spellId, target))
                        {
                            return false;
                        }
                    }
                }

                return true;
            }
        }
        else
        {
            return true;
        }
    }

    return false;
}

bool CastItemTargetAction::isUseful()
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(GetItemId());
    if (proto)
    {
        std::set<uint32>& skipSpells = AI_VALUE(std::set<uint32>&, "skip spells list");
        if (!skipSpells.empty())
        {
            for (ItemEffectEntry const* effect : proto->Effects)
            {
                uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
                if (spellId)
                {
                    if (skipSpells.find(spellId) != skipSpells.end())
                    {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    return false;
}

bool CastItemTargetAction::isPossible()
{
    uint32 itemId = GetItemId();
    if (!itemId)
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);

    if (!proto)
        return false;

    if (HasItemSpellCooldown(itemId))
        return false;

    if (!ai->HasCheat(BotCheatMask::item) && !bot->HasItemCount(itemId, 1))
        return false;

    uint32 spellCount = 0;

    for (ItemEffectEntry const* effect : proto->Effects)
    {
        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);

        // no spell
        if (!spellId)
            continue;

        // wrong triggering type
        if (effect->TriggerType != ITEM_SPELLTRIGGER_ON_USE && effect->TriggerType != ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
            continue;

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!spellInfo)
        {
            continue;
        }

        spellCount++;
    }

    return spellCount;
}

bool CastItemTargetAction::Execute(Event& event)
{
    uint32 itemId = GetItemId();
    Unit* target = GetTarget();
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);

    if (!proto)
        return false;

    Item* item = nullptr;

    if (!ai->HasCheat(BotCheatMask::item)) //If bot has no item cheat it needs an item to cast.
    {
        std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", chat->formatQItem(itemId));

        if (items.empty())
            return false;

        item = items.front();
    }

    return tbhost::itemcast::CastItemOnTarget(bot, target, item);
}

bool CastItemTargetAction::HasItemSpellCooldown(uint32 itemId)
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);

    if (!proto)
        return false;

    for (ItemEffectEntry const* effect : proto->Effects)
    {
        if (effect->TriggerType != ITEM_SPELLTRIGGER_ON_USE)
        {
            continue;
        }

        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
        if (spellId > 0)
        {
            if (!sServerFacade.IsSpellReady(bot, spellId))
                return true;

            if (!sServerFacade.IsSpellReady(bot, spellId, itemId))
                return true;
        }
    }

    return false;
}

bool CurePartyMemberAction::isUseful()
{
    if (!CastSpellAction::isUseful())
        return false;
    if (!bot->IsInCombat() || !PlayerbotAI::IsTank(bot, true))
        return true;
    Unit* const target = GetTarget();
    if (!target || target == bot)
        return true;
    if (target->IsPlayer() && PlayerbotAI::IsHeal((Player*)target, true))
        return true;
    // Another living healer on the map takes the cleanse.
    if (Group* const group = bot->GetGroup())
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* const member = ref->GetSource();
            if (member && member != bot && member->IsAlive() && member->IsInWorld() && member->GetMapId() == bot->GetMapId() &&
                PlayerbotAI::IsHeal(member, true))
                return false;
        }
    return true;
}
