
#include "playerbot/playerbot.h"
#include "CcTargetValue.h"
#include "CurrentCcTargetValue.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/Action.h"
#include "PossibleAttackTargetsValue.h"
#include "CcMarkHoldPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/policy/combat/AutoCcPolicy.h"
#include "../../../../runtime/CcOrderFamily.h"
#include "../../../../runtime/CommandedGroupQuery.h"
#include "../../../../runtime/PlayerbotAIStorage.h"
#include "../../../../runtime/TotemSpellPolicy.h"
#include "../../../../runtime/WhyTrace.h"

static_assert(ai::autocc::ClassWarrior == CLASS_WARRIOR, "AutoCcPolicy.h: warrior id");
static_assert(ai::autocc::ClassPaladin == CLASS_PALADIN, "AutoCcPolicy.h: paladin id");
static_assert(ai::autocc::ClassHunter == CLASS_HUNTER, "AutoCcPolicy.h: hunter id");
static_assert(ai::autocc::ClassRogue == CLASS_ROGUE, "AutoCcPolicy.h: rogue id");
static_assert(ai::autocc::ClassPriest == CLASS_PRIEST, "AutoCcPolicy.h: priest id");
static_assert(ai::autocc::ClassShaman == CLASS_SHAMAN, "AutoCcPolicy.h: shaman id");
static_assert(ai::autocc::ClassMage == CLASS_MAGE, "AutoCcPolicy.h: mage id");
static_assert(ai::autocc::ClassWarlock == CLASS_WARLOCK, "AutoCcPolicy.h: warlock id");
static_assert(ai::autocc::ClassDruid == CLASS_DRUID, "AutoCcPolicy.h: druid id");
static_assert(ai::autocc::CreatureBeast == CREATURE_TYPE_BEAST, "AutoCcPolicy.h: beast id");
static_assert(ai::autocc::CreatureDragonkin == CREATURE_TYPE_DRAGONKIN, "AutoCcPolicy.h: dragonkin id");
static_assert(ai::autocc::CreatureDemon == CREATURE_TYPE_DEMON, "AutoCcPolicy.h: demon id");
static_assert(ai::autocc::CreatureElemental == CREATURE_TYPE_ELEMENTAL, "AutoCcPolicy.h: elemental id");
static_assert(ai::autocc::CreatureUndead == CREATURE_TYPE_UNDEAD, "AutoCcPolicy.h: undead id");
static_assert(ai::autocc::CreatureHumanoid == CREATURE_TYPE_HUMANOID, "AutoCcPolicy.h: humanoid id");
static_assert(ai::autocc::CreatureCritter == CREATURE_TYPE_CRITTER, "AutoCcPolicy.h: critter id");
static_assert(ai::autocc::CreatureMechanical == CREATURE_TYPE_MECHANICAL, "AutoCcPolicy.h: mechanical id");

using namespace ai;

