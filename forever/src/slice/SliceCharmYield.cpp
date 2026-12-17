// The charmed-ally hold (AiPlayerbot.DungeonRunCharmYield): while a creature charms a group member the core turns that
// member hostile for the duration, so the bot's own area blast or bolt would kill it. This is the veto the always-on
// "avoid aoe" strategy carries (CharmedAllyHoldMultiplier); the pure reach rules are in playerbot/CharmYieldPolicy.h.
// Every bot carries the multiplier, so the key alone decides on any map, with no boss row.

#include "playerbot/playerbot.h"
#include "playerbot/CharmYieldPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/combat/AoeOffPolicy.h"
#include "playerbot/strategy/actions/AttackAction.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/strategy/actions/EnemyAreaSpell.h"
#include "playerbot/strategy/actions/GenericSpellActions.h"
#include "playerbot/strategy/hunter/HunterActions.h"
#include "playerbot/strategy/triggers/DungeonTriggers.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "playerbot/strategy/values/PeriodicDamageAura.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "host/TbSpellHelpers.h"
#include "host/TbSpellTargetingPure.h"
#include "SpellMgr.h"

using namespace ai;

namespace
{
// Whether the action damages enemies in an area: the threat mark, the shared action-name set (the thrown consumables,
// the class blasts the mark misses) or the spell's own shape (IsEnemyAreaSpell: every effect enumerating enemy units in
// an area, chains included).
bool IsAreaDamageAction(PlayerbotAI* ai, Action* action)
{
    if (!action)
        return false;
    // Heals and the melee sibling of the attacker debuff carry ACTION_THREAT_AOE (GenericSpellActions.h) but hit no
    // area: the same early returns FocusMultiplier makes before it reads the mark.
    if (dynamic_cast<CastHealingSpellAction*>(action) != nullptr)
        return false;
    if (dynamic_cast<CastMeleeDebuffSpellOnAttackerAction*>(action) != nullptr)
        return false;
    if (action->GetThreatType() == ActionThreatType::ACTION_THREAT_AOE)
        return true;
    if (IsAreaSpellAction(action->GetName()))
        return true;
    CastSpellAction* cast = dynamic_cast<CastSpellAction*>(action);
    if (!cast)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();
    uint32 const spellId = AI_VALUE2(uint32, "spell id", cast->GetSpellName());
    return IsEnemyAreaSpell(sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE));
}

// A buff that turns the bot's own swings into an area: Sweeping Strikes and Blade Flurry copy each melee hit onto
// nearby enemies, so a held member in melee reach is damaged without the action looking like an area cast.
bool IsCleaveToggleAction(Action* action)
{
    if (!action)
        return false;
    std::string const& name = action->GetName();
    return name == "sweeping strikes" || name == "blade flurry";
}

// Whether a single-target action hurts the unit it names: an attack (a swing, an assist, a taunt, a wand shot) or a
// cast at a hostile pick (damage, interrupt, stun, silence, CC). Heals, buffs, cures and protection cast on a party
// member are not harm: their target names are "party member ..." or "self target", and healing the charmed member
// stays allowed.
bool IsHarmfulTargetedAction(Action* action)
{
    if (!action)
        return false;
    if (dynamic_cast<CastHealingSpellAction*>(action) != nullptr ||
        dynamic_cast<CastBuffSpellAction*>(action) != nullptr)
        return false;
    std::string const targetName = action->GetTargetName();
    if (targetName == "self target" || targetName.compare(0, 12, "party member") == 0)
        return false;
    return dynamic_cast<AttackAction*>(action) != nullptr ||
           dynamic_cast<CastSpellAction*>(action) != nullptr;
}

// Mechanics that make a cast control or interrupt the charmed member instead of plain damage; the damage-break rule
// allows single-target damage only.
constexpr std::uint64_t kNoDamageBreakMechanicMask =
    (1ull << MECHANIC_CHARM) | (1ull << MECHANIC_DISORIENTED) | (1ull << MECHANIC_FEAR) |
    (1ull << MECHANIC_ROOT) | (1ull << MECHANIC_SILENCE) | (1ull << MECHANIC_SLEEP) |
    (1ull << MECHANIC_SNARE) | (1ull << MECHANIC_STUN) | (1ull << MECHANIC_FREEZE) |
    (1ull << MECHANIC_KNOCKOUT) | (1ull << MECHANIC_POLYMORPH) | (1ull << MECHANIC_BANISH) |
    (1ull << MECHANIC_SHACKLE) | (1ull << MECHANIC_TURN) | (1ull << MECHANIC_HORROR) |
    (1ull << MECHANIC_INTERRUPT) | (1ull << MECHANIC_SAPPED);

