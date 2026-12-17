
#include "playerbot/playerbot.h"
#include "ReviveFromCorpseAction.h"
#include "playerbot/PlayerbotFactory.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "Config.h"
#include "playerbot/FleeManager.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/DeadValues.h"
#include "playerbot/policy/death/SafeRevivePolicy.h"
#include "DB2Structure.h"
#include "playerbot/policy/dungeon/GhostStallPolicy.h"
#include "playerbot/policy/travel/GraveyardTeleportPolicy.h"
#include "playerbot/CorpseEntrancePolicy.h"
#include "MiscPackets.h"
#include "NPCPackets.h"
#include "DB2Stores.h"
#include "Globals/ObjectMgr.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Phasing/PhasingHandler.h"
#include "TbBotMgr.h"
#include "host/TbGridHelpers.h"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

using namespace ai;

namespace
{
    bool IsSpiritHealer(Unit* unit)
    {
        return unit && unit->IsSpiritHealer();
    }

    // The core's own interact reach (GetNPCIfCanInteractWith: combat reach + 4 yd).
    bool SpiritHealerInReach(Player* bot, Unit* healer)
    {
        Creature* creature = healer ? healer->ToCreature() : nullptr;
        return bot && creature && bot->IsWithinDistInMap(creature, creature->GetCombatReach() + 4.0f);
    }

    bool ActivateSpiritHealer(Player* bot, Unit* healer)
    {
        if (!bot || !healer || !bot->GetSession())
            return false;
        WorldPackets::NPC::SpiritHealerActivate packet{ WorldPacket(CMSG_SPIRIT_HEALER_ACTIVATE) };
        packet.Healer = healer->GetGUID();
        bot->GetSession()->HandleSpiritHealerActivate(packet);
        if (!bot->IsAlive())
            return false;
        // Bots run to their body by default and take the healer only when the
        // body is out of reach or among the mobs that killed them: the sickness
        // on top only sent them back into a fight at a quarter of their stats.
        if (!sConfigMgr->GetBoolDefault("TortoiseBots.World.BotResurrectionSickness", false))
            bot->RemoveAurasDueToSpell(SPELL_ID_PASSIVE_RESURRECTION_SICKNESS);
        return true;
    }