class FindTargetForCcStrategy : public FindNonCcTargetStrategy
{
public:
    FindTargetForCcStrategy(PlayerbotAI* ai, std::string spell, bool botAlreadyCcing) : FindNonCcTargetStrategy(ai)
    {
        this->spell = spell;
        this->botAlreadyCcing = botAlreadyCcing;
        maxDistance = 0;
        // Once per calculation: the bot's bound party runs a run leader
        // (`.bot run`), whose crowd control is its ordered mark only.
        inRun = TortoiseBots::BotCommands::IsInRunningDungeonRun(ai->GetBot());
        selfIsHealer = PlayerbotAI::IsHeal(ai->GetBot());
        if (selfIsHealer)
            CollectOtherPartyBots();
    }

public:
    virtual void CheckAttacker(Unit* creature, ThreatManager* threatManager)
    {
        Player* bot = ai->GetBot();

        AiObjectContext* context = ai->GetAiObjectContext();

        if (botAlreadyCcing)
            return;

        // The assigned mark wins the whole tournament: the free-pick rules
        // below assign `result` without looking at what it holds, so an
        // open-world candidate checked after the mark replaced it and the
        // CC bot sheeped another mob, or alternated, instead of its mark.
        // One read per candidate: the value re-resolves its guid through
        // the object accessor on every Get, and the mark is the same unit
        // the assigned branch below compares against.
        Unit* const assignedMark = AI_VALUE(Unit*, "rti cc target");
        if (result && CcChooserKeepsResult(result == assignedMark))
            return;

        // A totem is never crowd-controlled (immune to it). A unit an NPC
        // summoned or created (a mob's pet, a skeleton) stays a candidate,
        // except in a run whose plan lists it kill_first (Zul'Farrak's
        // Greater Healing Ward 8179: a mage polymorphed one while the party
        // was told to kill it). runtime/TotemSpellPolicy.h.
        if (creature->IsCreature())
        {
            bool const totem = static_cast<Creature*>(creature)->IsTotem();
            bool const npcSummoned = creature->GetOwnerGUID().IsCreature() || creature->GetCreatorGUID().IsCreature();
            bool const runKillFirst = inRun && npcSummoned &&
                TortoiseBots::BotCommands::IsRunKillFirst(bot, creature->GetEntry());
            if (TortoiseBots::CcLeavesOut(totem, npcSummoned, inRun, runKillFirst))
                return;
        }

        // Never CC over another CC (generalized from the Fear mark-only
        // branch): a mob already held by someone's breakable/unbreakable aura
        // stays held. Re-CC of our own aura of the same spell still flows
        // through "current cc target" (HasCcTargetTrigger), not this chooser.
        if (!ai->HasAura(spell, creature) &&
            (PossibleAttackTargetsValue::HasBreakableCC(creature, bot) ||
             PossibleAttackTargetsValue::HasUnBreakableCC(creature, bot)))
            return;

        // A bot assigned to this raid mark may still need to close distance.
        // Keep the normal legality/resource checks, but let the mature reach
        // prerequisite handle range for that one assigned target: it stays
        // the "cc target" out of range or sight, and the cast itself waits
        // until "reach cc" has it in sight and inside the range margin
        // (CastCrowdControlSpellAction::isPossible), so a 1.5 s cast is not
        // started on a mark that can leave range before it finishes.

        const bool assignedTarget = assignedMark && assignedMark == creature;

        // In a run leader's party only the run's ordered mark is crowd-
        // controlled (19z5: ten Polymorphs on Blood Drinkers nobody ordered).
        if (inRun && !assignedTarget)
            return;

        // The legacy chooser never free-picks a mob the group is fighting: a
        // sheep there is broken by the next hit (Blade Flurry, a swing, a
        // pet). Only an explicit mark may CC a mob someone is on. Auto cc
        // uses the policy's tank-only guard and health threshold below, so a
        // damage dealer already on the add does not block it.
        bool const autoCc = ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT);
        if (!assignedTarget && !autoCc && IsGroupFighting(creature))
            return;

        autocc::Spell const ccSpell = autoCc ? autocc::SpellFromName(spell) : autocc::Spell::None;
        std::uint32_t const ccKind = autocc::SpellPermissionKind(ccSpell);
        if (autoCc && !assignedTarget &&
            (ccSpell == autocc::Spell::None ||
             !autocc::SpellAllowedForAutoCc(ccSpell, bot->IsInCombat()) ||
             !autocc::SpellFitsCreature(ccSpell, creature->GetCreatureType()) ||
             (ccKind != 0 && (ai->GetCcDeniedMask() & ccKind) != 0)))
        {
            TortoiseBots::WhyTraceService::Instance().Note(ai, "autocc",
                "spell=" + spell + " entry=" + std::to_string(creature->GetEntry()) + " spell-unfit type=" +
                std::to_string(creature->GetCreatureType()));
            return;
        }

        if (!ai->CanCastSpell(spell, creature, true, nullptr, assignedTarget, true))
        {
            if (autoCc)
                TortoiseBots::WhyTraceService::Instance().Note(ai, "autocc",
                    "spell=" + spell + " entry=" + std::to_string(creature->GetEntry()) + " cannot-cast");
            return;
        }

        if (assignedTarget)
        {
            // The run's automatic crowd control never holds a unit the party
            // has dotted: the ticks break the hold the moment it lands (ZG
            // walk 32: joiners dotted by the warlocks' and hunters' DoTs before
            // their mark went out). The order stays on the mark; the cast does
            // not go out. Banish and Fear are exempt, as the legacy pick below
            // is: a banished unit is immune while the banish lasts, and damage
            // never breaks a fear.
            if (sPlayerbotAIConfig.dungeonRunAutoCc && spell != "fear" && spell != "banish")
            {
                CcGuard ccGuard(ai);
                if (ccGuard.PartyDotOn(creature))
                    return;
            }
            // Never CC once only CC marks are left: the party then kills
            // the marks last (DPS/tank kill-last fallback, same test), so
            // re-CCing would only stall the fight or ping-pong sheep and
            // damage. A stunned/rooted/feared unmarked mob still counts.
            if (OnlyCcMarksLeft(creature))
                return;
            result = creature;
            return;
        }

