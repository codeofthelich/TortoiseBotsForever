#include "host/TbCoreGlue.h"
#include "playerbot/strategy/Action.h"
#include "host/TbGuidKey.h"
#include "host/TbPetHelpers.h"
#include "ChooseTargetActions.h"
#include "MovementGenerator.h"
#include "CreatureAI.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/strategy/generic/PullStrategy.h"
#include "playerbot/strategy/values/FreeMoveValues.h"
#include "playerbot/policy/pull/PullRegenPolicy.h"
#include "playerbot/SurvivePolicy.h"
#include "playerbot/strategy/values/PossibleAttackTargetsValue.h"
#include "playerbot/strategy/values/TargetValue.h"
#include "playerbot/strategy/values/GrindTargetValue.h"
#include "playerbot/GuildOrderSources.h"
#include "playerbot/strategy/values/WorldPvpSeekChecks.h"
#include "playerbot/strategy/values/WorldPvpSeekLog.h"
#include "../../../../runtime/policy/pvp/WorldPvpFightPolicy.h"
#include <map>

bool DpsAssistAction::isUseful()
{
    // if carry flag, do not start fight
    if (bot->HasAura(23333) || bot->HasAura(23335))
        return false;

    return true;
}

bool AttackAnythingAction::isUseful()
{
    // A unit that just hit the bot must not be left unanswered; when the live run
    // still shows a death, this names the first gate that refused. Throttled per
    // bot and attacker in NoteNoAnswer (`NoAnswer` bot_events row).
    auto refuse = [this](char const* gate)
    {
        if (Unit* attacker = ai->RecentHostileDamager())
            ai->NoteNoAnswer(attacker, gate);
        return false;
    };

    if (!bot->IsAlive()) // a ghost travelling or picking fights instead of going for its corpse
        return false;

    if (!ai->AllowActivity(GRIND_ACTIVITY)) //Bot not allowed to be active
        return refuse("activity");

    if (ai->HasRealPlayerMaster())
        return refuse("has-master");

    if (!AI_VALUE(bool, "can move around"))
        return refuse("cannot-move");

    Unit* target = GetTarget();

    if (!target || !ai->IsSafe(target))
        return refuse(target ? "not-safe" : "no-target");

    // Revenge first: a mob already fighting the bot (victim set), or one that
    // damaged it inside ai::AttackerAnswerWindowMs, is always answered, even
    // wounded and even while travelling - this is self-defence on every trip,
    // including a completed hand-in walk. Like the donor (whose
    // AttackAnythingAction has no facing gate), there is no isInFront check: a
    // mob that aggros from the side or behind while the bot walks on never
    // stands in front, and requiring it left travelling bots dying without
    // fighting back (quest-taker trips: 5% fought back within 90 s vs 60-93%
    // elsewhere, Oct 2026 pool). Answering an attacker that already holds the
    // bot as victim pulls nothing new, so there is no adds risk; the damage
    // memory covers the attacker the core dropped from the attacker scan after
    // an evade/not-reachable combat stop.
    bool const isRevenge = !target->IsPlayer() && target->IsHostileTo(bot) &&
        ai::ShouldAnswerAttacker(target->GetVictim() == bot, ai->WasRecentlyDamagedBy(target));
    if (isRevenge)
        return true;

    // A guild-order delivery is a courier trip: the carried stock goes to the
    // guild bank or the mailbox, so the bot rides past the mobs instead of
    // grinding the zone on the way. Revenge above still answers everything
    // that attacks it; without this the live delivery walks stopped at every
    // pack and the 8-minute fallback mailed the stock instead.
    if (AI_VALUE(bool, "has guild order delivery"))
        return refuse("delivery");

    // An order bot healing from a death (resurrection sickness or under half
    // health) starts no new fight: the camp that killed it is where it stands,
    // and each new pull there ended at the spirit healer with a fresh sickness.
    // The revenge above still answers everything that attacks it.
    if (ai::GuildOrderRecovering(bot))
        return refuse("recovering");

    // Healers start no fights on their own: without a dps kit (offdps) the
    // order would arm a target the combat engine never swings at. Revenge
    // above already answered, so this gate only ever refuses a NEW pull.
    if (ai->ContainsStrategy(STRATEGY_TYPE_HEAL) && !ai->HasStrategy("offdps", BotState::BOT_STATE_COMBAT))
        return refuse("healer");

    // A pool bot fresh from a revive (50% health, standing where it died or
    // at the graveyard) pulls nothing for the revive grace minute: it rests
    // first. Over half of all revives died again within 10 min (Oct 2026
    // pool). Revenge above still answers anything that attacks it.
    if (ai->InReviveGrace() && sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster())
        return refuse("revive-grace");

    // The same for the whole resurrection sickness: at a quarter of its stats a
    // free bot that pulls a mob its own level dies again, back at the healer
    // with a fresh sickness. Revenge above still answers anything that attacks.
    if (bot->HasAura(SPELL_ID_PASSIVE_RESURRECTION_SICKNESS) && sRandomBotFacade.IsFreeBot(bot) &&
        !ai->HasRealPlayerMaster())
        return refuse("sickness");

    // A finished quest waiting at its taker is the bot's own business: the walk
    // to the hand-in must not lose to "attack before being attacked", or a bot
    // with a level-appropriate mob in front of it never takes a step. Scoped to
    // that one case - an objective, grind spot, vendor or giver target keeps the
    // old attack-first rule - so grinding is not starved for bots that merely
    // happen to be travelling.
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    TravelDestination* destination = travelTarget->IsActive() ? travelTarget->GetDestination() : nullptr;
    if (destination && destination->GetPurpose() == TravelDestinationPurpose::QuestTaker)
    {
        // QuestTaker destinations are only ever built as
        // QuestRelationTravelDestination (TravelMgr::AddDestination), whose id
        // is the quest that taker rewards.
        QuestTravelDestination* questDestination = static_cast<QuestTravelDestination*>(destination);
        if (bot->GetQuestStatus(questDestination->GetQuestId()) == QUEST_STATUS_COMPLETE &&
            CanFreeMoveValue::CanFreeMoveTo(ai, *travelTarget->getPosition()))
            return refuse("quest-taker");
    }
    // A wounded pool bot sits out a NEW pull until it eats/drinks back above
    // mediumHealth (mana users: mediumMana too). Revenge above already
    // answered, so the gate below only runs with no attacker holding the bot.
    // Pool-only (masterless random): owned bots and bots with a real
    // player master keep today's behaviour.
    if (!bot->InBattleground() && sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster() &&
        bot->getAttackers().empty())
    {
        uint8 const healthPct = AI_VALUE2(uint8, "health", "self target");
        bool const hasMana = AI_VALUE2(bool, "has mana", "self target");
        uint8 const manaPct = hasMana ? AI_VALUE2(uint8, "mana", "self target") : 100;
        if (ai::ShouldDeferGrindPull(healthPct, hasMana, manaPct,
            sPlayerbotAIConfig.mediumHealth, sPlayerbotAIConfig.mediumMana))
            return refuse("low-resource");
    }

    // The pre-emptive "attack before being attacked" strike while travelling
    // only starts a fresh pull when no possible adds lurk nearby and the mob
    // is inside the grind level cap. It keeps the front-arc check: starting a
    // fight is only for what the bot walks into, never for side aggro (that
    // is revenge above once it lands, or walked past otherwise).
    if (!target->IsPlayer() && sServerFacade.isInFront(bot, target, ((target)->GetMeleeRange(bot) + 0.0f) * 1.5f, M_PI_F * 0.5f) && target->IsHostileTo(bot) &&
        ai::AllowPreemptiveStrike((int)target->GetLevel(), bot->GetLevel(), ai->HasRealPlayerMaster(), AI_VALUE(bool, "possible adds")))
        return true;

    if (travelTarget && ai::TbTravelBlocksOtherTravel(travelTarget->IsTbPinned()))
        return refuse("tb travel");

    if (AI_VALUE(bool, "travel target traveling") && CanFreeMoveValue::CanFreeMoveTo(ai, *travelTarget->getPosition())) //Bot is traveling
        return refuse("travelling");

    return true;
}