CharmedAllySpellShape SpellDamageShape(SpellInfo const* info, std::string const& spellName)
{
    CharmedAllySpellShape shape;
    if (!info)
        return shape;
    shape.positive = info->IsPositive();
    shape.area = IsEnemyAreaSpell(info);
    shape.channeled = info->IsChanneled();
    shape.controlOrInterruptMechanic = (info->GetAllEffectsMechanicMask() & kNoDamageBreakMechanicMask) != 0;
    shape.finisher = CharmedAllyFinisherSpell(spellName);
    auto const& effects = info->GetEffects();
    size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
    for (size_t i = 0; i < effectCount; ++i)
    {
        SpellEffectInfo const& effect = effects[i];
        if (effect.Effect == SPELL_EFFECT_INTERRUPT_CAST)
            shape.interruptCast = true;
        if (IsPeriodicDamageAura(effect.ApplyAuraName))
            shape.periodicDamage = true;
        if (effect.Effect == SPELL_EFFECT_SCHOOL_DAMAGE ||
            effect.Effect == SPELL_EFFECT_WEAPON_DAMAGE ||
            effect.Effect == SPELL_EFFECT_WEAPON_DAMAGE_NOSCHOOL ||
            effect.Effect == SPELL_EFFECT_WEAPON_PERCENT_DAMAGE ||
            effect.Effect == SPELL_EFFECT_NORMALIZED_WEAPON_DMG ||
            effect.Effect == SPELL_EFFECT_HEALTH_LEECH)
            shape.directDamage = true;
    }
    return shape;
}

// Whether an action is direct single-target damage (a swing, a wand shot, a direct-damage spell): the only action
// a damage-break charmed member takes. Damage-over-time auras, channels, execute-type finishers, area damage, crowd
// control, interrupts, taunts, buffs and heals are excluded here, and the caller has already checked the member is
// in reach of no area action.
bool IsSingleTargetDamageAction(PlayerbotAI* ai, Action* action)
{
    if (!action)
        return false;
    if (dynamic_cast<CastCrowdControlSpellAction*>(action) != nullptr ||
        dynamic_cast<CastInterruptSpellAction*>(action) != nullptr ||
        dynamic_cast<CastSnareSpellAction*>(action) != nullptr ||
        dynamic_cast<CastProtectSpellAction*>(action) != nullptr ||
        dynamic_cast<CastBuffSpellAction*>(action) != nullptr ||
        dynamic_cast<CastHealingSpellAction*>(action) != nullptr)
        return false;
    if (dynamic_cast<AttackAction*>(action) != nullptr || dynamic_cast<CastShootAction*>(action) != nullptr)
        return true;
    CastSpellAction* cast = dynamic_cast<CastSpellAction*>(action);
    if (!cast)
        return false;
    std::string const targetName = action->GetTargetName();
    if (targetName == "self target" || targetName.compare(0, 12, "party member") == 0)
        return false;
    std::uint32_t spellId = cast->GetSpellID();
    if (!spellId)
    {
        AiObjectContext* context = ai->GetAiObjectContext();
        spellId = AI_VALUE2(uint32, "spell id", cast->GetSpellName());
    }
    return CharmedAllyDirectDamageSpellShape(
        SpellDamageShape(sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE), cast->GetSpellName()));
}

// Whether an action is only an auto-attack: a melee swing (the melee and attack actions), a wand's Shoot or a hunter's
// Auto Shot. These are the only actions the sole attacker takes below the sole-attacker line.
bool IsAutoAttackAction(Action* action)
{
    if (!action)
        return false;
    if (dynamic_cast<AttackAction*>(action) != nullptr || dynamic_cast<CastShootAction*>(action) != nullptr)
        return true;
    CastSpellAction* const cast = dynamic_cast<CastSpellAction*>(action);
    return cast && cast->GetSpellName() == "auto shot";
}

