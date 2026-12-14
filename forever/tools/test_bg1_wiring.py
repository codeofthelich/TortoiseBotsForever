"""Wiring pins for round BG1 (BATTLEGROUNDS-SPEC.md): the queue, the join, the leave and the death of a bot in a battleground.

The core calls cannot run without a server, so these pin them in the source; each assertion fails on the code before BG1.

  1 the module queues only through WorldSession::JoinBattlegroundQueue (never BattlegroundQueue::AddGroup or a queue structure)
  2 an invitation is answered only through HandleBattleFieldPortOpcode (no direct SetBattlegroundId / SendToBattleground)
  3 the three LeaveBattleground calls carry D5's Deserter flag (match over: plain; Bg.MaxMinutes and a bound bot's absent
    human: true, true) and there are no others
  4 no float literal in forever/src/host/bg/ or policy/bg/ except the named constants of BgLimits.h (positions come from the core)
  5 every id in BgIds.h is in the pinned core text it cites (skipped when no core checkout can be read)
  6 Bg.Enable = 0 does no hook work: every hook and the tick return first, and the code default is the template's 1
  7 every `TortoiseBots.Bg.*` code fallback equals the value in forever/conf/tortoisebots.conf.dist
  8 slice_gen_context.py --check is clean (the BG actions are not registered by editing the generated file)
  9 no file under the core's src/ is in the diff (needs the base ref; skipped when git cannot answer)
 10 (BG1 only: the BG2 PvP files stayed out of every slice list. BG2 put them in SLICE-W4.txt; test_bg2_wiring.py pins them there.)
 11 the pool holds a session only for a bot inside a match, never for one waiting in a queue (TbPoolScheduler passes inBg)
 12 W1's ghost rescue is off inside a battleground (TbBotMgr)
 13 the core's creation hook is vetoed until the fill reaches the target, and a bot-only creation stays off (BgVetoCreate)
 14 a queue bucket is re-evaluated every fill, so bots still waiting follow the human into his instance
 15 a module-queued bot leaves a bucket with no human and times out (BgQueuedDrop)
 16 a candidate is checked against the demand bracket, never its own level bracket
 17 the caps count every bot the module holds (queued, invited, inside) once per match: a running match by its instance, a
    queued reservation by its bucket, a leftover entry whose humans are already inside reserves nothing, and only the fill's own
    bucket (or a running bot-only bucket the seeder tops up, ownBucketRunning) is exempt (BgCapsOfTracks, ownBucketCounted); an
    invitation re-checks Bg.MaxBots only, never the instance cap (BgAcceptCapsOver)
 18 a bound bot enters only after its human has entered the instance, leaves after the master grace (BgMasterLeave), and follows
    the human out of the queue when the human cancels, logs out, unbinds it or went into another battleground (BgBoundQueueHeld,
    BgHumanInTrackMatch)
 19 a map turns off when a spawn is missing (offWhy is a std::string, checked with empty())
 20 release and spirit-healer waits read the core's own state, not a cached flag: a bot queues only at an area spirit
    healer of its own team (the core's wave never assists the other team), the wait clock starts on the core's stored GUID,
    and the host completes a wave the core did not deliver only after the core's own 30 s interval; a ghost no usable
    guide serves gets the same spirit heal at its graveyard after that interval (BgHealerPolicy)
 21 a bot mid-teleport keeps its track (only a real logout erases it)
 22 an invitation is answered on human presence: a free bot needs a human inside its instance and a bound bot its own
    human, declined at the core's window (BgHumanEntryInviteAnswer) — an invited human is not presence. A bot the autonomous
    seeder queued is its own demand and accepts its bot-only match without a human
 23 a queue entry never keeps a bound bot online after its master's grace (TbBotMgr holds only a running match)
 24 a bound bot queued before the module looked is picked up and follows its human (TrackQueuedBots)
 25 a human's join only touches maps the round manages (Bg.Enable stays inert for AV and random queues)
 26 R1: the Alterac Valley ids are the core's (map 30, list 1, the nine banner entries of the SQL, 300000 + node*10, the two
     generals, the two scores, 15 nodes), and the node decode is the core's own (AvNodeOfSpawnGroup)
 27 R1: av is a map only when Bg.Maps lists it (the default does not), the AV bucket target never fills below the template's
     own minimum (BgSideMin), and the AV points come from the core's spawn store: fewer than 15 nodes or a missing general
     turns the map off
 28 R1: a bucket is filled only when both sides can reach the core's own minimum with the uninvited queue and the pool offers
     (BgBucketCanMatch); a bucket that lost that capacity releases its own waiting bots instead of holding them for a match that
     cannot start
 29 R1: dropping a map from Bg.Maps on `.reload config` drains its tracked queue entries through the core's own calls (a waiting
     bot leaves by RemovePlayer + RemoveBattlegroundQueueId, an invited one declines), and a bot inside the dropped map's own match
     keeps it
 30 R2: the fill also pays the shared Bg.MaxBots cap. Both sides' shortfall to the core minimum must fit the bots the cap still
     allows (BgPlanFill, counted against the uninvited queue), and the margin is queued only after them; a bucket that does not fit
     releases its bots with the reason and the pass re-reads the cap without them
 31 R2: the reload drain goes by the bot's own queue slots and the core's queue record, not by the single map its track kept: a
     bot a human queued for the dropped map and then for another leaves the dropped entry (declining an invitation) and keeps the
     other queue
 32 R3: a cap lowered under reservations already made is charged to the bucket holding them (BgChargeBucket): below the map's
     minimum the whole queue goes, above it only the margin over each side's minimum, side by side. The reload drain keeps only
     the slot of the match a bot is inside (BgDrainKeepsActiveMatch), so a bot playing another map loses the dropped map's entry

BG_MUTATE=1 runs the same checks against mutated text and expects each to fail.
"""
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOST = ROOT / "forever/src/host/bg"
POLICY = ROOT / "ai/playerbot/policy/bg"
CONF = ROOT / "forever/conf/tortoisebots.conf.dist"
SCRIPTS = ROOT / "forever/src/TbScripts.cpp"
SCHED = ROOT / "forever/src/host/pool/TbPoolScheduler.cpp"
SCHED_POLICY = ROOT / "ai/playerbot/policy/world/PoolSchedulePolicy.h"
MGR = ROOT / "forever/src/TbBotMgr.cpp"
PIN = (ROOT / "forever/PINNED_CORE").read_text().strip()


def read(path, override=None):
    return override if override is not None else path.read_text()


def sources(overrides=None):
    overrides = overrides or {}
    out = {}
    for path in sorted(HOST.glob("*.cpp")) + sorted(HOST.glob("*.h")) + sorted(POLICY.glob("*.h")):
        rel = path.relative_to(ROOT).as_posix()
        out[rel] = read(path, overrides.get(rel))
    return out


# ---- the checks, each a function of the source texts so the mutations reuse them ----