bool ai::AttackAnythingAction::isPossible()
{
    return AttackAction::isPossible() && GetTarget();
}

bool ai::AttackAnythingAction::Execute(Event& event)
{
    // Recheck cached picks before AttackAction can arm a target or start moving.
    Unit* selfTarget = GetTarget();
    if (!GrindTargetValue::IsAllowedInstanceTarget(ai, selfTarget))
        return false;

    bool result = AttackAction::Execute(event);
    if (!result && selfTarget && ai->WasRecentlyDamagedBy(selfTarget))
    {
        // An attacker the core has flagged evading/unreachable refuses the arm (the
        // same flag drops all damage aimed at it), but standing still in its range is
        // what killed the bot. Close the distance anyway unless it is walking home
        // invulnerable - the reach action refuses that chase on purpose. The flag
        // clears once the target can be hit; the next order then lands.
        bool const evading = selfTarget->IsCreature() && static_cast<Creature*>(selfTarget)->IsInEvadeMode();
        char const* gate = "attack-refused";
        if (evading)
            gate = "evading";
        else if (selfTarget->IsCreature() && static_cast<Creature*>(selfTarget)->CanNotReachTarget())
            gate = "unreachable";
        ai->NoteNoAnswer(selfTarget, gate);
        if (ai::SelfDefenceOrderCarriesWalk(evading))
        {
            const bool rangedKit = ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
                !ai->HasStrategy("close", BotState::BOT_STATE_COMBAT);
            if (ai->DoSpecificAction(rangedKit ? "reach spell" : "reach melee", event, true))
                SetDuration(ai->GetAIInternalUpdateDelay());
        }
    }
    if (result)
    {
        Unit* grindTarget = GetTarget();
        bool const selfDefence = grindTarget && ai->WasRecentlyDamagedBy(grindTarget);
        // The grind pick is cached: a mob the core flagged unreachable after the pick
        // still gets ordered here. Refuse it before "current target" arms, so the bot
        // never holds a ghost it cannot path to. Self-defence keeps the order: the
        // reach action gives up on it, but the next hit updates the memory anyway.
        if (!selfDefence && grindTarget && grindTarget->IsCreature() &&
            static_cast<Creature*>(grindTarget)->CanNotReachTarget())
        {
            return false;
        }
        if (grindTarget)
        {
            std::string grindName = grindTarget->GetName();
            if (!grindName.empty())
            {
                sPlayerbotAIConfig.logEvent(ai, "AttackAnythingAction", grindName + " (lvl " + std::to_string(grindTarget->GetLevel()) + ")", std::to_string(grindTarget->GetEntry()));
                LogRepeatOrder(grindTarget);

                // The order above was the last one worth giving this creature.
                if (GiveUpOnGrindTarget(grindTarget))
                    return true;

                if (ai->HasStrategy("pull", BotState::BOT_STATE_COMBAT))
                {
                    if (PullStrategy* strategy = PullStrategy::Get(ai))
                    {
                        if (strategy->CanDoPullAction(grindTarget) && (ai->GetBot()->GetClass() == CLASS_DRUID || ai->GetBot()->GetClass() == CLASS_PALADIN || AI_VALUE2(uint32, "item count", "ammo")))
                        {
                            Event pullEvent("attack anything", grindTarget->GetGUID());
                            bool doAction = ai->DoSpecificAction("pull my target", pullEvent, true);

                            if (doAction)
                            {
                                return true;
                            }
                        }
                    }
                }

                // This is autonomous/grind state, not a human command. Do
                // not let it inherit an old command-only priority marker.
                context->GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());
                context->GetValue<ObjectGuid>("attack target")->Set(grindTarget->GetGUID());

                // The order has to carry the walk to the target with it. A grind target is
                // picked from up to sightDistance (60 yd) away, and the only other thing that
                // closes that distance is the combat engine's reach action - which does not
                // reliably run: of 395 live bots watched for 150 s at 1 Hz, none of the 207
                // that ended the window where they started ever executed one, while 22 reach
                // melee and 25 reach spell samples belong to the 188 that did move. Those 207
                // spent the window on the stuck reset, "select new target" or nothing at all -
                // standing still 20-60 yd from a mob they had just ordered. Donor
                // mod-playerbots keeps its StopMoving commented out here for the same reason:
                // the order must not itself break the approach. So close the distance here,
                // where the order is given, and stand still only when already inside attack
                // range. The reach action brings its own guards: it is a no-op in range, it
                // gives up on a target it cannot close on for 15 s - blacklisting the creature,
                // and on a second give-up the whole spot - and it never moves a bot that has
                // "stay". Kit choice mirrors the combat engine: the ranged kit holds casting
                // distance, everything else fights in melee (which is also what a kit with
                // neither carries as its default action: the below-10 leveling druid).
                const bool rangedKit = ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
                    !ai->HasStrategy("close", BotState::BOT_STATE_COMBAT);
                if (ai->DoSpecificAction(rangedKit ? "reach spell" : "reach melee", event, true))
                {
                    // The nested reach has booked its own walk wait (ReachTargetAction::Execute
                    // -> WaitForReach -> SetDuration -> Engine::ListenAndExecute ->
                    // SetActionDuration), but the engine applies the *outer* action's duration
                    // once Execute() returns - and this action's own duration is the reactDelay
                    // default. Without this the 100 ms would land on top of the reach's wait
                    // (up to MaxWaitForMove), the bot would tick straight away again, the combat
                    // engine would re-run the reach and relaunch the spline once per tick for the
                    // whole walk. Carry the wait the reach asked for as this action's duration.
                    SetDuration(ai->GetAIInternalUpdateDelay());
                }
                else
                {
                    ai->StopMoving();
                    // No movement was taken, so this action must not keep a wait from an
                    // earlier walk (the action object is cached per context): release the
                    // default so the next order is considered on the next tick.
                    SetDuration(sPlayerbotAIConfig.reactDelay);
                }
            }
        }
    }

    return result;
}