// The creature-charmed members of the bot's group, read once per AI update: the hold multiplier asks for every action
// the engine weighs, and the roster cannot change inside one update. The charmer GUID stays the cheap filter; only
// charmed members pay the small damage-break aura table lookup.
constexpr std::size_t kCharmedAllyMax = 40; // a raid's member slots
struct CharmedAllyCache
{
    PlayerbotAI* ai = nullptr;
    Player* bot = nullptr;
    uint32 tick = 0;
    bool valid = false;
    std::size_t count = 0;
    Player* members[kCharmedAllyMax] = {};
    std::uint32_t breakBelowPct[kCharmedAllyMax] = {};
    std::uint32_t expectedAttackers[kCharmedAllyMax] = {};
    std::uint32_t pendingDamagePct[kCharmedAllyMax] = {};
    bool soleAttacker[kCharmedAllyMax] = {};
};
thread_local CharmedAllyCache t_charmedAllies;

const CharmedAllyCache& CharmedAllies(PlayerbotAI* ai, Player* bot)
{
    uint32 const tick = ai->UpdateTick();
    if (t_charmedAllies.valid && t_charmedAllies.ai == ai && t_charmedAllies.bot == bot &&
        t_charmedAllies.tick == tick)
        return t_charmedAllies;
    t_charmedAllies = CharmedAllyCache();
    t_charmedAllies.ai = ai;
    t_charmedAllies.bot = bot;
    t_charmedAllies.tick = tick;
    t_charmedAllies.valid = true;
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return t_charmedAllies;
    for (Player* member : LiveGroupMembers(group))
    {
        if (t_charmedAllies.count >= kCharmedAllyMax)
            break;
        if (!member || member == bot)
            continue;
        ObjectGuid const charmer = member->GetCharmerGUID();
        // A player charmer is the core's business (it installs its own AI); only a creature's charm leaves the bot's
        // own AI running beside the charmer's control.
        if (charmer.IsEmpty() || charmer.IsPlayer())
            continue;
        std::uint32_t const breakBelowPct = ai::HeldCharmBreakBelowPct(
            [member](std::uint32_t spellId) { return member->HasAura(spellId); });
        std::uint32_t const healthPct = breakBelowPct != 0 && member->GetMaxHealth()
            ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(member->GetHealth()) * 100u /
                member->GetMaxHealth())
            : 100u;
        std::uint32_t const expected = breakBelowPct != 0
            ? AttackersValue::CharmedAllyExpectedAttackerCount(member, bot)
            : 1u;
        std::uint32_t const pending = breakBelowPct != 0
            ? AttackersValue::CharmedAllyPendingDamagePct(member, bot)
            : 0u;
        bool const needSole = breakBelowPct != 0 &&
            healthPct < ai::CharmedAllySoleAttackerBelowPct(breakBelowPct, expected, pending) &&
            !PlayerbotAI::IsTank(bot) && !PlayerbotAI::IsHeal(bot);
        t_charmedAllies.members[t_charmedAllies.count] = member;
        t_charmedAllies.breakBelowPct[t_charmedAllies.count] = breakBelowPct;
        t_charmedAllies.expectedAttackers[t_charmedAllies.count] = expected;
        t_charmedAllies.pendingDamagePct[t_charmedAllies.count] = pending;
        t_charmedAllies.soleAttacker[t_charmedAllies.count] = needSole &&
            AttackersValue::CharmedAllyDamageBreakSoleAttacker(member, bot) == bot;
        ++t_charmedAllies.count;
    }
    return t_charmedAllies;
}