    // The map's own height with the retry of a vmap miss at the full search distance.
    float GhostGroundHeight(Map* map, float x, float y, float z)
    {
        PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
        float height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, DEFAULT_HEIGHT_SEARCH);
        if (height <= INVALID_HEIGHT)
            height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, 10000.0f);
        return height;
    }

    // The revive can land inside a hostile camp even when the corpse decision
    // above saw the danger: a spirit healer stands on its graveyard safe
    // location, and the live pool has graveyards with aggressive mobs spawned
    // on that exact point. Return a point outside the pack's reach so the
    // caller can walk the freshly revived bot out before it is parked there.
    bool FindReviveEscapePoint(PlayerbotAI* ai, Player* bot, float& x, float& y, float& z)
    {
        AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
        // A bot answering to a real player stays where the player put it; the
        // safe-revive rule above is pool-only for the same reason.
        if (!context || !bot || !bot->IsAlive() || ai->HasActivePlayerMaster())
            return false;

        Value<std::list<ObjectGuid>>* nearUnits = context->GetValue<std::list<ObjectGuid>>("possible targets no los");
        if (!nearUnits)
            return false;
        nearUnits->Reset();

        uint32 const aggro = WorldPosition(bot).GetUnitsAggro(nearUnits->Get(), bot);
        if (!TortoiseBots::ShouldEscapeReviveSpot(aggro))
            return false;

        FleeManager manager(bot, TortoiseBots::kReviveEscapeYd, 0.0f, true, WorldPosition(bot));
        return manager.CalculateDestination(&x, &y, &z);
    }

    // Alive units near an arbitrary point, the same set "possible targets no
    // los" holds around the bot.
    struct UnfriendlyNearPointCheck
    {
        Player const* bot;
        WorldPosition const& point;
        float rangeSq;

        bool operator()(Unit* unit) const
        {
            return unit && unit->IsAlive() && !bot->IsFriendlyTo(unit) &&
                point.sqDistance(unit) <= rangeSq;
        }
    };

    // Static spawn data answers for points no loaded grid holds. A spawn with
    // a phase of its own is not visible to a ghost standing in the empty phase.
    bool SpawnInEmptyPhase(CreatureData const& data)
    {
        return !data.phaseUseFlags && !data.phaseId && !data.phaseGroup;
    }

    // Hostile creatures spawned within reach of a point, read from the static
    // spawn index instead of the map grids (always loaded, and a per-tick walk
    // of ~90k rows is not). A spawn standing on the revive point is a real
    // hostile even when the point's grid is not loaded. The index stores no
    // wander distance, so a mob that spawns farther away and wanders in is not
    // counted: that answer stays "unknown", never "quiet".
    uint32 CountHostileSpawnsAt(Player* bot, WorldPosition const& point)
    {
        if (!bot || !point.isValid())
            return 0;
        return point.getHostileSpawnCountNear(TortoiseBots::kSpawnAggroScanYd, bot->GetTeam());
    }

    // Spawn points of spirit healers, built once: a few dozen rows in the whole
    // world, so a yard candidate can be checked for an actual revive NPC
    // without walking the spawn table per query.
    std::vector<WorldPosition> const& SpiritHealerSpawns()
    {
        static std::once_flag once;
        static std::vector<WorldPosition> spawns;
        std::call_once(once, []()
        {
            std::vector<WorldPosition> built;
            for (auto const& spawn : sObjectMgr->GetAllCreatureData())
            {
                CreatureData const& data = spawn.second;
                if (!SpawnInEmptyPhase(data))
                    continue;
                CreatureTemplate const* tmpl = sObjectMgr->GetCreatureTemplate(data.id);
                if (tmpl && (tmpl->npcflag & UNIT_NPC_FLAG_SPIRIT_HEALER))
                    built.push_back(WorldPosition::SpawnLocation(data));
            }
            spawns = std::move(built);
        });
        return spawns;
    }

    // A spirit healer spawned at the yard, so a walk there can end in a revive
    // and not in a ghost standing at a yard without one.
    bool HasSpawnedSpiritHealerAt(WorldPosition const& point)
    {
        if (!point.isValid())
            return false;
        float const reachSq = sPlayerbotAIConfig.sightDistance * sPlayerbotAIConfig.sightDistance;
        for (WorldPosition const& spawn : SpiritHealerSpawns())
            if (spawn.GetMapId() == point.GetMapId() && spawn.sqDistance(point) <= reachSq)
                return true;
        return false;
    }

    // Hostiles that would notice a bot standing on `point`, using the same rule
    // as WorldPosition::getUnitsAggro: an aggressive hostile creature pulls from
    // its aggro radius, not melee range. The bot's own target list answers for
    // a point in sight; a point further away (a graveyard the ghost may be sent
    // to) gets one bounded grid query instead. When the point has no live
    // reader (out of sight, grid not loaded) static spawn rows answer instead:
    // `trusted` is true only for a real answer - a live scan, or a hostile
    // spawned on the point. A clean spawn point stays untrusted: a patrol may
    // be standing there, so the ghost walks to it and judges on arrival.
    //
    // A graveyard revive point also counts its spawned hostiles when the live
    // scan does answer (`countSpawnedHostiles`): a mob killed minutes ago is
    // not gone, it is on its respawn timer, and the yard is where the ghost
    // stands long enough to meet it. A body is different - the camp that killed
    // the bot spawns there by definition, and the safe-revive wait exists to
    // revive at the body once it has cleared - so body scans stay live-only.
    struct ReviveSpotScan
    {
        uint32 hostiles = 0;
        bool trusted = false;
        TortoiseBots::SpawnYardVerdict spawnVerdict = TortoiseBots::SpawnYardVerdict::Unknown;
    };

    ReviveSpotScan ScanReviveSpot(PlayerbotAI* ai, Player* bot, WorldPosition const& point,
        bool countSpawnedHostiles = false)
    {
        ReviveSpotScan scan;
        if (!ai || !bot || !point.isValid() || point.GetMapId() != bot->GetMapId())
            return scan;

        AiObjectContext* context = ai->GetAiObjectContext();
        Map* map = bot->GetMap();
        if (!context || !map)
            return scan;

        uint32 const spawned = countSpawnedHostiles ? CountHostileSpawnsAt(bot, point) : 0;
        bool const inSight = WorldPosition(bot).fDist(point) <= sPlayerbotAIConfig.sightDistance;
        bool const gridLoaded = map->IsGridLoaded(point.getX(), point.getY());
        if (!TortoiseBots::ReviveSpotScanTrusted(inSight, gridLoaded))
        {
            // No live reader for this point. Static spawn rows are always in
            // memory, so a hostile spawned on the revive point is a real
            // hostile even when the grid query saw an empty grid: Flame Crest's
            // four Blackrock Soldiers stand on the healer and read quiet for
            // every revive decided from the body 480 yd away.
            scan.hostiles = spawned;
            scan.spawnVerdict = TortoiseBots::JudgeSpawnYard(spawned,
                spawned ? false : HasSpawnedSpiritHealerAt(point));
            scan.trusted = scan.spawnVerdict == TortoiseBots::SpawnYardVerdict::Hostile;
            return scan;
        }

        std::list<ObjectGuid> units;
        if (inSight)
        {
            Value<std::list<ObjectGuid>>* possible = context->GetValue<std::list<ObjectGuid>>("possible targets no los");
            if (!possible)
                return scan;
            units = possible->Get();
        }
        else
        {
            std::list<Unit*> found;
            UnfriendlyNearPointCheck check{ bot, point,
                TortoiseBots::kReviveAggroScanYd * TortoiseBots::kReviveAggroScanYd };
            TortoiseBots::units::VisitUnitsAt(point.getX(), point.getY(), map, found, check,
                TortoiseBots::kReviveAggroScanYd);
            for (Unit* unit : found)
                units.push_back(unit->GetGUID());
        }
        scan.trusted = true;
        scan.hostiles = std::max(point.GetUnitsAggro(units, bot), spawned);
        return scan;
    }

    struct NextGraveyard
    {
        WorldSafeLocsEntry const* entry = nullptr;
        bool liveVerified = false;
    };

    // The nearest graveyard on `reference`'s map, other than `avoid`, that the
    // core itself would serve this bot and whose revive point has no hostiles
    // on it. Candidates are the world_safe_locs rows in range; asking the core's
    // own closest-graveyard lookup at a candidate's position returns that
    // candidate only when it is a graveyard the core serves there (linked ghost
    // zone, faction conditions), so no zone or team table is duplicated here.
    //
    // A live-verified quiet yard always wins. When none exists (every nearby
    // yard's grid is unloaded), a yard whose spawn data is clean and where a
    // spirit healer is spawned is still a walk target: the ghost walks there
    // and the arrival scan makes the real call. Without this the search came
    // back empty at Flame Crest and the only "choice" left was the four
    // Blackrock Soldiers standing on its healer. The arrival scan is the more
    // cautious of the two (it adds the escape slack), so a spawn-clean yard can
    // still turn out occupied: then the ghost revives there only when no better
    // yard exists and the escape walk carries it out.
    NextGraveyard FindQuietGraveyard(PlayerbotAI* ai, Player* bot,
        WorldPosition const& reference, WorldSafeLocsEntry const* avoid)
    {
        if (!ai || !bot || !reference.isValid())
            return {};

        std::vector<std::pair<float, WorldSafeLocsEntry const*>> candidates;
        for (auto const& worldSafeLoc : sObjectMgr->GetWorldSafeLocs())
        {
            WorldSafeLocsEntry const* candidate = &worldSafeLoc.second;
            if (candidate->Loc.GetMapId() != reference.GetMapId())
                continue;
            WorldPosition const position(candidate);
            if (avoid && WorldPosition(avoid).fDist(position) < TortoiseBots::kGraveyardMinSeparationYd)
                continue;
            if (std::find(ai->reviveGraveRejectedIds_.begin(), ai->reviveGraveRejectedIds_.end(),
                    candidate->ID) != ai->reviveGraveRejectedIds_.end())
                continue;
            float const distance = position.fDist(reference);
            if (distance > TortoiseBots::kNextGraveyardSearchYd)
                continue;
            candidates.emplace_back(distance, candidate);
        }
        std::sort(candidates.begin(), candidates.end(),
            [](std::pair<float, WorldSafeLocsEntry const*> const& left,
                std::pair<float, WorldSafeLocsEntry const*> const& right)
            {
                return left.first < right.first;
            });

        // Bounded: a hostile cluster must not turn one decision into a grid scan
        // of the whole map.
        std::size_t const kMaxCandidatesChecked = 12;
        NextGraveyard walkable;
        for (std::size_t i = 0; i < candidates.size() && i < kMaxCandidatesChecked; ++i)
        {
            WorldSafeLocsEntry const* candidate = candidates[i].second;
            WorldSafeLocsEntry const* picked = ClosestGraveyardSafe(bot,
                candidate->Loc.GetMapId(), candidate->Loc.GetPositionX(), candidate->Loc.GetPositionY(),
                candidate->Loc.GetPositionZ(), bot->GetTeam());
            if (!picked || picked->ID != candidate->ID)
                continue;
            ReviveSpotScan const scan = ScanReviveSpot(ai, bot, WorldPosition(candidate), true);
            if (scan.hostiles > 0)
                continue;
            // A yard whose grid is not loaded cannot be judged from here; the
            // grid query would read it quiet for a camp of mobs. Only a yard
            // the bot could survey is a candidate to revive at.
            if (scan.trusted)
                return { candidate, true };
            if (walkable.entry)
                continue;
            if (scan.spawnVerdict == TortoiseBots::SpawnYardVerdict::ReviveTarget)
                walkable = { candidate, false };
        }
        return walkable;
    }

    // The graveyard the spirit-healer revive should use for the current death.
    // Returns true when the healer must be skipped for a corpse run (the body is
    // quiet). The choice is cached against the corpse's ghost time: the grid
    // around a yard the ghost has walked away from unloads, and a fresh scan of
    // an unloaded point reads "quiet". A yard that cannot be surveyed at all
    // (out of sight, grid not loaded) is therefore not revived at here: the
    // ghost walks to it and the call made standing on it sees what is really
    // there. The same opening re-checks a cached yard on arrival, because a
    // pack dead when the choice was made can respawn during the walk.
    bool ResolveHealerGraveyard(PlayerbotAI* ai, Player* bot, Corpse* corpse,
        WorldSafeLocsEntry const*& graveEntry, GuidPosition& grave)
    {
        if (!ai || !bot || !corpse)
            return false;
        // A bot answering to a real player stays where the player put it.
        if (ai->HasActivePlayerMaster())
            return false;
        // Instance corpses keep the existing entrance/run handling.
        MapEntry const* corpseMap = sMapStore.LookupEntry(corpse->GetMapId());
        if (corpseMap && corpseMap->IsDungeon())
            return false;

        WorldPosition const corpsePos(corpse);
        time_t const ghostTime = corpse->GetGhostTime();

        // A cached choice is re-decided when the point it picked has turned
        // hostile. A corpse run re-checks its body; any other choice re-checks
        // the yard the ghost is standing at. Otherwise the cached answer stands.
        bool baseRuledOut = false;
        if (ai->reviveGraveDecidedGhostTime_ == ghostTime)
        {
            if (ai->reviveGraveCorpseRun_)
            {
                if (corpsePos.GetMapId() == bot->GetMapId() &&
                    WorldPosition(bot).fDist(corpsePos) <= sPlayerbotAIConfig.sightDistance &&
                    ScanReviveSpot(ai, bot, corpsePos).hostiles > 0)
                {
                    ai->ClearReviveGraveChoice();
                    // The yard that sent the ghost on that corpse run is not
                    // trusted again for this death: its grid may have unloaded.
                    baseRuledOut = true;
                }
                else
                    return true;
            }
            else
            {
                // The yard was picked from a distance (the walk is up to 1500
                // yd, minutes long). A pack that was dead when the choice was
                // made can respawn before the ghost gets there, so the point is
                // judged again where the ghost actually stands.
                WorldPosition chosen;
                if (ai->reviveGraveSafeLocId_)
                {
                    if (WorldSafeLocsEntry const* cached = sObjectMgr->GetWorldSafeLoc(ai->reviveGraveSafeLocId_))
                        chosen = WorldPosition(cached);
                }
                else
                    chosen = graveEntry ? WorldPosition(graveEntry) : WorldPosition(grave);

                if (!chosen.isValid() || chosen.GetMapId() != bot->GetMapId() ||
                    WorldPosition(bot).fDist(chosen) > sPlayerbotAIConfig.sightDistance)
                    return false;

                ReviveSpotScan const arrival = ScanReviveSpot(ai, bot, chosen, true);
                if (!arrival.trusted || arrival.hostiles == 0)
                    return false;

                // With somewhere better to go, this yard is rejected for the
                // rest of the death and the decision runs again. With nothing
                // better in reach, reviving here (and walking out with the
                // escape) beats walking back to the yard that sent the ghost.
                WorldSafeLocsEntry const* chosenEntry = ai->reviveGraveSafeLocId_
                    ? sObjectMgr->GetWorldSafeLoc(ai->reviveGraveSafeLocId_) : graveEntry;
                NextGraveyard const alternative = FindQuietGraveyard(ai, bot, chosen, chosenEntry);
                if (!alternative.entry)
                    return false;

                uint32 const rejectedId = ai->reviveGraveSafeLocId_;
                ai->ClearReviveGraveChoice();
                if (rejectedId)
                    ai->reviveGraveRejectedIds_.push_back(rejectedId);
                else
                    baseRuledOut = true;
            }
        }

        if (ai->reviveGraveDecidedGhostTime_ != ghostTime)
        {
            // Rejected yards belong to one death: a new corpse starts clean.
            if (ai->reviveGraveRejectedGhostTime_ != ghostTime)
            {
                ai->reviveGraveRejectedIds_.clear();
                ai->reviveGraveRejectedGhostTime_ = ghostTime;
            }

            WorldPosition const gravePos = graveEntry ? WorldPosition(graveEntry) : WorldPosition(grave);
            ReviveSpotScan const graveScan = ScanReviveSpot(ai, bot, gravePos, true);
            bool graveTrusted = graveScan.trusted;
            uint32 graveAggro = graveScan.hostiles;
            if (baseRuledOut)
            {
                graveTrusted = true;
                graveAggro = std::max<uint32>(graveAggro, 1);
            }

            bool const corpseKnown = corpsePos.GetMapId() == bot->GetMapId();
            ReviveSpotScan const corpseScan = corpseKnown ? ScanReviveSpot(ai, bot, corpsePos) : ReviveSpotScan{};
            bool const corpseTrusted = corpseScan.trusted;
            uint32 const corpseAggro = corpseScan.hostiles;
            bool const corpseQuiet = corpseKnown && corpseTrusted && corpseAggro == 0;

            if (!graveTrusted)
            {
                // The yard's grid is not loaded: the grid query answered nothing
                // because it had nothing to read, not because the yard is quiet.
                // With a body on this map the yard is not needed at all - the
                // safe revive at the body judges that spot (a quiet one revives
                // there, a hostile one waits and then takes the healer). With no
                // body here, walk to the yard and let the arrival decide.
                if (corpseKnown)
                {
                    ai->reviveGraveDecidedGhostTime_ = ghostTime;
                    ai->reviveGraveSafeLocId_ = 0;
                    ai->reviveGraveCorpseRun_ = true;
                    sPlayerbotAIConfig.logEvent(ai, "ReviveGraveyardAvoided", "corpse", "");
                    sLog.outDetail("[BOT CORPSE] %s: spirit healer revive - graveyard out of scan reach (grid not loaded), running to the corpse instead",
                        bot->GetName().c_str());
                    return true;
                }
                sLog.outDetail("[BOT CORPSE] %s: spirit healer revive - graveyard map %u at %.0f,%.0f is out of scan reach (grid not loaded), walking there to judge it",
                    bot->GetName().c_str(), gravePos.GetMapId(), gravePos.getX(), gravePos.getY());
                return false;
            }

            NextGraveyard next;
            if (TortoiseBots::ShouldEscapeReviveSpot(graveAggro) && !corpseQuiet)
                next = FindQuietGraveyard(ai, bot, corpseKnown ? corpsePos : gravePos, graveEntry);

            // A ghost that has already spent the safe-revive wait at its body
            // must not be sent back to it forever: from then on the hostile
            // yard is the bounded last resort (the escape walk moves the fresh
            // bot out).
            bool const reviveWaitExpired = ai->safeReviveCorpseGhostTime_ == ghostTime &&
                TortoiseBots::SafeReviveWaitExpired(ai->safeReviveUnsafeSinceMs_, WorldTimer::getMSTime());

            ai->reviveGraveDecidedGhostTime_ = ghostTime;
            ai->reviveGraveSafeLocId_ = 0;
            ai->reviveGraveCorpseRun_ = false;
            switch (TortoiseBots::ChooseGraveyardRevive(graveAggro, corpseKnown,
                corpseTrusted ? corpseAggro : 1, next.entry != nullptr, reviveWaitExpired))
            {
                case TortoiseBots::GraveyardReviveChoice::CorpseRun:
                    ai->reviveGraveCorpseRun_ = true;
                    sPlayerbotAIConfig.logEvent(ai, "ReviveGraveyardAvoided", "corpse", "");
                    sLog.outDetail("[BOT CORPSE] %s: spirit healer revive - graveyard has %u hostile(s), running to the corpse instead",
                        bot->GetName().c_str(), graveAggro);
                    return true;
                case TortoiseBots::GraveyardReviveChoice::NextGraveyard:
                {
                    ai->reviveGraveSafeLocId_ = next.entry->ID;
                    graveEntry = next.entry;
                    grave = GuidPosition(0, next.entry);
                    char nextInfo[96];
                    snprintf(nextInfo, sizeof(nextInfo), "%.1f,%.1f,%.1f",
                        next.entry->Loc.GetPositionX(), next.entry->Loc.GetPositionY(), next.entry->Loc.GetPositionZ());
                    sPlayerbotAIConfig.logEvent(ai, "ReviveGraveyardAvoided", "next", nextInfo);
                    sLog.outDetail("[BOT CORPSE] %s: spirit healer revive - graveyard has %u hostile(s), walking to %s graveyard %u at %s",
                        bot->GetName().c_str(), graveAggro,
                        next.liveVerified ? "quiet" : "spawn-clean (judged on arrival)", next.entry->ID, nextInfo);
                    break;
                }
                default:
                    if (graveAggro)
                        sLog.outDetail("[BOT CORPSE] %s: spirit healer revive - graveyard has %u hostile(s) and no usable graveyard within %.0f yd",
                            bot->GetName().c_str(), graveAggro, TortoiseBots::kNextGraveyardSearchYd);
                    break;
            }
        }

        if (ai->reviveGraveCorpseRun_)
            return true;

        if (ai->reviveGraveSafeLocId_)
        {
            if (WorldSafeLocsEntry const* cached = sObjectMgr->GetWorldSafeLoc(ai->reviveGraveSafeLocId_))
            {
                graveEntry = cached;
                grave = GuidPosition(0, cached);
            }
        }
        return false;
    }
}
// Ghost stall (m-stuck §5.2): the corpse-run spline is re-dispatched from IDLE
// every tick and never ridden (ghost_moves.csv: 2187/2189 rows IDLE->POINT with
// no displacement), and the wait-then-teleport below never fires with
// DisableActivityPriorities=1 (AllowActivity(DETAILED_MOVE) is always true).
// FindCorpseAction therefore keeps riding a healthy in-flight POINT spline and
// falls back to a deadTime/distance stall teleport that ignores the activity gate.

