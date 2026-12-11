"""`.bot summon` (#842, reviews of PR #844): who may summon which bot, and the party change made only by a summon that goes ahead.

The rules are pure and driven by standalone tests this file compiles and runs, also against mutants of their headers:
  * forever/src/host/TbSummonPartyPure.h (the party change and the entry into the caller's copy, decided on the state the join would
    make) by forever/tools/test_summon_party.cpp;
  * forever/src/host/player/TbPlayerAuthPure.h (DecideSummon, InCallersOwnParty, SummonStampCaller) and
    behavior/SummonConditionPolicy.h (SummonDialsFor) by forever/tools/test_summon_authority.cpp.
The glue pins below hold the order the rules rely on:

  * HandleSummon asks the party rule before the summon service (which may raise the bot), changes no party itself, keys the wait by
    caller and bot, reads "your party" as InCallersOwnParty, and hands the service only the dials the caller's own rights open;
  * h4::TeleportBotNextTo decides with h4::SummonPartyFactsOf, joins (GroupWith) after every other check of the teleport, leaves only
    Player::TeleportTo after the join, never takes a join back, and claims the copy only after the teleport started;
  * the staged join and its undo are gone from BotMgr; the copy's entry rules are read by BotMgr::ReadCopyEntry, which changes nothing.

Run: python3 -m unittest forever/tools/test_summon_party_wiring.py
"""
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "forever" / "src"
HEADER = SRC / "host" / "TbSummonPartyPure.h"
TEST = ROOT / "forever" / "tools" / "test_summon_party.cpp"
AUTH_TEST = ROOT / "forever" / "tools" / "test_summon_authority.cpp"
AUTH = SRC / "host" / "player" / "TbPlayerAuthPure.h"
DIALS = ROOT / "behavior" / "SummonConditionPolicy.h"


def read(path):
    return path.read_text(encoding="utf-8")


def function_body(text, signature_regex):
    m = re.search(signature_regex, text)
    if not m:
        raise AssertionError(f"signature not found: {signature_regex}")
    depth, i = 1, m.end()
    while depth:
        c = text[i]
        depth += c == "{"
        depth -= c == "}"
        i += 1
    return text[m.end():i - 1]


def run_unit(header_text):
    """Compile the unit test against `header_text`; (passed, output)."""
    with tempfile.TemporaryDirectory() as tmp:
        holder = pathlib.Path(tmp) / "host"
        holder.mkdir(parents=True)
        (holder / "TbSummonPartyPure.h").write_text(header_text)
        exe = pathlib.Path(tmp) / "test_summon_party"
        built = subprocess.run(["g++", "-std=c++17", "-O0", "-Wall", "-Wextra", "-I", tmp, str(TEST), "-o", str(exe)],
                               capture_output=True, text=True)
        if built.returncode != 0:
            return False, built.stderr
        ran = subprocess.run([str(exe)], capture_output=True, text=True)
        return ran.returncode == 0, ran.stdout


def run_auth_unit(auth_text, dials_text):
    """Compile the authority test against the two headers; (passed, output)."""
    with tempfile.TemporaryDirectory() as tmp:
        (pathlib.Path(tmp) / "host" / "player").mkdir(parents=True)
        (pathlib.Path(tmp) / "behavior").mkdir()
        (pathlib.Path(tmp) / "host" / "player" / "TbPlayerAuthPure.h").write_text(auth_text)
        (pathlib.Path(tmp) / "behavior" / "SummonConditionPolicy.h").write_text(dials_text)
        exe = pathlib.Path(tmp) / "test_summon_authority"
        built = subprocess.run(["g++", "-std=c++17", "-O0", "-Wall", "-Wextra", "-I", tmp, str(AUTH_TEST), "-o", str(exe)],
                               capture_output=True, text=True)
        if built.returncode != 0:
            return False, built.stderr
        ran = subprocess.run([str(exe)], capture_output=True, text=True)
        return ran.returncode == 0, ran.stdout