Unit* DefendSelfAction::GetTarget()
{
    // SelfDefenceTarget() is the damage memory: an attacker that holds the bot
    // as its victim, the newest unit that hit it inside the answer window, or a
    // creature fighting a unit the bot controls (totem, pet, guardian).
    // Players keep their own kit (attack enemy player); this order answers
    // creatures only.
    Unit* target = ai->SelfDefenceTarget();
    if (!target || target->IsPlayer() || !target->IsInWorld() || !target->IsAlive())
        return nullptr;
    if (FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target))
        return nullptr;
    return target;
}

bool DefendSelfAction::isUseful()
{
    Unit* target = GetTarget();
    // Already swinging at it: the order is in effect, no need to re-issue.
    return target && bot->GetVictim() != target;
}

void DefendSelfAction::LogTarget(Unit* target)
{
    // An attacker that evade-resets and comes back would otherwise write one row
    // per re-order; the memory already answers on the next hit, so one row per
    // target per ten seconds is the whole trace the lead needs.
    uint32 const now = WorldTimer::getMSTime();
    if (lastLogGuid == target->GetGUID() && WorldTimer::getMSTimeDiff(lastLogMs, now) < 10000)
        return;
    lastLogGuid = target->GetGUID();
    lastLogMs = now;
    sPlayerbotAIConfig.logEvent(ai, "SelfDefence", target->GetName(), std::to_string(target->GetEntry()));
}