        // Smart auto CC ("auto cc"): take the loose add. Explicit marks always
        // win (returned above), so this only runs unmarked candidates. The
        // decision is the pure policy in policy/combat/AutoCcPolicy.h; this
        // branch fills its facts from the live group and keeps the nearest
        // fitting candidate. With the strategy present this is the only free
        // pick (the legacy chooser below must not run, since the strategy
        // also lifts the dungeon mark gate).
        if (autoCc)
        {
            if (ccSpell != autocc::Spell::None &&
                autocc::SpellUsableForAutoCcOnCreature(ccSpell, creature->GetCreatureType(), bot->IsInCombat(),
                    ai->GetCcDeniedMask()) &&
                IsAutoCcTarget(creature))
            {
                float const distance = sServerFacade.GetDistance2d(bot, creature);
                if (!result || distance < maxDistance)
                {
                    result = creature;
                    maxDistance = distance;
                }
            }
            return;
        }

        if (AI_VALUE(Unit*,"current target") == creature)
            return;

        if (AI_VALUE(Unit*,"rti target") == creature)
            return;

        uint8 health = creature->GetHealthPct();
        if (health < sPlayerbotAIConfig.mediumHealth)
            return;

        float minDistance = ai->GetRange("spell");
        Group* group = bot->GetGroup();
        if (!group)
            return;

        if (AI_VALUE(uint8,"aoe count") > 2)
        {
            WorldPosition aoe = AI_VALUE(WorldPosition,"aoe position");
            if (sServerFacade.IsDistanceLessOrEqualThan(sServerFacade.GetDistance2d(creature, aoe.x, aoe.y), sPlayerbotAIConfig.aoeRadius))
                return;
        }

        if (creature->HasAuraType(SPELL_AURA_PERIODIC_DAMAGE) && !(spell == "fear" || spell == "banish"))
            return;

        if (!creature->IsPlayer())
        {
            int tankCount, dpsCount;
            GetPlayerCount(creature, &tankCount, &dpsCount);
            if (!tankCount || !dpsCount)
            {
                result = creature;
                return;
            }
        }

        Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
        for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
        {
            Player *member = ObjectAccessor::FindPlayer(itr->guid);
            if(!member || !sServerFacade.IsAlive(member) || member == bot || bot->GetMapId() != member->GetMapId())
                continue;

            if (!ai->IsTank(member))
                continue;

            float distance = sServerFacade.GetDistance2d(member, creature);
            if (distance < minDistance)
                minDistance = distance;
        }

        if ((!result && !creature->IsPlayer()) || minDistance > maxDistance)
        {
            result = creature;
            maxDistance = minDistance;
        }
    }