MUTANTS = [
    ("pull-out-of-other-party", "if (f.botHasGroup && !f.botInCallersGroup)", "if (false)"),
    ("enter-foreign-copy", "if (f.instanceOwned && !f.instanceOwnedByCallersGroup)", "if (false)"),
    ("claim-owned-copy", "plan.claim = !f.instanceOwned;", "plan.claim = true;"),
    ("no-join", "plan.join = join;", "plan.join = false;"),
    ("gm-bot-joins", "if (!f.destInstanceable || f.botIsGameMaster)", "if (!f.destInstanceable)"),
    ("convert-full-party", "if (f.callerHasGroup && !f.callerGroupIsRaid && f.callerGroupMembers >= 5)", "if (false)"),
    ("join-under-another-leader", "if (f.callerHasGroup && !f.callerLeadsGroup)", "if (false)"),
    ("join-with-invite", "if (f.invitePending)", "if (false)"),
    ("raid-when-off", "if (f.callerHasGroup && f.callerGroupIsRaid && !f.raidsEnabled)", "if (false)"),
    ("raid-past-40", "if (f.callerHasGroup && f.callerGroupIsRaid && f.callerGroupMembers >= 40)", "if (false)"),
    ("skip-access", "if (!f.accessCode.empty())", "if (false)"),
    ("skip-full", "if (f.copyFull)", "if (false)"),
    ("skip-lock", "if (!f.lockCode.empty())", "if (false)"),
    ("skip-raid-group", "if (f.mapNeedsRaidGroup && !wouldBeRaid)", "if (false)"),
    ("cap-a-bound-bot", "bool const staysFree = f.botFree && !join;", "bool const staysFree = f.botFree;"),
    ("no-cap", "if (staysFree && f.freeCapReached)", "if (false)"),
    ("entry-only-when-joining", "if (f.changesMap)", "if (f.changesMap && join)"),
]

AUTH_MUTANTS = [
    ("party-reaches-owned", "inCallersParty && bot.poolUnowned && bot.hirer == 0 &&", "inCallersParty &&"),
    ("party-reaches-hire", "inCallersParty && bot.poolUnowned && bot.hirer == 0 &&", "inCallersParty && bot.poolUnowned &&"),
    ("party-reaches-invited-pool-bot", "(bot.master == 0 || bot.master == caller.guid))", "true)"),
    ("raid-is-your-party", "return sameGroup && (!groupIsRaid || sameSubgroup);", "return sameGroup;"),
    ("party-gets-owner-dials", "right.ownRights = right.verdict == Verdict::Allowed;\n    if", "right.ownRights = true;\n    if"),
    ("stamp-per-bot", "return caller.account != 0 ? ((std::uint64_t(1) << 63) | caller.account) : caller.guid;", "return 0;"),
]

DIALS_MUTANTS = [
    ("party-revives", "        dials.revive = false;\n", ""),
    ("party-in-combat", "        dials.allowInCombat = false;\n", ""),
    ("party-repairs", "        dials.repair = false;\n", ""),
]


class SummonPartyRule(unittest.TestCase):
    def test_unit_passes(self):
        ok, out = run_unit(read(HEADER))
        self.assertTrue(ok, out)
        self.assertIn(" 0 failed", out)

    def test_unit_kills_every_mutant(self):
        header = read(HEADER)
        for name, original, mutant in MUTANTS:
            with self.subTest(mutant=name):
                self.assertEqual(header.count(original), 1, f"{name}: anchor not unique")
                ok, _ = run_unit(header.replace(original, mutant, 1))
                self.assertFalse(ok, f"mutant {name} survived the unit test")


