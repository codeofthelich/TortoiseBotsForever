#!/usr/bin/env python3
"""The field-coverage table of package F6 (forever/docs/RUN-S6-F-FIELDS.tsv).

    python3 forever/tools/facts_f6_table.py <facts_rfc fields.tsv> <classes.tsv> > forever/docs/RUN-S6-F-FIELDS.tsv

Inputs: the R0 report's field list (`facts_rfc_report.py --tsv`: field, decl, group, dynamic, static_reads, ...) and the class of each field
(A / yes / check / no / D, from RUN-S5-FACTS-RFC.md). One line per `Facts` field: what the F6 reader does with it.
Status: filled (read from the core), config (copied from aiplayerbot.conf), forced (the glue sets the value, whatever the conf says),
notknown (the core cannot tell: the default is the do-less value), skipped (not filled: the RFC run does not read it in a way F6 serves; default stands),
never (no read site in the policy).
"""
import csv, sys

F = "filled"; C = "config"; X = "forced"; N = "notknown"; S = "skipped"
GRP = "Group.h:341 GetMemberSlots"
T = {}
def put(names, status, src):
    for n in names.split():
        T[n] = (status, src)

# ---- A (read in the simulated run) ----
put("checkpointRoster", F, "ReadParty captures original group slot GUIDs before filtering for party bring and manual landing checkpoints")
put("players", F, "slots of the lead's group that are not host bots (Group.h:341, ObjectAccessor::FindPlayer)")
put("raid", F, "a raid run only (Rec::raid and the group still a raid): RollUpRaid sets raid.on, the tank/healer totals, the raid rest floor and the near-wipe stop; every other raid sub-rule is forced off")
put("raidIcons raidIconsRead", F, "Group::GetTargetIcon Group.h:365, each mark a guid handle")
put("bossDeadNearSpot bossDeadNearLead bossCorpseGuid bossCorpseX bossCorpseY bossCorpseZ", F, "grid search of the boss entry, WorldObject::GetCreatureListWithEntryInGrid Object.h:500; Creature::IsAlive")
put("bossOwnDead bossOwnDeadEntry", F, "spawn id of the S5 unit row (role boss) -> Map::GetCreatureBySpawnId Map.h:456; not loaded: Map::GetCreatureRespawnTime Map.h:554 in the future = dead. No unit row matched: not known (false)")
put("bossGateStacks bossGateMax bossGateSpell bossGateHoldS bossGatePriests", X, "no pull gate: ai_boss_tactic has no row for map 389 and boss tactics are not ported (stacks -1, rest 0/empty)")
put("seekSiphonCycle", X, "0: the seek-aura clock is Hakkar only (map 309)")
put("linkedDeath nearWipeStopCount nearWipeStopWindowMs fightForward lightRest packClearMarginYd packClearRepulls walkBackAfterWonFight retreatAt2Dead", C, "PlayerbotAIConfig (aiplayerbot.conf keys DungeonRun*), copied once per read")
put("restCapExtend", C, "TortoiseBots.Run.RestCapExtend (tortoisebots.conf, default 1), copied once per read (TbRunFacts.cpp ReadConfig); the full rest row's cap extension")
put("restHostileRead restHostileNear", S, "the host's rest read only (TbRunFacts.cpp ReadFacts), a full rest row within a window of its cap; ReadStepFacts reads none")
put("reviveRouteReturn routeReturnStallMs routeReturnFarYd moveReachYd", C, "PlayerbotAIConfig (AiPlayerbot.DungeonRunReviveRouteReturn / DungeonRunRouteReturnStallSec / DungeonRunRouteReturnFarYd; the walk reach is AiPlayerbot.ReactDistance), copied once per read")
put("absentNames", F, "members out of the world (teleporting, loading): RollUpParty lists them so the death rules do not count them dead")
put("standPullLosPause standPullLeash", C, "PlayerbotAIConfig (DungeonRunStandPullLosPause default 0 / DungeonRunStandPullLeash default 1), copied once per read (#1016)")
put("standPullOwnSpawns standPullOwnFormations", F, "the stand-pull read's own units and their formations (ScopeStandPullFacts / FillStandPullUnits, forever/src/host/run/TbRunFactsPure.h), read by the map threads' chase veto (DungeonRun::StandChaseVetoOwnUnit, runtime/DungeonRunPolicy.h)")
put("standPullOwnNearestYd", F, "the nearest alive own body distance from the row's point, read by the host per own body and per formation member (TbRunFacts.cpp CoreStepWorld::StandPullOwn; fx::FillStandPullOwn); the stealth bait's timeout note names it (DungeonRunPolicy.h StealthBaitTick)")
put("walkBackRescue joinerCeiling aggroWalkRing pullStand standClearance standDiscipline respawnNest stragglerPull", C, "PlayerbotAIConfig (aiplayerbot.conf keys DungeonRun*), copied once per read; the aggro ceiling and ring only with DungeonRunAggroEstimate on")
put("autoCc autoCcAbove autoCcRisky", C, "PlayerbotAIConfig (DungeonRunAutoCc/Above/Risky), copied once per read; the risky families only with DungeonRunAutoCc on")
put("leadTargetGuid", F, "the lead bot's selected target as a guid handle, read when the automatic crowd control is on")
put("bossTacticNoCc", C, "the map's kill_first and linked_death entries (ai::GetBossTactics().NoCcEntries), read when the automatic crowd control is on")
put("rescueRead rescueReadX rescueReadY rescueReadZ rescueReadGate rescueReach", F, "the rescue's own point read (ReadRescueFacts): a point grid search of the hostile creatures within kRescueScanYd, their aggro reach at the party's lowest level; read only on the tick the run asks")
put("teleportReturnYd reviveHoldYd dryWalk rezHold lootFfaOn", X, "forced off: the teleport return and the revive stand-still hold are GM powers, the dry walk has no reader")
put("standPullPreCc totemFocus auraGatedTargets packFocusSparesTacticUnits", X, "forced off whatever the conf says: the readers of these features (pre-pull crowd control, totems, the aura-gated skip) are not ported")
put("engagedUnits engagedRead staleCombat anyInCombat leadInCombat", F, "Unit::getAttackers Unit.h:749, GetVictim :743, IsInCombat :1075 of the bots and their pets")
put("ownFightRead ownFightUnits", F, "one ObjectAccessor::GetUnit per remembered guid handle (Alive/Dead/Gone; a dropped handle stays Unknown)")
put("killFirst", F, "the engaged units whose entry the plan lists in kill_first (the grid read of a totem key is not ported)")
put("leadHasAttacker leadAttacker leadHit partyAttackers leadIsTank leadStaying leadStayKnown leadStayX leadStayY leadStayZ leadReaching reachAggro leadPullRead leadPullActive", F, "getAttackers of the lead and of the party bots within kGuardYd, Unit::CanReachWithMeleeAutoAttack, PlayerbotAI::IsTank, the 'stay' strategy and 'position' value, PullStrategy")
put("minHealerManaPct minHealthPct minManaPct rezzer", F, "Unit::GetHealth/GetPower of the living bots; priest, paladin or shaman out of combat")
put("eating", F, "PlayerbotAI::HasSeatedMeal(food/drink) PlayerbotAI.h:1060")
put("total alive dead members deadNames maxMemberYd", F, "the lead's group slots: a slot with no player in the world counts dead and 1000 yd away")
put("leadAlive leadX leadY leadZ carrier team", F, "the lead Player (Player::IsAlive, position, GetName, GetTeam)")
put("leadOffFloor leadFloorZ", F, "Map height read (GetHeightCompat, Map.h:333) and the navmesh presence (WorldPosition::isMmapLoaded); no feet probe: leadFloorZ is the height read")
put("leadResting leadCasting leadMoving leadInWater leadMoveFailed leadMoveFailReason", F, "PlayerbotAI seated meal, Unit::GetStandState, IsNonMeleeSpellCast, isMoving, IsInWater; 'last movement' value")
put("pointLiquid", F, "terrain liquid status at the point (TbCompat LiquidStatusCompat over TerrainInfo::GetLiquidStatus); an unreadable terrain refuses the point")
put("anchorPathRead anchorReachable", F, "one PathGenerator query (PathGenerator.h:119), only on the tick after a gather asked")
put("proofRead proofUp", F, "TbRunFacts.cpp CoreStepWorld::ProofAt (#1035): the open_proof row's one `entries` entry within its radius of the row's point, a spawned game object (GameObject::isSpawned) or, with flag 2048, a living creature; read only when the lead is alive on the plan's map, the point in reach and its grid loaded, or the instance's done Secret Circle on Sunken Temple (#1107)")
put("directPathCrossesPack", N, "false: the test needs the live list of uncleared packs along the path")
put("approachIncomplete approachKnown approachRead approachX approachY approachZ seen leadPathGood leadIsland", F, "one PathGenerator query toward the step point (PathGenerator.h:119/100/102); a path that cannot be read: leadPathGood=false, approachKnown=false")
put("units patrollers packResidue packNearestLeft packNearestLeftRead", F, "grid search of the step's entries, classified by the policy's own ClassifyPullRead; Creature::GetCreatureData spawnPoint, GetDefaultMovementType, GetFormation")
put("hopUnits", F, "Trinity::AnyUnfriendlyUnitInObjectRangeCheck Grids/Notifiers/GridNotifiers.h:1190 + Cell::VisitAllObjects, IsWithinLOSInMap Object.h:364, at most 4 path queries")
put("leadShotYd", F, "PullStrategy::GetRangedOpeningRange of the lead bot, on an authored stand-pull step only (fx::LeadShotYd, #942); 0 elsewhere and under 20 yd")
put("waitWalkerShotYd", F, "PullStrategy::GetRangedOpeningRange of the lead bot, on a wait_clear step only (its returning-walker pull; fx::LeadShotYd); 0 elsewhere and under 20 yd")
put("waitWalkerShotMinYd", F, "PullStrategy::GetRangedOpeningMinRange of the lead bot (a shoot pull's dead zone, 8 yd; 0 for a spell pull), on a wait_clear step only (the walker pull stays outside it); 0 elsewhere")
put("shotStandGuid", F, "no firing-stand reader: a stand request reads as none found (fx::AnswerShotStandUnread, #942)")
# ---- C yes ----
put("bossSearchRead bossSearchAlive bossSearchAliveEntry bossAliveX bossAliveY bossAliveZ bossSearchDead bossSearchUnloaded bossSearchOwnDead bossSearchCorpseGuid bossSearchCorpseX bossSearchCorpseY bossSearchCorpseZ", F, "the matched spawns of the boss entry (S5 unit rows): Map::GetCreatureBySpawnId, respawn time, Map::IsGridLoaded Map.h:281")
put("bossSearchNoSpawn bossSearchEventOff bossSearchEventId bossSearchEventName", N, "false/0: no spawn-less or game-event read (the RFC bosses are plain spawns with unit rows)")
put("lootCandsRead lootObjectAtPoint lootCands", F, "the loot row's candidate corpses (StepWorld::LootCorpses): the dead bodies of its entry within kEntrySearchYd of the point and its own unit by the plan's spawn row, each with every party member's loot view (Creature::GetLootForPlayer), and the members whose own path does not reach it; lootObjectAtPoint records a chest at the plan point so entry@point keeps precedence; the policy decides the target (DecideLootTarget)")
put("lootAheadRead lootAheadItemHeld lootAheadHolder lootAheadCarrier lootAheadTurn lootAheadReply lootAheadText lootAheadLost", F, "Run::LootAhead: TaskBags of the later loot row while a loot-ahead death is pending or active (ReadLootAheadFacts), the item in a party bag, the default carrier, the corpse's round-robin turn holder, and the loot-ahead task answer or lost order")
put("lootAheadBodyState lootAheadBodyRemainSec", F, "Parsed the marked loot-ahead body's guid each tick through the handle table and Map::GetCreature while a mark exists, with CorpseRemainSec for a dead body")
put("lootAheadPackUnits", F, "the plan unit rows near a point for the loot-ahead pack veto (TbRunFacts.cpp ReadLead): UnitsOfPlan + CheckPlanOnMap matched spawns + SpawnAliveOnMap, read while a loot-ahead death is pending or active")
put("lootAheadPackRowsRead lootAheadPackRows", F, "serializable plan unit rows near the active loot-ahead corpse or loot step target for decision capture/replay (FillLootAheadPackRows)")
put("lootMethod lootThreshold lootGroupGuid", F, "the lead bot's group: PolicyLootMethod(GetLootMethod), GetLootThreshold and GuidKeyCompat(GetGUID) (TbRunFacts.cpp ReadFacts); the policy's ffa detour binds restore to lootGroupGuid")
put("shortcutRead shortcutFor shortcutOk forwardRead forwardFor forwardPathOk forwardLos forwardHostileNear forwardHopAlive", F, "PathGenerator query and a hostile scan on the tick after the policy asked (Run::fightForwardWanted, shortcutWanted)")
# ---- C check ----
put("bossHpPct", F, "Unit::GetHealthPct of the living plan boss")
put("bossBerserk seekSiphonDosed seekSiphonUndosed", N, "false/0: Hakkar's enrage and siphon are map 309 only")
put("goodSpotCut leadStayWalkResting leadStayWalkFails stallDirectRead stallDirectClear", N, "default: the stall fallback reads (second island sign, stay-walk back-off, swim line) are not ported")
put("dpsAlive", F, "living bots that are neither tank nor healer")
# The class of everything else: skipped / never
def main():
    fields = {r["field"]: r for r in csv.DictReader(open(sys.argv[1]), delimiter="\t")}
    cls = {}
    for line in open(sys.argv[2]):
        f, decl, c, grp = line.rstrip("\n").split("\t")
        cls[f] = (decl, c, grp)
    w = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
    w.writerow(["field", "decl", "class", "status", "static_reads", "source_or_reason"])
    for name in fields:
        decl, c, grp = cls[name]
        if name in T:
            status, src = T[name]
        elif c == "D":
            status, src = "never", "no read site in DungeonRunPolicy.h"
        else:
            status, src = S, "not read by an RFC run (" + grp + "): the Facts() default stands"
        w.writerow([name, decl, c, status, fields[name]["static_reads"], src])
main()