private:
    void CollectOtherPartyBots()
    {
        Player* bot = ai->GetBot();
        Group* group = bot->GetGroup();
        if (!group)
            return;
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || member == bot || !sServerFacade.IsAlive(member) ||
                member->GetMapId() != bot->GetMapId())
                continue;
            PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
            if (!memberAi)
                continue;
            autocc::PartyCcMember entry;
            entry.alive = member->IsInWorld() && sServerFacade.IsAlive(member);
            entry.sameMap = member->GetMapId() == bot->GetMapId();
            entry.hasCcKit = memberAi->HasStrategy("cc", BotState::BOT_STATE_COMBAT);
            entry.isHealer = PlayerbotAI::IsHeal(member);
            entry.isTank = PlayerbotAI::IsTank(member);
            entry.knownSpells = autocc::KnownAutoCcSpells(member->GetClass(),
                [memberAi](char const* name) { return memberAi->HasSpell(std::string(name)); });
            entry.deniedMask = memberAi->GetCcDeniedMask();
            otherPartyBots.push_back(entry);
        }
    }

    // True when a group member (this bot included) or a member's pet is
    // fighting the mob: its victim, or another member's selected target (a
    // bot's attack target, a player's target). This bot's own selection is
    // skipped: a cast with no prior selection leaves it on the cast target
    // (the sheep itself); its own victim still counts.
    // Guid compares only, no lookups.
    // mod-playerbots 79bd428 (CcTargetValue.cpp) skips only the bot's own
    // current target and lets a mob with no tank on it through.
    bool IsGroupFighting(Unit* creature)
    {
        Player* bot = ai->GetBot();
        Group* group = bot->GetGroup();
        if (!group)
            return bot->GetVictim() == creature;

        const ObjectGuid guid = creature->GetGUID();
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || !sServerFacade.IsAlive(member) || member->GetMapId() != bot->GetMapId())
                continue;
            if (member->GetVictim() == creature ||
                (member != bot && member->GetTarget() == guid))
                return true;
            if (Unit* pet = member->GetPet())
                if (pet->GetVictim() == creature)
                    return true;
        }
        return false;
    }

    // True when the group's tank (or its pet) is attacking or targeting the
    // mob. Other members targeting or starting to hit it do not count: the
    // damage dealers leave it once the CC lands.
    bool IsTankAttackingOrTargeting(Unit* creature)
    {
        Player* bot = ai->GetBot();
        Group* group = bot->GetGroup();
        const ObjectGuid guid = creature->GetGUID();
        if (!group)
        {
            if (!PlayerbotAI::IsTank(bot))
                return false;
            if (bot->GetVictim() == creature)
                return true;
            if (Unit* pet = bot->GetPet())
                if (pet->GetVictim() == creature)
                    return true;
            return false;
        }

        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || !sServerFacade.IsAlive(member) || member->GetMapId() != bot->GetMapId())
                continue;
            if (!PlayerbotAI::IsTank(member))
                continue;
            if (member->GetVictim() == creature)
                return true;
            if (member != bot && member->GetTarget() == guid)
                return true;
            if (Unit* pet = member->GetPet())
                if (pet->GetVictim() == creature)
                    return true;
        }
        return false;
    }

    // Smart auto-CC candidacy: the live facts for policy/combat/AutoCcPolicy.h.
    bool IsAutoCcTarget(Unit* creature)
    {
        Player* bot = ai->GetBot();
        Group* group = bot->GetGroup();

        autocc::AutoCcCandidateFacts facts;
        facts.inWorld = bot->IsInWorld();
        facts.inGroup = group != nullptr;

        // Group combat only: at least two live enemies engaged with the group.
        // Count distinct attackers (one mob may hit several members).
        std::set<Unit*> liveEnemies;
        if (group)
        {
            for (Player* member : LiveGroupMembers(group))
            {
                if (!member || !sServerFacade.IsAlive(member) || member->GetMapId() != bot->GetMapId())
                    continue;
                for (Unit* attacker : member->getAttackers())
                    if (attacker && sServerFacade.IsAlive(attacker))
                        liveEnemies.insert(attacker);
                if (liveEnemies.size() > 1)
                    break;
            }
        }
        facts.liveEnemies = static_cast<std::uint32_t>(liveEnemies.size());

        // A mob hitting any group member (or a member's pet) except a tank.
        Unit* victim = creature->GetVictim();
        if (victim)
        {
            Player* victimPlayer = dynamic_cast<Player*>(victim);
            if (victimPlayer)
            {
                if (group && victimPlayer->GetGroup() == group && sServerFacade.IsAlive(victimPlayer) &&
                    victimPlayer->GetMapId() == bot->GetMapId())
                {
                    facts.victimIsGroupMember = true;
                    facts.victimIsTank = PlayerbotAI::IsTank(victimPlayer);
                }
            }
            else
            {
                Player* owner = victim->GetCharmerOrOwnerPlayerOrPlayerItself();
                if (owner && group && owner->GetGroup() == group && sServerFacade.IsAlive(owner) &&
                    owner->GetMapId() == bot->GetMapId())
                {
                    facts.victimIsGroupPet = true;
                    facts.victimIsTank = PlayerbotAI::IsTank(owner);
                }
            }
        }

        facts.tankAttackingOrTargeting = IsTankAttackingOrTargeting(creature);
        facts.healthPct = creature->GetHealthPct();
        facts.periodicDamage = creature->HasAuraType(SPELL_AURA_PERIODIC_DAMAGE);
        if (group)
        {
            for (uint8 icon = 0; icon < 8; ++icon)
            {
                if (group->GetTargetIcon(icon) == creature->GetGUID())
                {
                    facts.marked = true;
                    break;
                }
            }
        }
        facts.alreadyCrowdControlled = ai->HasAura(spell, creature) ||
            (spell == "polymorph" &&
                (ai->HasMyAura("polymorph: pig", creature) || ai->HasMyAura("polymorph: turtle", creature))) ||
            PossibleAttackTargetsValue::HasBreakableCC(creature, bot) ||
            PossibleAttackTargetsValue::HasUnBreakableCC(creature, bot);
        facts.botAlreadyCcing = botAlreadyCcing;
        if (selfIsHealer)
            facts.healerDefers = autocc::HealerDefersToOther(true, otherPartyBots, creature->GetCreatureType(),
                bot->IsInCombat());
        bool const picked = autocc::IsAutoCcTarget(facts);
        if (TortoiseBots::WhyTraceService::Instance().Traces(ai))
        {
            char line[320];
            snprintf(line, sizeof(line),
                "spell=%s entry=%u picked=%d enemies=%u victimMember=%d victimPet=%d victimTank=%d tankOn=%d hp=%u dot=%d "
                "marked=%d held=%d busy=%d healerDefers=%d",
                spell.c_str(), creature->GetEntry(), picked ? 1 : 0, facts.liveEnemies, facts.victimIsGroupMember,
                facts.victimIsGroupPet, facts.victimIsTank, facts.tankAttackingOrTargeting, unsigned(facts.healthPct),
                facts.periodicDamage, facts.marked, facts.alreadyCrowdControlled, facts.botAlreadyCcing,
                facts.healerDefers);
            TortoiseBots::WhyTraceService::Instance().Note(ai, "autocc", line);
        }
        return picked;
    }

    std::string spell;
    bool inRun = false;
    bool botAlreadyCcing = false;
    bool selfIsHealer = false;
    std::vector<autocc::PartyCcMember> otherPartyBots;
    float maxDistance;
};