// Rate-limited ghost-movement diagnostics (live-server triage for the "ghost
// stands still" stall: the move action reports success but the bot does not
// displace). One row per bot per 30 s on the ghost corpse-run dispatch path,
// written to ghost_moves.csv when it is listed in AiPlayerbot.AllowedLogFiles.
// Fields: target + 3D distance, motion stack type before/after MoveTo (IDLE vs
// POINT vs anything else), whether a movement was actually started, and
// seconds without a position change.
static void LogGhostMoveDiag(PlayerbotAI* ai, Player* bot, WorldPosition const& botBefore,
    WorldPosition const& target, float distBefore, int32 movegenBefore, int32 movegenAfter,
    bool started, bool moveResult, float distAfter, uint32 posUnchangedSec)
{
    if (!bot || !ai || !sPlayerbotAIConfig.hasLog("ghost_moves.csv"))
        return;
    AiObjectContext* context = ai->GetAiObjectContext();
    if (!context)
        return;
    time_t now = time(nullptr);
    time_t last = AI_VALUE2(time_t, "manual time", "ghost move diag");
    if (last && now - last < 30)
        return;
    SET_AI_VALUE2(time_t, "manual time", "ghost move diag", now);
    // name,map,fromX,fromY,fromZ,targetX,targetY,targetZ,dist,movegenBefore,movegenAfter,started,result,distAfter,posUnchangedSec
    char row[320];
    snprintf(row, sizeof(row), "%s,%u,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%d,%d,%d,%.1f,%u",
        (bot->GetName().c_str()), target.GetMapId(), botBefore.getX(), botBefore.getY(), botBefore.getZ(),
        target.getX(), target.getY(), target.getZ(), distBefore, movegenBefore, movegenAfter,
        started ? 1 : 0, moveResult ? 1 : 0, distAfter, posUnchangedSec);
    sPlayerbotAIConfig.log("ghost_moves.csv", row);
}


// How long a corpse run waits for a nearby resurrect-capable master before
// running anyway. Covers the grouped report (random bot + real-player leader,
// ghost idle at the graveyard): the master may be the wrong class, OOM, mid-
// fight, or simply not noticing - waiting forever is never right. Donor
// mod-playerbots has no wait gate at all (wait block commented out,
// ReviveFromCorpseAction.cpp:85-90); 90 s keeps the polite wait without the
// infinite stall.
static constexpr int64 kWaitForMasterTimeoutSec = 90;

// The walk to the graveyard stalls the same way the corpse run does: the MoveTo
// spline is dispatched every tick and never ridden, so the ghost stands still.
// The corpse run is guarded by DeadValues.cpp's 60 s rule, but that guard only
// hands the run over - once the ghost is on the spirit-healer leg nothing watches
// it any more, and the leg ends only on the ten-minute deadTime teleport below.
// On the live cycle-5 pool that is what the 601 s ghost runs are: stall detected
// at 60 s, hand-off, then nine more minutes of a dead bot on the graveyard walk.
// Same 60 s / 5 yd progress rule as the corpse run; the stuck ghost is teleported
// here instead of handed over, because the graveyard is already its destination.
static constexpr uint32 kSpiritHealerStallSec = 60;
static constexpr float kSpiritHealerStallProgressYd = 5.0f;

// How far a ghost steps off the spirit healer before reviving there.
static constexpr float kSpiritStepYd = 10.0f;