class SummonAuthorityRule(unittest.TestCase):
    def test_unit_passes(self):
        ok, out = run_auth_unit(read(AUTH), read(DIALS))
        self.assertTrue(ok, out)
        self.assertIn(" 0 failed", out)

    def test_unit_kills_every_mutant(self):
        auth, dials = read(AUTH), read(DIALS)
        for name, original, mutant in AUTH_MUTANTS:
            with self.subTest(mutant=name):
                self.assertEqual(auth.count(original), 1, f"{name}: anchor not unique")
                ok, _ = run_auth_unit(auth.replace(original, mutant, 1), dials)
                self.assertFalse(ok, f"mutant {name} survived the unit test")
        for name, original, mutant in DIALS_MUTANTS:
            with self.subTest(mutant=name):
                self.assertEqual(dials.count(original), 1, f"{name}: anchor not unique")
                ok, _ = run_auth_unit(auth, dials.replace(original, mutant, 1))
                self.assertFalse(ok, f"mutant {name} survived the unit test")


class SummonPartyWiring(unittest.TestCase):
    TELEPORT = r"TeleportResult TeleportBotNextTo\(Player\* source, Player\* dest, bool revive, Rec& rec,[^)]*bool joinDestParty, bool markPractice\)\s*\{"
    SUMMON = r"bool HandleSummon\(Player\* player, Caller const& caller, OwnerScope const& scope, std::string_view tail\)\s*\{"

    def test_handler_asks_the_rule_first_and_moves_no_party(self):
        body = function_body(read(SRC / "host" / "player" / "TbPlayerCmd.cpp"), self.SUMMON)
        for gone in ("Ungroup(", "GroupWith(", "TrySetOwningGroup(", "JoinPartyStaged("):
            self.assertNotIn(gone, body)                                   # the handler changes no party itself
        plan = body.index("h4::PlanSummonParty(h4::SummonPartyFactsOf(bot, player))")
        self.assertIn("plan.Refused()", body)
        self.assertLess(plan, body.index("RequestGroupSummon("))            # before the service (which may raise the bot)
        self.assertLess(plan, body.index("h4::TeleportBotNextTo("))
        self.assertIn("/*joinDestParty*/ true", body[body.index("RequestGroupSummon("):])
        tele = body[body.index("h4::TeleportBotNextTo("):]
        self.assertIn("/*joinDestParty*/ true", tele[:tele.index(";")])

    def test_handler_rights_party_wait_and_dials(self):
        body = function_body(read(SRC / "host" / "player" / "TbPlayerCmd.cpp"), self.SUMMON)
        self.assertIn("InCallersOwnParty(", body)                           # a raid is your subgroup, not the whole raid
        self.assertIn("SameSubGroup(player, bot)", body)
        self.assertIn("DecideSummon(caller, facts, inCallersParty)", body)
        self.assertIn("SummonStampOf(caller, ", body)                       # the wait is the caller's own
        self.assertIn("StampSummon(caller, ", body)
        self.assertNotIn("SummonStamps()[bot", body)
        self.assertIn("SummonDialsFor(dials, right.ownRights)", body)       # owner dials follow the caller's own rights
        self.assertLess(body.index("SummonDialsFor("), body.index("RequestGroupSummon("))
        cmd = read(SRC / "host" / "player" / "TbPlayerCmd.cpp")
        facts = function_body(cmd, r"BotFacts FactsOf\(Player\* requester, Player\* bot, OwnerScope const& scope\)\s*\{")
        self.assertIn("facts.poolUnowned = BotMgr::Instance().IsPoolBot(guid) && !BotMgr::Instance().IsOwnedBot(guid)", facts)
        self.assertIn("!HireLifecycle::Instance().IsHired(guid)", facts)
        self.assertIn("!ClaimLifecycle::Instance().IsClaimed(", facts)
        self.assertNotIn("SummonStamps()[bot", cmd)                         # `revive here` stamps the caller's wait too

    def test_service_passes_the_join_through(self):
        cpp = read(SRC / "host" / "TbHostSummon.cpp")
        self.assertIn("conditions.allowMasterDead, joinDestParty);", cpp)
        self.assertIn("allowDeadDestination, true,\n        joinDestParty);", cpp)
        # The group-accept route keeps the old rule (no join).
        flow = read(SRC / "host" / "TbHostSummonFlow.cpp")
        self.assertIn("RequestGroupSummon(inviter, bot, conditions);", flow)

    def test_teleport_joins_last_and_never_undoes(self):
        body = function_body(read(SRC / "host" / "TbH4.cpp"), self.TELEPORT)
        plan = body.index("PlanSummonParty(SummonPartyFactsOf(source, dest))")
        join = body.index("GroupWith(source->GetGUID(), dest->GetGUID(), partyPlan.intoRaid)")
        self.assertLess(plan, join)
        # Every refusal of the teleport's own checks and of the rule comes before the join ...
        before = body[:join]
        for code in ('"bad-target"', '"teleporting"', '"in-flight"', '"in-combat"', '"dead"', '"already-on-map"', "partyPlan.code"):
            self.assertIn(code, before)
        # ... the join's own failure leaves nothing (JoinParty takes down a party it made) ...
        after = body[join:]
        first = after.index("return refuse(")
        self.assertIn("if (!error.empty())", after[:first])
        # ... and the only refusal of the summon path after it is Player::TeleportTo's: from the join to the end of the summon branch
        # nothing else returns, and after the instance block the teleport's own refusal is the only one.
        branch_end = body.index("        else\n", join)
        self.assertNotIn("return refuse(", body[join:branch_end][body[join:branch_end].index("joined = true;"):])
        self.assertNotIn("CheckEntry(", body[body.index("if (joinDestParty)"):branch_end])   # the entry is the rule's
        tail = body[body.index("TeleportToOptions const options"):]
        self.assertEqual(tail.count("return refuse("), 1)
        self.assertLess(tail.index("source->TeleportTo(destination"), tail.index("return refuse("))
        self.assertIn('"teleport-refused"', tail)
        for gone in ("UndoStagedJoin", "CommitStagedJoin", "JoinPartyStaged", "RemoveFromGroup", "Disband(", "Ungroup("):
            self.assertNotIn(gone, body)
        # The claim follows only a teleport that started.
        started = body.index("if (!started)")
        claim = body.index("TrySetOwningGroup(")
        self.assertLess(started, claim)
        self.assertEqual(body.count("TrySetOwningGroup("), 1)
        self.assertIn("if (partyPlan.claim)", body)

    def test_facts_reader_and_copy_entry_change_nothing(self):
        h4 = read(SRC / "host" / "TbH4.cpp")
        facts = function_body(h4, r"SummonPartyFacts SummonPartyFactsOf\(Player\* bot, Player\* caller\)\s*\{")
        self.assertIn("BotMgr::ReadCopyEntry(bot, map)", facts)
        self.assertIn("if (f.changesMap && !f.botIsGameMaster)", facts)
        mgr = read(SRC / "TbBotMgr.cpp")
        entry = function_body(mgr, r"BotMgr::CopyEntryFacts BotMgr::ReadCopyEntry\(Player\* who, Map\* copy\)\s*\{")
        for gone in ("PlayerCannotEnter", "CannotEnter(", "AddMember", "RemoveFromGroup", "GroupWith", "BindMaster", "SetFree"):
            self.assertNotIn(gone, entry)                                   # no abort path, no state change
        for read_ in ("Satisfy(", "CanJoinInstanceLock(", "GetPlayersCountExceptGMs()", "GetPlayerCapacity()", "FreeMapCapFor(", "CONFIG_INSTANCE_IGNORE_RAID"):
            self.assertIn(read_, entry)
        self.assertNotIn("GetMaxPlayers()", entry)                        # the configured cap is the core's admission rule
        for gone in ("JoinPartyStaged", "UndoStagedJoin", "CommitStagedJoin", "StagedJoin"):
            self.assertNotIn(gone, mgr)
            self.assertNotIn(gone, read(SRC / "TbBotMgr.h"))


if __name__ == "__main__":
    unittest.main()