Unit* CcTargetValue::Calculate()
{
    std::list<ObjectGuid> possible = AI_VALUE(std::list<ObjectGuid>,"possible targets no los");

    bool botAlreadyCcing = false;
    for (std::list<ObjectGuid>::iterator i = possible.begin(); i != possible.end(); ++i)
    {
        ObjectGuid guid = *i;
        Unit* add = ai->GetUnit(guid);
        if (!add)
            continue;

        if (!ai->IsSafe(add))
            continue;

        if (ai->HasMyAura(CcAuraName(qualifier), add))
        {
            botAlreadyCcing = true;
            break;
        }

        if (qualifier == "polymorph")
        {
            if (ai->HasMyAura("polymorph: pig", add) || ai->HasMyAura("polymorph: turtle", add))
            {
                botAlreadyCcing = true;
                break;
            }
        }
    }

    FindTargetForCcStrategy strategy(ai, qualifier, botAlreadyCcing);

    // An order assigned a mark (ApplyCcOrder writes `rti cc` and the family
    // together; a plain Moon mark carries "none"): it is the target at any
    // range. The tournament below only lists units already fighting the group,
    // so a mark ordered on a pack that has not opened yet had no `cc target`
    // at all and the cast never went out (live #208: three accepted `cmd cc`
    // orders, no Polymorph, the mark killed with the pack). The same rules as
    // an assigned tournament candidate apply through CheckAttacker: only CC
    // marks left still refuses (the party kills those last), a party DoT or an
    // uncastable target still refuses, and `reach cc` closes the distance
    // before the cast (CcChooserTakesAssignedMark, CcMarkHoldPolicy.h).
    std::string const family = AI_VALUE(std::string, "run cc family");
    if (Unit* assigned = AI_VALUE(Unit*, "rti cc target"))
    {
        bool const ordered = !family.empty() && family != "none" &&
            TortoiseBots::DungeonRun::CcOrderFamilyAllows(family, qualifier);
        if (CcChooserTakesAssignedMark(ordered, strategy.OnlyCcMarksLeft(assigned)))
        {
            strategy.CheckAttacker(assigned, nullptr);
            if (Unit* picked = strategy.GetResult())
                return picked;
        }
    }

    return FindTarget(&strategy);
}
