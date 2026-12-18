#!/usr/bin/env python3
"""Wiring pins for #351: a raid group may start a run on a raid map (AiPlayerbot.DungeonRunRaid).

The pure half is forever/src/host/run/TbRunRaidPure.h (checked by forever/tools/test_run_raid_check.cpp); this file pins where the run
start, the facts reader and the run record use it, and that nothing of the shared policy, the shared command list or the compat layer moved.

Run: python3 -m unittest forever/tools/test_run_raid_wiring.py        (or python3 forever/tools/test_run_raid_wiring.py --mutate)
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
RUN_CPP_PATH = ROOT / "forever/src/host/run/TbRun.cpp"
RUN_H_PATH = ROOT / "forever/src/host/run/TbRun.h"
FACTS_CPP_PATH = ROOT / "forever/src/host/run/TbRunFacts.cpp"
HEADER_PATH = ROOT / "forever/src/host/run/TbRunRaidPure.h"
FACTS_PURE_PATH = ROOT / "forever/src/host/run/TbRunFactsPure.h"
CHECK_CPP = ROOT / "forever/tools/test_run_raid_check.cpp"

REFUSALS = ["group-bg", "group-raid", "group-too-large", "raid-map", "mixed-faction"]


def read(path):
    return path.read_text() if path.exists() else ""


RUN_CPP = read(RUN_CPP_PATH)
RUN_H = read(RUN_H_PATH)
FACTS_CPP = read(FACTS_CPP_PATH)
HEADER = read(HEADER_PATH)
FACTS_PURE = read(FACTS_PURE_PATH)


def region(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def start_run_body(run_cpp=None):
    return region(run_cpp if run_cpp is not None else RUN_CPP, "StartOutcome StartRun(", "StartOutcome StartPlayerLedRun(")


def check_group_kind_is_wired(run_cpp=None):
    """W1: the unconditional raid refusal is gone; the knob, the pure check and its five codes are in its place, before the role commit."""
    body = start_run_body(run_cpp)
    if re.search(r'if\s*\(\s*group->isRaidGroup\(\)\s*\)\s*\n\s*return refuse\("group-raid"', body):
        raise AssertionError("StartRun still refuses every raid group before anything else looks at it")
    if "sPlayerbotAIConfig.dungeonRunRaid" not in body:
        raise AssertionError("StartRun does not read AiPlayerbot.DungeonRunRaid")
    if "raidrun::CheckGroupKind(" not in body:
        raise AssertionError("StartRun does not call the raid group-kind check")
    prepare = body.index("CommitStartRoles(leader")
    for code in REFUSALS:
        literal = 'refuse("%s"' % code
        if literal not in body:
            raise AssertionError("StartRun lost the refusal " + code)
        if body.index(literal) >= prepare:
            raise AssertionError(code + " reads only the world: it goes before the role commit")


def check_record_flag(run_cpp=None):
    """W2: the record says the run is a raid run."""
    body = start_run_body(run_cpp)
    create = body.index("Create(")
    if "rec->raid = " not in body:
        raise AssertionError("StartRun never sets RunRec::raid")
    if body.index("rec->raid = ") < create:
        raise AssertionError("RunRec::raid is set before the record exists")


def check_facts_rollup(facts_cpp=None):
    """W3: the raid roll-up follows the party one, only for a raid run."""
    body = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadParty(", "// Both objects stand on the SAME Map object")
    party = body.index("fx::RollUpParty(")
    if "fx::RollUpRaid(" not in body:
        raise AssertionError("ReadParty never rolls the raid facts up")
    rollup = body.index("fx::RollUpRaid(")
    if rollup < party:
        raise AssertionError("the raid roll-up comes before the party one: the raid floor would be overwritten")
    guard = body[party:rollup]
    if "raid" not in guard or "isRaidGroup()" not in body:
        raise AssertionError("ReadParty rolls a raid up without checking that the run is a raid run on a raid group")
    if not re.search(r"if\s*\([^)]*raid", guard):
        raise AssertionError("the raid roll-up is not guarded by a condition naming the raid flag")


def check_party_path_isolated(facts_cpp=None):
    """A party run reads no raid-only fact: the dead member's role reads are a raid run's."""
    body = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadParty(", "// Both objects stand on the SAME Map object")
    dead = body.index("if (!e.alive)")
    block = body[dead:body.index("party.push_back(e);", dead)]
    if "IsTankMember(" not in block or "PlayerbotAI::IsHeal(" not in block:
        raise AssertionError("the dead member's role reads moved: update this pin")
    if "if (raidRun)" not in block:
        raise AssertionError("a dead party member gets role reads only a raid run needs: gate them on raidRun")


def check_los_shortcut(facts_cpp=None):
    """W4: a raid tick makes no healer line-of-sight query."""
    body = facts_cpp if facts_cpp is not None else FACTS_CPP
    at = body.index("m.healerSight = ")
    line_end = body.index("\n", at)
    line = body[at:line_end]
    if "IsWithinLOSInMapCompat" not in line:
        raise AssertionError("the healer sight read moved: update this pin")
    if "raid" not in line[:line.index("IsWithinLOSInMapCompat")]:
        raise AssertionError("the healer sight read runs on a raid tick: the raid flag must short-circuit it first")


def check_record_group(run_cpp=None):
    """W5: only a raid run's record carries the group kind, so party records stay byte-identical."""
    body = region(run_cpp if run_cpp is not None else RUN_CPP, "h3::Rec RunRecord(", "h3::Rec EventRecord(")
    if body.count('out.S("group"') != 1:
        raise AssertionError("RunRecord writes the group kind %d times" % body.count('out.S("group"'))
    if not re.search(r'if\s*\(rec\.raid\)\s*\n\s*out\.S\("group", "raid"\)\.N\("members"', body):
        raise AssertionError("the group kind and the member count are not one `if (rec.raid)` statement")