// The door into the corpse's map whose destination lies nearest the corpse
// (CorpseEntrancePolicy.h): a map with several doors (Scarlet Monastery's four
// wings) is entered where the body lies, not by the door nearest the ghost.
// Only external entrances count: a trigger on an open-world map that leads onto
// another map (never an intra-instance teleport, never a door inside another
// instance). `rules` say which of those may be taken. None: false, the caller
// keeps its fallback.
static bool FindEntranceTriggerByRules(uint32 corpseMapId, WorldPosition const& botPos,
    WorldPosition const& corpsePos, CorpseEntranceRules const& rules,
    AreaTriggerEntry const*& outAtEntry, AreaTriggerTeleport const*& outAt)
{
    outAtEntry = nullptr;
    outAt = nullptr;
    std::vector<CorpseEntranceCandidate> candidates;
    std::vector<std::pair<AreaTriggerEntry const*, AreaTriggerTeleport const*>> doors;

    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); ++i)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = sObjectMgr->GetAreaTrigger(i);
        if (!at || at->Loc.GetMapId() != corpseMapId)
            continue;

        uint32 const atMap = atEntry->ContinentID;
        MapEntry const* sourceMap = sMapStore.LookupEntry(atMap);
        bool const onGhostMap = atMap == rules.ghostMap;
        CorpseEntranceCandidate c;
        c.triggerId = i;
        c.sourceMap = atMap;
        c.sourceInstanceable = !sourceMap || sourceMap->Instanceable(); // unknown map: never a door
        c.destX = at->Loc.GetPositionX();
        c.destY = at->Loc.GetPositionY();
        c.destZ = at->Loc.GetPositionZ();
        c.ghostSqYd = onGhostMap ? botPos.sqDistance2d(WorldPosition(atMap, atEntry->Pos.X, atEntry->Pos.Y, atEntry->Pos.Z)) : -1.0f;
        candidates.push_back(c);
        doors.emplace_back(atEntry, at);
    }

    int const pick = PickCorpseEntrance(candidates, corpsePos.getX(), corpsePos.getY(), corpsePos.getZ(), rules);
    if (pick < 0)
        return false;
    outAtEntry = doors[static_cast<size_t>(pick)].first;
    outAt = doors[static_cast<size_t>(pick)].second;
    return true;
}

// The corpse run: the walk takes the doors on the ghost's own map; the 300 s
// timeout (it teleports) those on the ghost's map or on the map the instance is
// entered from (MapEntry::CorpseMapID, the ghost-mode entrance map).
static bool FindInstanceEntranceTrigger(uint32 corpseMapId, uint32 botMapId, WorldPosition const& botPos,
    WorldPosition const& corpsePos, bool timeout,
    AreaTriggerEntry const*& outAtEntry, AreaTriggerTeleport const*& outAt)
{
    CorpseEntranceRules rules;
    rules.destMap = corpseMapId;
    rules.ghostMap = botMapId;
    rules.timeout = timeout;
    if (MapEntry const* corpseMap = sMapStore.LookupEntry(corpseMapId))
        rules.entranceMap = corpseMap->CorpseMapID;
    return FindEntranceTriggerByRules(corpseMapId, botPos, corpsePos, rules, outAtEntry, outAt);
}

// The core's managed-bot repop hook: a bot released inside dungeon `dungeonMapId`
// revives at the door nearest its corpse (RepopEntranceRules), on validated maps
// only. 0: no answer, the core keeps GetMapEntranceTrigger. The return is the
// world_safe_locs id of that door's destination, the id InstanceScript stores.
uint32 ai::PickRepopEntrance(Player* bot, uint32 dungeonMapId, float corpseX, float corpseY, float corpseZ)
{
    if (!bot || !RepopDoorMapValidated(dungeonMapId))
        return 0;
    MapEntry const* dungeonMap = sMapStore.LookupEntry(dungeonMapId);
    if (!dungeonMap)
        return 0;
    AreaTriggerEntry const* atEntry = nullptr;
    AreaTriggerTeleport const* at = nullptr;
    WorldPosition const corpsePos(dungeonMapId, corpseX, corpseY, corpseZ);
    if (!FindEntranceTriggerByRules(dungeonMapId, WorldPosition(bot), corpsePos,
            RepopEntranceRules(dungeonMapId, dungeonMap->CorpseMapID), atEntry, at))
        return 0;
    sLog.outDetail("[BOT REPOP] %s: released in map %u at %.1f %.1f %.1f, revives at entrance trigger %u (world_safe_locs %u)",
        (bot->GetName().c_str()), dungeonMapId, corpseX, corpseY, corpseZ, atEntry->ID, at->ID);
    return at->ID;
}

uint32 ai::MapEntranceFallbackDoor(Player* bot)
{
    Map const* const map = bot ? bot->FindMap() : nullptr;
    if (!map || !map->IsDungeon())
        return 0;
    InstanceScript const* const script = bot->GetInstanceScript();
    if (!script || sObjectMgr->GetWorldSafeLoc(script->GetEntranceLocation()))
        return 0;
    AreaTriggerTeleport const* const first = sObjectMgr->GetMapEntranceTrigger(map->GetId());
    if (!first || first->Loc.GetMapId() != map->GetId())
        return 0;
    WorldSafeLocsEntry const* const loc = sObjectMgr->GetWorldSafeLoc(first->ID);
    return loc && loc->Loc.GetMapId() == map->GetId() ? first->ID : 0;
}