// Whether this action stands down because a creature-charmed group member would take it: a hostile ally is healable
// damage for the duration, while an ally's blast or bolt on it is not. A single-target attack, damage, interrupt or CC
// cast aimed at the member is refused by identity. An area action (class area damage, thrown explosives, a tank area
// such as Thunder Clap, the Sweeping Strikes and Blade Flurry toggles) is judged by reach: a self-centred blast has no
// point but the bot; anything else is judged at its target, and an action with nothing picked yet from the bot, the
// conservative side.
bool CharmedAllyVeto(PlayerbotAI* ai, Player* bot, Action* action)
{
    if (!action || !ai || !bot)
        return false;
    bool const keyOn = sPlayerbotAIConfig.dungeonRunCharmYield;
    const CharmedAllyCache& charmed = CharmedAllies(ai, bot);
    if (charmed.count == 0)
        return false;
    bool const cleave = IsCleaveToggleAction(action);
    bool const area = !cleave && IsAreaDamageAction(ai, action);
    if (!cleave && !area)
    {
        Unit* const aimed = action->GetTarget();
        if (!aimed)
            return false;
        for (std::size_t i = 0; i < charmed.count; ++i)
        {
            if (charmed.members[i] != aimed)
                continue;
            std::uint32_t const breakBelowPct = charmed.breakBelowPct[i];
            bool const healingBuffOrProtect =
                dynamic_cast<CastHealingSpellAction*>(action) != nullptr ||
                dynamic_cast<CastBuffSpellAction*>(action) != nullptr ||
                dynamic_cast<CastProtectSpellAction*>(action) != nullptr;
            bool const harmful = IsHarmfulTargetedAction(action);
            bool damageBreakAttackAllowed = false;
            bool singleTargetDamage = false;
            if (breakBelowPct != 0 && harmful && !healingBuffOrProtect)
            {
                Player* const member = charmed.members[i];
                std::uint32_t const healthPct = member->GetMaxHealth()
                    ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(member->GetHealth()) * 100u /
                        member->GetMaxHealth())
                    : 100u;
                bool const damageDealer = !PlayerbotAI::IsTank(bot) && !PlayerbotAI::IsHeal(bot);
                damageBreakAttackAllowed = CharmedAllyMayAttackWithBreak(true, true, false, damageDealer,
                    charmed.soleAttacker[i], breakBelowPct, healthPct,
                    AttackersValue::CharmedAllyDamageBreakRecoveryOpen(member, bot),
                    charmed.expectedAttackers[i], charmed.pendingDamagePct[i]);
                // Below the sole-attacker line the one attacker only auto-attacks: no spell, no ability.
                singleTargetDamage = CharmedAllyDamageActionShapeAllowed(IsAutoAttackAction(action),
                    IsSingleTargetDamageAction(ai, action),
                    healthPct < CharmedAllySoleAttackerBelowPct(breakBelowPct, charmed.expectedAttackers[i],
                        charmed.pendingDamagePct[i]));
            }
            return CharmedAllyAimedActionVeto(keyOn, breakBelowPct != 0, healingBuffOrProtect, harmful,
                singleTargetDamage, damageBreakAttackAllowed);
        }
        return false;
    }
    Unit* const point = cleave ? nullptr : action->GetTarget();
    bool const selfCentred = !point || point == bot || action->GetTargetName() == "self target";
    for (std::size_t i = 0; i < charmed.count; ++i)
    {
        Player* const member = charmed.members[i];
        float const toPoint = selfCentred ? 0.0f : point->GetDistance(member);
        if (CharmedAllyAreaActionVeto(keyOn, charmed.breakBelowPct[i] != 0, cleave, toPoint,
                bot->GetDistance(member), selfCentred))
            return true;
    }
    return false;
}

bool SpellIsCleaveToggle(uint32 spellId, char const* spellName)
{
    if (spellId == 12292u || spellId == 13877u)
        return true;
    if (!spellName)
        return false;
    auto eqFold = [](char const* a, char const* b)
    {
        for (; *a && *b; ++a, ++b)
        {
            unsigned char const ca = static_cast<unsigned char>(*a);
            unsigned char const la = (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + ('a' - 'A')) : ca;
            if (la != static_cast<unsigned char>(*b))
                return false;
        }
        return *a == '\0' && *b == '\0';
    };
    return eqFold(spellName, "sweeping strikes") || eqFold(spellName, "blade flurry");
}