bool DefendSelfAction::Execute(Event& event)
{
    Unit* target = GetTarget();
    if (!target)
        return false;

    bool const evading = target->IsCreature() && static_cast<Creature*>(target)->IsInEvadeMode();
    auto const reachName = [this]()
    {
        bool const rangedKit = ai->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
            !ai->HasStrategy("close", BotState::BOT_STATE_COMBAT);
        return rangedKit ? "reach spell" : "reach melee";
    };

    if (AttackAction::Execute(event))
    {
        LogTarget(target);

        // A self-defence order is a fight, not one swing. Commit it the way the
        // grind and enemy-player orders do: "attack target" is what the target
        // reselect and the no-answer watchdog read, and the core victim alone
        // is cleared by the next "select new target". Then carry the order's
        // movement - without it the bot keeps the travel/follow spline it was
        // on, its cast is refused while moving and a swing never gets in range,
        // so the attacker keeps its full health while the bot dies.
        context->GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());
        context->GetValue<ObjectGuid>("attack target")->Set(target->GetGUID());
        if (ai::SelfDefenceOrderCarriesWalk(evading) && ai->DoSpecificAction(reachName(), event, true))
        {
            // Carry the wait the reach booked: the engine applies this outer
            // action's duration after Execute returns, and the default
            // reactDelay would tick the bot again and relaunch the spline.
            SetDuration(ai->GetAIInternalUpdateDelay());
        }
        else
        {
            ai->StopMoving();
            SetDuration(sPlayerbotAIConfig.reactDelay);
        }
        return true;
    }

    // The core refuses evading/unreachable creatures in Unit::Attack itself; the
    // same reasons the grind order reports. An attacking creature that cannot be
    // hit is still worth closing on (the reach gives up after 15 s), an evading
    // one walks home invulnerable and is left alone.
    ai->NoteNoAnswer(target, evading ? "evading" : "attack-refused");
    if (ai::SelfDefenceOrderCarriesWalk(evading) && ai->DoSpecificAction(reachName(), event, true))
        SetDuration(ai->GetAIInternalUpdateDelay());
    return false;
}