bool ReviveFromCorpseAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    Player* master = ai->GetGroupMaster();
    Corpse* corpse = bot->GetCorpse();

    // follow master when master revives
    WorldPacket& p = event.GetPacket();
    if (!p.empty() && p.GetOpcode() == CMSG_RECLAIM_CORPSE && master && !corpse && sServerFacade.IsAlive(bot))
    {
        if (sServerFacade.IsDistanceLessThan(AI_VALUE2(float, "distance", "master target"), sPlayerbotAIConfig.farDistance))
        {
            std::string defaultMovementStrategy = ai->GetDefaultMovementStrategy();

            if (!ai->HasStrategy(defaultMovementStrategy, BotState::BOT_STATE_NON_COMBAT))
            {
                ai->TellPlayerNoFacing(requester, "Welcome back!", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                ai->ChangeStrategy("+" + defaultMovementStrategy + ",-stay", BotState::BOT_STATE_NON_COMBAT);
                return true;
            }
        }
    }

    if (!corpse)
        return false;

    if (corpse->GetGhostTime() + bot->GetCorpseReclaimDelay(corpse->GetType() == CORPSE_RESURRECTABLE_PVP) > time(nullptr))
    {
        int64 wait = corpse->GetGhostTime() + bot->GetCorpseReclaimDelay(corpse->GetType() == CORPSE_RESURRECTABLE_PVP) - time(nullptr);
        sLog.outDetail("[BOT CORPSE] %s: revive from corpse - BLOCKED: reclaim delay not elapsed (%llds left)", (bot->GetName().c_str()), (long long)wait);
        return false;
    }

    if (master)
    {
        //Revive with master.
        if (bot != master && sServerFacade.UnitIsDead(master) && master->GetCorpse() && sServerFacade.IsDistanceLessThan(AI_VALUE2(float, "distance", "master target"), sPlayerbotAIConfig.farDistance))
        {
            sLog.outDetail("[BOT CORPSE] %s: revive from corpse - BLOCKED: master is dead & nearby, waiting to revive together", (bot->GetName().c_str()));
            return false;
        }
    }

    // The core drops CMSG_RECLAIM_CORPSE silently in five cases (not alive-check
    // inverted: alive, not ghost, no corpse, reclaim delay, out of
    // CORPSE_RECLAIM_RADIUS=39 yd, BG not in progress - MiscHandler.cpp:710-732),
    // so only claim success when the bot is actually alive afterwards. On a drop
    // the corpse-run continues next tick (corpse near re-fires) instead of
    // logging a phantom revive and running the post-rez rescue for a still-dead bot.
    float reclaimDist = (float)CORPSE_RECLAIM_RADIUS;
    if (!corpse->IsWithinDistInMap(bot, reclaimDist, true))
    {
        sLog.outDetail("[BOT CORPSE] %s: revive from corpse - BLOCKED: corpse %.1f yd away, core needs within %d yd; walking closer",
            (bot->GetName().c_str()), bot->GetDistance(corpse), CORPSE_RECLAIM_RADIUS);
        return false;
    }

    if (!master && !ai->HasActivePlayerMaster())
    {
        std::list<ObjectGuid> nearUnits = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");
        uint32 const aggro = WorldPosition(bot).GetUnitsAggro(nearUnits, bot);
        bool safePointInReach = false;
        if (aggro)
        {
            FleeManager manager(bot, reclaimDist, 0.0, urand(0, 1), WorldPosition(corpse));
            float rx, ry, rz;
            safePointInReach = manager.CalculateDestination(&rx, &ry, &rz);
        }
        TortoiseBots::SafeReviveDecision const decision = TortoiseBots::DecideSafeRevive(aggro, safePointInReach);
        if (decision != TortoiseBots::SafeReviveDecision::Revive)
        {
            if (!ai->safeReviveUnsafeSinceMs_ || ai->safeReviveCorpseGhostTime_ != corpse->GetGhostTime())
            {
                ai->safeReviveUnsafeSinceMs_ = WorldTimer::getMSTime();
                ai->safeReviveCorpseGhostTime_ = corpse->GetGhostTime();
            }
            ai->safeReviveNoSafePoint_ = decision == TortoiseBots::SafeReviveDecision::SpiritHealer;
            sLog.outDetail("[BOT CORPSE] %s: revive from corpse - BLOCKED: %u hostile(s) would aggro here, %s",
                (bot->GetName().c_str()), aggro, safePointInReach ? "moving to a safe point" : "no safe point, spirit healer");
            return false;
        }
    }

    sLog.outDetail("[BOT CORPSE] %s: revive from corpse - RECLAIMING corpse now", (bot->GetName().c_str()));

    ai->StopMoving();
    bool reclaimed = false;
    if (WorldSession* const session = bot->GetSession())
    {
        WorldPackets::Misc::ReclaimCorpse packet{ WorldPacket(CMSG_RECLAIM_CORPSE) };
        packet.CorpseGUID = corpse ? corpse->GetGUID() : ObjectGuid::Empty;
        session->HandleReclaimCorpse(packet);
        reclaimed = bot->IsAlive();
    }
    if (!reclaimed)
    {
        sLog.outDetail("[BOT CORPSE] %s: revive from corpse - RECLAIM DROPPED by core (still dead), retrying next tick", (bot->GetName().c_str()));
        return false;
    }

    sLog.outDetail("Bot #%llu %s:%d <%s> revives at body", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
    ai->safeReviveUnsafeSinceMs_ = 0;
    SET_AI_VALUE(bool, "corpse run", false);
    // Deliberately NOT resetting "death count" here. BestGraveyardValue only
    // switches to a graveyard outside the current zone once the count reaches
    // DEATH_COUNT_BEFORE_TRYING_ANOTHER_GRAVEYARD - but a bot resurrecting is
    // exactly the moment the count has to survive. Resetting here pinned it at
    // 1 forever, so the escape hatch was unreachable and bots that died inside
    // an enemy town (Razor Hill, Aerie Peak) resurrected into the same guards
    // indefinitely. The count is still cleared by XpGainAction, i.e. once the
    // bot is alive and earning again.
    TortoiseBots::BotMgr::Instance().NoteReviveKind(bot->GetGUID(), 0);   // 0: reclaimed at the body
    ai->ClearReviveGraveChoice();
    sPlayerbotAIConfig.logEvent(ai, "ReviveFromCorpseAction");
    float escapeX, escapeY, escapeZ;
    if (FindReviveEscapePoint(ai, bot, escapeX, escapeY, escapeZ))
    {
        // ignoreEnemyTargets: the hostiles stand on the revive point, and the
        // ordinary enemy clip ends the route at the first one of them, before
        // the walk can start.
        bool const escaped = MoveTo(bot->GetMapId(), escapeX, escapeY, escapeZ, false, false, false, true, "move_revive_escape");
        char escapeInfo[96];
        snprintf(escapeInfo, sizeof(escapeInfo), "%.1f,%.1f,%.1f %s",
            escapeX, escapeY, escapeZ, escaped ? "moving" : "refused");
        char escapeMap[16];
        snprintf(escapeMap, sizeof(escapeMap), "map %u", bot->GetMapId());
        char escapeWhy[32] = "";
        if (!escaped)
            snprintf(escapeWhy, sizeof(escapeWhy), "%s",
                ai::MoveFailReasonName(AI_VALUE(LastMovement&, "last movement").moveFailReason));
        sPlayerbotAIConfig.logEvent(ai, "ReviveEscape", "corpse", escapeInfo, escapeMap, escapeWhy);
        sLog.outDetail("[BOT CORPSE] %s: revive escape (corpse) to %s",
            bot->GetName().c_str(), escapeInfo);
    }

    return true;
}

bool FindCorpseAction::Execute(Event& event)
{
    if (bot->InBattleground())
        return false;

    Corpse* corpse = bot->GetCorpse();
    if (!corpse)
    {
        sLog.outDetail("[BOT CORPSE] %s: find corpse - no corpse, abort", (bot->GetName().c_str()));
        return false;
    }

    // Manual override: the master commanded "corpse run", so ignore the wait-for-master gate
    // below and run to the corpse regardless of master proximity. Useful when the master cannot
    // resurrect the bot (no res spell / too low level) and would otherwise leave it waiting.
    bool manualCorpseRun = AI_VALUE(bool, "corpse run");

    Player* master = ai->GetGroupMaster();
    WorldPosition botPos(bot), corpsePos(corpse), moveToPos = corpsePos, masterPos(master);
    float reclaimDist = CORPSE_RECLAIM_RADIUS - 5.0f;
    int64 deadTime = time(nullptr) - corpse->GetGhostTime();

    MapEntry const* corpseMapEntry = sMapStore.LookupEntry(corpsePos.getMapId());
    bool corpseInDungeon = corpseMapEntry && corpseMapEntry->IsDungeon();
    uint32 dungeonMapId = corpseInDungeon ? corpsePos.getMapId() : 0;

    // Bounded wait for a nearby resurrect-capable master. Past the timeout the run
    // goes anyway: the master may be the wrong class, OOM, mid-fight, or simply not
    // noticing, and waiting forever strands the ghost at the graveyard (grouped
    // report, Sep 2026). Donor mod-playerbots has no wait gate at all (its wait
    // block is commented out); 90 s keeps the polite wait without the infinite stall.
    bool waitForMasterTimedOut = deadTime > kWaitForMasterTimeoutSec;
    if (waitForMasterTimedOut && master && !manualCorpseRun && master->GetMapId() == bot->GetMapId() && !corpseInDungeon)
    {
        // The condition stays true every tick for the whole walk back, so log
        // at most once a minute per bot via a dedicated manual-time key.
        time_t nowWait = time(nullptr);
        time_t lastWaitLog = AI_VALUE2(time_t, "manual time", "wait master logged");
        if (!lastWaitLog || nowWait - lastWaitLog >= 60)
        {
            SET_AI_VALUE2(time_t, "manual time", "wait master logged", nowWait);
            sLog.outDetail("[BOT CORPSE] %s: find corpse - wait-for-master timed out after %llds, running to corpse anyway",
                (bot->GetName().c_str()), (long long)deadTime);
        }
    }
    if (master && !manualCorpseRun && !waitForMasterTimedOut && master->GetMapId() == bot->GetMapId() && !corpseInDungeon)
    {
        bool masterCanResurrect = sServerFacade.IsAlive(master) && !master->HasPlayerFlag(PLAYER_FLAGS_GHOST) &&
                                  (PlayerbotAI::IsHeal(master) || master->GetClass() == CLASS_PRIEST || master->GetClass() == CLASS_PALADIN ||
                                   master->GetClass() == CLASS_SHAMAN || master->GetClass() == CLASS_DRUID);

        float masterTargetDist = AI_VALUE2(float, "distance", "master target");
        if (masterCanResurrect && botPos.GetMapId() == corpsePos.GetMapId() && !PlayerbotAIStorage::Instance().GetAI(master) && sServerFacade.IsDistanceLessThan(masterTargetDist, sPlayerbotAIConfig.farDistance))
        {
            sLog.outDetail("[BOT CORPSE] %s: find corpse - BLOCKED: real-player master within farDistance (dist=%.1f < %.1f). Waiting for master to resurrect. Say 'corpse run' to override.",
                (bot->GetName().c_str()), masterTargetDist, sPlayerbotAIConfig.farDistance);
            return false;
        }
    }

    // Five minutes dead inside an instance without reaching the body: give up the
    // corpse run, revive at the entrance nearest the body, and teleport the living
    // bot there. The walk takes the doors on the ghost's own map; this timeout
    // teleports, so it may also take a door on the map the instance is entered
    // from (CorpseEntrancePolicy.h), with the core's own trigger as the fallback.
    if (corpseInDungeon && deadTime >= 5 * MINUTE)
    {
        AreaTriggerEntry const* entranceTrigger = nullptr;
        AreaTriggerTeleport const* entranceTeleport = nullptr;
        if (!FindInstanceEntranceTrigger(dungeonMapId, botPos.GetMapId(), botPos, corpsePos, true, entranceTrigger, entranceTeleport))
            entranceTeleport = sObjectMgr->GetMapEntranceTrigger(dungeonMapId);
        if (entranceTeleport)
        {
            sLog.outBasic("[BOT CORPSE] %s: instance corpse run timeout (%llds >= 300s), appearing revived at dungeon entrance (map %u, trigger %u)",
                (bot->GetName().c_str()), (long long)deadTime, dungeonMapId, entranceTrigger ? entranceTrigger->ID : 0u);
            bot->GetMotionMaster()->Clear();
            // Resurrect BEFORE the teleport. TeleportTo onto another map is async:
            // the player is pulled off its map and m_currMap is null until the
            // worldport ack lands next tick, and Player::ResurrectPlayer -> GetMap()
            // asserts on a mapless player. Never resurrect a mapless bot.
            if (!bot->FindMap())
                return true;
            bot->ResurrectPlayer(0.5f, false);
            bot->SpawnCorpseBones();
            bot->TeleportTo(entranceTeleport->Loc.GetMapId(), entranceTeleport->Loc.GetPositionX(),
                entranceTeleport->Loc.GetPositionY(), entranceTeleport->Loc.GetPositionZ(),
                entranceTeleport->Loc.GetOrientation());
            bot->SaveToDB();
            SET_AI_VALUE(bool, "corpse run", false);
            return true;
        }
    }

    if (botPos.GetMapId() != corpsePos.GetMapId())
    {
        AreaTriggerEntry const* entranceTrigger = nullptr;
        AreaTriggerTeleport const* entranceTeleport = nullptr;
        if (FindInstanceEntranceTrigger(corpsePos.GetMapId(), botPos.GetMapId(), botPos, corpsePos, false, entranceTrigger, entranceTeleport))
        {
            // Near the door: step into the instance. Otherwise walk to it on this map.
            float const triggerRadius = std::max(5.0f, entranceTrigger->Radius);
            WorldPosition const portalPos(entranceTrigger->ContinentID, entranceTrigger->Pos.X, entranceTrigger->Pos.Y, entranceTrigger->Pos.Z);
            float const distToPortal = botPos.fDist(portalPos);
            if (distToPortal <= triggerRadius + 2.0f)
            {
                sLog.outBasic("[BOT CORPSE] %s: reached instance entrance portal %u (dist=%.1f <= %.1f), entering instance %u",
                    (bot->GetName().c_str()), entranceTrigger->ID, distToPortal, triggerRadius + 2.0f, corpsePos.GetMapId());
                bot->GetMotionMaster()->Clear();
                bot->TeleportTo(entranceTeleport->Loc.GetMapId(), entranceTeleport->Loc.GetPositionX(),
                    entranceTeleport->Loc.GetPositionY(), entranceTeleport->Loc.GetPositionZ(),
                    entranceTeleport->Loc.GetOrientation());
                return true;
            }

            sLog.outDetail("[BOT CORPSE] %s: find corpse - walking to entrance %u on map %u for a corpse on map %u",
                (bot->GetName().c_str()), entranceTrigger->ID, botPos.GetMapId(), corpsePos.GetMapId());
            moveToPos = portalPos;
        }
        else
        {
            sLog.outDetail("[BOT CORPSE] %s: find corpse - corpse on map %u but no entrance trigger from map %u",
                (bot->GetName().c_str()), corpsePos.GetMapId(), botPos.GetMapId());
            return false;
        }
    }
    else
    {
        float corpseDist = botPos.distance(corpsePos);

        //If player fell through terrain move corpse to player position.
        if (isRealPlayer_Helper(bot) && botPos.GetMapId() == moveToPos.GetMapId())
        {
            //Try to correct the position upward.
            if (!moveToPos.ClosestCorrectPoint(5.0f, 500.0f, bot->GetInstanceId()))
            {
                //Revive in place.
                corpse->Relocate(botPos.getX(), botPos.getY(), botPos.getZ());
                corpsePos = corpse;
                corpseDist = botPos.distance(corpsePos);
            }
            else
            {
                corpse->Relocate(moveToPos.getX(), moveToPos.getY(), moveToPos.getZ());
                corpsePos = corpse;
                corpseDist = botPos.distance(corpsePos);
            }
        }

        bool moveToMaster = master && master != bot && master->GetMapId() == corpsePos.GetMapId() && masterPos.fDist(corpsePos) < reclaimDist;

        sLog.outDetail("[BOT CORPSE] %s: find corpse - corpseDist=%.1f reclaimDist=%.1f reactDist=%.1f moveToMaster=%d deadTime=%llds",
            (bot->GetName().c_str()), corpseDist, reclaimDist, sPlayerbotAIConfig.reactDistance, moveToMaster ? 1 : 0, (long long)deadTime);

        //Should we ressurect? If so, return false. Uses the core's own reclaim
        // predicate (39 yd 3D, same call the core enforces in MiscHandler) so the
        // ghost stops walking exactly when a reclaim would succeed - never earlier
        // (phantom yield outside reclaim range) and never later (walking past the
        // point where ReviveFromCorpse would fire). The old 34 yd 3D gate left a
        // dead band: at 34-39 yd FindCorpse kept dispatching MoveTo to a flee/
        // sidestep point ~34 yd away while ReviveFromCorpse could already have
        // reclaimed, and each dispatch re-launched a POINT spline the bot never
        // rode (live: byte-identical from-positions for 5+ min, dist 34-38).
        bool insideReclaimRange = corpse->IsWithinDistInMap(bot, (float)CORPSE_RECLAIM_RADIUS, true);
        if (insideReclaimRange)
        {
            if (moveToMaster) //We are near master.
            {
                if (botPos.fDist(masterPos) < sPlayerbotAIConfig.spellDistance)
                {
                    sLog.outDetail("[BOT CORPSE] %s: find corpse - within core reclaim range & near master, yielding to revive-from-corpse", (bot->GetName().c_str()));
                    return false;
                }
                // En route to the master but not yet in spell range: the master
                // may stand 26-34 yd from the corpse, so keep walking (the move
                // target below stays masterPos). Only the 8-min walked-too-long
                // backstop below may still yield - it runs for master legs too so
                // a stale one can never strand the ghost past it.
            }
            // Core reclaim delay still running: park the ghost where it is and wait
            // for the delay to expire. Walking closer cannot help (already inside
            // the 39 yd range) and risks gliding into a pack; the delay branch in
            // ReviveFromCorpseAction reclaims the moment it expires. Without this
            // the ghost walks to the corpse, MoveTo at destination returns false,
            // and the fallback below abandons the run for the spirit healer.
            // A ghost still walking to its master keeps walking.
            int64 reclaimWait = corpse->GetGhostTime() + bot->GetCorpseReclaimDelay(corpse->GetType() == CORPSE_RESURRECTABLE_PVP) - time(nullptr);
            if (reclaimWait > 0 && !moveToMaster)
            {
                ai->StopMoving();
                time_t const nowWait = time(nullptr);
                if (nowWait - AI_VALUE2(time_t, "manual time", "reclaim wait logged") >= 15)
                {
                    SET_AI_VALUE2(time_t, "manual time", "reclaim wait logged", nowWait);
                    sLog.outDetail("[BOT CORPSE] %s: find corpse - inside reclaim range, waiting out reclaim delay (%llds left)",
                        (bot->GetName().c_str()), (long long)reclaimWait);
                }
                return true;
            }
            if (deadTime > 8 * MINUTE) //We have walked too long already.
            {
                sLog.outDetail("[BOT CORPSE] %s: find corpse - within core reclaim range & deadTime>8min, yielding to revive-from-corpse", (bot->GetName().c_str()));
                return false;
            }
            if (!moveToMaster)
            {
                std::list<ObjectGuid> units = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");

                if (botPos.GetUnitsAggro(units, bot) == 0) //There are no mobs near.
                {
                    sLog.outDetail("[BOT CORPSE] %s: find corpse - within core reclaim range & no mobs near, yielding to revive-from-corpse", (bot->GetName().c_str()));
                    return false;
                }
            }
        }

        // Walk straight at the corpse only when already inside the core reclaim
        // range, ungrouped, and with no flee-worthy threat: any sidestep target
        // ~34 yd away re-launches a POINT spline every tick that the bot never
        // rides (the 34-38 yd stall). A grouped ghost keeps its master target
        // (within spellDistance the yield gate above fires and the reclaim runs);
        // with a threat the FleeManager branch below still picks a safe vector
        // instead of the pack that killed the bot.
        bool walkStraightToCorpse = false;
        if (insideReclaimRange && !moveToMaster)
        {
            std::list<ObjectGuid> nearUnits = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");
            FleeManager probe(bot, reclaimDist, 0.0, urand(0, 1), moveToPos);
            if (!probe.IsUseful() && botPos.GetUnitsAggro(nearUnits, bot) == 0)
                walkStraightToCorpse = true;
        }
        if (walkStraightToCorpse)
            moveToPos = corpsePos;
        else if (corpseDist < sPlayerbotAIConfig.reactDistance)
        {
            if (moveToMaster)
            {
                if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::ostringstream out;
                    out << "Moving to revive near master.";
                    ai->TellPlayerNoFacing(GetMaster(), out);
                }
                moveToPos = masterPos;
            }
            else
            {
                FleeManager manager(bot, reclaimDist, 0.0, urand(0, 1), moveToPos);

                if (manager.IsUseful())
                {
                    float rx, ry, rz;
                    if (manager.CalculateDestination(&rx, &ry, &rz))
                    {
                        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
                        {
                            std::ostringstream out;
                            out << "Moving to revive some where safe.";
                            ai->TellPlayerNoFacing(GetMaster(), out);
                        }
                        moveToPos = WorldPosition(moveToPos.GetMapId(), rx, ry, rz, 0.0);
                    }
                    else if (!moveToPos.GetReachableRandomPointOnGround(bot, reclaimDist, urand(0, 1)))
                    {
                        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
                        {
                            std::ostringstream out;
                            out << "Moving to revive at corpse.";
                            ai->TellPlayerNoFacing(GetMaster(), out);
                        }
                        moveToPos = corpsePos;
                    }
                }
                else
                {
                    // No flee-worthy threat near: still step aside onto reachable
                    // ground within the reclaim radius so the reclaim lands off the
                    // exact death spot (revive->death median was 129 s live), instead
                    // of inside the same pack that killed the bot.
                    WorldPosition sidestep = corpsePos;
                    if (sidestep.GetReachableRandomPointOnGround(bot, reclaimDist, true))
                        moveToPos = WorldPosition(moveToPos.GetMapId(), sidestep.getX(), sidestep.getY(), sidestep.getZ(), 0.0);
                }
            }
        }
        else
        {
            if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
            {
                std::ostringstream out;
                out << "Moving towards corpse.";
                ai->TellPlayerNoFacing(GetMaster(), out);
            }
        }
    }
    //Actual mobing part.
    bool moved = false;

    // Ghost-stall hop, independent of the activity-priority gate: a ghost that
    // stopped closing the distance to its corpse is not corpse-running any more
    // (the per-tick re-dispatch below never advances - see the keep-riding guard
    // there), so hop it toward the corpse instead of standing there until the
    // long dead-time gates hand the run to the spirit healer. Fires on distance
    // progress only: the anchor is armed here on real progress and reset by any
    // 5+ yd gain, so a slow-but-moving run never trips it. Inside the core reclaim
    // radius the reclaim path fires without walking, so it never counts. Owned or
    // hired bots (active player master) keep today's handling, and only same-map
    // legs hop (a cross-map leg walks to its door).
    if (!ai->HasActivePlayerMaster() && bot->HasPlayerFlag(PLAYER_FLAGS_GHOST) &&
        botPos.GetMapId() == corpsePos.GetMapId() &&
        !corpse->IsWithinDistInMap(bot, (float)CORPSE_RECLAIM_RADIUS, true))
    {
        float const stallDist = WorldPosition(bot).fDist(corpse);
        time_t const now = time(nullptr);
        int32 bestDist = AI_VALUE2(int32, "manual int", "ghost stall best");
        time_t anchor = AI_VALUE2(time_t, "manual time", "ghost stall anchor");

        // An anchor from a previous death restarts the clock; so does progress.
        if (anchor < corpse->GetGhostTime())
        {
            anchor = 0;
            bestDist = 0;
        }

        if (bestDist <= 0 || stallDist < (float)bestDist - kGhostStallProgressYd)
        {
            SET_AI_VALUE2(int32, "manual int", "ghost stall best", (int32)stallDist);
            SET_AI_VALUE2(time_t, "manual time", "ghost stall anchor", now);
            anchor = now;
        }

        if (ShouldGhostStallTeleport(ai->HasActivePlayerMaster(),
                corpse->IsWithinDistInMap(bot, (float)CORPSE_RECLAIM_RADIUS, true), anchor, now))
        {
            sLog.outDetail("[BOT CORPSE] %s: find corpse stalled %.1fy from the corpse for %us, hopping toward the corpse",
                (bot->GetName().c_str()), stallDist, kGhostStallTeleportSec);
            bot->GetMotionMaster()->Clear();
            bot->TeleportTo(moveToPos.GetMapId(), moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(), bot->GetOrientation());
            SET_AI_VALUE2(time_t, "manual time", "ghost stall anchor", now); // re-arm, the walk resumes after the hop
            return true;
        }
    }

    {
        if (bot->isMoving())
            moved = true;
        if (moved)
        {
            sLog.outDetail("[BOT CORPSE] %s: find corpse - already moving towards corpse", (bot->GetName().c_str()));
        }
        else
        {
            // Ghost-stall keep-riding guard: when the motion stack already
            // carries a live POINT generator toward (nearly) the same
            // destination, a previous dispatch is still in flight - launching
            // another MoveTo stacks a second POINT generator on top
            // (MotionMaster::Mutate pushes without popping POINT) and each new
            // dispatch restarts the ghost at the route start, so no spline
            // ever advances (ghost_moves.csv: median 120 s unchanged). Keep
            // riding instead. Owned/hired bots keep today's handling.
            int32 keepMovegen = bot->GetMotionMaster() ? (int32)bot->GetMotionMaster()->GetCurrentMovementGeneratorType() : -1;
            if (ShouldKeepRidingCorpseRun(ai->HasActivePlayerMaster(),
                bot->HasPlayerFlag(PLAYER_FLAGS_GHOST),
                keepMovegen, (int32)POINT_MOTION_TYPE, WorldPosition(bot).distance(moveToPos)))
            {
                sLog.outDetail("[BOT CORPSE] %s: find corpse - POINT spline still in flight, keeping it instead of re-dispatching",
                    (bot->GetName().c_str()));
                return true;
            }
            // Ghost-movement triage: capture the motion stack before/after the
            // dispatch. MoveTo=true with a live POINT generator that never
            // displaces the bot is the stall signature; MoveTo=true with an
            // IDLE stack means nothing was launched. Logged throttled
            // (one line per bot per 30 s).
            WorldPosition ghostBefore(bot);
            float ghostDistBefore = ghostBefore.distance(moveToPos);
            int32 movegenBefore = bot->GetMotionMaster() ? (int32)bot->GetMotionMaster()->GetCurrentMovementGeneratorType() : -1;
            moved = MoveTo(moveToPos.GetMapId(), moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(),
                false, false, false, false, "move_revive");
            int32 movegenAfter = bot->GetMotionMaster() ? (int32)bot->GetMotionMaster()->GetCurrentMovementGeneratorType() : -1;
            bool started = bot->isMoving() || (bot->GetMotionMaster() && !bot->GetMotionMaster()->Empty() && movegenAfter != (int32)IDLE_MOTION_TYPE);
            float ghostDistAfter = WorldPosition(bot).distance(moveToPos);
            uint32 posUnchangedSec = AI_VALUE2(uint32, "time since last change", "current position");
            // Per-tick during a stall; failures drive the spirit-healer retry
            // below, so log them at most once a minute too (same key covers the
            // MoveTo line and both failure lines - one line per minute max).
            time_t nowMove = time(nullptr);
            time_t lastMoveLog = AI_VALUE2(time_t, "manual time", "find corpse moveto");
            bool logMoveTo = !lastMoveLog || nowMove - lastMoveLog >= 60;
            if (logMoveTo)
                SET_AI_VALUE2(time_t, "manual time", "find corpse moveto", nowMove);
            if (logMoveTo)
                sLog.outDetail("[BOT CORPSE] %s: find corpse - MoveTo(%.1f,%.1f,%.1f) returned %s",
                    (bot->GetName().c_str()), moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(), moved ? "true" : "false");
            // Throttled ghost-move CSV row (30 s key inside LogGhostMoveDiag):
            // the stall signature is MoveTo=true with a POINT generator that
            // never displaces the bot. A false return already falls through to
            // the spirit-healer retry below, so it needs no triage row.
            if (moved)
                LogGhostMoveDiag(ai, bot, ghostBefore, moveToPos, ghostDistBefore, movegenBefore, movegenAfter,
                    started, moved, ghostDistAfter, posUnchangedSec);

            if (!moved && !ai->HasActivePlayerMaster()) //We could not move to coprse. Try spirithealer instead.
            {
                if (logMoveTo)
                    sLog.outDetail("[BOT CORPSE] %s: find corpse - MoveTo failed & no active player master, trying spirit healer", (bot->GetName().c_str()));
                moved = ai->DoSpecificAction("spirit healer", Event(), true);
            }
            else if (!moved)
            {
                if (logMoveTo)
                    sLog.outDetail("[BOT CORPSE] %s: find corpse - MoveTo failed but has active player master, NOT using spirit healer -> FAILED loop", (bot->GetName().c_str()));
            }
        }
    }

    return moved;
}