bool BlocksAreaSpell(PlayerbotAI* ai, Player* bot, SpellInfo const* info, Unit* target, bool explicitDst,
    float dstX, float dstY, float dstZ)
{
    if (!ai || !bot || !info)
        return false;
    bool const keyOn = sPlayerbotAIConfig.dungeonRunCharmYield;
    const CharmedAllyCache& charmed = CharmedAllies(ai, bot);
    if (charmed.count == 0)
        return false;

    char const* const spellName = TbSpellHelpers::SpellName(info);
    bool const cleave = SpellIsCleaveToggle(info->Id, spellName);
    bool const positive = !TortoiseBots::spelltarget::TargetsEnemy(info->Id, info->IsPositive());
    bool areaAtTarget = false;
    float areaRadius = 0.0f;
    bool const enemyArea = !cleave && EnemyAreaOf(info, areaAtTarget, areaRadius);
    bool const area = !cleave && CharmedAllyBlocksAreaShape(positive, enemyArea, IsEnemyAreaSpell(info));
    if (!cleave && !area)
        return false;

    bool selfCentred = cleave;
    float x = bot->GetPositionX();
    float y = bot->GetPositionY();
    float z = bot->GetPositionZ();
    if (!cleave)
    {
        if (explicitDst)
        {
            x = dstX;
            y = dstY;
            z = dstZ;
        }
        else if (info->Targets & TARGET_FLAG_DEST_LOCATION)
        {
            WorldPosition aoe = ai->GetAiObjectContext()->GetValue<WorldPosition>("aoe position")->Get();
            if (aoe.x != 0)
            {
                x = aoe.x;
                y = aoe.y;
                z = aoe.z;
            }
            else if (target && target != bot)
            {
                x = target->GetPositionX();
                y = target->GetPositionY();
                z = target->GetPositionZ();
            }
            else
                selfCentred = true;
        }
        else if (info->Targets & TARGET_FLAG_SOURCE_LOCATION)
            selfCentred = true;
        else
        {
            bool atTarget = false;
            float radius = 0.0f;
            if (EnemyAreaOf(info, atTarget, radius) && atTarget && target && target != bot)
            {
                x = target->GetPositionX();
                y = target->GetPositionY();
                z = target->GetPositionZ();
            }
            else
                selfCentred = true;
        }
    }

    for (std::size_t i = 0; i < charmed.count; ++i)
    {
        Player* const member = charmed.members[i];
        if (!member || member->GetMapId() != bot->GetMapId())
            continue;
        float const toPoint = selfCentred ? 0.0f : member->GetDistance(x, y, z);
        if (CharmedAllyAreaActionVeto(keyOn, charmed.breakBelowPct[i] != 0, cleave, toPoint,
                bot->GetDistance(member), selfCentred))
            return true;
    }
    return false;
}
}

namespace ai
{
float CharmedAllyHoldMultiplier::GetValue(Action* action)
{
    return CharmedAllyVeto(ai, bot, action) ? 0.0f : 1.0f;
}

bool CharmedAllyBlocksSpell(PlayerbotAI* ai, uint32 spellId, Unit* target)
{
    if (!ai || !spellId)
        return false;
    Player* const bot = ai->GetBot();
    if (!bot || !bot->GetGroup())
        return false;
    SpellInfo const* const info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info)
        return false;
    if (BlocksAreaSpell(ai, bot, info, target, false, 0.0f, 0.0f, 0.0f))
        return true;
    if (!target || !target->IsPlayer())
        return false;
    bool const keyOn = sPlayerbotAIConfig.dungeonRunCharmYield;
    const CharmedAllyCache& charmed = CharmedAllies(ai, bot);
    for (std::size_t i = 0; i < charmed.count; ++i)
    {
        if (charmed.members[i] != target)
            continue;
        std::uint32_t const breakBelowPct = charmed.breakBelowPct[i];
        bool const positive = !TortoiseBots::spelltarget::TargetsEnemy(info->Id, info->IsPositive());
        bool damageBreakAttackAllowed = false;
        bool singleTargetDamage = false;
        if (breakBelowPct != 0 && !positive)
        {
            Player* const member = charmed.members[i];
            std::uint32_t const healthPct = member->GetMaxHealth()
                ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(member->GetHealth()) * 100u /
                    member->GetMaxHealth())
                : 100u;
            bool const damageDealer = !PlayerbotAI::IsTank(bot) && !PlayerbotAI::IsHeal(bot);
            damageBreakAttackAllowed = CharmedAllyMayAttackWithBreak(true, true, false, damageDealer,
                charmed.soleAttacker[i], breakBelowPct, healthPct,
                AttackersValue::CharmedAllyDamageBreakRecoveryOpen(member, bot),
                charmed.expectedAttackers[i], charmed.pendingDamagePct[i]);
            bool const autoRepeat = info->IsAutoRepeatRangedSpell();
            char const* const rawName = TbSpellHelpers::SpellName(info);
            std::string const spellName = rawName ? rawName : "";
            bool const directShape = autoRepeat ||
                CharmedAllyDirectDamageSpellShape(SpellDamageShape(info, spellName));
            singleTargetDamage = CharmedAllyDamageActionShapeAllowed(autoRepeat, directShape,
                healthPct < CharmedAllySoleAttackerBelowPct(breakBelowPct, charmed.expectedAttackers[i],
                    charmed.pendingDamagePct[i]));
        }
        return CharmedAllyAimedActionVeto(keyOn, breakBelowPct != 0, positive, !positive, singleTargetDamage,
            damageBreakAttackAllowed);
    }
    return false;
}