void ai::AttackAnythingAction::LogRepeatOrder(Unit* target)
{
    // A second order on the same mob inside this window is a repeat: a bot that killed a
    // mob and moved on does not come back to the same creature in under a minute.
    uint32 const repeatWindowMs = 60 * IN_MILLISECONDS;
    // Logging starts at the third repeat (a single repeat is normal - target re-selected
    // after a reset) and then at most one row per window.
    uint32 const minRepeatsToLog = 3;

    uint32 const nowMs = WorldTimer::getMSTime();
    bool const repeat = lastGrindOrderMs && lastGrindTarget == target->GetGUID() &&
        WorldTimer::getMSTimeDiff(lastGrindOrderMs, nowMs) < repeatWindowMs;

    lastGrindTarget = target->GetGUID();
    lastGrindOrderMs = nowMs;
    grindRepeatCount = repeat ? grindRepeatCount + 1 : 0;

    if (grindRepeatCount < minRepeatsToLog)
        return;

    if (lastRepeatLogMs && WorldTimer::getMSTimeDiff(lastRepeatLogMs, nowMs) < repeatWindowMs)
        return;

    lastRepeatLogMs = nowMs;

    std::ostringstream out;
    out << "guid=" << tbhost::GuidKey(target->GetGUID());
    out << " entry=" << target->GetEntry();
    out << " dz=" << (int)(bot->GetPositionZ() - target->GetPositionZ());
    out << " dist=" << (int)sServerFacade.GetDistance2d(bot, target);
    out << " incombat=" << (int)bot->IsInCombat();
    out << " victim=" << (int)(target->GetVictim() == bot);
    out << " repeats=" << grindRepeatCount;
    sPlayerbotAIConfig.logEvent(ai, "GrindTargetRepeat", out.str(), std::to_string(target->GetEntry()));
}

// The telemetry above separates the two shapes of a repeated order, and live data
// showed the dominant one: 67 of 500 fresh bots frozen at a single coordinate for
// 30+ minutes, ordering the same creature 27 times an hour with repeats=3..14,
// incombat=0, victim=0 and 10-59 yd still to go - no kill, no loot, no travel move
// (report-stationary.md). ReachTargetAction has the right remedy - 15 s without
// headway puts the creature on the "unreachable targets"/"unreachable entries"
// lists for five minutes, which also drops the grind destination
// (GrindTravelDestination::IsActive) so the bot walks somewhere else - but its
// window restarts whenever the creature wanders two yards closer or the order
// moves to another creature of the same kind, so on a field of wandering mobs it
// can go an hour without ever firing.
//
// So run the same rule on the order record instead, where the bot's intent is
// known: kGrindGiveUpOrders orders of the same creature, spread over at least
// kGrindGiveUpMinSpanMs, with the bot never in that fight and no order ever seeing
// the creature closer than 2 yd under the best distance so far, means every route
// the picker offers ends in the same standstill. Blacklist exactly what the reach
// action would have, so the existing escape paths do the rest.
static uint32 const kGrindGiveUpOrders = 5;
static uint32 const kGrindGiveUpMinSpanMs = 60 * IN_MILLISECONDS;

// Two stranded creatures of one kind this close together is a bad camp, not bad luck; the reach
// action uses the same three minutes for its spot rule.
static uint32 const kGrindGiveUpEntryWindowMs = 3 * MINUTE * IN_MILLISECONDS;