def check_queue_only(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "JoinBattlegroundQueue(" in text, "the fill must queue through WorldSession::JoinBattlegroundQueue"
    for forbidden in ("AddGroup(", "m_QueuedGroups", "m_SelectionPools"):
        assert forbidden not in text, f"the module must not touch a queue structure ({forbidden})"


def check_port_only(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "HandleBattleFieldPortOpcode(" in text, "an invitation is answered through the core's handler"
    for forbidden in ("SetBattlegroundId(", "SendToBattleground("):
        assert forbidden not in text, f"the module must not enter a battleground itself ({forbidden})"


def check_leave_flags(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    calls = re.findall(r"LeaveBattleground\(([^)]*)\)", text)
    assert calls, "BG1 leaves a match"
    assert len(calls) == 4, f"only D5's leaves (match over, MaxMinutes, absent master, make-room): {calls}"
    plain = [c for c in calls if c.strip() == ""]
    without = [c for c in calls if "withoutDeserterDebuff" in c and c.strip().startswith("true")]
    assert len(plain) == 1, f"the match-over leave is the plain LeaveBattleground(): {calls}"
    assert len(without) == 3, f"MaxMinutes, master-gone and make-room leave with LeaveBattleground(true, true): {calls}"
    # the free bot's own branches in order: the match-over leave, then MaxMinutes
    assert text.index('"match-over"') < text.index('"max-minutes"'), "match-over before max-minutes"


FLOAT = re.compile(r"(?<![\w.])\d+\.\d+(?:[eE][+-]?\d+)?f?")
NAMED_FLOAT = re.compile(r"inline constexpr float k[A-Za-z0-9_]+ = \d+\.\d+f;")


def check_no_float_literal(src):
    for rel, text in src.items():
        if rel.endswith("BgLimits.h"):
            for line in text.splitlines():
                if FLOAT.search(line):
                    assert NAMED_FLOAT.search(line.strip()), f"float literal not a named constant in {rel}: {line.strip()}"
            continue
        for number, line in enumerate(text.splitlines(), 1):
            assert not FLOAT.search(line), f"float literal in {rel}:{number}: {line.strip()}"


def core_text(relative):
    """The file at the pin, from any readable core checkout (the FOREVER_CORE environment variable, or a checkout next to the home directory named after the pin)."""
    candidates = []
    if os.environ.get("FOREVER_CORE"):
        candidates.append(pathlib.Path(os.environ["FOREVER_CORE"]))
    candidates.append(pathlib.Path.home() / "ForeverCore")
    candidates.append(pathlib.Path.home() / f"ForeverCore-{PIN[:9]}")
    for core in candidates:
        if not (core / ".git").exists() and not (core / "src").exists():
            continue
        run = subprocess.run(["git", "-C", str(core), "show", f"{PIN}:src/server/{relative}"],
                             capture_output=True, text=True)
        if run.returncode == 0:
            return run.stdout
    return None


def core_sql(pattern):
    """The lines `git grep` finds under the core's sql/custom/world at the pin (the AV banner entries live there, not in src)."""
    candidates = []
    if os.environ.get("FOREVER_CORE"):
        candidates.append(pathlib.Path(os.environ["FOREVER_CORE"]))
    candidates.append(pathlib.Path.home() / "ForeverCore")
    candidates.append(pathlib.Path.home() / f"ForeverCore-{PIN[:9]}")
    for core in candidates:
        if not (core / ".git").exists() and not (core / "src").exists():
            continue
        run = subprocess.run(["git", "-C", str(core), "grep", "-n", "-F", pattern, PIN, "--", "sql/custom/world"],
                             capture_output=True, text=True)
        if run.returncode in (0, 1):
            return run.stdout
    return None


def check_ids(src):
    ids = src["ai/playerbot/policy/bg/BgIds.h"]
    wanted = {
        "kWsgListId": "game/Miscellaneous/SharedDefines.h",
        "kAbListId": "game/Miscellaneous/SharedDefines.h",
        "kWsgMapId": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kAbMapId": "scripts/Battlegrounds/ArathiBasin/battleground_arathi_basin.cpp",
        "kWsgSilverwingFlag": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgWarsongFlag": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgSilverwingFlagDropped": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgWarsongFlagDropped": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgFlagTakenAlliance": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgFlagTakenHorde": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgCapturesAlliance": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kWsgCapturesHorde": "scripts/Battlegrounds/WarsongGulch/battleground_warsong_gulch.cpp",
        "kAbResourcesAlliance": "scripts/Battlegrounds/ArathiBasin/battleground_arathi_basin.cpp",
        "kAbResourcesHorde": "scripts/Battlegrounds/ArathiBasin/battleground_arathi_basin.cpp",
    }
    cache = {}
    for name, relative in wanted.items():
        match = re.search(rf"{name}\s*=\s*(\d+)", ids)
        assert match, f"{name} is not a plain number in BgIds.h"
        number = match.group(1)
        if relative not in cache:
            cache[relative] = core_text(relative)
        text = cache[relative]
        if text is None:
            raise unittest.SkipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
        assert re.search(rf"(?<![\w]){number}(?![\w])", text), f"{name} = {number} is not in {relative} at the pin"
    # the arrays carry five banners and five state ids, in the core's NodeData order, and each is in the AB script
    ab_script = cache.get("scripts/Battlegrounds/ArathiBasin/battleground_arathi_basin.cpp")
    if ab_script is None:
        raise unittest.SkipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
    # the status numbers the pure leave rule mirrors are the core's enum values
    battleground = core_text("game/Battlegrounds/Battleground.h")
    if battleground is None:
        raise unittest.SkipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
    pure = src["ai/playerbot/policy/bg/BgJoinLeavePolicy.h"]
    for name, core_name in (("statusWaitJoin", "STATUS_WAIT_JOIN"), ("statusInProgress", "STATUS_IN_PROGRESS"),
                            ("statusWaitLeave", "STATUS_WAIT_LEAVE")):
        ours = re.search(rf"constexpr std::int32_t {name} = (\d+);", pure)
        assert ours, f"{name} missing from the pure leave rule"
        theirs = re.search(rf"{core_name}\s*=\s*(\d+)", battleground)
        assert theirs, f"{core_name} missing from the core enum"
        assert ours.group(1) == theirs.group(1), f"{name} = {ours.group(1)} but {core_name} = {theirs.group(1)}"
    for array in ("kAbNodeBanners", "kAbNodeStateWorldStates"):
        match = re.search(rf"{array}\[kAbNodeBannerCount\]\s*=\s*\{{([^}}]*)\}}", ids)
        assert match, f"{array} missing"
        values = [v.strip() for v in match.group(1).split(",") if v.strip()]
        assert len(values) == 5, f"{array} must hold five ids"
        for value in values:
            assert re.search(rf"(?<![\w]){re.escape(value)}(?![\w])", ab_script), f"{array}: {value} is not in the AB script"


def number_of(ids, name):
    match = re.search(rf"{name}\s*=\s*(\d+)", ids)
    assert match, f"{name} is not a plain number in BgIds.h"
    return match.group(1)


def check_av_ids(src):
    """R1: the Alterac Valley ids in BgIds.h are the pinned core's own numbers."""
    ids = src["ai/playerbot/policy/bg/BgIds.h"]
    script = core_text("scripts/Battlegrounds/AlteracValley/battleground_alterac_valley.cpp")
    defines = core_text("game/Miscellaneous/SharedDefines.h")
    sql = core_sql("go_classic_av_banner")
    if script is None or defines is None or sql is None:
        raise unittest.SkipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
    # map 30, bound to the classic script only (the table row is on map 30, the retail script also registers it)
    assert number_of(ids, "kAvMapId") == "30", "kAvMapId is not 30"
    assert "RegisterBattlegroundMapScript(battleground_classic_alterac_valley, 30)" in script, \
        "the core does not register the classic AV script on map 30"
    assert number_of(ids, "kAvListId") == "1", "kAvListId is not 1"
    assert re.search(r"BATTLEGROUND_AV\s*=\s*1", defines), "BATTLEGROUND_AV is not 1 in the core"
    # the node decode is the core's: GroupBase 300000, `(groupId - GroupBase) / 10`, 15 nodes
    assert number_of(ids, "kAvGroupBase") == "300000", "kAvGroupBase is not 300000"
    assert re.search(r"GroupBase\s*=\s*300000", script), "the core's AV GroupBase is not 300000"
    assert number_of(ids, "kAvNodeCount") == "15", "kAvNodeCount is not the core's NodesMax"
    assert re.search(r"NodesMax\s*=\s*15", script), "the core's AV NodesMax is not 15"
    node = ids[ids.index("AvNodeOfSpawnGroup"):]
    node = node[:node.index("\n}")]
    assert "kAvGroupBase + kAvNodeCount * 10" in node and "(group - kAvGroupBase) / 10" in node, \
        "the node decode must be the core's (groupId - GroupBase) / 10, bounded to the 15 nodes"
    # the two generals and the two scores the status line reads
    for name, core_name in (("kAvDrekThar", "BG_AV_CREATURE_DREKTHAR"), ("kAvVanndar", "BG_AV_CREATURE_VANNDAR")):
        theirs = re.search(rf"{core_name}\s*=\s*(\d+)", script)
        assert theirs, f"{core_name} missing from the core's AV script"
        assert number_of(ids, name) == theirs.group(1), f"{name} does not match the core's {core_name}"
    for name, core_name in (("kAvScoreAlliance", "CAV_WS_SCORE_ALLIANCE"), ("kAvScoreHorde", "CAV_WS_SCORE_HORDE")):
        theirs = re.search(rf"{core_name}\s*=\s*(\d+)", script)
        assert theirs, f"{core_name} missing from the core's AV script"
        assert number_of(ids, name) == theirs.group(1), f"{name} does not match the core's {core_name}"
    # the banner entries are the ones the core puts go_classic_av_banner on, and only those
    banner_line = next((line for line in sql.splitlines() if "go_classic_av_banner" in line), "")
    assert banner_line, "the core SQL does not set go_classic_av_banner on any entry"
    match = re.search(r"kAvBanners\[[^\]]*\]\s*=\s*\{([^}]*)\}", ids)
    assert match, "kAvBanners is missing"
    values = [v.strip() for v in match.group(1).split(",") if v.strip()]
    assert len(values) == 9, f"kAvBanners must hold the core's nine banner entries: {values}"
    for value in values:
        assert re.search(rf"(?<![\w]){value}(?![\w])", banner_line), f"banner {value} is not in the core's SQL"
    in_sql = set(re.findall(r"\d{6}", banner_line.split("IN (", 1)[1] if "IN (" in banner_line else ""))
    assert set(values) == in_sql, f"kAvBanners {sorted(values)} != the core's IN list {sorted(in_sql)}"


def check_av_maps(src, conf):
    """R1: AV is a map the round can play, and only when an operator lists it; the bucket target respects the core's minimum."""
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "bool mapOn[4]" in text, "the maps switch must hold the AV and random slots"
    assert 'word == "av"' in text, "TortoiseBots.Bg.Maps must accept av"
    assert "s.mapOn[2] = maps[2];" in text, "the AV slot must be set from the parse"
    assert "std::uint32_t avMinPerTeam" in text, "the AV minimum needs its own state"
    assert re.search(r'GetIntDefault\("TortoiseBots\.Bg\.Av\.MinPlayersPerTeam", 10\)', text), \
        "Bg.Av.MinPlayersPerTeam defaults to 10"
    assert re.search(r'GetStringDefault\("TortoiseBots\.Bg\.Maps", "wsg,ab"\)', text), \
        "the code default of Bg.Maps must not list av"
    assert re.search(r'^TortoiseBots\.Bg\.Maps = "wsg,ab"$', conf, re.M), "the template must ship Bg.Maps without av"
    assert re.search(r"^TortoiseBots\.Bg\.Av\.MinPlayersPerTeam = 10$", conf, re.M), \
        "the template must ship the AV minimum at 10"
    facts = text[text.index("BgBucketFacts BucketFacts("):]
    facts = facts[:facts.index("\n}")]
    assert "BgSideMin(" in facts and "templ->GetMinPlayersPerTeam()" in facts, \
        "the bucket target must never fill below the template's own minimum"
    assert "avMinPerTeam" in facts, "the AV bucket reads its own minimum"
    assert "kAvScoreAlliance" in text and "kAvScoreHorde" in text, ".tb bg status must print the AV scores"
    assert "av map=30 list=1" in text, ".tb bg status must name the AV map"
    # the queue paths may not act on a map whose data loaded but whose operator never listed it: AV is loaded on every server
    played = text[text.index("BgMapInfo const* PlayedMap("):]
    played = played[:played.index("\n}")]
    assert "!map->enabled" in played and "!S().mapOn[slot]" in played, \
        "a played map is one that is loaded AND listed in Bg.Maps"
    for hook, end, played in (("void OnBattlegroundQueueJoin(", "void OnBattlegroundInvite(", "PlayedMap(bgTypeId)"),
                               ("void OnBattlegroundInvite(", "void OnBattlegroundPortFailed(", "PlayedMap(listId)")):
        body = text[text.index(hook):text.index(end)]
        assert played in body, f"{hook} must not act on a map Bg.Maps does not list"
    pickup = text[text.index("void TrackQueuedBots()"):]
    pickup = pickup[:pickup.index("\n}")]
    assert "PlayedMap(" in pickup, "a bound bot queued on an unlisted map is not picked up"
    for list_id in ("kWsgListId", "kAbListId", "kAvListId", "kRandomListId"):
        assert list_id in text[text.index("std::string mapLine = \"bg maps:\""):][:900], \
            f"the map line must loop over {list_id}"
    status = text[text.index("std::vector<std::string> Status()"):]
    assert "for (std::uint32_t listId : { kWsgListId, kAbListId, kAvListId, kRandomListId })" in status


def check_av_data(src):
    """R1: the AV node and general points come from the core's spawn store, and a missing one turns the map off."""
    header = src["forever/src/host/bg/TbBgMapData.h"]
    data = src["forever/src/host/bg/TbBgMapData.cpp"]
    assert "Av = 3" in header, "BgMapKind needs the AV kind"
    assert "avNodes" in header and "avNodesLoaded" in header and "generals" in header
    assert "AvNodeOfSpawnGroup(" in data, "the node must be decoded by the core's own rule"
    assert "spawnGroupData" in data, "the node comes from the spawn group, as the core's GetSpawnEvent reads it"
    assert "kAvBanners" in data and "kAvDrekThar" in data and "kAvVanndar" in data
    assert "avNodesLoaded != kAvNodeCount" in data, "fewer than 15 nodes must turn the map off"
    assert "(group - kAvGroupBase) / 10" not in data, "the node is decoded once, in BgIds.h"
    body = data[data.index("void LoadBgMapData()"):]
    assert "offWhy.empty() && map.kind == BgMapKind::Av" in body, "the AV off checks must run"
    assert "av node banner spawn is missing on map 30" in body, "the missing-node line must name map 30"
    assert "a general spawn is missing on map 30" in body, "a missing general must turn the map off"
    assert "(!generalSpawn[0] || !generalSpawn[1])" in body, "the general check must look at both spawns"


def check_random_queue(src, conf):
    """R3: the core's random battleground queue (list 32) is one more map, played only when every map the core can pick is."""
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    header = src["forever/src/host/bg/TbBgMapData.h"]
    data = src["forever/src/host/bg/TbBgMapData.cpp"]
    ids = src["ai/playerbot/policy/bg/BgIds.h"]
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]

    # The id is the core's own, quoted from SharedDefines.h at the pin: `BATTLEGROUND_RB             = 32`.
    assert number_of(ids, "kRandomListId") == "32", "kRandomListId is not 32"
    defines = core_text("game/Miscellaneous/SharedDefines.h")
    if defines is None:
        raise unittest.SkipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
    assert re.search(r"BATTLEGROUND_RB\s*=\s*32", defines), "the core's random battleground is not SharedDefines' 32"

    # A match's list id is the queue it was created for, never the map a random pick landed on.
    assert "GetTypeID()" not in text, \
        "a random match's GetTypeID is the picked map: every list comparison reads GetQueueID().BattlemasterListId"
    helper = text[text.index("std::uint32_t MatchListId("):]
    helper = helper[:helper.index("\n}")]
    assert "GetQueueID().BattlemasterListId" in helper, "MatchListId is the queue the match was created for"
    # The random entry shares the bracket map (template 32's MapIDs.front()), so the by-map lookup must never answer it.
    assert "Random = 4" in header, "BgMapKind needs the random slot"
    assert "std::vector<std::uint32_t> randomMaps;" in header, "the random entry keeps the maps the core can pick"
    assert "std::array<BgMapInfo, 4>" in data and "maps[3].kind = BgMapKind::Random;" in data, \
        "the store holds four maps, random at index 3"
    lookup = data[data.index("BgMapInfo const* BgMapByMapId("):]
    lookup = lookup[:lookup.index("\n}")]
    assert "map.kind == BgMapKind::Random" in lookup and "continue;" in lookup, \
        "a WSG match on map 489 must not read as the random entry"
    body = data[data.index("void LoadBgMapData()"):]
    for needle in ("BgMapKind::Random", "InternalOnly", "IsDisabledFor(DISABLE_TYPE_BATTLEGROUND", "randomMaps"):
        assert needle in body, f"the random entry's off checks miss {needle}"

    # Bg.Maps accepts random, and the template keeps it out of the default: the round only plays what an operator lists.
    assert 'else if (word == "random")' in text, "TortoiseBots.Bg.Maps must accept random"
    assert "bool const wasOn[4]" in text and "std::uint32_t const listIds[4] = { kWsgListId, kAbListId, kAvListId, kRandomListId };" in text, \
        "the fourth slot is random, drained on a reload like the others"
    assert "s.mapOn[3] = maps[3];" in text, "the random slot must be set from the parse"
    assert re.search(r'GetStringDefault\("TortoiseBots\.Bg\.Maps", "wsg,ab"\)', text), \
        "the code default of Bg.Maps must not list random"
    assert re.search(r'^TortoiseBots\.Bg\.Maps = "wsg,ab"$', conf, re.M), "the template must ship Bg.Maps without random"

    # A random pick can be any map of the core's list, so the round plays random only when every one of them is in Bg.Maps.
    played = text[text.index("BgMapInfo const* PlayedMap("):]
    played = played[:played.index("\n}")]
    assert "GetBattlegroundTemplateByMapId" not in text and "GetBattlegroundTemplateByMapId" not in data, \
        "the by-map template lookup is private in the core: a managed map's one-map template by list id is the same object"
    assert "RandomMapsListed(*map)" in played, "random is played only when every map of the core's list is in Bg.Maps"
    assert "not in Bg.Maps" in text, ".tb bg status must name the map that keeps random off"
    assert '"random not in Bg.Maps"' in text, ".tb bg status must say so while the random token itself is absent"
    # Removing a map while `random` stays listed stops the queue without a token change: it is drained, and a pending tick
    # answers no invitation on a map the round no longer plays.
    load = text[text.index("void LoadConfig()"):]
    load = load[:load.index("\nbool Enabled()")]
    assert "wasRandomPlayed" in load and "DrainMap(kRandomListId);" in load, \
        "removing a map random needs drains the random queue"
    assert "if (!PlayedMap(track.listId))" in text, \
        "a queued or invited bot on a map that is no longer played leaves instead of accepting"
    # A list whose largest core minimum does not fit its smallest side can never fill a picked map to its minimum.
    data_body = data[data.index("void LoadBgMapData()"):]
    assert "largestMin > smallestMax" in data_body, "an unfillable random list must be off, not underfilled"
    status = text[text.index("std::vector<std::string> Status()"):]
    map_line = status[:status.index("// Instances holding bots")]
    assert "kRandomListId" in map_line and "randomMaps" in map_line, \
        "the map line must print the random row and its maps"
    assert "list=" in status and "MatchListId(battleground)" in status, \
        "a running match line prints the queue it was created for, not the picked map"

    # The target: the largest of its maps' minimums, capped at the smallest full side.
    assert "struct BgRandomMapLimits" in policy
    assert "inline std::uint32_t BgRandomSideMin(" in policy
    assert "min = std::max(min, map.effectiveMin);" in policy, "the target takes the largest minimum of its maps"
    assert "return std::min(min, cap);" in policy, "a minimum above the smallest full side is capped"
    facts = text[text.index("BgBucketFacts BucketFacts("):]
    facts = facts[:facts.index("\n}")]
    assert "BgRandomSideMin(" in facts and "randomMaps" in facts, "a random bucket's target covers every pick"


def check_fill_minimum(src):
    """R1/R2: the fill reserves bots only for a bucket both sides can bring to the core's own minimum within the shared bot cap,
    and takes its own reservations back when either no longer holds."""
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    fill = text[text.index("void FillHumanQueues("):]
    fill = fill[:fill.index("\n// `.tb bg status`")]
    assert "BattlegroundTemplate const* templ = sBattlegroundMgr->GetBattlegroundTemplateByTypeId(" in fill, \
        "the core minimum must come from the map's own template"
    assert "templ->GetMinPlayersPerTeam()" in fill, "the core's minimum per side is the floor a match needs"
    assert "BgBucketCanMatch(coreMin, bucket.waiting[0], available[0], bucket.waiting[1], available[1])" in fill, \
        "the gap to the minimum is what the uninvited queue holds: an invitation in flight is not selectable for a new match"
    # R2: the whole shortfall to the core minimum, both sides together, is paid from what Bg.MaxBots leaves after every held bot.
    assert "bucketCaps.maxBots > bucketCaps.botsInBattlegrounds" in fill and \
        "bucketCaps.maxBots - bucketCaps.botsInBattlegrounds" in fill, \
        "the budget is the cap minus the bots the module already holds"
    assert "BgFillPlan plan = BgPlanFill(bucket, coreMin, budget);" in fill, "the per-side limits come from the budget plan"
    assert "bool const fillable = canMatch && plan.fit && charge.fit && !releaseTotal;" in fill, \
        "a bucket is filled only when the pool can match it, the cap can pay it, and it is not over a lowered cap"
    assert 'ReleaseBucketReservations(demand.listId, demand.bracket, canMatch ? "max-bots" : "unfillable",' in fill, \
        "a bucket that lost either capacity releases its reservations with the reason"
    assert "\n            tracks = TrackFacts();" in fill, \
        "released reservations give their cap back for the rest of the pass"
    assert "if (want && !pairMissing && fillable)" in fill, "no bot is queued for a bucket that cannot form or fit"
    assert "std::uint32_t const want = std::min(need[side], plan.side[side]);" in fill, \
        "each side queues no more than the plan allows"
    release = text[text.index("void ReleaseBucketReservations("):]
    release = release[:release.index("\n}")]
    assert "void ReleaseBucketReservations(std::uint32_t listId, std::uint32_t bracket, char const* why," in release and \
        "std::uint32_t const perSide[2] = nullptr, bool autonomousOnly = false)" in release, \
        "the release takes at most a margin per side, everything without one, and can be limited to the seeder's entries"
    assert "if (autonomousOnly && !track.autonomous)" in release, \
        "the seeder never returns a human fill's reservation"
    assert "if (track.inside || track.invited || !track.ours || !track.weQueued)" in release, \
        "only the fill's own waiting bots are released"
    assert "DemandInInstance(track.serves, listId)" in release, \
        "a leftover of a match already running stays for its free-slot fill"
    assert "if (!RemoveQueueSlots(player, track.listId, track.bracket))" in release and \
        "S().bots.erase(found);" in release, \
        "a released bot leaves through the core's pair and its track goes with the entry, so the pass's caps stop counting it"
    assert "LogEvent(\"leave\", track, why," in release, "the release says why"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    assert "inline bool BgBucketCanMatch(" in policy, "the capacity rule is pure"
    assert "held0 + available0 >= coreMin && held1 + available1 >= coreMin" in policy, \
        "both sides must reach the core minimum"
    assert "inline BgFillPlan BgPlanFill(" in policy, "the bot-budget rule is pure"
    assert "coreNeed[side] = facts.waiting[side] >= coreMin ? 0 : coreMin - facts.waiting[side];" in policy, \
        "the shortfall is counted against the uninvited queue, never the invitations in flight"
    assert "coreNeed[0] + coreNeed[1] > budget" in policy, \
        "both sides' shortfall to the core minimum must fit the budget"
    assert "plan.side[side] = std::min(need, coreNeed[side] + extra);" in policy, \
        "the margin comes after both core minimums, and never past the side's own need"


def check_fill_charge(src):
    """R2 fix: a cap lowered under reservations already made is charged to the bucket that holds them, which takes waiting
    reservations back; only the match a bot is inside keeps its queue slot when its map is dropped on `.reload config`."""
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    facts = text[text.index("BgBucketFacts BucketFacts("):]
    facts = facts[:facts.index("\n}")]
    assert "if (track.ours)\n            ++facts.heldBots;" in facts, \
        "the bucket counts the bots it holds: the shared cap charges them to it"
    assert "if (!track.invited)" in facts and "++facts.queuedBots[TeamIndex(player->GetTeam())];" in facts, \
        "the bucket counts its own waiting reservations per side, the ones a release can take back"
    assert "track.ours && track.weQueued && !DemandInInstance(track.serves, listId)" in facts, \
        "an invitation, another module's bot and a leftover of a running match are never a releasable reservation"
    assert "BgBucketCharge const charge = BgChargeBucket(bucket, coreMin, bucketCap);" in text, \
        "the bucket's own bot count is charged against the cap it may spend"
    fill = text[text.index("void FillHumanQueues("):]
    fill = fill[:fill.index("\n// `.tb bg status`")]
    assert "bucketCaps.maxBots > heldElsewhere ? bucketCaps.maxBots - heldElsewhere : 0" in fill, \
        "the cap a bucket may spend is Bg.MaxBots minus every bot held elsewhere"
    assert "bucketCaps.botsInBattlegrounds > bucket.heldBots" in fill and \
        "bucketCaps.botsInBattlegrounds - bucket.heldBots" in fill, \
        "the bucket's own bots are not charged twice"
    assert "std::uint32_t const releaseTotal = charge.release[0] + charge.release[1];" in fill and \
        "charge.fit && !releaseTotal" in fill, \
        "a bucket over a lowered cap is not fillable until its margin is taken back"
    assert "bool const marginsOnly = canMatch && plan.fit && charge.fit;" in fill and \
        "marginsOnly ? charge.release : nullptr" in fill, \
        "a bucket that only sits over the cap gives back the margin, side by side; everything else goes whole"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    assert "inline BgBucketCharge BgChargeBucket(BgBucketFacts const& facts, std::uint32_t coreMin, std::uint32_t cap)" in policy, \
        "the charge rule is pure"
    assert "facts.waiting[side] - std::min(facts.waiting[side], facts.queuedBots[side]) + facts.invited[side]" in policy, \
        "the floor counts every player the bucket cannot take back"
    assert "if (floorBots > cap)" in policy, "a bucket whose floor does not fit is released whole"
    assert "if (facts.heldBots <= cap)" in policy, "a bucket within the cap keeps its reservations"
    assert "std::uint32_t const margin = held > coreMin ? std::min(held - coreMin, facts.queuedBots[side]) : 0;" in policy, \
        "only the margin above the core minimum is releasable, and never an invitation"
    drain = text[text.index("void DrainMap("):]
    drain = drain[:drain.index("\n}")]
    assert "BgDrainKeepsActiveMatch(insideListId, listId)" in drain, \
        "only the match the bot is inside keeps its slot; a secondary slot for the dropped map goes"
    assert "inline bool BgDrainKeepsActiveMatch(std::uint32_t insideListId, std::uint32_t drainedListId)" in policy, \
        "the drain rule is pure"
    assert "return insideListId != 0 && insideListId == drainedListId;" in policy


def check_map_reload_drain(src):
    """R1/R2: dropping a map from Bg.Maps on `.reload config` drains every slot queued for it, whatever map the bot's track
    names, declining an invitation and leaving the bot's other queues alone."""
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    load = text[text.index("void LoadConfig()"):]
    load = load[:load.index("\nbool Enabled()")]
    assert "bool const wasOn[4] = { s.mapOn[0], s.mapOn[1], s.mapOn[2], s.mapOn[3] };" in load, \
        "the reload must remember which maps were on"
    assert "std::uint32_t const listIds[4] = { kWsgListId, kAbListId, kAvListId, kRandomListId };" in load, \
        "the slots map to their list ids"
    assert "if (wasOn[slot] && !s.mapOn[slot])" in load and "DrainMap(listIds[slot]);" in load, \
        "a map dropped from Bg.Maps is drained"
    drain = text[text.index("void DrainMap("):]
    drain = drain[:drain.index("\n}")]
    assert "for (ObjectGuid const guid : BotMgr::Instance().BotGuids())" in drain, \
        "every bot is looked at, also one the module tracks not at all"
    assert "if (!player)" in drain, "every bot with a slot is looked at, also one the module tracks not at all"
    assert "if (BgDrainKeepsActiveMatch(insideListId, listId))" in drain, \
        "a bot inside another map's match still holds a slot for the dropped map: only its own match keeps one"
    assert "player->GetBattleground()" in drain, "the match the bot is inside comes from the core's own pointer"
    assert "bool const invited = QueueInvited(player, listId);" in drain, \
        "the invitation state is read from the core's own queue record for that map"
    assert "if (!invited && !HoldsQueueSlot(player, listId))" in drain, \
        "the bot's own queue slots decide, not the single map its track kept"
    assert "bool const own = found != S().bots.end() && found->second.listId == listId;" in drain, \
        "a slot kept under another map's track leaves that track alone"
    assert "SendPort(player, listId, false)" in drain, "an invited bot declines through the core"
    assert "RemoveQueueSlots(player, listId, bracket);" in drain, \
        "a waiting bot leaves through the core's pair"
    assert "BracketOfSlot(player, listId, found == S().bots.end() ? 0 : found->second.bracket)" in drain, \
        "the dropped map's own bracket comes from the bot's level, also for a bot with no track"
    assert '"map-off"' in drain, "the leave says why"
    holds = text[text.index("bool HoldsQueueSlot("):]
    holds = holds[:holds.index("\n}")]
    assert "GetBattlegroundQueueIndex(QueueIdOf(listId))" in holds, "the slot is looked up by the queue id for that map"
    assert "track" not in holds, "the slot test never reads a track"


def check_disabled_is_inert(src, conf):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert re.search(r"bool Enabled\(\)", text)
    # each hook starts with the enabled test; no hook reaches the core while disabled
    for hook in ("OnBattlegroundQueueJoin", "OnBattlegroundInvite", "OnBattlegroundPortFailed"):
        body = text[text.index(f"void {hook}("):]
        body = body[:body.index("\n    }")]
        assert "if (!Enabled()" in body, f"{hook} must return before doing work while Bg.Enable is 0"
    update = text[text.index("bool Update(std::uint32_t diff)"):]
    update = update[:update.index("\n}")]
    assert "if (!s.enabled)" in update and "return false;" in update, "Update must do nothing while disabled"
    assert re.search(r'GetIntDefault\("TortoiseBots\.Bg\.Enable", 1\)', text), "the code default of Enable is 1"
    assert re.search(r"^TortoiseBots\.Bg\.Enable = 1$", conf, re.M), "the template ships Enable = 1"


def check_config_defaults(src, conf):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    keys = re.findall(r'GetIntDefault\("TortoiseBots\.Bg\.([A-Za-z.]+)", (-?\d+)\)', text)
    assert len(keys) >= 7, keys
    for key, default in keys:
        match = re.search(rf"^TortoiseBots\.Bg\.{re.escape(key)} = (-?\d+)$", conf, re.M)
        assert match, f"{key} has no template line"
        assert match.group(1) == default, f"{key}: code fallback {default} != template {match.group(1)}"
        assert f"#    TortoiseBots.Bg.{key}" in conf, f"{key} has no comment block"
    assert re.search(r'GetStringDefault\("TortoiseBots\.Bg\.Maps", "wsg,ab"\)', text)
    assert re.search(r'^TortoiseBots\.Bg\.Maps = "wsg,ab"$', conf, re.M)


def check_slice_gen_clean():
    run = subprocess.run(["python3", str(ROOT / "forever/tools/slice_gen_context.py"), "--check"],
                         capture_output=True, text=True)
    assert run.returncode == 0, run.stdout + run.stderr


def check_core_untouched():
    # The base the PR is read against: tbf/dev when the branch is ported on it, else tbf/main.
    base = "tbf/dev" if subprocess.run(["git", "-C", str(ROOT), "rev-parse", "-q", "--verify", "tbf/dev"], capture_output=True).returncode == 0 else "tbf/main"
    run = subprocess.run(["git", "-C", str(ROOT), "diff", "--name-only", f"{base}...HEAD"], capture_output=True, text=True)
    if run.returncode != 0:
        raise unittest.SkipTest("git cannot name the base ref")
    touched = [p for p in run.stdout.split() if p.startswith(("src/server/", "src/common/"))]
    assert not touched, f"a core file is in the diff: {touched}"


def check_pool_hold(sched, policy):
    assert "facts.inBg = player->InBattleground();" in sched, \
        "only a bot inside a match holds its session: a queue entry leaves with the logout"
    assert "InBattlegroundQueue" not in sched.split("facts.inBg =")[1].split(";")[0], \
        "a queued bot must never hold the pool lease"
    assert "kPoolBgHoldMs" in policy and "bot.sessionEndsMs = now + kPoolBgHoldMs;" in policy, \
        "a session that ended in a battleground is deferred, not spent"
    assert "bot.inBg" in policy.split("if (in.stopping)")[1].split("return out;")[0], \
        "a stop must skip a bot in a battleground"
    assert "bool inBg = false;" in policy


def check_w1_off_in_bg(mgr):
    body = mgr[mgr.index("void BotMgr::GhostRescue"):]
    life = mgr[mgr.index("void BotMgr::TrackLife"):]
    life = life[:life.index("\nvoid BotMgr::")]
    assert "IsBattleground()" in life and "GhostRescue(bot, me);" in life
    assert re.search(r"inBattleground = [^;]*IsBattleground\(\)", life), "the battleground test reads the map"
    assert "if (rescueCovered && !inBattleground)" in life, "the battleground test must guard the rescue"
    assert life.index("IsBattleground()") < life.index("GhostRescue(bot, me);")
    assert "ghostRescue.Reset()" in life


def check_create_veto(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "class BgWorldScript final : public WorldScript" in text, "the creation veto needs a WorldScript"
    assert "CanCreateBattleground(uint32 battlemasterListId, uint8 bracketId) override" in text, \
        "the hook must be the core's own CanCreateBattleground"
    assert "new BgWorldScript();" in text, "the world script must be registered"
    assert "BgVetoCreate(" in text, "the decision is the pure BgVetoCreate"
    body = text[text.index("bool CanCreate("):]
    body = body[:body.index("\n}")]
    assert "if (!s.enabled)" in body and "return true;" in body, "a disabled module must never veto"
    assert "if (!s.fillHumanQueues || !s.maxBots || !s.maxInstances)" in body and "return true;" in body, \
        "a turned-off fill (or a zero cap) must never hold a human's queue back"
    assert "if (s.autonomous && s.autonomousMaxInstances && !SeedCreateAllowed(listId, bracketId))" in body, \
        "a queued seed opens a match only within the seeder's own instance budget"
    assert "bool const veto = BgVetoCreate(BucketFacts(" in body, "the veto reads the same bucket view as the fill"
    assert "if (!PlayedMap(listId))" in body, "a map this round does not play is never held back"


def check_schedule_updates(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "sBattlegroundMgr->ScheduleQueueUpdate(" in text, "the core only re-evaluates a queue on an event"
    fill = text[text.index("void FillHumanQueues("):]
    fill = fill[:fill.index("\n// `.tb bg status`")]
    assert "ScheduleQueues(demands)" in fill, "every fill pass must schedule its buckets, also with no human demand"
    schedule = text[text.index("void ScheduleQueues("):]
    schedule = schedule[:schedule.index("\n}")]
    assert "for (auto const& [guid, track] : S().bots)" in schedule, \
        "a bucket with a bot still waiting is scheduled too"
    assert "if (!track.inside && !track.invited)" in schedule, \
        "a bot still waiting is scheduled even after its human entered, and a bound bot's too"
    assert "ScheduleQueueUpdate(" in schedule
    remove = text[text.index("bool RemoveQueueSlots("):]
    remove = remove[:remove.index("\n}")]
    assert "ScheduleQueueUpdate(" in remove, "a removed queue entry must be re-evaluated at once"
    delegate = text[text.index("void RemoveFromQueue("):]
    delegate = delegate[:delegate.index("\n}")]
    assert "RemoveQueueSlots(player, track.listId, track.bracket);" in delegate, \
        "a track's own removal goes through the same slot pair"


def check_queue_drop(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    queued = text[text.index("void TickQueued("):text.index("struct BucketKey")]
    assert "BgQueuedDrop(" in queued and "orphanSinceMs" in queued, "a humanless bucket must drop the bot"
    assert "RemoveFromQueue(player, track);" in queued and "BgQueueDropWhy(drop)" in queued, \
        "the drop uses the core's remove pair and says why"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    assert "kBgDeficitMs = 180000" in policy and "kOrphanQueueGraceMs = 10000" in policy
    assert "kQueuedTimeoutMs = 3 * 180000" in policy


def check_demand_bracket(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    fill = text[text.index("void FillHumanQueues("):]
    fill = fill[:fill.index("\n// `.tb bg status`")]
    assert "GetBattlegroundBracketById(map->mapId, BattlegroundBracketId(demand.bracket))" in fill, \
        "the fill must resolve the demand's bracket entry"
    assert "FillFacts(player, map, demandBracket, caps, facts);" in fill, \
        "the candidate is checked against the demand's bracket"
    assert "FillFacts(player, map, BracketOf(map, player), caps, facts);" not in fill, \
        "the bot's own bracket made inBracket trivially true"


def check_caps_hold_queued(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    facts = text[text.index("std::vector<BgTrackFact> TrackFacts()"):]
    facts = facts[:facts.index("\n}")]
    assert "for (auto const& [guid, track] : S().bots)" in facts, "every tracked bot is a candidate for the count"
    assert "if (!track.ours)" in facts, "a bound bot's group entry is its human's, not the module's to cap"
    assert "BgTrackState::Queued" in facts and "BgTrackState::Invited" in facts and "BgTrackState::Inside" in facts
    assert "fact.demandPlaced = DemandInInstance(track.serves, track.listId);" in facts, \
        "a queue entry whose humans went into their instance reserves nothing"
    assert "BgQueueCaps CapsOfCurrentWorld(" in text and "BgCapsOfTracks(TrackFacts()" in text
    fill = text[text.index("void FillHumanQueues("):]
    fill = fill[:fill.index("\n// `.tb bg status`")]
    assert "std::vector<BgTrackFact> tracks = TrackFacts();" in fill, "the pass counts from one track view"
    assert "BgCapsOfTracks(tracks, s.maxInstances, s.maxBots, listId, bracket)" in fill, \
        "a candidate's caps say whether its own bucket is already counted"
    assert "tracks.push_back(fact);" in fill, "the pass must count each bot it queues"
    assert "track.serves = demand.humans;" in fill, "a queued bot names the humans whose queue it reserves"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    assert "bool ownBucketCounted = false;" in policy and "bool ownBucketRunning = false;" in policy and \
        "!facts.caps.ownBucketCounted && !facts.caps.ownBucketRunning &&" in policy and \
        "facts.caps.instancesWithBots >= facts.caps.maxInstances" in policy, \
        "the instance cap must not hold a human's own bucket against him, nor a bot-only top-up"
    assert "caps.instancesWithBots = std::uint32_t(instances.size() + queued.size());" in policy, \
        "a running match and a queued reservation are counted apart"
    assert "instances.emplace(track.listId, track.instance);" in policy, \
        "a running match is identified by its instance, never by its bracket"
    assert "caps.ownBucketCounted = queued.count({ candidateList, candidateBracket }) != 0;" in policy, \
        "only the bucket this fill reserves is exempt, never a match running in the same bracket"
    assert "bool demandPlaced = false;" in policy and "if (!track.demandPlaced)\n                queued.emplace" in policy, \
        "the instance count skips a leftover entry, keeping the bot count"


def check_bound_follows_human(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    queued = text[text.index("void TickQueued("):text.index("struct BucketKey")]
    assert "FollowerHoldsQueue(botGuid, track)" in queued, "a bound bot's queue entry follows its human"
    assert "track.masterAtQueue" in queued, "an unbound bot (its master changed) leaves the queue"
    assert 'LogEvent("leave", track, "master-gone"' in queued, "the leave says why"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    assert "inline bool BgBoundQueueHeld(" in policy, "the follow rule is pure"
    assert "inline bool BgHumanInTrackMatch(" in policy, "the human's battleground check is pure"
    assert "BgHumanInTrackMatch(humanList, humanInstance, track.listId, track.instance)" in text, \
        "only the human's entry into this track's own match holds the queue"
    follow = text[text.index("bool FollowerHoldsQueue("):text.index("bool HumanInInstance(")]
    assert "BgBoundQueueHeld(!human.IsEmpty(), master != nullptr, inQueue, inTrackMatch)" in follow, \
        "the hold is the track match, not any battleground the human is in"
    join = text[text.index("void OnBattlegroundQueueJoin("):text.index("void OnBattlegroundInvite(")]
    assert "group->GetMembers()" in join and "track.follower = player->GetGUID();" in join, \
        "the group join tracks every bot member under its human"
    assert "track.masterAtQueue = BotMgr::Instance().MasterOf(" in join
    assert "BgMapInfo const* map = PlayedMap(bgTypeId);" in join and "if (!map)" in join, \
        "a human joining a map the round does not play (AV unless listed, random) is left alone"
    tick = text[text.index("void TickBots("):text.index("\nstruct Demand")]
    assert "TrackQueuedBots();" in tick, "a bound bot queued before the module looked is picked up too"
    pickup = text[text.index("void TrackQueuedBots()"):]
    pickup = pickup[:pickup.index("\n}")]
    assert "BotMgr::Instance().MasterOf(guid)" in pickup and "track.follower = master;" in pickup


def check_master_hold(mgr):
    for name in ("void BotMgr::DetachFromMaster", "bool BotMgr::UpdateMasterAway"):
        body = mgr[mgr.index(name):]
        body = body[:body.index("\n}")]
        assert "InBattleground()" in body, f"{name} must hold a bot inside a running match"
        assert "InBattlegroundQueue()" not in body, \
            f"{name} must not keep a bound bot online for a queue entry the module cleans up"


def check_accept_recheck(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    accept = text[text.index("bool AcceptUsable("):]
    accept = accept[:accept.index("\n}")]
    assert "BgAcceptCapsOver(caps)" in accept, "Bg.MaxBots is enforced again at accept"
    assert "instancesWithBots" not in accept, \
        "an invitation enters an instance that already exists: the instance cap was paid when it was queued"
    assert "BgAcceptEligible(facts)" in accept, "only the refusals that still matter decline the invite"
    assert "BgQueueCaps const caps = CapsOfCurrentWorld();" in accept, "the caps are read from the whole world"
    policy = src["ai/playerbot/policy/bg/BgQueuePolicy.h"]
    accept_caps = policy[policy.index("inline bool BgAcceptCapsOver("):]
    accept_caps = accept_caps[:accept_caps.index("\n}")]
    assert "caps.botsInBattlegrounds > caps.maxBots" in accept_caps and "instancesWithBots" not in accept_caps, \
        "only Bg.MaxBots refuses an accept, and only once it dropped below what is held"
    queued = text[text.index("void TickQueued("):text.index("struct BucketKey")]
    assert "AcceptUsable(player, track)" in queued
    assert "bool const humanInside = free ? HumanInInstance(track.listId, track.instance)" in queued and \
        "MasterEnteredInstance(botGuid, track);" in queued, \
        "an invitation waits for the human who matters to be inside the instance, free bot or bound"
    assert "HumanInvitedToInstance" not in text, \
        "an invited human is not presence: his invite can lapse and leave the bots alone"
    assert "bool const deadlinePassed = BgInviteDeadlinePassed(now, track.inviteDeadlineMs);" in queued, \
        "a human who never enters gets the invitation declined at the core's window"
    assert "BgHumanEntryInviteAnswer(usable, humanInside, acceptDue, deadlinePassed, track.autonomous && S().autonomous && free)" in queued, \
        "one presence rule answers a free and a bound bot's invitation, and the seeder's bot-only match needs no human"
    human = text[text.index("bool HumanInInstance("):]
    human = human[:human.index("\n}")]
    assert "player->InBattleground()" in human and "GetInstanceID() == instance" in human, \
        "a human is present as soon as his accepted instance id names the instance (the port ack race)"


def check_bound_master(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    inside = text[text.index("void TickInside("):text.index("void TickQueued(")]
    assert "MasterEnteredInstance(player->GetGUID(), track)" in inside, "a bound bot tracks its human"
    assert "if (!track.leaving && BgMasterLeave(false, masterHere, away))" in inside, \
        "the bound bot leaves once the master grace ran out"
    assert 'LogEvent("leave", track, "master-gone"' in inside, "the leave says why"
    assert "masterAbsentSinceMs" in inside


def check_map_data_ready(src):
    data = src["forever/src/host/bg/TbBgMapData.cpp"]
    assert not re.search(r"!map\.offWhy(?!\.empty\(\))", data), \
        "a pointer test on offWhy was always false: the missing-spawn checks never ran"
    assert "map.offWhy.empty()" in data, "the off reason must be read as a string"
    header = src["forever/src/host/bg/TbBgMapData.h"]
    assert "std::string offWhy;" in header, "a char const* offWhy made !offWhy compile as a null test"


def check_spirit_state(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    assert "track.released = player->HasPlayerFlag(PLAYER_FLAGS_GHOST);" in text, \
        "a release is only done when the core set the ghost flag"
    assert "ObjectGuid const queued = player->GetSpiritHealerGUID();" in text, "the healer queue state is the core's own"
    assert "player->GetSpiritHealerGUID() == healer->GetGUID()" in text, \
        "a queue entry counts only when the core stored THIS healer's GUID"
    assert "player->IsHostileTo(creature)" in text, \
        "never queue at the other team's guide: the core's wave only assists its own team (and neutrals)"
    assert "player->SetAreaSpiritHealer(nullptr);" in text, \
        "a stale queue (another, despawned or other-team healer) is dropped before asking again"
    accepted = ("if (player->GetSpiritHealerGUID() == healer->GetGUID())\n"
                "                {\n"
                "                    track.healerWaitSinceMs = now;")
    assert accepted in text, "the wait clock starts only on a request the core accepted"
    assert "CompleteSpiritHeal(player);" in text, "a wave the core did not deliver is completed on the host"
    assert "player->ResurrectPlayer(1);" in text, "the host revival is the core's area spirit heal, not a plain raise"
    assert "kSpiritHealerWaveMs" in text, "the host waits the core's own wave interval before completing it"
    assert "track.ghostSinceMs" in text, "the graveyard fallback waits a full wave as a ghost"
    assert "BgHealerStep::ReviveHere" in text, "a ghost no usable healer serves is revived where the core put it"
    assert '"no-healer"' in text, "the fallback says why it revived away from a guide"
    assert "healerQueued" not in text, "no cached boolean stands in for the core's queue state"


def check_teleport_track(src):
    text = src["forever/src/host/bg/TbBgQueue.cpp"]
    bots = text[text.index("void TickBots("):]
    bots = bots[:bots.index("\nstruct Demand")]
    assert "if (BotMgr::Instance().IsBot(guid))" in bots, "a logged-in bot mid-teleport must keep its track"
    assert bots.index("IsBot(guid)") < bots.index('LogEvent("leave", track, "logout");'), \
        "only a real logout writes the leave event"


class Bg1Wiring(unittest.TestCase):
    def test_queue_only_through_the_core(self):
        check_queue_only(sources())

    def test_accept_only_through_the_port_handler(self):
        check_port_only(sources())

    def test_leave_calls_carry_the_deserter_flag(self):
        check_leave_flags(sources())

    def test_no_float_literal(self):
        check_no_float_literal(sources())

    def test_ids_match_the_pinned_core(self):
        check_ids(sources())

    def test_av_ids_match_the_pinned_core(self):
        check_av_ids(sources())

    def test_av_is_an_opt_in_map(self):
        check_av_maps(sources(), CONF.read_text())

    def test_av_points_come_from_the_core_data(self):
        check_av_data(sources())

    def test_the_random_queue_is_the_core_list(self):
        check_random_queue(sources(), CONF.read_text())

    def test_fill_keeps_bots_for_a_bucket_that_can_form(self):
        check_fill_minimum(sources())

    def test_a_lowered_cap_is_charged_to_the_bucket(self):
        check_fill_charge(sources())

    def test_dropping_a_map_drains_its_queues(self):
        check_map_reload_drain(sources())

    def test_disabled_does_no_hook_work(self):
        check_disabled_is_inert(sources(), CONF.read_text())

    def test_config_defaults_match_the_template(self):
        check_config_defaults(sources(), CONF.read_text())

    def test_slice_context_is_generated(self):
        check_slice_gen_clean()

    def test_no_core_file_touched(self):
        check_core_untouched()

    def test_pool_holds_a_battleground_session(self):
        check_pool_hold(SCHED.read_text(), SCHED_POLICY.read_text())

    def test_the_core_cannot_start_a_premature_match(self):
        check_create_veto(sources())

    def test_every_fill_pass_schedules_the_bucket(self):
        check_schedule_updates(sources())

    def test_a_humanless_bucket_drops_its_bots(self):
        check_queue_drop(sources())

    def test_candidates_use_the_demand_bracket(self):
        check_demand_bracket(sources())

    def test_caps_count_queued_and_invited_bots(self):
        check_caps_hold_queued(sources())

    def test_an_invitation_is_rechecked_at_accept(self):
        check_accept_recheck(sources())

    def test_a_bound_bot_follows_its_human(self):
        check_bound_master(sources())

    def test_a_bound_bot_leaves_the_queue_with_its_human(self):
        check_bound_follows_human(sources())

    def test_a_queue_entry_does_not_hold_a_bound_bot(self):
        check_master_hold(MGR.read_text())

    def test_a_map_without_its_spawns_is_off(self):
        check_map_data_ready(sources())

    def test_death_state_comes_from_the_core(self):
        check_spirit_state(sources())

    def test_healer_step_rules(self):
        if shutil.which("g++") is None:
            self.skipTest("no g++")
        source = ROOT / "forever/tools/test_bg_healer_policy.cpp"
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "test_bg_healer_policy"
            build = subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT), str(source), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("0 failed", run.stdout)

    def test_a_bot_mid_teleport_keeps_its_track(self):
        check_teleport_track(sources())

    def test_w1_off_inside_a_battleground(self):
        check_w1_off_in_bg(MGR.read_text())

    def test_the_scripts_file_calls_the_round(self):
        text = SCRIPTS.read_text()
        for needle in ("TortoiseBots::bg::LoadConfig();", "TortoiseBots::bg::LoadBgMapData();",
                       "TortoiseBots::bg::Update(diff);", "TortoiseBots::bg::RegisterScripts();"):
            self.assertIn(needle, text)


@unittest.skipUnless(os.environ.get("BG_MUTATE") == "1", "mutations are run on purpose: BG_MUTATE=1")
class Bg1Mutations(unittest.TestCase):
    """Each check must fail on a broken tree: the mutation is the smallest change that removes the guarantee."""

    def assertFails(self, fn, *args):
        with self.assertRaises(AssertionError):
            fn(*args)

    def test_queue_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace("session->JoinBattlegroundQueue(queueId);", "/* queued */")
        self.assertFails(check_queue_only, mutated)

    def test_add_group_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace("session->JoinBattlegroundQueue(queueId);",
                                           "sBattlegroundMgr->GetBattlegroundQueue(queueId).AddGroup(player, nullptr, ALLIANCE, nullptr, false, 0);")
        self.assertFails(check_queue_only, mutated)

    def test_port_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace("session->HandleBattleFieldPortOpcode(packet);", "BattlegroundMgr::SendToBattleground(player, nullptr);")
        self.assertFails(check_port_only, mutated)

    def test_leave_flag_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace("LeaveBattleground(true, /*withoutDeserterDebuff*/ true);", "LeaveBattleground();")
        self.assertFails(check_leave_flags, mutated)

    def test_float_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgMapData.cpp"
        mutated[rel] = mutated[rel].replace("out.x = position.GetPositionX();", "out.x = 1540.4f;")
        self.assertFails(check_no_float_literal, mutated)

    def test_enabled_default_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace('GetIntDefault("TortoiseBots.Bg.Enable", 1)', 'GetIntDefault("TortoiseBots.Bg.Enable", 0)')
        self.assertFails(check_disabled_is_inert, mutated, CONF.read_text())

    def test_config_default_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace('GetIntDefault("TortoiseBots.Bg.MaxBots", 50)', 'GetIntDefault("TortoiseBots.Bg.MaxBots", 40)')
        self.assertFails(check_config_defaults, mutated, CONF.read_text())

    def test_pool_mutation(self):
        policy = SCHED_POLICY.read_text().replace("bot.sessionEndsMs = now + kPoolBgHoldMs;", "")
        self.assertFails(check_pool_hold, SCHED.read_text(), policy)

    def test_w1_mutation(self):
        mgr = MGR.read_text().replace("if (bot.free && !inBattleground)", "if (bot.free)")
        self.assertFails(check_w1_off_in_bg, mgr)

    def mutate(self, rel, old, new):
        mutated = sources()
        assert old in mutated[rel], f"mutation target missing: {old}"
        mutated[rel] = mutated[rel].replace(old, new)
        return mutated

    def test_create_veto_mutation(self):
        self.assertFails(check_create_veto, self.mutate("forever/src/host/bg/TbBgQueue.cpp", "new BgWorldScript();", ""))

    def test_veto_zero_cap_mutation(self):
        self.assertFails(check_create_veto, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (!s.fillHumanQueues || !s.maxBots || !s.maxInstances)",
            "if (!s.fillHumanQueues)"))

    def test_veto_body_mutation(self):
        self.assertFails(check_create_veto, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "bool const veto = BgVetoCreate(BucketFacts(", "bool const veto = false && BgVetoCreate(BucketFacts("))

    def test_seed_budget_veto_mutation(self):
        self.assertFails(check_create_veto, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "!SeedCreateAllowed(listId, bracketId)", "false"))

    def test_schedule_mutation(self):
        self.assertFails(check_schedule_updates, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            """    for (auto const& [guid, track] : S().bots)
        if (!track.inside && !track.invited)
            buckets.insert(BucketKey{ track.listId, track.bracket });
""", ""))

    def test_drop_mutation(self):
        self.assertFails(check_queue_drop, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "BgQueueDrop const drop = BgQueuedDrop(humanWaiting, orphanMs, queuedMs);",
            "BgQueueDrop const drop = BgQueueDrop::None;"))

    def test_bracket_mutation(self):
        self.assertFails(check_demand_bracket, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "FillFacts(player, map, demandBracket, caps, facts);",
            "FillFacts(player, map, BracketOf(map, player), caps, facts);"))

    def test_caps_mutation(self):
        self.assertFails(check_caps_hold_queued, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "        if (!track.ours)\n            continue;", "        if (false)\n            continue;"))

    def test_caps_double_count_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace("instances.size() + queued.size()", "instances.size()")
        self.assertFails(check_caps_hold_queued, mutated)

    def test_own_bucket_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "caps.ownBucketCounted = queued.count({ candidateList, candidateBracket }) != 0;",
            "caps.ownBucketCounted = true;")
        self.assertFails(check_caps_hold_queued, mutated)

    def test_bracket_not_match_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "        instances.emplace(track.listId, track.instance);",
            "        instances.emplace(track.listId, track.bracket);")
        self.assertFails(check_caps_hold_queued, mutated)

    def test_accept_caps_mutation(self):
        self.assertFails(check_accept_recheck, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "    if (BgAcceptCapsOver(caps))\n        return false;", ""))

    def test_accept_instance_cap_mutation(self):
        self.assertFails(check_accept_recheck, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "    if (BgAcceptCapsOver(caps))",
            "    if (BgAcceptCapsOver(caps) || caps.instancesWithBots > caps.maxInstances)"))

    def test_leftover_reservation_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "            if (!track.demandPlaced)\n                queued.emplace(track.listId, track.bracket);",
            "            queued.emplace(track.listId, track.bracket);")
        self.assertFails(check_caps_hold_queued, mutated)

    def test_serves_mutation(self):
        self.assertFails(check_caps_hold_queued, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "                    track.serves = demand.humans;\n", ""))

    def test_demand_placed_mutation(self):
        self.assertFails(check_caps_hold_queued, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "            fact.demandPlaced = DemandInInstance(track.serves, track.listId);\n", ""))

    def test_botonly_accept_mutation(self):
        self.assertFails(check_accept_recheck, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            """        bool const humanInside = free ? HumanInInstance(track.listId, track.instance)
                                      : MasterEnteredInstance(botGuid, track);""",
            "        bool const humanInside = true;"))

    def test_invited_is_presence_mutation(self):
        self.assertFails(check_accept_recheck, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "bool const humanInside = free ? HumanInInstance(track.listId, track.instance)",
            "bool const humanInside = free ? (HumanInInstance(track.listId, track.instance) || "
            "HumanInvitedToInstance(track.listId, track.instance))"))

    def test_bound_track_mutation(self):
        self.assertFails(check_bound_follows_human, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            """    auto const [humanList, humanInstance] = HumanBattleground(master);
    bool const inTrackMatch = BgHumanInTrackMatch(humanList, humanInstance, track.listId, track.instance);""",
            "    bool const inTrackMatch = master && master->InBattleground();"))

    def test_join_gate_mutation(self):
        self.assertFails(check_bound_follows_human, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            """        // Bg.Enable stays inert for a map the round does not play (AV unless Bg.Maps lists it, random): the fill has nothing to
        // queue there, and the tracking below would only take the bots out of a queue whose invitations are never answered.
        BgMapInfo const* map = PlayedMap(bgTypeId);
        if (!map)
            return;
""", ""))

    def test_master_entered_mutation(self):
        self.assertFails(check_accept_recheck, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            ": MasterEnteredInstance(botGuid, track);",
            ": true;"))

    def test_bound_follow_mutation(self):
        self.assertFails(check_bound_follows_human, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if ((unbound || (followsHuman && !FollowerHoldsQueue(botGuid, track))))", "if (false)"))

    def test_bound_pickup_mutation(self):
        self.assertFails(check_bound_follows_human, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "    TrackQueuedBots();\n", ""))

    def test_master_hold_mutation(self):
        mgr = MGR.read_text().replace("return me && me->IsInWorld() && me->InBattleground();",
                                      "return me && me->IsInWorld() && (me->InBattleground() || me->InBattlegroundQueue());")
        self.assertFails(check_master_hold, mgr)

    def test_master_leave_mutation(self):
        self.assertFails(check_bound_master, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (!track.leaving && BgMasterLeave(false, masterHere, away))",
            "if (false && BgMasterLeave(false, masterHere, away))"))

    def test_off_why_mutation(self):
        self.assertFails(check_map_data_ready, self.mutate("forever/src/host/bg/TbBgMapData.cpp",
            "if (map.offWhy.empty() && map.kind == BgMapKind::Wsg)", "if (!map.offWhy && map.kind == BgMapKind::Wsg)"))

    def test_release_mutation(self):
        self.assertFails(check_spirit_state, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "track.released = player->HasPlayerFlag(PLAYER_FLAGS_GHOST);", "track.released = true;"))

    def test_other_team_healer_mutation(self):
        self.assertFails(check_spirit_state, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "player->IsHostileTo(creature)", "false"))

    def test_healer_wait_mutation(self):
        self.assertFails(check_spirit_state, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (player->GetSpiritHealerGUID() == healer->GetGUID())", "if (true)"))

    def test_no_healer_fallback_mutation(self):
        self.assertFails(check_spirit_state, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "case BgHealerStep::ReviveHere:", "case BgHealerStep::None: //"))

    def test_teleport_mutation(self):
        self.assertFails(check_teleport_track, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            """            if (BotMgr::Instance().IsBot(guid))
            {
                ++itr;
                continue;
            }
""", ""))

    def test_pool_queue_mutation(self):
        sched = SCHED.read_text().replace(
            "facts.inBg = player->InBattleground();",
            "facts.inBg = player->InBattleground() || player->InBattlegroundQueue();")
        self.assertFails(check_pool_hold, sched, SCHED_POLICY.read_text())

    def test_av_node_decode_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgIds.h"
        mutated[rel] = mutated[rel].replace("(group - kAvGroupBase) / 10", "(group - kAvGroupBase) % 10")
        self.assertFails(check_av_ids, mutated)

    def test_av_banner_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgIds.h"
        mutated[rel] = mutated[rel].replace("180418", "180419")
        self.assertFails(check_av_ids, mutated)

    def test_av_parse_mutation(self):
        self.assertFails(check_av_maps, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            'word == "av"', 'word == "avx"'), CONF.read_text())

    def test_av_default_mutation(self):
        self.assertFails(check_av_maps, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            'GetStringDefault("TortoiseBots.Bg.Maps", "wsg,ab")', 'GetStringDefault("TortoiseBots.Bg.Maps", "wsg,ab,av")'),
            CONF.read_text())

    def test_av_template_min_mutation(self):
        self.assertFails(check_av_maps, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "templ->GetMinPlayersPerTeam()", "1"), CONF.read_text())

    def test_av_avmin_mutation(self):
        self.assertFails(check_av_maps, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            'GetIntDefault("TortoiseBots.Bg.Av.MinPlayersPerTeam", 10)',
            'GetIntDefault("TortoiseBots.Bg.Av.MinPlayersPerTeam", 0)'), CONF.read_text())

    def test_av_node_count_mutation(self):
        self.assertFails(check_av_data, self.mutate("forever/src/host/bg/TbBgMapData.cpp",
            "avNodesLoaded != kAvNodeCount", "avNodesLoaded != 14"))

    def test_av_general_mutation(self):
        self.assertFails(check_av_data, self.mutate("forever/src/host/bg/TbBgMapData.cpp",
            "a general spawn is missing on map 30", "a general spawn is missing"))

    def test_av_general_condition_mutation(self):
        self.assertFails(check_av_data, self.mutate("forever/src/host/bg/TbBgMapData.cpp",
            "(!generalSpawn[0] || !generalSpawn[1])", "(false)"))

    def test_av_unlisted_map_mutation(self):
        self.assertFails(check_av_maps, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "|| !S().mapOn[slot]", "|| false"), CONF.read_text())

    def test_fill_gate_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (want && !pairMissing && fillable)", "if (want && !pairMissing)"))

    def test_fill_release_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "            ReleaseBucketReservations(demand.listId, demand.bracket, canMatch ? \"max-bots\" : \"unfillable\",\n"
            "                marginsOnly ? charge.release : nullptr);\n", ""))

    def test_fill_both_sides_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "held0 + available0 >= coreMin && held1 + available1 >= coreMin",
            "held0 + available0 >= coreMin || held1 + available1 >= coreMin")
        self.assertFails(check_fill_minimum, mutated)

    def test_fill_budget_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "bool const fillable = canMatch && plan.fit && charge.fit && !releaseTotal;",
            "bool const fillable = canMatch && !releaseTotal;"))

    def test_fill_budget_rule_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace("coreNeed[0] + coreNeed[1] > budget",
                                            "coreNeed[0] + coreNeed[1] >= budget")
        self.assertFails(check_fill_minimum, mutated)

    def test_fill_release_accounting_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "            tracks = TrackFacts();\n", ""))

    def test_fill_release_track_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "        S().bots.erase(found);\n", ""))

    def test_fill_waiting_mutation(self):
        self.assertFails(check_fill_minimum, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "BgBucketCanMatch(coreMin, bucket.waiting[0], available[0], bucket.waiting[1], available[1])",
            "BgBucketCanMatch(coreMin, BgSideHeld(bucket, 0), available[0], BgSideHeld(bucket, 1), available[1])"))

    def test_fill_plan_waiting_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "coreNeed[side] = facts.waiting[side] >= coreMin ? 0 : coreMin - facts.waiting[side];",
            "coreNeed[side] = BgSideHeld(facts, side) >= coreMin ? 0 : coreMin - BgSideHeld(facts, side);")
        self.assertFails(check_fill_minimum, mutated)

    def test_fill_charge_mutation(self):
        self.assertFails(check_fill_charge, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "bool const fillable = canMatch && plan.fit && charge.fit && !releaseTotal;",
            "bool const fillable = canMatch && plan.fit;"))

    def test_fill_charge_rule_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace("if (floorBots > cap)", "if (false)")
        self.assertFails(check_fill_charge, mutated)

    def test_fill_charge_held_mutation(self):
        mutated = sources()
        rel = "forever/src/host/bg/TbBgQueue.cpp"
        mutated[rel] = mutated[rel].replace("if (track.ours)\n            ++facts.heldBots;", "")
        self.assertFails(check_fill_charge, mutated)

    def test_fill_release_margin_mutation(self):
        self.assertFails(check_fill_charge, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "marginsOnly ? charge.release : nullptr", "nullptr"))

    def test_map_drain_inside_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (BgDrainKeepsActiveMatch(insideListId, listId))", "if (player->InBattleground())"))

    def test_map_drain_rule_mutation(self):
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace(
            "return insideListId != 0 && insideListId == drainedListId;", "return insideListId != 0;")
        self.assertFails(check_fill_charge, mutated)

    def test_map_drain_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "        if (wasOn[slot] && !s.mapOn[slot])\n            DrainMap(listIds[slot]);\n", ""))

    def test_map_drain_decline_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (SendPort(player, listId, false))", "if (false)"))

    def test_map_drain_slots_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (!invited && !HoldsQueueSlot(player, listId))", "if (!invited)"))

    def test_map_drain_tracked_only_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "for (ObjectGuid const guid : BotMgr::Instance().BotGuids())", "for (auto const& [guid, track] : S().bots)"))

    def test_map_drain_bracket_mutation(self):
        self.assertFails(check_map_reload_drain, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "            BracketOfSlot(player, listId, found == S().bots.end() ? 0 : found->second.bracket);",
            "            found == S().bots.end() ? 0 : found->second.bracket;"))

    def test_random_get_type_mutation(self):
        # one compare back on the picked map: a random match then reads as WSG/AB/AV and never matches its own queue
        self.assertFails(check_random_queue, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "MatchListId(battleground) == listId)", "std::uint32_t(battleground->GetTypeID()) == listId)"),
            CONF.read_text())

    def test_random_unlisted_map_mutation(self):
        # random played while one of the core's maps is not in Bg.Maps: a random pick can land on a map the round did not fill
        self.assertFails(check_random_queue, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "    if (map->kind == BgMapKind::Random && !RandomMapsListed(*map))\n        return nullptr;\n", ""),
            CONF.read_text())

    def test_random_by_map_mutation(self):
        # the random entry answers the by-map lookup on its bracket map: every WSG match reads as random
        mutated = sources()
        rel = "forever/src/host/bg/TbBgMapData.cpp"
        mutated[rel] = mutated[rel].replace("        if (map.kind == BgMapKind::Random)\n            continue;\n", "")
        self.assertFails(check_random_queue, mutated, CONF.read_text())

    def test_random_smallest_min_mutation(self):
        # the smallest minimum instead of the largest: a random queue fills for the cheapest map and starts the costliest below it
        mutated = sources()
        rel = "ai/playerbot/policy/bg/BgQueuePolicy.h"
        mutated[rel] = mutated[rel].replace("min = std::max(min, map.effectiveMin);",
            "min = min ? std::min(min, map.effectiveMin) : map.effectiveMin;")
        self.assertFails(check_random_queue, mutated, CONF.read_text())

    def test_random_reload_drain_mutation(self):
        # removing `av` while `random` stays listed leaves list-32 bots queued for a queue the round no longer answers
        self.assertFails(check_random_queue, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "    if (wasRandomPlayed && s.mapOn[3] && !PlayedMap(kRandomListId))\n        DrainMap(kRandomListId);\n", ""),
            CONF.read_text())

    def test_random_accept_disabled_mutation(self):
        # a pending list-32 invitation is accepted after its map stopped being played
        self.assertFails(check_random_queue, self.mutate("forever/src/host/bg/TbBgQueue.cpp",
            "if (!PlayedMap(track.listId))", "if (false)"), CONF.read_text())

    def test_random_impossible_limits_mutation(self):
        # a random list whose largest minimum does not fit its smallest side is left on and underfilled
        mutated = sources()
        rel = "forever/src/host/bg/TbBgMapData.cpp"
        mutated[rel] = mutated[rel].replace("largestMin > smallestMax", "false")
        self.assertFails(check_random_queue, mutated, CONF.read_text())


if __name__ == "__main__":
    unittest.main()