bool FindCorpseAction::isUseful()
{
    if (bot->InBattleground())
        return false;

    return bot->GetCorpse();
}

// Resurrection sickness only for bots a real player answers for. A pool bot
// revived at -75% stats walked straight back into fights: 55% of level 20+
// spirit-healer revives died again within 10 min (Oct 2026 pool). The donor
// never pays it either (mod-playerbots revives random bots in place at full
// health). The repair cheat keeps skipping it as before.
bool SpiritHealerAction::ShouldApplyResurrectionSickness()
{
    if (ai->HasCheat(BotCheatMask::repair))
        return false;
    return !(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster());
}

bool SpiritHealerAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    SET_AI_VALUE2(int32, "manual int", "w1 ghost leg", 1);   // `.tb state corpserun=healer`
    Corpse* corpse = bot->GetCorpse();
    if (!corpse)
    {
        // A ghost whose corpse the core already removed has nothing to reclaim, and every
        // graveyard lookup below is corpse-based: it used to fail here silently forever.
        // Do what a player would: resurrect at the nearest spirit healer.
        if (bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
        {
            // A ghost without a corpse revives at a spirit healer through the core's handler, and walks to it when it is not
            // in reach. With none around it does nothing; the host's ghost rescue is the way out.
            Unit* healer = nullptr;
            std::list<ObjectGuid> npcs = AI_VALUE(std::list<ObjectGuid>, "nearest npcs");
            for (ObjectGuid const& guid : npcs)
            {
                Unit* unit = ai->GetUnit(guid);
                if (!IsSpiritHealer(unit) || !bot->IsWithinDistInMap(unit, sPlayerbotAIConfig.sightDistance))
                    continue;
                healer = unit;
                if (SpiritHealerInReach(bot, unit))
                    break;
            }
            if (healer && SpiritHealerInReach(bot, healer) && ActivateSpiritHealer(bot, healer))
            {
                sLog.outDetail("Bot #%llu <%s> is a ghost without a corpse, revived at a spirit healer", (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()));
                SET_AI_VALUE(bool, "corpse run", false);
                SET_AI_VALUE2(int32, "manual int", "w1 ghost leg", 0);
                TortoiseBots::BotMgr::Instance().NoteReviveKind(bot->GetGUID(), 1);
                ai->ClearReviveGraveChoice();
                sPlayerbotAIConfig.logEvent(ai, "ReviveFromSpiritHealerAction", "no corpse");
                return true;
            }
            if (healer)
                return MoveTo(healer->GetMapId(), healer->GetPositionX(), healer->GetPositionY(), healer->GetPositionZ(),
                    false, false, false, false, "move_healer");
            sLog.outDetail("Bot #%llu <%s> is a ghost without a corpse and no spirit healer is near", (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()));
            return false;
        }

        ai->TellPlayerNoFacing(requester, "I am not a spirit");
        return false;
    }

    uint32 dCount = AI_VALUE(uint32, "death count");

    // Revive where a player's release would: the graveyard of the bot's own team
    // closest to the corpse, i.e. the core lookup RepopAtGraveyard already used
    // when the ghost was released. "Best graveyard" can point zones away - at the
    // master's, or (with a dropped travel target) at the null target's shared
    // position, map 0 at (0,0,0), which resolves to Alterac Mountains. Walking or
    // teleporting a ghost there is how level-5 bots released in Elwynn/Tirisfal
    // ended up in Hillsbrad, 8.6k yd away in a level-22 zone (91 of 129
    // spirit-healer revives on the last live pool landed >500 yd from the corpse,
    // 35 of them at Tarren Mill/Southshore). The corpse position is the only
    // reference a dead bot always has.
    GuidPosition grave;
    WorldSafeLocsEntry const* graveEntry = nullptr;
    if (WorldSafeLocsEntry const* corpseGrave = ClosestGraveyardSafe(bot,
            corpse->GetMapId(), corpse->GetPositionX(), corpse->GetPositionY(), corpse->GetPositionZ(),
            bot->GetTeam()))
    {
        // Same guard as RepopAction: the core lookup can return a linked
        // graveyard on another map (entryFar) when the corpse's zone links
        // nothing usable (GraveyardTeleportPolicy.h). Only follow the pick
        // when it shares the corpse's map and is reasonably near.
        if (IsUsableGraveyardTarget(true, corpseGrave->Loc.GetMapId() == corpse->GetMapId(),
            WorldPosition(corpseGrave).fDist(WorldPosition(corpse))))
        {
            graveEntry = corpseGrave;
            grave = GuidPosition(0, corpseGrave);
        }
        else
            sLog.outDetail("SpiritHealer: nearest graveyard for bot #%llu <%s> corpse is off-map/far (map %u), trying best graveyard instead",
                (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()), corpseGrave->Loc.GetMapId());
    }

    // "Best graveyard" runs the same unguarded core lookup (DeadValues.cpp),
    // so it can hand back the same off-map/far graveyard. Only take it when
    // the ghost can actually get there; otherwise leave grave empty and let
    // the evacuation below run (repop degrades to spawn/homebind).
    if (!grave)
    {
        GuidPosition bestGrave = AI_VALUE(GuidPosition, "best graveyard");
        if (bestGrave && IsUsableGraveyardTarget(true, bestGrave.getMapId() == bot->GetMapId(), bestGrave.fDist(bot)))
        {
            grave = bestGrave;
            graveEntry = ClosestGraveyardSafe(bot, bestGrave.getMapId(), bestGrave.getX(), bestGrave.getY(),
                bestGrave.getZ(), bot->GetTeam());
        }
        else if (bestGrave)
            sLog.outDetail("SpiritHealer: best graveyard for bot #%llu <%s> is off-map/far (map %u), evacuating instead",
                (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()), bestGrave.getMapId());
    }

    //something went wrong
    if (!grave)
    {
        //prevent doing weird stuff OR GOING TO 0,0,0
        sLog.outDetail(
            "ERROR: no graveyard in SpiritHealerAction for bot #%llu %s:%d <%s>, evacuating to prevent weird behavior",
            (unsigned long long)bot->GetGUID().GetCounter(),
            bot->GetTeam() == ALLIANCE ? "A" : "H",
            bot->GetLevel(),
            (bot->GetName().c_str())
        );
        return false;
    }

    // A yard with hostiles on its revive point is not used while the body is
    // quiet or a quiet yard is in walking reach (SafeRevivePolicy.h).
    if (ResolveHealerGraveyard(ai, bot, corpse, graveEntry, grave))
        return false;

    if (grave && grave.fDist(bot) < sPlayerbotAIConfig.sightDistance)
    {
        bool foundSpiritHealer = false;
        Unit* spiritHealer = nullptr;
        // An overridden yard is the only revive point this ghost may use: a
        // healer left at the unsafe yard must not revive it there.
        bool const overriddenYard = ai->reviveGraveSafeLocId_ != 0 && !ai->reviveGraveCorpseRun_;
        WorldPosition const gravePos(grave);
        std::list<ObjectGuid> npcs = AI_VALUE(std::list<ObjectGuid>, "nearest npcs");
        for (std::list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); i++)
        {
            Unit* unit = ai->GetUnit(*i);
            if (IsSpiritHealer(unit))
            {
                if (overriddenYard && gravePos.fDist(WorldPosition(unit)) > TortoiseBots::kGraveyardMinSeparationYd)
                    continue;
                foundSpiritHealer = true;
                spiritHealer = unit;
                if (SpiritHealerInReach(bot, unit))
                    break;
            }
        }

        if (!foundSpiritHealer)
        {
            sLog.outDetail("Bot #%llu %s:%d <%s> can't find a spirit healer", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
            ai->TellPlayerNoFacing(requester, "Cannot find any spirit healer nearby");
        }

        if (spiritHealer && SpiritHealerInReach(bot, spiritHealer) && ActivateSpiritHealer(bot, spiritHealer))
        {
            sLog.outDetail("Bot #%llu <%s> revives at spirit healer", (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()));
            SET_AI_VALUE(bool, "corpse run", false);
            SET_AI_VALUE2(int32, "manual int", "w1 ghost leg", 0);
            TortoiseBots::BotMgr::Instance().NoteReviveKind(bot->GetGUID(), 1);
            ai->ClearReviveGraveChoice();
            sPlayerbotAIConfig.logEvent(ai, "ReviveFromSpiritHealerAction");
            float escapeX, escapeY, escapeZ;
            if (FindReviveEscapePoint(ai, bot, escapeX, escapeY, escapeZ))
            {
                // ignoreEnemyTargets: the hostiles stand on the revive point,
                // and the ordinary enemy clip ends the route at the first one
                // of them, before the walk can start.
                bool const escaped = MoveTo(bot->GetMapId(), escapeX, escapeY, escapeZ, false, false, false, true, "move_revive_escape");
                char escapeInfo[96];
                snprintf(escapeInfo, sizeof(escapeInfo), "%.1f,%.1f,%.1f %s",
                    escapeX, escapeY, escapeZ, escaped ? "moving" : "refused");
                char escapeMap[16];
                snprintf(escapeMap, sizeof(escapeMap), "map %u", bot->GetMapId());
                char escapeWhy[32] = "";
                if (!escaped)
                    snprintf(escapeWhy, sizeof(escapeWhy), "%s",
                        ai::MoveFailReasonName(AI_VALUE(LastMovement&, "last movement").moveFailReason));
                sPlayerbotAIConfig.logEvent(ai, "ReviveEscape", "healer", escapeInfo, escapeMap, escapeWhy);
                sLog.outDetail("[BOT CORPSE] %s: revive escape (healer) to %s",
                    bot->GetName().c_str(), escapeInfo);
            }
            return true;
        }
        if (spiritHealer)
            return MoveTo(spiritHealer->GetMapId(), spiritHealer->GetPositionX(), spiritHealer->GetPositionY(),
                spiritHealer->GetPositionZ(), false, false, false, false, "move_healer");
        // No healer near the graveyard: wait where the ghost stands; the host's rescue covers a ghost that cannot get
        // anywhere (it still walks to the graveyard below only when one is in sight).
        return false;
    }

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Moving towards graveyard.";
        ai->TellPlayerNoFacing(GetMaster(), out);
    }

    if (grave.getMapId() != bot->GetMapId())
    {
        // A ghost cannot walk across maps (no transports): MoveTo would
        // fail every tick and strand the bot in ghost form. Evacuate.
        sLog.outDetail("SpiritHealer: graveyard for bot #%llu <%s> is on map %u, evacuating instead of walking cross-map",
            (unsigned long long)bot->GetGUID().GetCounter(), (bot->GetName().c_str()), grave.getMapId());
        return false;
    }

    // Walking off a yard with hostiles on it (the next-graveyard choice) is
    // the one graveyard walk that must not be clipped by them: they stand on
    // the route's start and the ordinary enemy clip would end it there.
    bool const leavingHostileYard = ai->reviveGraveSafeLocId_ != 0 && !ai->reviveGraveCorpseRun_;
    return MoveTo(grave.getMapId(), grave.getX(), grave.getY(), grave.getZ(), false, false, false,
        leavingHostileYard, "move_revive");
}

bool SpiritHealerAction::isUseful()
{
    if (bot->InBattleground())
        return false;

    return bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
}