bool ai::AttackAnythingAction::GiveUpOnGrindTarget(Unit* target)
{
    if (!target || !target->IsCreature())
        return false;

    // A bot that is in the fight - or that the creature is fighting - is
    // reachable by definition, and a target that keeps coming after it is
    // handled by the reach action's own exception.
    if (bot->IsInCombat() || target->GetVictim() == bot)
    {
        grindUnreachableTarget = ObjectGuid();
        grindUnreachableSinceMs = 0;
        grindUnreachableOrders = 0;
        return false;
    }

    uint32 const nowMs = WorldTimer::getMSTime();
    float const distance = sServerFacade.GetDistance2d(bot, target);

    if (grindUnreachableTarget != target->GetGUID() || grindUnreachableSinceMs == 0)
    {
        grindUnreachableTarget = target->GetGUID();
        grindUnreachableSinceMs = nowMs;
        grindUnreachableBestDist = distance;
        grindUnreachableOrders = 1;
        return false;
    }

    ++grindUnreachableOrders;

    // Any order that finds the creature closer than the best distance so far is
    // the bot actually closing in - the mob walking to us counts, exactly as the
    // reach action counts it.
    if (distance < grindUnreachableBestDist - 2.0f)
    {
        grindUnreachableBestDist = distance;
        grindUnreachableOrders = 1;
        return false;
    }

    if (grindUnreachableOrders < kGrindGiveUpOrders ||
        WorldTimer::getMSTimeDiff(grindUnreachableSinceMs, nowMs) < kGrindGiveUpMinSpanMs)
        return false;

    uint32 const expiresAt = nowMs + 5 * MINUTE * IN_MILLISECONDS;
    context->GetValue<std::map<ObjectGuid, uint32>&>("unreachable targets")->Get()[grindUnreachableTarget] = expiresAt;

    // Never the whole kind on one creature. "unreachable entries" ignores every creature of the
    // entry in target selection and drops the entry as a grind destination, so one thug stuck
    // behind the abbey fence would hide the entire species for five minutes - quest targets
    // included. A second, different creature of the same kind stranded inside the window is
    // what makes the kind itself suspect; then set it aside, exactly as the reach action does
    // on its second give-up in three minutes.
    uint32 const entry = target->GetEntry();
    if (grindGiveUpEntry == entry && grindGiveUpEntryTarget != grindUnreachableTarget &&
        WorldTimer::getMSTimeDiff(grindGiveUpEntryMs, nowMs) <= kGrindGiveUpEntryWindowMs)
    {
        context->GetValue<std::map<uint32, uint32>&>("unreachable entries")->Get()[entry] = expiresAt;
        grindGiveUpEntry = 0;
        grindGiveUpEntryTarget = ObjectGuid();
        grindGiveUpEntryMs = 0;
    }
    else
    {
        grindGiveUpEntry = entry;
        grindGiveUpEntryTarget = grindUnreachableTarget;
        grindGiveUpEntryMs = nowMs;
    }

    // Drop the order with the creature so the next pick starts from a clean
    // slate instead of re-arming the target we just blacklisted. CurrentTargetValue
    // resolves from its own selection guid, so it has to be Set() to null - Reset()
    // only clears the base value it never reads.
    context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    context->GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());
    context->GetValue<Unit*>("current target")->Set(nullptr);
    bot->AttackStop();

    ai->TellDebug(ai->GetMaster(), "Giving up on " + std::string(target->GetName()) +
        " - ordered " + std::to_string(grindUnreachableOrders) + " times without ever reaching it", "debug move");

    grindUnreachableTarget = ObjectGuid();
    grindUnreachableSinceMs = 0;
    grindUnreachableOrders = 0;
    return true;
}

// An enemy player picked by "attack enemy player" or "attack enemy flag carrier" is
// usually not fighting the bot yet. Attack() only selects it and arms the swing; the
// combat engine's "invalid target" check then refused it on the next tick, because a
// player counts as a valid target only once it is fighting the bot
// (AttackersValue::InCombat) or is the bot's "attack target". The target was dropped,
// combat ended, the non-combat engine gave the same order again - and the bot stood
// still in mid-field with the order "succeeding" every tick. Arm "attack target" as
// the grind order does, and carry the walk with the order; the reach action gives up
// after 15 s without headway and blacklists the player ("unreachable targets", which
// EnemyPlayersValue honours), so the bot goes back to its objective.
static bool CommitEnemyPlayerOrder(PlayerbotAI* botAi, Unit* target, Event& event)
{
    botAi->GetAiObjectContext()->GetValue<ObjectGuid>("attack target")->Set(target->GetGUID());

    const bool rangedKit = botAi->HasStrategy("ranged", BotState::BOT_STATE_COMBAT) &&
        !botAi->HasStrategy("close", BotState::BOT_STATE_COMBAT);
    return botAi->DoSpecificAction(rangedKit ? "reach spell" : "reach melee", event, true);
}