bool CharmedAllyBlocksAreaSpell(PlayerbotAI* ai, uint32 spellId, float x, float y, float z)
{
    if (!ai || !spellId)
        return false;
    Player* const bot = ai->GetBot();
    if (!bot || !bot->GetGroup())
        return false;
    SpellInfo const* const info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info)
        return false;
    return BlocksAreaSpell(ai, bot, info, nullptr, true, x, y, z);
}

namespace
{
bool BotWieldsWand(Player* bot)
{
    Item* const ranged = bot ? bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED) : nullptr;
    return ranged && ranged->GetTemplate() && ranged->GetTemplate()->GetSubClass() == ITEM_SUBCLASS_WEAPON_WAND;
}

Unit* ActiveSoleBandPossessedTarget(PlayerbotAI* ai, Player* bot)
{
    if (!ai || !bot || !bot->IsAlive() || !bot->GetGroup())
        return nullptr;
    Unit* const target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    if (!target || !target->IsPlayer() || target == bot)
        return nullptr;
    std::uint32_t const breakBelowPct = ai::HeldCharmBreakBelowPct(
        [target](std::uint32_t spellId) { return target->HasAura(spellId); });
    if (!breakBelowPct || !target->GetMaxHealth())
        return nullptr;
    std::uint32_t const healthPct = static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(target->GetHealth()) * 100u / target->GetMaxHealth());
    std::uint32_t const expected = AttackersValue::CharmedAllyExpectedAttackerCount(target, bot);
    std::uint32_t const pending = AttackersValue::CharmedAllyPendingDamagePct(target, bot);
    if (healthPct >= ai::CharmedAllySoleAttackerBelowPct(breakBelowPct, expected, pending))
        return nullptr;
    return AttackersValue::CharmedAllyDamageBreakOpen(target, bot) ? target : nullptr;
}

bool RunningAutoRepeatRanged(Player* bot, Unit* target)
{
    Spell* const repeat = bot ? bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL) : nullptr;
    if (!repeat || !repeat->m_spellInfo || !repeat->m_spellInfo->IsAutoRepeatRangedSpell())
        return false;
    return target && repeat->m_targets.GetUnitTargetGUID() == target->GetGUID();
}
}

bool CharmedAllySoleShootTrigger::IsActive()
{
    Unit* const target = ActiveSoleBandPossessedTarget(ai, bot);
    if (!target)
        return false;
    return BotWieldsWand(bot) && !bot->IsNonMeleeSpellCast(false, true, true) &&
        !RunningAutoRepeatRanged(bot, target);
}

bool CharmedAllySoleAutoShotTrigger::IsActive()
{
    Unit* const target = ActiveSoleBandPossessedTarget(ai, bot);
    if (!target)
        return false;
    return bot->GetClass() == CLASS_HUNTER && ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
        HunterHasLoadedRangedWeapon(ai) && !bot->IsNonMeleeSpellCast(false, true, true) &&
        !RunningAutoRepeatRanged(bot, target);
}

bool CharmedAllySoleMeleeTrigger::IsActive()
{
    Unit* const target = ActiveSoleBandPossessedTarget(ai, bot);
    if (!target)
        return false;
    if (BotWieldsWand(bot))
        return false;
    if (bot->GetClass() == CLASS_HUNTER && ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
        HunterHasLoadedRangedWeapon(ai))
        return false;
    return bot->GetVictim() != target || !bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING);
}
}