def check_player_led_unchanged(run_cpp=None):
    """W6: a player-led raid run is still refused by its own check."""
    body = region(run_cpp if run_cpp is not None else RUN_CPP, "StartOutcome StartPlayerLedRun(", "StopOutcome StopRun(")
    if "obs.raid" not in body or "DecideStart(" not in body:
        raise AssertionError("StartPlayerLedRun no longer hands its group facts to the player-led policy")


def check_absent_role(facts_cpp=None):
    """W8: an absent member's raid role comes from the record's cache, which a raid tick rebuilds from the members in the world."""
    body = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadParty(", "// Both objects stand on the SAME Map object")
    absent = body.index("if (!e.present)")
    block = body[absent:body.index("party.push_back(e);", absent)]
    if "raidRoles" not in block:
        raise AssertionError("an absent member no longer gets its last known raid role: the raid's core-down test would miss it")
    if "IsTankMember(" not in body or body.count("roles[order[i]] =") < 2:
        raise AssertionError("a present member's raid role is not recorded for the ticks it is out of the world")
    if "c.rec->raidRoles = std::move(roles)" not in body:
        raise AssertionError("the raid role cache is never committed: the next tick reads nothing")


def check_start_seed_roles(run_cpp=None):
    """W12: a raid run's role cache starts full, and a member admitted mid-run is cached when it is bound."""
    text = run_cpp if run_cpp is not None else RUN_CPP
    body = start_run_body(text)
    if not re.search(r"if\s*\(rec->raid\)\s*\n\s*\{\s*\n\s*rec->raidRoles\[", body):
        raise AssertionError("the raid role cache is not seeded from the committed start, so a healer that leaves before the first read counts as no healer")
    if body.index("rec->raidRoles[") < body.index("rec->roleChanges = std::move(changes);"):
        raise AssertionError("the role cache is seeded before the start commits its roles: it would hold the roles the run replaced")
    bind = region(text, "bool BindMember(", "void ReleaseMember(")
    if "raidRoles" not in bind:
        raise AssertionError("a member admitted mid-run reaches the raid role cache only at its first fact read")


def check_party_exclusive(run_cpp=None):
    """W9: a start over a bot another live run holds is refused before anything changes."""
    body = start_run_body(run_cpp)
    prepare = body.index("CommitStartRoles(")
    if "PartyConflict(" not in body:
        raise AssertionError("StartRun takes the party without asking whether a live run holds one of its bots")
    if body.index("PartyConflict(") >= prepare:
        raise AssertionError("the live-run check reads only the world: it goes before the role commit")
    holds = region(run_cpp if run_cpp is not None else RUN_CPP, "void LiveHolds(", "void OnBotLogout(")
    for token in ("other->leader", "other->bound", "other->roleChanges"):
        if token not in holds:
            raise AssertionError("the live-run check ignores " + token + ": a bot it holds could be taken")
    if "already-running" not in body[body.index("PartyConflict("):prepare]:
        raise AssertionError("a party a live run holds is not refused with already-running")


def check_left_role_restored(run_cpp=None):
    """W10: a member that left the party gets its temporary role back at once."""
    body = region(run_cpp if run_cpp is not None else RUN_CPP, "void SyncBinding(", "void BaselineOrders(")
    at = body.index("for (ObjectGuid guid : left)")
    block = body[at:body.index("}", body.index("ReleaseMember(rec, guid);", at))]
    if "RetireStartRole(" not in block:
        raise AssertionError("a member that left the party keeps the run's temporary role")
    retire = region(run_cpp if run_cpp is not None else RUN_CPP, "void RetireStartRole(", "void LogRunTank(")
    if "RestoreRoleChange(" not in retire or "rec.roleChanges.erase(" not in retire:
        raise AssertionError("RetireStartRole must put the role back and drop the change")


def check_combat_budget(facts_cpp=None):
    """W11: the combat read is bounded by visits, resolves members without a roster scan, and a cut read is incomplete."""
    body = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadEngaged(Ctx& c, Facts& f)", "// ---- the guard reads")
    if "fx::CombatBudget" not in body or "budget.Complete()" not in body:
        raise AssertionError("the fight read visits every attacker set and combat reference: its budget is gone")
    if "budget.Take()" not in body:
        raise AssertionError("the fight read spends no visit on the candidates it walks")
    members = body[body.index("for (MemberFact& m : f.members)"):]
    if re.search(r"for\s*\(\s*Player\s*\*\s*\w+\s*:\s*c\.bots\s*\)", members):
        raise AssertionError("each fighting member scans the roster again: resolve its bot once")
    # A filtered candidate spends its visit too: a suppressed PvE reference and a member's filtered attacker cannot be walked for free.
    refs = body[body.index("GetPvECombatRefs()"):]
    if refs.index("budget.Take()") > refs.index("IsSuppressedFor(bot)"):
        raise AssertionError("a suppressed PvE reference is filtered before the budget charges it")
    if "m.engagedRead = read" not in members or "budgetOut" not in members:
        raise AssertionError("a member's list cut by the budget or the cap still reads as read: the member drops need every unit")
    # The member attacker count and the guard's reach walk are bounded the same way.
    party = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadParty(", "// Both objects stand on the SAME Map object")
    if "looked >= fx::kMaxListed" not in party:
        raise AssertionError("the member's attacker count walks its whole attacker set and the pack")
    guard = region(facts_cpp if facts_cpp is not None else FACTS_CPP, "void ReadGuard(", "// ---- ")
    if "fx::CombatBudget" not in guard[guard.index("if (target)"):]:
        raise AssertionError("the guard's reach walk over every member's attacker set is unbounded")


def check_boundaries():
    """W7: no compat file, no shared policy file, no DB query in the files this change touches."""
    def git(*args):
        return subprocess.run(["git", *args], cwd=str(ROOT), capture_output=True, text=True)

    if git("rev-parse", "--verify", "--quiet", "tbf/dev").returncode != 0:
        return "tbf/dev is not a ref here"
    # The branch's own change, not every commit tbf/dev took since it forked: the merge base is what the review reads.
    base = git("merge-base", "tbf/dev", "HEAD")
    if base.returncode != 0 or not base.stdout.strip():
        return "no merge base with tbf/dev"
    names = set()
    for args in (("diff", "--name-only", base.stdout.strip()), ("ls-files", "--others", "--exclude-standard")):
        out = git(*args)
        if out.returncode != 0:
            raise AssertionError("git %s failed: %s" % (" ".join(args), out.stderr.strip()))
        names.update(line.strip() for line in out.stdout.splitlines() if line.strip())
    # A port deletes its row from the closed table (UnportedFeatures.h), so that one shared file is meant to change.
    # The boss-tactics rules are the ported five-man mechanics themselves, so their policy file changes with a row kind.
    # The formation slot walk is the formation feature's own engine code: its
    # policy, shapes, trigger and action change with it. The pull-hold feature
    # owns its bot-side edits the same way: the run-hold flag and the movement
    # setter, the pull window's puller, the two pull files, and the tank/skull
    # target policies it gave their add ranking.
    # The paladin pull is the paladin kit's own strategy: its context registration and the strategy file change with it.
    # The run leader's step machine is the run feature's own engine code: a run
    # fix changes it with its policy test and its documentation; a rule of its
    # gates changes inside it. The plan format's step kinds and flags live in
    # DungeonPlanPolicy.h, which the run's loader reads and no other feature
    # touches, so a new plan flag changes it the same way. Its decision capture
    # header is generated from those structs (tools/gen_decision_capture.py), so a
    # policy field changes it too. The runner finish is the bot AI's own policy: a
    # runner's chase is bounded where its movement is decided, so it changes with
    # its policy, its value glue and the fight anchor.
    # The swim mode of a map (TBF #1032): the plan loader's one query, ai::DungeonRunSwimOn, beside the plan table it reads.
    # The breath watch's order has to reach a bot the stealth, prowl and wait-for-attack multipliers hold back, so their
    # three allow-lists change with it (one action name each); nothing else in those files belongs to the run.
    settled = {"ai/playerbot/DungeonPlanMgr.cpp", "ai/playerbot/DungeonPlanMgr.h",
               "ai/playerbot/strategy/generic/PullStrategy.cpp", "ai/playerbot/strategy/generic/PullStrategy.h",
               "ai/playerbot/strategy/rogue/RogueStrategy.cpp", "ai/playerbot/strategy/druid/DpsFeralDruidStrategy.cpp",
               "ai/playerbot/strategy/generic/CombatStrategy.cpp",
               "ai/playerbot/UnportedFeatures.h", "ai/playerbot/BossTacticsFiveManPolicy.h",
               "runtime/DungeonRunPolicy.h", "ai/playerbot/DungeonPlanPolicy.h", "runtime/DecisionCaptureFields.gen.h",
               "ai/playerbot/policy/combat/RunnerFinishPolicy.h",
               "ai/playerbot/FormationStationPolicy.h", "ai/playerbot/policy/group/LineTargetPolicy.h",
               "ai/playerbot/strategy/actions/FollowActions.cpp", "ai/playerbot/strategy/triggers/RangeTriggers.h",
               "ai/playerbot/strategy/values/Formations.cpp", "ai/playerbot/strategy/values/LastMovementValue.h",
               # The swim rules are a shared movement feature: its policy, the core movement/path glue, the
               # run policy and the plan flags change with it.
               "ai/playerbot/DungeonPlanPolicy.h", "ai/playerbot/SwimPathPolicy.h",
               "ai/playerbot/policy/move/BotSwimPolicy.h", "ai/playerbot/WorldPosition.cpp",
               "ai/playerbot/WorldPosition.h", # the lowered-point mark the move dispatch reads
               "ai/playerbot/strategy/actions/MovementActions.cpp", "ai/playerbot/strategy/actions/MovementActions.h",
               "ai/playerbot/strategy/actions/PositionAction.cpp", "runtime/StayArrivalPolicy.h",   # #1037: no stay walk during an opening cast
               # The turn smoothing rules are a shared movement feature: its policy changes with it.
               "ai/playerbot/policy/move/PathTurnSmoothingPolicy.h",
               "ai/playerbot/strategy/PassiveMultiplier.cpp",   # the watchdog runs for a passive bot too
               # The breath watchdog's keys: the trigger header and the action/trigger contexts that register them.
               "ai/playerbot/strategy/triggers/DungeonTriggers.h", "ai/playerbot/strategy/triggers/TriggerContext.h",
               "ai/playerbot/strategy/actions/ActionContext.h",
               # A revived member's rescue asks the boss tactics whether they own the bot's movement before it moves it:
               # that query lives beside the owner state, so the stand header changes with it.
               "ai/playerbot/BossTacticsStand.h",
               # The water rescue's own rule (the 5 yd / 30 s clock and its gates): its policy changes with that feature.
               "ai/playerbot/policy/dungeon/ReviveWaterPolicy.h",
               "ai/playerbot/strategy/paladin/PaladinAiObjectContext.cpp", "ai/playerbot/strategy/paladin/PaladinPullStrategy.cpp",
               "ai/playerbot/strategy/paladin/PaladinPullStrategy.h",
               # The between-runs vendor is that feature's own code: its gear and loot-roll policies, the quest-log
               # keep policies its sale consults, the usage verdict that answers them, the sell and loot-roll actions,
               # the maintenance strategy and the triggers it registers change with it.
               "ai/playerbot/policy/gear/BetweenRunsVendorPolicy.h", "ai/playerbot/policy/loot/LootRollPolicy.h",
               "ai/playerbot/policy/loot/QuestLogKeepPolicy.h", "ai/playerbot/policy/loot/QuestSourceItemPolicy.h",
               "ai/playerbot/policy/loot/QuestStockPassPolicy.h",
               "ai/playerbot/strategy/values/ItemUsageValue.cpp", "ai/playerbot/strategy/values/ItemUsageValue.h",
               "ai/playerbot/strategy/actions/LootRollAction.cpp", "ai/playerbot/strategy/actions/LootRollAction.h",
               "ai/playerbot/strategy/actions/SellAction.cpp", "ai/playerbot/strategy/actions/SellAction.h",
               "ai/playerbot/strategy/generic/MaintenanceStrategy.cpp",
               "ai/playerbot/strategy/triggers/GenericTriggers.cpp", "ai/playerbot/strategy/triggers/GenericTriggers.h",
               # The pull's healer gate is the run leader's own policy and its keys are read by the run glue: the shared
               # run policy, the shared config registry and the decision schema generated from their fields are that
               # feature's engine code.
               "ai/playerbot/PlayerbotAIConfig.h", "ai/playerbot/PlayerbotAIConfig.cpp",
               "ai/playerbot/MovementModePolicy.h", "ai/playerbot/PullJoinWindowPolicy.h",
               "ai/playerbot/PlayerbotAI.cpp", "ai/playerbot/PlayerbotAI.h",
               "ai/playerbot/strategy/actions/PullActions.cpp", "ai/playerbot/strategy/triggers/PullTriggers.cpp",
               # A pack's summoned proximity mine (Gnomeregan's Dark Iron Land Mine, #1080) is an avoid-aoe hazard: its table
               # and rules, the trigger list that names it and the stand-pull leash's walk check change with it.
               "ai/playerbot/AvoidAoePolicy.h", "ai/playerbot/strategy/values/PossibleTargetsValue.cpp",
               "ai/playerbot/strategy/actions/ReachTargetActions.cpp",
               # Copying the player's jumps and the catch-up (issue #956) are the follow's own feature: the trail policy that
               # holds the per-bot state and the gates, and Karrz's two ported rule headers, change with it.
               "ai/playerbot/FollowTrailPolicy.h", "ai/playerbot/strategy/actions/FollowActions.h", "ai/playerbot/policy/move/OwnerTrailPolicy.h",
               "ai/playerbot/policy/move/OwnerCatchUpPolicy.h",
               "ai/playerbot/policy/combat/AttackerOfNonTankPolicy.h", "ai/playerbot/policy/combat/DpsTargetPolicy.h",
               "ai/playerbot/strategy/values/DpsTargetValue.cpp", "ai/playerbot/strategy/values/TankTargetValue.cpp",
               # A live run's crew is its own engine case: the master-target value (the follow target a bound bot
               # takes) and the navmesh rescue's landing choice read the run's lead, and the engine-side query
               # header carries that one question.
               "ai/playerbot/strategy/values/MasterTargetValue.h", "ai/playerbot/strategy/actions/MovementActions.cpp",
               # The escort guard is the run leader's own code in the tank kit: its taunt value reads the run's NPC
               # (BotCommands::RunEscortNpc), and the question the AI asks the host lives beside the other run questions.
               "ai/playerbot/strategy/values/AttackerOfNonTankTargetValue.cpp", "runtime/CommandedGroupQuery.h",
               # The bot-only battleground seeder is the battleground feature's own code: the queue policy and the
               # join/leave policy change with it.
               "ai/playerbot/policy/bg/BgJoinLeavePolicy.h", "ai/playerbot/policy/bg/BgQueuePolicy.h",
               # The battleground objective play is that feature's own code: its Warsong Gulch and Arathi Basin policies,
               # the id and distance tables the three battleground rounds share, the shared move gate, and the reach stop
               # that lets a flag carrier's walk survive the fight.
               "ai/playerbot/policy/bg/AbObjectivePolicy.h", "ai/playerbot/policy/bg/WsgObjectivePolicy.h",
               "ai/playerbot/policy/bg/BgIds.h", "ai/playerbot/policy/bg/BgLimits.h",
               "ai/playerbot/policy/bg/BgObjectiveMove.h", "ai/playerbot/strategy/actions/ReachTargetActions.h",
               # The pull window's queued safe-distance walk rechecks the hold inside the wait action that would dispatch it,
               # so that action changes with the window.
               "ai/playerbot/strategy/actions/WaitForAttackAction.cpp",
               # The window's exemption is the wait multiplier, which lives in the combat strategy beside ShouldWait.
               "ai/playerbot/strategy/generic/CombatStrategy.cpp",
               # The stand-pull leash and the fight tether (#945/#1049) are that feature's own engine code: its leash and tether
               # policies, the run-to-AI bridge, the reach that asks them, the ranged approach whose firing point the bound
               # constrains, and the hunter's kite landing behind the bound.
               "ai/playerbot/policy/combat/FightTetherPolicy.h", "ai/playerbot/policy/combat/StandPullLeashPolicy.h",
               "ai/playerbot/policy/combat/RangedApproachPolicy.h",
               "ai/playerbot/FightTetherGlue.h",
               "ai/playerbot/strategy/hunter/HunterActions.cpp",
               # #1065: the paladin protection action and its victim-escape word are renamed to the Forever spell name
               # (one-word edits; the paladin action file and the Hire intro comment are touched by the same rename).
               "ai/playerbot/VictimEscapePolicy.h", "ai/playerbot/strategy/paladin/PaladinActions.h",
               "runtime/policy/hire/HireIntroPolicy.h",
               # #1082: the Blessing of Protection target choice (the pure rule, its standalone test is tools/test_bop_target_policy.cpp)
               "ai/playerbot/policy/class/BopTargetPolicy.h",
               # #1082 round 3: the shared Blessing of Protection value and trigger, and the three paladin rows that pair them.
               "ai/playerbot/strategy/values/PartyMemberToHeal.cpp", "ai/playerbot/strategy/values/PartyMemberToHeal.h",
               "ai/playerbot/strategy/values/ValueContext.h", "ai/playerbot/strategy/triggers/GenericTriggers.h",
               "ai/playerbot/strategy/triggers/TriggerContext.h", "ai/playerbot/strategy/paladin/GenericPaladinStrategy.cpp",
               "ai/playerbot/strategy/paladin/PaladinStrategy.cpp", "ai/playerbot/strategy/paladin/HolyPaladinStrategy.cpp",
               # #1082 round 4: the one tank predicate and the encounter-veto function both Blessing of Protection paths call.
               "ai/playerbot/strategy/actions/VictimEscapeActions.h",
               # #1075: the Turtle-only removals (raid registrations, the dead map row, the mount and
               # race rows) and the isolated-zone config list; these files hold no run policy.
               "ai/playerbot/MagmaHazardPolicy.h", "ai/playerbot/PlayerbotFactory.h",
               "ai/playerbot/TravelNode.cpp", "ai/playerbot/policy/travel/MountShopPolicy.h",
               "ai/playerbot/strategy/StrategyContext.h",
               "ai/playerbot/strategy/triggers/EmeraldSanctumDungeonTriggers.h",
               "runtime/BotNameData.h", "runtime/BotNames.h", "runtime/RemoteCommanderPolicy.h",
               # The post-revive rescue's own destination rule: a rescue fix changes it with its policy test and its
               # wiring pin, and no run path reads it.
               "ai/playerbot/policy/death/RelocationPolicy.h",
               # #1073: the quest filter policy is the quest AI's own rule set: its eligibility, deny and spawn-gate
               # rules change with the quest behaviour that reads them.
               "ai/playerbot/policy/quest/QuestFilterPolicy.h",
               # #1074: grind deny list + open-world levelling food
               "ai/playerbot/GrindSpotPolicy.h", "ai/playerbot/TravelMgr.cpp",
               "ai/playerbot/policy/raid/RaidConsumablePolicy.h", "ai/playerbot/policy/world/FreeGrindPolicy.h",
               "ai/playerbot/strategy/actions/RaidConsumableAction.cpp",
               "ai/playerbot/strategy/triggers/RaidConsumableTrigger.h",
               "ai/playerbot/strategy/values/GrindTargetValue.cpp",
               # The combat kit's spec tab is the factory's own resolution: the role/spec feature reads it there (a forced
               # non-tank role disarms a protection tab), so that factory header changes with it.
               "ai/playerbot/AiFactory.h",
               # #1119: the reflect guard's enemy test and the mage wand row's immune probe (the pure
               # WandForUnusableNuke rule and its tools test) hold no run path.
               "ai/playerbot/PlayerbotAISpells.cpp", "ai/playerbot/WandPolicy.h",
               "ai/playerbot/strategy/mage/MageTriggers.cpp",
               # #210: the warlock kit's own rows, its curse-order helper, the shared class choice
               # policy that names the curses, and the curse slot rule: a class port changes these
               # with its rows, and no run path reads them.
               "ai/playerbot/strategy/generic/ClassChoicePolicy.h",
               "ai/playerbot/strategy/warlock/DestructionWarlockStrategy.cpp",
               "ai/playerbot/strategy/warlock/WarlockActions.h",
               "ai/playerbot/strategy/warlock/WarlockAiObjectContext.cpp",
               "ai/playerbot/strategy/warlock/WarlockCurseOrder.h",
               "ai/playerbot/strategy/warlock/WarlockStrategy.cpp",
               "ai/playerbot/strategy/warlock/WarlockTriggers.cpp",
               "ai/playerbot/strategy/warlock/WarlockTriggers.h",
               "runtime/policy/class/WarlockCurseSlotPolicy.h",
               # The run leader's quest row is checked against the plan data the run uses (its NPC, vendor, item
               # and door), so the shared plan-data check grows that row's case with it.
               "ai/playerbot/DungeonPlanDataCheck.h",
               # Files the merged dev tree changed (the merge base of this batch predates them).
               "ai/playerbot/PullAggroEstimatePolicy.h", "ai/playerbot/SurvivePolicy.h",
               "ai/playerbot/strategy/Action.h", "ai/playerbot/strategy/Engine.cpp", "ai/playerbot/strategy/Engine.h",
               "ai/playerbot/strategy/Queue.cpp", "ai/playerbot/strategy/Queue.h",
               "ai/playerbot/strategy/QueueProvenance.h",
               "runtime/DecisionCaptureCodec.h", "runtime/DecisionCaptureRecorder.h",
               "runtime/DungeonRunTuning.h", "runtime/PlayerLedPolicy.h",
               # The merged dev tree's lift, travel and teleport work (the base predates those branches).
               "ai/playerbot/RouteReplayPolicy.h", "ai/playerbot/TravelMgr.h",
               "ai/playerbot/policy/move/TeleportTaxiCleanupPolicy.h",
               "ai/playerbot/policy/travel/MesaLiftPolicy.h", "ai/playerbot/policy/travel/TbTravelPolicy.h",
               "ai/playerbot/strategy/actions/ChooseRpgTargetAction.cpp",
               "ai/playerbot/strategy/actions/ChooseTargetActions.cpp",
               "ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp",
               "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp",
               "ai/playerbot/strategy/actions/MoveToTravelTargetAction.h",
               "ai/playerbot/strategy/actions/StayActions.cpp", "ai/playerbot/strategy/actions/UnstuckAction.cpp",
               "ai/playerbot/strategy/generic/FollowMasterStrategy.cpp",
               "ai/playerbot/strategy/generic/FollowMasterStrategy.h",
               "ai/playerbot/strategy/generic/TravelStrategy.cpp", "ai/playerbot/strategy/generic/TravelStrategy.h",
               "ai/playerbot/strategy/values/TargetValue.cpp",
               "ai/playerbot/strategy/values/TravelValues.cpp", "ai/playerbot/strategy/values/TravelValues.h",
               # The class kits' own rows: the conjure rank pick (its policy and the cast that reads it) and
               # Nature's Swiftness, which the druid and the shaman kits each declare.
               "ai/playerbot/policy/item/ConjureYieldPolicy.h",
               "ai/playerbot/strategy/actions/GenericActions.h", "ai/playerbot/strategy/actions/GenericSpellActions.cpp",
               "ai/playerbot/strategy/druid/DruidActions.h", "ai/playerbot/strategy/shaman/ShamanActions.h",
               # The run leader's split-build API header and the declarations generated from its body.
               "runtime/DungeonRunApi.h", "runtime/DungeonRunApi.gen.h"}

    # TbTravelNodeHelpers.h already held its core travel query before #1075; the removal
    # only deletes the unused high-elf compat, so only added lines are checked.
    # TbPlanCommands.cpp: the plan verb's own two reads (`CountPlanRows`, `ReadPlanSource`) already
    # escaped their plan name with the world pool before this boundary rule and go through the
    # TbSqlNames guard; `.tb plan reload`'s body moved into the one shared function `.tb run replan`
    # also calls, so the file is edited without touching those reads. Only added lines are checked,
    # so a new direct database touch in it still fails.
    DIFF_ONLY_DB_HOST_FILES = {"forever/src/host/TbUnported.h", "forever/src/host/TbTravelNodeHelpers.h",
                               "forever/src/host/run/TbPlanCommands.cpp"}

    def perf_guard_only(name, base_sha):
        """True when the shared file's change is only perf-guard instrumentation and its config read."""
        diff = git("diff", "--unified=0", base_sha, "--", name)
        if diff.returncode != 0:
            return False
        # Instrumentation, its include, and exactly one config read: the key this lever adds. Any other
        # config.GetIntDefault line is a real engine change and must still fail the boundary.
        allowed = ("TbPerfGuard", "perfguard::", "SetFarTeleportAcksPerPass",
                   'config.GetIntDefault("AiPlayerbot.FarTeleportAcksPerPass"')
        for line in diff.stdout.splitlines():
            if line.startswith("-") and not line.startswith("---"):
                if line[1:].strip():
                    return False
                continue
            if not line.startswith("+") or line.startswith("+++"):
                continue
            text = line[1:].strip()
            if not text or text.startswith("//"):
                continue
            if not any(token in text for token in allowed):
                return False
        return True
    for name in sorted(names):
        if name.startswith("forever/src/compat/"):
            raise AssertionError("a compat file changed: " + name)
        if name.startswith(("runtime/", "ai/", "commands/")) and name not in settled:
            # The perf guard is cross-cutting instrumentation: its include, its config read and one step scope may
            # enter a shared engine file, because the step has to name the work inside it. Any other edit still
            # fails the boundary.
            if name in ("ai/playerbot/PlayerbotAI.cpp", "ai/playerbot/PlayerbotAIConfig.cpp") \
                    and perf_guard_only(name, base.stdout.strip()):
                continue
            raise AssertionError("a shared file changed: " + name)
    for name in sorted(names):
        if not name.startswith("forever/src/host/"):
            continue
        text = read(ROOT / name)
        if name in DIFF_ONLY_DB_HOST_FILES:
            # A compat header that already calls the core's database API (ForeverCore compat layer, not this branch's code):
            # only the lines this branch ADDS are checked, so an unrelated edit there is not a database touch.
            added = git("diff", "--unified=0", base.stdout.strip(), "--", name).stdout
            text = "\n".join(l[1:] for l in added.splitlines() if l.startswith("+") and not l.startswith("+++"))
        # A host file may pass the core's database connection strings to a child program; naming those config keys is
        # not a database touch, so they do not count as one.
        code = re.sub(r'"(?:Character|World)Database(?:\.Info|Info)"', '""', text)
        # A host file reaches the world only through the module's schema guard: TbSqlNames::Query for a read and
        # TbWorldWrite's ExecuteIfSchema for the one guarded write. The characters DB goes through its own guard
        # (TbCharStore), whose stores are the only host code that also commits a direct CharacterDatabase transaction:
        # the async item-durability commit. tools/test_forever_no_direct_queries.py counts every raw pool call
        # repo-wide; these tokens keep the other host files off the database entirely. The travel module's read is the
        # compat guarded read (WorldQueryCompat, host/TbWorldQueryHelpers.h): it answers no rows for a missing table
        # instead of aborting, so the files that call it are on the guarded path too.
        if "WorldDatabase" in code:
            raise AssertionError("%s reads the database directly (WorldDatabase)" % name)
        if "CharacterDatabase" in code and "host/TbCharStore.h" not in code:
            raise AssertionError("%s reads the database directly (CharacterDatabase)" % name)
        if "QueryResult" in code and "host/TbSqlNames.h" not in code and "host/TbCharStore.h" not in code \
                and "WorldQueryCompat" not in code:
            raise AssertionError("%s reads a query result without the schema guard" % name)
    return None


def _compiler():
    return shutil.which("g++") or shutil.which("c++")


def check_pure(header_text=None):
    gxx = _compiler()
    if not gxx:
        return "no C++ compiler"
    with tempfile.TemporaryDirectory() as tmp:
        args = [gxx, "-std=c++17", "-O1", "-Wall", "-Wextra"]
        if header_text is not None:
            shadow = pathlib.Path(tmp) / "forever/src/host/run"
            shadow.mkdir(parents=True)
            (shadow / "TbRunRaidPure.h").write_text(header_text)
            args += ["-I", tmp]
        args += ["-I", str(ROOT), str(CHECK_CPP), "-o", str(pathlib.Path(tmp) / "test_run_raid_check")]
        build = subprocess.run(args, capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError("test_run_raid_check.cpp does not compile:\n" + build.stderr[-3000:])
        run = subprocess.run([str(pathlib.Path(tmp) / "test_run_raid_check")], capture_output=True, text=True)
        if run.returncode != 0 or "RESULT: PASS" not in run.stdout:
            raise AssertionError("the raid run check failed:\n" + run.stdout + run.stderr)
    return None


def check_pure_facts(header_text=None):
    gxx = _compiler()
    if not gxx:
        return "no C++ compiler"
    with tempfile.TemporaryDirectory() as tmp:
        args = [gxx, "-std=c++17", "-O1", "-Wall", "-Wextra"]
        if header_text is not None:
            shadow = pathlib.Path(tmp) / "forever/src/host/run"
            shadow.mkdir(parents=True)
            (shadow / "TbRunFactsPure.h").write_text(header_text)
            args += ["-I", tmp]
        args += ["-I", str(ROOT), str(CHECK_CPP), "-o", str(pathlib.Path(tmp) / "test_run_raid_check_facts")]
        build = subprocess.run(args, capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError("test_run_raid_check.cpp does not compile against the facts header:\n" + build.stderr[-3000:])
        run = subprocess.run([str(pathlib.Path(tmp) / "test_run_raid_check_facts")], capture_output=True, text=True)
        if run.returncode != 0 or "RESULT: PASS" not in run.stdout:
            raise AssertionError("the fight read check failed:\n" + run.stdout + run.stderr)
    return None


class RaidStart(unittest.TestCase):
    def test_group_kind_check_is_wired(self):
        check_group_kind_is_wired()

    def test_record_flag(self):
        check_record_flag()

    def test_record_group_kind(self):
        check_record_group()

    def test_player_led_unchanged(self):
        check_player_led_unchanged()

    def test_party_a_live_run_holds_is_refused(self):
        check_party_exclusive()

    def test_a_member_that_left_gets_its_role_back(self):
        check_left_role_restored()

    def test_raid_role_cache_starts_full(self):
        check_start_seed_roles()


class RaidFacts(unittest.TestCase):
    def test_raid_rollup_after_the_party_one(self):
        check_facts_rollup()

    def test_no_los_query_on_a_raid_tick(self):
        check_los_shortcut()

    def test_party_path_reads_no_raid_fact(self):
        check_party_path_isolated()

    def test_absent_member_keeps_its_role(self):
        check_absent_role()

    def test_combat_read_is_bounded(self):
        check_combat_budget()


class Boundaries(unittest.TestCase):
    def test_no_compat_policy_or_database_touch(self):
        skipped = check_boundaries()
        if skipped:
            self.skipTest(skipped)


class PureCheck(unittest.TestCase):
    def test_pure_check_runs(self):
        skipped = check_pure()
        if skipped:
            self.skipTest(skipped)

    def test_header_is_pure(self):
        for core in ("Player.h", "ObjectGuid.h", "Define.h", "Group.h", "Map.h", "compat/"):
            if core in HEADER:
                raise AssertionError("the raid group-kind header carries " + core)
        if "namespace raidrun" not in HEADER:
            raise AssertionError("the raid group-kind check lives in namespace raidrun")


if __name__ == "__main__":
    if "--mutate" in sys.argv:
        def swap_conditions(header):
            a, b = "if (o.isBg)", "if (o.isRaid && !o.knobOn)"
            return header.replace(a, "\x00").replace(b, a).replace("\x00", b)

        mutations = [
            ("knob-ignored", lambda: check_pure(HEADER.replace("!o.knobOn", "false"))),
            ("no-raid-rollup", lambda: check_facts_rollup(FACTS_CPP.replace("fx::RollUpRaid(", "fx::RollUpRaidDisabled("))),
            ("no-los-shortcut", lambda: check_los_shortcut(re.sub(r"raidRun \|\| ", "", FACTS_CPP, count=1))),
            ("bg-after-raid", lambda: check_pure(swap_conditions(HEADER))),
            ("dead-party-roles", lambda: check_party_path_isolated(
                re.sub(r"\n\s*if \(raidRun\)\n\s*\{\n", "\n", FACTS_CPP, count=1))),
            ("absent-role-dropped", lambda: check_absent_role(FACTS_CPP.replace("c.rec->raidRoles = std::move(roles);", ""))),
            ("no-start-role-seed", lambda: check_start_seed_roles(RUN_CPP.replace("rec->raidRoles[leader->GetGUID()]", "", 1))),
            ("no-bind-role-cache", lambda: check_start_seed_roles(RUN_CPP.replace(
                "rec.raidRoles[guid] = RunRec::RaidRole{ IsTankMember(bot), PlayerbotAI::IsHeal(bot) };", ""))),
            ("no-party-conflict", lambda: check_party_exclusive(RUN_CPP.replace("PartyConflict(", "PartyConflictDisabled("))),
            ("left-keeps-role", lambda: check_left_role_restored(RUN_CPP.replace('RetireStartRole(rec, guid, "left the party");', ""))),
            ("unbounded-combat", lambda: check_combat_budget(FACTS_CPP.replace("budget.Take()", "true"))),
            ("cut-read-claims-read", lambda: check_pure_facts(FACTS_PURE.replace("f.engagedRead = full;", "f.engagedRead = true;"))),
            ("member-list-always-read", lambda: check_combat_budget(FACTS_CPP.replace("m.engagedRead = read;", "m.engagedRead = true;"))),
            ("filtered-ref-free", lambda: check_combat_budget(re.sub(
                r"if \(!budget\.Take\(\)\)\s*\{\s*ok = false;\s*break;\s*\}\s*if \(ref\.second && ref\.second->IsSuppressedFor\(bot\)\)",
                "if (ref.second && ref.second->IsSuppressedFor(bot))", FACTS_CPP, count=1))),
            ("unbounded-count", lambda: check_combat_budget(FACTS_CPP.replace("if (looked >= fx::kMaxListed)", "if (false)"))),
            ("unbounded-guard", lambda: check_combat_budget(FACTS_CPP.replace(
                "fx::CombatBudget budget;\n            for (Player* bot : c.bots)", "for (Player* bot : c.bots)"))),
        ]
        missed = 0
        for name, run in mutations:
            try:
                run()
            except AssertionError:
                print("mutate caught: " + name)
            else:
                print("MUTATE MISSED: " + name)
                missed += 1
        sys.exit(1 if missed else 0)
    unittest.main()