bool AttackEnemyPlayerAction::isUseful()
{
    // A flag carrier runs the flag home instead of starting fights (mod-playerbots
    // 79bd428 refuses this order to a carrier too).
    if (bot->HasAura(23333) || bot->HasAura(23335))
        return false;

    if (sPlayerbotAIConfig.IsInPvpProhibitedZone(sServerFacade.GetAreaId(bot)))
        return false;

    if (!bot->InBattleground() && WorldPvpSeekChecks::IsSeeking(ai, bot))
    {
        Unit* target = GetTarget();
        Player* enemy = dynamic_cast<Player*>(target);
        if (!enemy)
        {
            ai->worldPvpPursuitGuidLow_ = 0;
            ai->worldPvpPursuitStartMs_ = 0;
            return false;
        }

        uint32 const nowMs = WorldTimer::getMSTime();
        if (ai->worldPvpPursuitGuidLow_ == enemy->GetGUID().GetCounter() && ai->worldPvpPursuitStartMs_)
        {
            if (!TortoiseBots::WorldPvpPursuitHolds(ai->worldPvpPursuitStartMs_, nowMs,
                bot->IsWithinDist(enemy, sPlayerbotAIConfig.sightDistance)))
            {
                ai->worldPvpPursuitGuidLow_ = 0;
                ai->worldPvpPursuitStartMs_ = 0;
                return false;
            }
            return true;
        }

        if (!WorldPvpSeekChecks::IsSeekTarget(ai, bot, enemy))
        {
            ai->worldPvpPursuitGuidLow_ = 0;
            ai->worldPvpPursuitStartMs_ = 0;
            return false;
        }
    }

    return true;
}

bool AttackEnemyPlayerAction::Execute(Event& event)
{
    if (!AttackAction::Execute(event))
        return false;

    Unit* target = GetTarget();
    if (!target)
        return true;

    if (!bot->InBattleground() && WorldPvpSeekChecks::IsSeeking(ai, bot))
    {
        uint32 const nowMs = WorldTimer::getMSTime();
        uint32 const targetLow = target->GetGUID().GetCounter();
        if (ai->worldPvpPursuitGuidLow_ != targetLow)
        {
            ai->worldPvpPursuitGuidLow_ = targetLow;
            ai->worldPvpPursuitStartMs_ = nowMs;
            WorldPvpSeekLog::LogEngagement(ai, bot, target);
        }
    }

    // The nested reach booked its own walk wait; carry it as this action's duration
    // (see AttackAnythingAction::Execute), or release the default when nothing moved.
    SetDuration(CommitEnemyPlayerOrder(ai, target, event) ? ai->GetAIInternalUpdateDelay() : sPlayerbotAIConfig.reactDelay);
    return true;
}

bool AttackEnemyFlagCarrierAction::Execute(Event& event)
{
    if (!AttackAction::Execute(event))
        return false;

    Unit* target = GetTarget();
    if (!target)
        return true;

    SetDuration(CommitEnemyPlayerOrder(ai, target, event) ? ai->GetAIInternalUpdateDelay() : sPlayerbotAIConfig.reactDelay);
    return true;
}

bool AttackEnemyFlagCarrierAction::isUseful()
{
    Unit* target = context->GetValue<Unit*>("enemy flag carrier")->Get();
    // Was bot->HasAura(...) (2026-07-27, fixed) - that's the "am I personally
    // carrying a flag" check used correctly one function above in
    // DpsAssistAction::isUseful() ("if carry flag, do not start fight"), but
    // it was copy-pasted here unchanged. Requiring the ATTACKING bot to
    // already be a flag carrier made this action nearly always false for a
    // normal bot chasing the enemy flag carrier, since regular chasers don't
    // carry a flag - confirmed live: bots chased flag carriers relentlessly
    // but never actually attacked once they caught up. The check belongs on
    // the TARGET (confirming it's genuinely still an active flag carrier),
    // not on the attacker.
    return target && sServerFacade.IsDistanceLessOrEqualThan(sServerFacade.GetDistance2d(bot, target), 75.0f) && (target->HasAura(23333) || target->HasAura(23335));
}

bool SelectNewTargetAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (target && sServerFacade.UnitIsDead(target))
    {
        // Save the dead target for later looting
        ObjectGuid guid = target->GetGUID();
        if (!guid.IsEmpty())
        {
            AI_VALUE(LootObjectStack*, "available loot")->Add(guid);
        }
    }

    // Clear the target variables. An explicit order target is exempt: it lives out to
    // the order range, not the background scan range, and clearing it here would drop
    // the very order the bot is walking to.
    ObjectGuid explicitAttackTarget = AI_VALUE(ObjectGuid, "explicit attack target");
    ObjectGuid attackTarget = AI_VALUE(ObjectGuid, "attack target");
    std::list<ObjectGuid> possible = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");
    if (!attackTarget.IsEmpty() && attackTarget != explicitAttackTarget &&
        find(possible.begin(), possible.end(), attackTarget) == possible.end())
    {
        SET_AI_VALUE(ObjectGuid, "attack target", ObjectGuid());
    }

    Unit* explicitTarget = !explicitAttackTarget.IsEmpty() ? ai->GetUnit(explicitAttackTarget) : nullptr;
    // Same wider ceiling as the order itself: a target inside order range must survive
    // reselection so the reach chain can walk the bot to it.
    if (!explicitAttackTarget.IsEmpty() && (!explicitTarget ||
        !PossibleAttackTargetsValue::IsValid(explicitTarget, bot,
            sPlayerbotAIConfig.reactDistance, false, false)))
    {
        SET_AI_VALUE(ObjectGuid, "explicit attack target", ObjectGuid());
    }

    // Save the old target and clear the current target
    if(target)
    {
        SET_AI_VALUE(Unit*, "old target", target);
        SET_AI_VALUE(Unit*, "current target", nullptr);
    }

    // Stop attacking
    bot->SetSelection(ObjectGuid());
    ai->InterruptSpell(true, "target_select");
    bot->AttackStop();


    bool moreAttackers = false;
    // Check if there is any enemy targets available to attack
    if (AI_VALUE(bool, "has attackers"))
    {
        if (ai->HasStrategy("pvp", BotState::BOT_STATE_COMBAT) ||
            ai->HasStrategy("duel", BotState::BOT_STATE_COMBAT))
        {
            // Check if there is an enemy player nearby
            if (AI_VALUE(bool, "has enemy player targets"))
            {
                moreAttackers = true;
                return ai->DoSpecificAction("attack enemy player", event, true);
            }
        }

        // Let the dps/tank assist pick a target to attack. Both assist strategies define combat
        // triggers only (DpsAssistStrategy / TankAssistStrategy), so asking the non-combat engine
        // here never found one: the action cleared the target and returned, and a bot in combat
        // with a live attacker (an add after the target died, the gray mob it was ordered to
        // attack) stood targetless for as long as the attacker lived.
        if (ai->HasStrategy("dps assist", BotState::BOT_STATE_COMBAT))
        {
            moreAttackers = true;
            return ai->DoSpecificAction("dps assist", event, true);
        }
        else if (ai->HasStrategy("tank assist", BotState::BOT_STATE_COMBAT))
        {
            moreAttackers = true;
            return ai->DoSpecificAction("tank assist", event, true);
        }
    }

    if (!moreAttackers)
    {
        // Stop pet attacking
        Pet* pet = bot->GetPet();
        if (pet)
        {
            UnitAI* creatureAI = ((Creature*)pet)->AI();
            if (creatureAI)
            {
                // Send pet action packet
                const ObjectGuid& petGuid = pet->GetGUID();
                const ObjectGuid& targetGuid = ObjectGuid();
                const uint8 flag = ACT_COMMAND;
                const uint32 spellId = COMMAND_FOLLOW;
                const uint32 command = (flag << 24) | spellId;

                tbhost::pet::HandlePetAction(bot->GetSession(), petGuid, command, targetGuid);
            }
        }
    }

    return false;
}
