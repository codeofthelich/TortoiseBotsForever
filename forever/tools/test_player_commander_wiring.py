#!/usr/bin/env python3
"""Wiring pins and mutations for the player commander (TBF #300 round R1: `.bot commander bind|unbind|status`).

The core calls cannot run without a server, so these tests pin where the handler stands, what it shares with `.tb master`
and which files it may not touch; the decision table itself runs through forever/tools/test_player_commander.cpp.
With PLAYER_CMDR_MUTATE=1 (run on the build VM) each mutation of the pure header is compiled with the real unit test and
must turn it red:
  owner-check-lead-only     the owner rule stops at the lead, so a pool bot in the party binds
  bg-check-dropped          a bind in a battleground or arena is accepted
  remote-gate-uses-inparty  the Remote shape reads the InParty switch
  unnamed-bot-skipped       InParty takes a party bot the bind did not name
  already-bound-dropped     a second binding is accepted
  fill-fact-dropped         a fill bot of the caller's party is refused as not-yours
  remote-fill-accepted      the Remote shape takes a fill bot instead of refusing fill-in-party
"""
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src"
PLAYER = SRC / "host" / "player"
TOOLS = ROOT / "forever" / "tools"
TEST = TOOLS / "test_player_commander.cpp"
PURE = PLAYER / "TbPlayerCommanderPure.h"
HANDLER = PLAYER / "TbPlayerCommander.cpp"
ORDERS = PLAYER / "TbPlayerCmdOrders.cpp"
ADDON = PLAYER / "TbPlayerCommanderAddon.cpp"
RUN = PLAYER / "TbPlayerCmdRun.cpp"
INFO = SRC / "host" / "TbAddonInfo.cpp"


def read(path):
    return Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end() - 1 if source[m.end() - 1] == "{" else m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class Wiring(unittest.TestCase):
    def setUp(self):
        self.cmd = read(PLAYER / "TbPlayerCmd.cpp")
        self.handler = read(HANDLER)
        self.orders_players = read(ORDERS)
        self.run_cmd = read(RUN)
        self.info = read(INFO)
        self.addon = read(ADDON)
        self.hdr = read(PLAYER / "TbPlayerCommander.h")
        self.pure = read(PURE)
        self.orders = read(SRC / "host" / "TbOrders.cpp")
        self.orders_hdr = read(SRC / "host" / "TbH3.h")
        self.scripts = read(SRC / "TbScripts.cpp")
        self.binding = read(SRC / "host" / "cmd" / "TbCmdBinding.cpp")
        self.binding_hdr = read(SRC / "host" / "cmd" / "TbCmdBinding.h")
        self.binding_pure = read(SRC / "host" / "cmd" / "TbCmdBindingPure.h")
        self.life = read(SRC / "host" / "cmd" / "TbCmdBindingLifePure.h")
        self.unit = read(TEST)

    def test_dispatch_routes_commander(self):
        dispatch = function_body(self.cmd, r"bool Dispatch\(Player\* player, std::string_view rest\)\s*\{")
        self.assertIn('if (verb == "commander")', dispatch)
        self.assertIn("cmdr::HandleCommander(player, caller, scope, AfterFirstWord(rest))", dispatch)
        # Before the unknown-verb refusal: an unknown `.bot` word still answers with the help hint.
        self.assertLess(dispatch.index('if (verb == "commander")'), dispatch.index('"unknown-verb"'))
        self.assertIn('#include "host/player/TbPlayerCommander.h"', self.cmd)

    def test_help_rows_are_gated_by_the_gates(self):
        help_body = function_body(self.cmd, r"bool HandleHelp\(Player\* player, Caller const& caller\)\s*\{")
        self.assertIn("cmdr::SurfaceOn()", help_body)
        for row in (".bot commander bind <LeadBot>", ".bot commander unbind", ".bot commander status", ".bot commander view on|off"):
            self.assertIn(row, help_body)
        surface = function_body(self.handler, r"bool SurfaceOn\(\)\s*\{")
        self.assertIn("CommanderSurfaceOn(Gates())", surface)
        # The three switches are read once, in the host file that already reads the bot configuration (TbOrders.cpp), so the
        # new player file needs no compat pre-include of its own. The read is the singleton the engine's Initialize fills;
        # PlayerbotAIConfig::instance() is a separate function-static object nobody initializes, so it always reads defaults.
        gates = function_body(self.orders, r"RemoteCommander::FeatureGates Gates\(\)\s*\{")
        self.assertIn("sPlayerbotAIConfig", gates)
        self.assertNotIn("PlayerbotAIConfig::instance()", gates)
        for key in ("remoteCommander", "dungeonSelfClear", "botLfgGroups"):
            self.assertIn(f"config.{key}", gates)
        self.assertNotIn("PlayerbotAIConfig.h", self.handler)

    def test_master_and_player_bind_share_one_body(self):
        master = function_body(self.orders, r"bool HandleMaster\(ChatHandler\* handler, Trinity::ChatCommands::Tail tail\)\s*\{")
        self.assertIn("ApplyMaster(commander, who.bots, who.leader, rows)", master)
        bind = function_body(self.handler, r"Outcome Bind\(Player\* player, Caller const& caller, OwnerScope const& scope, std::string_view tail\)\s*\{")
        self.assertIn("h3::ApplyMaster(player, attempt.bots, lead, rows)", bind)
        # The shared body is the only place the host writes a binding, notes the card or rebuilds a kit.
        apply_body = function_body(self.orders, r"void ApplyMaster\(Player\* commander, std::vector<Player\*> const& bots, Player\* leader, std::vector<MasterRow>& rows\)\s*\{")
        for needle in ("BindBotMaster", "ClearBotMaster", "SetCommander(", "IsBgBind", "cmd::NoteMaster(", "QueueRekit("):
            self.assertIn(needle, apply_body)
        self.assertNotIn("BindBotMaster", master)
        self.assertNotIn("SetCommander(", master)
        self.assertNotIn("cmd::NoteMaster(", master)
        self.assertIn("void ApplyMaster(Player* commander, std::vector<Player*> const& bots, Player* leader, std::vector<MasterRow>& rows);", self.orders_hdr)
        self.assertIn("struct MasterRow", self.orders_hdr)

    def test_bind_is_all_or_nothing(self):
        bind = function_body(self.handler, r"Outcome Bind\(Player\* player, Caller const& caller, OwnerScope const& scope, std::string_view tail\)\s*\{")
        # Every bound row is released when one row failed, before the refusal answers, and the release keeps the caller's
        # master (the bots are its own characters).
        self.assertIn("ReleaseBinding(boundBots)", bind)
        self.assertNotIn("h3::ApplyMaster(nullptr", bind)
        self.assertIn('"bind-failed"', bind)
        failure_answer = bind.index('return Refused("commander bind", "bind-failed", failure->detail')
        self.assertLess(bind.index("ReleaseBinding(boundBots)"), failure_answer)

    def test_unbind_releases_the_whole_saved_binding(self):
        unbind = function_body(self.handler, r"Outcome Unbind\(Player\* player\)\s*\{")
        # The saved record is the truth, not ResolveBinding's live-party filter: a member that left the party or is offline goes too.
        self.assertIn("cmd::ReleasePlayerBinding(player->GetGUID(), binding)", unbind)
        self.assertIn("cmd::ReleaseResult::NotBound", unbind)
        self.assertNotIn("ResolveBinding", unbind)
        self.assertNotIn("ClearBotMaster", unbind)                      # the caller owns the bots: the master stays
        release = function_body(self.binding,
            r"ReleaseResult ReleasePlayerBinding\(ObjectGuid commander, ReleasedBinding& out\)\s*\{")
        self.assertIn("it->second.members", release)                    # the record's members as saved
        self.assertIn("NormalBoundTo(commander)", release)              # and h3's live pairs
        self.assertIn("L::ReleaseSet(", release)
        self.assertIn("h3::SetCommander(", release)
        self.assertIn("store::Erase(", release)                         # the row goes, so a restart cannot restore it
        self.assertIn("RestoreFollower(", release)
        self.assertIn("DropPending(commander)", release)
        self.assertNotIn("ClearBotMaster", release)
        self.assertNotIn("ApplyPartyAction", release)                   # the player bind never made a party to clean up
        self.assertIn("ReleaseResult ReleasePlayerBinding(ObjectGuid commander, ReleasedBinding& out);",
            self.binding_hdr)
        self.assertIn("enum class ReleaseResult", self.binding_hdr)
        self.assertIn("struct ReleasedBinding", self.binding_hdr)

    def test_unbind_ends_the_entry_of_an_offline_member(self):
        # The failing case of the re-check: a saved member is offline, so h3's filtered read answers unbound for it while its entry is still
        # there. The release must clear the entry the binding wrote, or the pair reads valid again on a re-login under the same master and the
        # player's unbind is undone ("already-bound" for a fresh bind, the bot on the caller's card).
        release = function_body(self.binding,
            r"ReleaseResult ReleasePlayerBinding\(ObjectGuid commander, ReleasedBinding& out\)\s*\{")
        self.assertIn("L::ReleaseClearsEntry(h3::StoredCommander(guid).GetCounter(), commander.GetCounter())", release)
        self.assertNotIn("CommanderGuid", release)                      # the live pair alone is not the release's source of truth
        # The same entry rule ends a binding a group hook released, and one battleground bind.
        lifecycle = function_body(self.binding,
            r"void ReleaseCommander\(ObjectGuid commander, L::End end(?:, Group\* partyGroup = nullptr, bool partyKnown = false)?\)\s*\{")
        self.assertIn("L::ReleaseClearsEntry(h3::StoredCommander(member).GetCounter(), commander.GetCounter())", lifecycle)
        bg = self.binding[self.binding.index("void ReleaseBgMember("):self.binding.index("void RunBgCheck(")]
        self.assertIn("h3::StoredCommander(botGuid) == commanderGuid", bg)

    def test_unbind_says_an_incomplete_release_and_holds_only_a_lead_it_took(self):
        # HIGH 2: the row's DELETE is confirmed before the answer claims the binding is over; an unconfirmed (or kept) row is an ERR with the
        # incomplete text.
        release = function_body(self.binding,
            r"ReleaseResult ReleasePlayerBinding\(ObjectGuid commander, ReleasedBinding& out\)\s*\{")
        self.assertIn("store::EraseResult const erased = store::Erase(commander.GetCounter())", release)
        self.assertIn("erased == store::EraseResult::Pending", release)   # a delete the database did not confirm is an incomplete release
        self.assertIn("ReleaseResult::RowKept", release)
        self.assertIn("L::MayHoldAfterRelease(", release)
        self.assertIn("out.hold = out.lead", release)
        unbind = function_body(self.handler, r"Outcome Unbind\(Player\* player\)\s*\{")
        self.assertIn("cmd::ReleaseResult::RowKept", unbind)
        self.assertIn("facts.rowKept =", unbind)
        self.assertIn('"release-incomplete"', unbind)
        self.assertIn("UnbindKeptText()", unbind)
        self.assertIn("binding.hold", unbind)                           # the stay goes to the released lead, never to the saved one blindly
        self.assertIn("binding.leadReleased", unbind)                   # an offline released lead is still reported as offline
        self.assertIn("StayOutcome::Elsewhere", unbind)
        self.assertIn("facts.released = binding.bots.size()", unbind)   # the count is the bots really released
        pure = self.pure
        self.assertIn("bool rowKept = false;", pure)
        self.assertIn("Elsewhere,", pure)
        self.assertIn("UnbindKeptText()", pure)

    def test_a_bind_waits_for_a_pending_release(self):
        # The already-bound fact must include a release a group hook recorded and the tick has not run: ResolveBinding
        # answers false there, and a bind taken in that window would drop the pending cleanup in NoteMaster.
        attempt = function_body(self.handler, r"BindAttempt ReadBindAttempt\([^)]*\)\s*\{")
        self.assertIn("cmd::BindingBusy(player->GetGUID())", attempt)
        self.assertNotIn("ResolveBinding", attempt)
        busy = function_body(self.binding, r"bool BindingBusy\(ObjectGuid commander\)\s*\{")
        self.assertIn("HasPending(commander)", busy)
        self.assertIn("BoundTo(commander)", busy)
        self.assertIn("it->second.members", busy)
        self.assertIn("L::BindingPresent(", busy)
        self.assertIn("PresentFacts", busy)
        self.assertIn("bool BindingBusy(ObjectGuid commander);", self.binding_hdr)

    def test_unbind_reports_the_hold_that_really_happened(self):
        unbind = function_body(self.handler, r"Outcome Unbind\(Player\* player\)\s*\{")
        # The stay order's answer is read: a refused hold is reported as one, with the recovery command, never as a hold.
        self.assertIn("h3::QueueOrder(lead, stay, code, detail, seq)", unbind)
        self.assertIn("StayOutcome::Refused", unbind)
        self.assertIn("StayOutcome::NoLead", unbind)
        self.assertIn("UnbindLines(facts)", unbind)
        self.assertNotIn("holds where it stands", unbind)              # the line is built once, in the pure header
        lines = function_body(self.pure, r"inline std::vector<std::string> UnbindLines\(UnbindFacts const& facts\)\s*\{")
        self.assertIn("StayOutcome::Refused", lines)
        self.assertIn("StayOutcome::NoLead", lines)
        self.assertIn("holds where it stands", lines)
        self.assertIn(".bot stay ", lines)
        self.assertIn('"not-bound"', unbind)

    def test_status_lists_the_lead_first_and_marks_the_dead(self):
        status = function_body(self.handler, r"Outcome Status\(Player\* player\)\s*\{")
        self.assertIn("ordered.push_back(leadGuid)", status)
        self.assertIn("(dead)", status)
        self.assertIn('commander status: you command ', status)        # the human line; the ACK is Emit's
        self.assertIn('"not-bound"', status)

    def test_the_owner_rule_covers_every_member(self):
        # The lead is members[0]; FirstNotOwned walks all of them, so the failing case (only a non-lead member foreign)
        # is caught before any write.
        bind = function_body(self.handler, r"Outcome Bind\(Player\* player, Caller const& caller, OwnerScope const& scope, std::string_view tail\)\s*\{")
        self.assertLess(bind.index("JudgeBind(attempt.facts)"), bind.index("h3::ApplyMaster(player"))
        self.assertIn("Tier::Owner", self.handler)
        first = function_body(self.pure, r"inline Member const\* FirstNotOwned\(BindFacts const& facts\)\s*\{")
        self.assertIn("for (std::size_t i = 0; i < facts.members.size(); ++i)", first)
        self.assertIn("if (!MemberOwned(facts.members[i]))", first)
        owner = function_body(self.pure, r"inline bool OwnerOfAll\(BindFacts const& facts\)\s*\{")
        self.assertIn("FirstNotOwned(facts) == nullptr", owner)

    def test_a_hire_of_the_caller_counts_as_owned(self):
        # A hired companion is not on the caller's Battle.net account, so Decide answers not-yours for it; the recorded
        # hirer is what makes it the caller's for the bind. The host reads it from the hire ledger, and the pure rule
        # covers only the not-yours row.
        member = function_body(self.pure, r"inline bool MemberOwned\(Member const& member\)\s*\{")
        self.assertIn("member.verdict == Verdict::Allowed", member)
        self.assertIn("(member.hireOfCaller || member.fillOfCaller) && member.verdict == Verdict::NotYours", member)
        self.assertIn("bool hireOfCaller = false;", self.pure)
        self.assertIn("bool fillOfCaller = false;", self.pure)
        attempt = function_body(self.handler, r"BindAttempt ReadBindAttempt\([^)]*\)\s*\{")
        self.assertIn("entry.hireOfCaller = HiredByCaller(player, member);", attempt)
        hired = function_body(self.handler, r"bool HiredByCaller\(Player const\* hirer, Player const\* bot\)\s*\{")
        self.assertIn("HireLifecycle::Instance().GetMaster(bot->GetGUID())", hired)
        self.assertIn("recorded == hirer->GetGUID()", hired)
        self.assertIn('#include "runtime/HireLifecycle.h"', self.handler)

    def test_a_fill_bot_of_the_callers_party_counts_as_owned(self):
        # #1270: a Group Finder fill bot of the caller's party is not on the caller's account, so Decide answers not-yours;
        # the fill's live claim for the caller's entry is what makes it the caller's. The host reads it from the fill and
        # the orders path reads the same fact; the pure rule refuses a Remote bind and another player's or released bot.
        member = function_body(self.pure, r"inline bool MemberOwned\(Member const& member\)\s*\{")
        self.assertIn("member.fillOfCaller", member)
        attempt = function_body(self.handler, r"BindAttempt ReadBindAttempt\([^)]*\)\s*\{")
        self.assertIn("entry.fillOfCaller = FilledByCaller(player, member);", attempt)
        filled = function_body(self.handler, r"bool FilledByCaller\(Player const\* player, Player const\* bot\)\s*\{")
        self.assertIn("lfg::FillClaimsBotFor(player->GetGUID(), bot->GetGUID())", filled)
        self.assertIn("bool FilledByCaller(Player const* player, Player const* bot);", self.hdr)
        self.assertIn('#include "host/TbHostLfgFill.h"', self.handler)
        self.assertIn("member.fillOfCaller = FilledByCaller(player, bot);", self.orders_players)
        fill_claim = function_body(self.pure, r"inline Member const\* FirstFillOutOfParty\(BindFacts const& facts\)\s*\{")
        self.assertIn("facts.members[i].fillOfCaller", fill_claim)
        judge = function_body(self.pure, r"inline BindDecision JudgeBind\(BindFacts const& facts\)\s*\{")
        self.assertLess(judge.index("FirstHireOutOfParty(facts)"), judge.index("FirstFillOutOfParty(facts)"))
        self.assertIn('"fill-in-party"', self.pure)
        fill_header = read(SRC / "host" / "TbHostLfgFill.h")
        fill_service = read(SRC / "host" / "TbHostLfgFill.cpp")
        self.assertIn("bool FillClaimsBotFor(ObjectGuid const& player, ObjectGuid const& bot);", fill_header)
        claims = function_body(fill_service, r"bool FillClaimsBotFor\(ObjectGuid const& player, ObjectGuid const& bot\)\s*\{")
        self.assertIn("S().entries.find(player.GetCounter())", claims)
        self.assertIn("claim.bot == bot", claims)

    def test_a_hire_whose_end_is_queued_is_refused(self):
        # A companion removed from its group is queued for dismissal and deleted on a later tick whatever party it stands in
        # by then (the drain reads the hire record, not the group). The host asks the lifecycle, and the pure rule refuses
        # before any write, in both shapes.
        self.assertIn("bool pendingDismissal = false;", self.pure)
        ending = function_body(self.pure, r"inline Member const\* FirstEndingHire\(BindFacts const& facts\)\s*\{")
        self.assertIn("facts.members[i].hireOfCaller && facts.members[i].pendingDismissal", ending)
        attempt = function_body(self.handler, r"BindAttempt ReadBindAttempt\([^)]*\)\s*\{")
        self.assertIn("entry.pendingDismissal = HireLifecycle::Instance().IsDismissalPending(member->GetGUID());", attempt)
        self.assertLess(attempt.index("entry.hireOfCaller = HiredByCaller(player, member);"),
                        attempt.index("IsDismissalPending(member->GetGUID())"))
        judge = function_body(self.pure, r"inline BindDecision JudgeBind\(BindFacts const& facts\)\s*\{")
        self.assertLess(judge.index("FirstEndingHire(facts)"), judge.index("FirstHireOutOfParty(facts)"))
        self.assertIn('"hire-ending"', self.pure)

    def test_the_binding_end_spares_the_commanders_hire(self):
        # The end of an in-party binding takes the party's bots out of the group and clears their master. A companion the commander
        # hired is neither: the hire lifecycle reads a removed hire as a dismissal (the character is deleted), and the hirer is the
        # master the hire follows.
        party = function_body(self.binding, r"void ApplyPartyAction\(ObjectGuid commander, Meta const& m, L::End end, Group\* group\)\s*\{")
        self.assertIn("L::ReleaseTakes(BotMgr::Instance().IsBot(slot.guid), HiredByCommander(slot.guid, commander))", party)
        release = function_body(self.binding,
            r"void ReleaseCommander\(ObjectGuid commander, L::End end(?:, Group\* partyGroup = nullptr, bool partyKnown = false)?\)\s*\{")
        self.assertIn("if (L::ReleaseTakes(BotMgr::Instance().IsBot(bot), HiredByCommander(bot, commander)))", release)
        self.assertIn("h3::SetCommander(bot, ObjectGuid::Empty)", release)
        hired = function_body(self.binding, r"bool HiredByCommander\(ObjectGuid bot, ObjectGuid commander\)\s*\{")
        self.assertIn("HireLifecycle::Instance().GetMaster(bot) == commander", hired)
        self.assertIn('#include "runtime/HireLifecycle.h"', self.binding)
        self.assertIn("return isHostBot && !hiredByCommander;", self.life)

    def test_the_refusal_order_is_the_table(self):
        judge = function_body(self.pure, r"inline BindDecision JudgeBind\(BindFacts const& facts\)\s*\{")
        order = [
            "facts.nameCount == 0 || facts.nameCount > kMaxParty",
            "facts.raidWord",
            "RC::BindingKindEnabled(kind, facts.gates)",
            "facts.callerInBg || facts.leadInBg",
            "facts.callerAlreadyBound",
            "!facts.leadFound",
            "!facts.leadIsBot",
            "!facts.leadGrouped",
            "facts.partyIsRaid || facts.partySize > kMaxParty",
            "facts.callerInLeadParty",
            "!facts.callerInLeadParty",
            "!facts.namedNotInParty.empty()",
            "!(facts.callerLeadsParty || (facts.partyWord && facts.leadLeadsParty)) : !facts.leadLeadsParty",
            "facts.otherPlayerInRemoteParty",
            "facts.unnamedBotInParty",
            "FirstNotOwned(facts)",
            "FirstEndingHire(facts)",
            "FirstHireOutOfParty(facts)",
            "FirstFillOutOfParty(facts)",
            "FirstForeign(facts)",
        ]
        positions = []
        for needle in order:
            self.assertIn(needle, judge, f"refusal row missing: {needle}")
            positions.append(judge.index(needle))
        self.assertEqual(positions, sorted(positions), "the refusal rows are out of order")
        # The pure rule names every code of the table.
        for code in ("usage", "unsupported", "disabled", "battleground", "already-bound", "not-found", "not-a-bot",
                     "not-grouped", "raid", "in-party", "not-in-party", "not-leader", "player-in-party", "unnamed-bot",
                     "hire-ending", "hire-in-party", "fill-in-party"):
            self.assertIn(f'"{code}"', self.pure, f"refusal code {code} missing")

    def test_battleground_and_tokens_come_first(self):
        commander = function_body(self.handler, r"bool HandleCommander\(Player\* player, Caller const& caller, OwnerScope const& scope, std::string_view tail\)\s*\{")
        self.assertIn("HasToken(words)", commander)
        self.assertIn('"tokens are for .tb"', commander)
        self.assertLess(commander.index("HasToken(words)"), commander.index('verb == "bind"'))
        self.assertIn('verb == "view"', commander)
        self.assertIn("Emit(player, View(player, args))", commander)    # view arrives in R4
        self.assertNotIn("not ported yet", commander)
        bg = function_body(self.handler, r"bool InBattleground\(Player const\* player\)\s*\{")
        self.assertIn("GetBattlegroundId() != 0", bg)
        self.assertIn("IsBattlegroundOrArena()", bg)

    def test_no_group_surgery_and_no_new_sources_of_truth(self):
        code = strip_comments(self.handler)
        for forbidden in ("Group::AddMember", "->AddMember(", "AddGroup(", "RemoveMember", "ChangeLeader", "SetLeader",
                          "Invite", "AddMember("):
            self.assertNotIn(forbidden, code, f"the bind changed the group: {forbidden}")
        for forbidden in ("CharacterDatabase", "WorldDatabase", "PQuery", "PExecute", "->Execute(", "Query("):
            self.assertNotIn(forbidden, code, f"a raw database call in the bind: {forbidden}")

    def test_new_files_are_native_host_code(self):
        for path, text in ((HANDLER, self.handler), (ADDON, self.addon), (PURE, self.pure)):
            self.assertNotIn("compat/", text, f"{path.name} includes the translation layer")
            for line in strip_comments(text).splitlines():
                if "TbCompat_" in line:
                    self.fail(f"{path.name} names a compat helper: {line.strip()}")
        for text in (self.handler, self.addon):
            self.assertIn("#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1", text)
        # The pure header is core-free: it includes the shared gates and the player rule only.
        for line in self.pure.splitlines():
            if line.strip().startswith("#include") and '"' in line:
                self.assertRegex(line, r'"(runtime/RemoteCommanderPolicy\.h|host/player/TbPlayerAuthPure\.h)"')
        self.assertIn("#include <cstdint>", self.pure)

    def test_the_off_build_still_links(self):
        off = self.handler.split("#else", 1)[1]
        self.assertIn("bool HandleCommander(Player*, Caller const&, OwnerScope const&, std::string_view) { return false; }", off)
        self.assertIn("RemoteCommander::FeatureGates Gates()", off)
        off_addon = self.addon.split("#else", 1)[1]
        self.assertIn("void RegisterAddonVerbsCommander() { }", off_addon)

    def test_addon_verb_and_tokens(self):
        self.assertIn("addon::RegisterVerb(\"commander\", &HandleCommanderVerb)", self.addon)
        for token in ("commander:bind", "commander:unbind", "commander:status", "commander:view"):
            self.assertIn(f'addon::Advertise("{token}")', self.addon)
        run = function_body(self.addon, r"void HandleCapturedVerb\(Player\* requester, std::string_view word, std::string_view args\)\s*\{")
        self.assertIn("SetReplySink(&lines)", run)
        self.assertIn("Dispatch(requester, rest)", run)
        self.assertIn("SetReplySink(nullptr)", run)
        self.assertLess(run.index("SetReplySink(nullptr)"), run.index("addon::Send(requester, line)"))
        self.assertIn("TortoiseBots::player::cmdr::RegisterAddonVerbsCommander();", self.scripts)

    def test_one_builder_two_transports(self):
        emit = function_body(self.handler, r"void Emit\(Player\* player, Outcome const& outcome\)\s*\{")
        self.assertIn("Say(player, line)", emit)
        self.assertIn("addon::pure::AckLine(outcome.intent, outcome.scope, outcome.count, outcome.detail)", emit)
        self.assertIn("addon::pure::ErrLine(outcome.intent, outcome.code, outcome.message)", emit)
        # One wire line per answer: the ACK/ERR is built once, in Emit.
        self.assertEqual(self.handler.count("AckLine("), 1)
        self.assertEqual(self.handler.count("ErrLine("), 1)
        self.assertIn("struct Outcome", self.hdr)

    def test_the_required_unit_cases_are_named(self):
        for case in (
            "bind_refuses_foreign_member_not_lead", "valid_remote_and_inparty_bind", "no_lead_name_usage",
            "six_names_usage", "raid_word_unsupported", "remote_off_when_RemoteCommander_0",
            "inparty_on_with_selfclear_only", "battleground_refused_for_caller_or_lead", "already_bound_refused",
            "lead_not_found_or_not_a_bot", "lead_not_grouped_refused", "raid_group_refused",
            "caller_in_lead_party_needs_inparty", "inparty_shape_needs_caller_in_party",
            "named_bot_not_in_party_refused", "lead_does_not_lead_its_party", "inparty_caller_does_not_lead",
            "remote_party_with_player_refused", "inparty_unnamed_bot_refused", "owner_of_all_includes_lead",
            "bind_accepts_the_callers_hire_inparty", "remote_bind_refuses_the_callers_hire",
            "remote_bind_refuses_a_delisted_hire", "hire_does_not_cover_other_rows_or_other_hirers",
            "bind_refuses_a_hire_that_is_already_ending",
            "gm_owner_rows_pass", "foreign_member_refused_after_owner_rows",
            "battleground_wins_over_already_bound", "caller_in_party_wins_over_not_leader",
            "unnamed_bot_wins_over_owner", "every_refusal_has_a_stable_code_and_text",
            "unbind_reports_the_hold_that_really_happened", "unbind_says_an_incomplete_release",
            "unbind_holds_only_a_lead_it_released",
            "cmd_refuses_unowned_bound_bot", "valid_order_accepted", "cmd_allowlist_rejects_unknown_and_token",
            "cmd_place_cursor_refused", "order_off_inparty_when_remote_0", "order_needs_the_surface_and_a_card",
            "battleground_refused_after_the_switch", "cmd_refuses_in_run_member", "cmd_accepts_the_callers_hire",
            "read_cmd_reply_stance_and_engage", "read_cmd_reply_bot_scope", "read_cmd_reply_error",
            "read_cmd_reply_place_rows", "read_cmd_reply_waiting_head", "read_cmd_reply_tasks",
            "read_cmd_reply_is_bounded", "read_cmd_reply_no_reply",
            "read_cmd_reply_error_before_a_head_is_not_the_answer", "read_cmd_reply_result_words_after_the_scope",
            "read_cmd_reply_read_head_keeps_its_payload", "read_cmd_reply_confirmed_count_is_what_took_the_order",
            "read_cmd_reply_place_with_nothing_placed", "read_cmd_reply_end_without_a_count_keeps_the_head",
            "cmd_rate_limit_and_tick_budget", "cmd_per_commander_tick_budget_isolates_commanders_and_ignores_refused",
        ):
            self.assertIn(f"case: {case}", self.unit, f"missing case {case}")
        # The failing case comes first, before any other block.
        self.assertLess(self.unit.index("case: bind_refuses_foreign_member_not_lead"),
                        self.unit.index("case: valid_remote_and_inparty_bind"))

    # ---- R2: `.bot cmd <order>` ----

    def test_dispatch_routes_cmd(self):
        dispatch = function_body(self.cmd, r"bool Dispatch\(Player\* player, std::string_view rest\)\s*\{")
        self.assertIn('if (verb == "cmd")', dispatch)
        self.assertIn("cmdr::HandleCmdOrder(player, caller, scope, AfterFirstWord(rest))", dispatch)
        self.assertLess(dispatch.index('if (verb == "cmd")'), dispatch.index('"unknown-verb"'))
        self.assertIn('#include "host/player/TbPlayerCommander.h"', self.cmd)
        header = self.hdr
        self.assertIn("bool HandleCmdOrder(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail);", header)

    def test_cmd_handler_runs_the_same_tb_cmd_body(self):
        # The order is the `.tb cmd` body itself, never a copy: the file carries no order judge of its own.
        file = self.orders_players
        self.assertIn("cmd::HandleCmd(&capture, handleTail)", strip_comments(file))
        self.assertNotIn("run::Issue", strip_comments(file))
        self.assertNotIn("#include \"host/run/", file)
        # The capture handler carries the caller's session, so h3::SenderPlayer(handler) is the caller and every check inside
        # HandleCmd (CheckBotAccess, the place access check, the run's outside-order rule, the card log) runs as written.
        capture = function_body(file, r"class SessionCapture final : public ChatHandler\s*\{")
        self.assertIn("explicit SessionCapture(WorldSession* session) : ChatHandler(session)", capture)
        self.assertIn("void SendSysMessage(std::string_view text, bool", capture)
        self.assertIn("WorldSession*", file)
        handler = function_body(file, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("SessionCapture capture(player->GetSession())", handler)
        # A cursor placement a chat `place` left pending is answered on the caller's own chat before the capture, so its
        # `error code=cancelled` line is not read as the order's refusal.
        self.assertIn("place::CancelPending(player->GetGUID(), &pending)", handler)
        self.assertIn('#include "host/cmd/TbPlace.h"', file)
        self.assertIn("ReadCmdReply(capture.lines)", handler)
        self.assertLess(handler.index("cmd::HandleCmd("), handler.index("ReadCmdReply(capture.lines)"))

    def test_cmd_checks_the_owner_rule_before_running(self):
        handler = function_body(self.orders_players, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("JudgeOrder(facts)", handler)
        self.assertLess(handler.index("JudgeOrder(facts)"), handler.index("cmd::HandleCmd("))
        judge = function_body(self.pure, r"inline OrderDecision JudgeOrder\(OrderFacts const& facts\)\s*\{")
        order = ("RC::CommanderSurfaceOn(facts.gates)", "!facts.bound", "RC::OrderAllowed(facts.kind, facts.gates, false, facts.verb)",
                 "PlayerOrderOffText(facts.kind, facts.gates)", "facts.callerInBg", "!MemberOwned(member)")
        positions = []
        for needle in order:
            self.assertIn(needle, judge, f"order row missing: {needle}")
            positions.append(judge.index(needle))
        self.assertEqual(positions, sorted(positions), "the order refusals are out of order")
        self.assertIn("CodeOf(member.verdict)", judge)
        self.assertIn("OrderMemberText(member)", judge)
        member_text = function_body(self.pure, r"inline std::string OrderMemberText\(Member const& member\)\s*\{")
        self.assertIn(".bot run pause", member_text)
        # The caller's card kind is read from the card flags, never guessed from the group alone.
        self.assertIn("cmd::BindingKindOf(player->GetGUID(), kind)", handler)
        self.assertIn("cmd::ResolveBinding(player->GetGUID(), lead, members)", handler)
        self.assertIn("Tier::Owner", handler)
        self.assertIn("FactsOf(player, bot, scope)", handler)
        self.assertIn("HiredByCaller(player, bot)", handler)

    def test_binding_kind_reads_inparty_before_playerled(self):
        # The card's player-led flag is a live fact (the commander holds the party's lead) and an in-party bind must lead the
        # party, so PlayerLed cannot choose the order gate: an in-party card is InParty, the broad kind.
        kind = function_body(self.binding, r"bool BindingKindOf\(ObjectGuid commander, RemoteCommander::BindingKind& kind\)\s*\{")
        self.assertIn("L::FlagSystem", kind)
        self.assertLess(kind.index("L::FlagInParty"), kind.index("L::FlagPlayerLed"))

    def test_cmd_words_are_gated_before_any_card(self):
        handler = function_body(self.orders_players, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("OrderHasToken(args.w)", handler)
        self.assertIn('"tokens are for .tb"', handler)
        self.assertIn("CmdVerbOf(args.w)", handler)
        self.assertIn("IsPlayerCmdVerb(verb)", handler)
        self.assertIn("CmdNamesCursor(args.w, verb)", handler)
        # usage/allowlist/cursor come before the card is read.
        self.assertLess(handler.index("IsPlayerCmdVerb(verb)"), handler.index("ResolveBinding"))
        self.assertLess(handler.index("CmdNamesCursor(args.w, verb)"), handler.index("ResolveBinding"))
        for code in ('"usage"', '"unknown-verb"', '"unsupported"'):
            self.assertIn(code, handler)
        # The allowlist names every player order word and nothing else, in the one list the help line prints too.
        allow = function_body(self.pure, r"inline bool IsPlayerCmdVerb\(std::string const& verb\)\s*\{")
        self.assertIn("PlayerCmdVerbs()", allow)
        verbs = function_body(self.pure, r"inline std::vector<std::string> const& PlayerCmdVerbs\(\)\s*\{")
        for verb in ("move", "walk", "attack", "pull", "pullback", "focus", "cc", "rest", "revive", "stay", "follow",
                     "hold", "stop", "flee", "guard", "stance", "engage", "rebuff", "interrupt", "aoe", "autocc", "sap",
                     "corpserun", "loot", "open", "use", "gossip", "lootmethod", "state", "place", "rally", "fallback",
                     "back", "resume"):
            self.assertIn(f'"{verb}"', verbs, f"allowlist misses {verb}")
        for verb in ("summon", "ritual", "scout", "enter"):
            self.assertNotIn(f'"{verb}"', verbs, f"allowlist leaks {verb}")
        # A `.tb` word that is not a player order answers `unsupported`; the two codes come from the pure rule.
        non_player = function_body(self.pure, r"inline bool IsNonPlayerCmdWord\(std::string const& verb\)\s*\{")
        for verb in ("tele", "summon", "enter", "ritual", "scout"):
            self.assertIn(f'"{verb}"', non_player, f"non-player word list misses {verb}")
        self.assertIn("IsNonPlayerCmdWord(verb) ? Refused(\"cmd\", \"unsupported\"", handler)
        self.assertIn('Refused("cmd", "unknown-verb"', handler)

    def test_cmd_answer_is_one_builder_two_transports(self):
        handler = function_body(self.orders_players, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("Emit(player, outcome)", handler)
        self.assertIn("Refused(", handler)
        # The human summary and the captured rows both ride the one Outcome; the wire line is Emit's.
        self.assertIn("CmdOkLine(verb, reply)", handler)
        self.assertIn("outcome.lines", handler)
        self.assertNotIn("AckLine", self.orders_players)
        self.assertNotIn("ErrLine", self.orders_players)

    def test_cmd_addon_verb_and_help(self):
        self.assertIn('addon::RegisterVerb("cmd", &HandleCmdVerb)', self.addon)
        self.assertIn('addon::Advertise("cmd")', self.addon)
        addon_body = function_body(self.addon, r"void HandleCapturedVerb\(Player\* requester, std::string_view word, std::string_view args\)\s*\{")
        self.assertIn("SetReplySink(&lines)", addon_body)
        self.assertIn("Dispatch(requester, rest)", addon_body)
        self.assertIn("SetReplySink(nullptr)", addon_body)
        self.assertLess(addon_body.index("SetReplySink(nullptr)"), addon_body.index("addon::Send(requester, line)"))
        self.assertIn("HandleCapturedVerb(requester, \"cmd\", args)", self.addon)
        self.assertIn("HandleCapturedVerb(requester, \"commander\", args)", self.addon)
        help_body = function_body(self.cmd, r"bool HandleHelp\(Player\* player, Caller const& caller\)\s*\{")
        self.assertIn(".bot cmd <order>", help_body)
        self.assertIn("cmdr::SurfaceOn()", help_body)
        # The refused-word texts point at `.bot help`, so the help line prints the one list the allowlist uses.
        self.assertIn("cmdr::PlayerCmdVerbList()", help_body)

    def test_docs_list_the_round(self):
        doc = read(ROOT / "docs" / "play" / "commands" / "commander.md")
        self.assertIn("## Player Commander", doc)
        for needle in (".bot commander bind", ".bot commander unbind", ".bot commander status", ".bot commander view on|off", ".bot cmd", "not-yours",
                       "already-bound", "unnamed-bot", "hire-ending", "hire-in-party", "AiPlayerbot.RemoteCommander"):
            self.assertIn(needle, doc)
        commands = read(ROOT / "forever" / "docs" / "TB-COMMANDS.md")
        section = commands.split("## 1a. `.bot` (players)", 1)[1].split("\n## ", 1)[0]
        for needle in (".bot commander bind", ".bot commander unbind", ".bot commander status", ".bot commander view on\\|off", ".bot cmd <order>"):
            self.assertIn(needle, section)
        addon = read(ROOT / "docs" / "play" / "commands" / "addon.md")
        self.assertIn("`commander", addon)
        self.assertIn("`cmd ", addon)

    def test_cmd_rate_limit_and_tick_budget_inside_the_handler(self):
        dispatch = function_body(self.cmd, r"bool Dispatch\(Player\* player, std::string_view rest\)\s*\{")
        # The rate bucket runs inside the handler, after the word is known to be an order, so a refused word always answers.
        self.assertNotIn("AllowOrderDispatch", dispatch)
        self.assertNotIn("AllowOrderDispatch", self.hdr)
        self.assertIn("cmdr::ForgetOrderBudget(", self.cmd)
        handler = function_body(self.orders_players, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("RateAllowsOrder(player, verb)", handler)
        self.assertLess(handler.index("IsPlayerCmdVerb(verb)"), handler.index("RateAllowsOrder("))
        self.assertLess(handler.index("RateAllowsOrder("), handler.index("JudgeOrder(facts)"))
        self.assertLess(handler.index("RateAllowsOrder("), handler.index("cmd::HandleCmd("))
        allow = function_body(self.orders_players, r"bool RateAllowsOrder\([^)]*\)\s*\{")
        self.assertIn("OrderBuckets()", allow)
        self.assertNotIn("TryBegin(", allow)
        self.assertNotIn("TickBudget", allow)
        # Addon cmd verb routes through the same Dispatch, so chat and addon share the rate limit and tick budget.
        addon_body = function_body(self.addon, r"void HandleCapturedVerb\(Player\* requester, std::string_view word, std::string_view args\)\s*\{")
        self.assertIn("Dispatch(requester, rest)", addon_body)
        # Per-player rate bucket and per-commander tick budget reset once per world tick.
        self.assertIn("OrderRateBucket", self.orders_players)
        self.assertIn("OrderTickBudget", self.pure)
        self.assertIn("CommanderTickBudgets", self.orders_players)
        self.assertIn("RecordWork(", self.orders_players)
        self.assertIn("ResetOrderTickBudget()", self.scripts)

    def test_cmd_tick_budget_runs_after_permission_per_commander(self):
        allow = function_body(self.orders_players, r"bool RateAllowsOrder\([^)]*\)\s*\{")
        self.assertIn("OrderBuckets()", allow)
        self.assertNotIn("TryBegin(", allow)
        self.assertNotIn("TickBudget", allow)

        run_order = function_body(self.orders_players, r"void RunOrder\([^)]*\)\s*\{")
        self.assertIn("JudgeOrder(facts)", run_order)
        self.assertIn("TickBudgets().TryBegin(commanderKey)", run_order)
        self.assertLess(run_order.index("JudgeOrder(facts)"), run_order.index("TickBudgets().TryBegin(commanderKey)"))
        self.assertLess(run_order.index("TickBudgets().TryBegin(commanderKey)"), run_order.index("place::CancelPending("))
        self.assertLess(run_order.index("TickBudgets().TryBegin(commanderKey)"), run_order.index("cmd::HandleCmd("))
        self.assertIn("TickBudgets().RecordWork(commanderKey,", run_order)

        forget = function_body(self.orders_players, r"void ForgetOrderBudget\([^)]*\)\s*\{")
        self.assertIn("OrderBuckets().erase(", forget)
        self.assertIn("TickBudgets().Forget(", forget)

    def test_direct_move_checks_distance_and_queue_before_follower_pathfinding(self):
        run_orders = read(SRC / "host" / "run" / "TbRunOrders.cpp")
        do_move = function_body(run_orders, r"OrderAnswer DoMove\([^)]*\)\s*\{")
        direct_block = do_move[do_move.index("if (p.direct)"):do_move.index("MoveCheck const check = CheckLeadMove(")]
        # The follower reads (the navmesh path among them, in TbRunDirectJoin.cpp) come after the lead's own checks.
        path_idx = direct_block.index("directjoin::ReadFollower(")
        self.assertLess(direct_block.index("DirectStepPrecheck("), path_idx)
        self.assertLess(direct_block.index("h3::PreflightOrder(lead,"), path_idx)
        self.assertLess(direct_block.index("h3::PreflightOrder(lead,"), direct_block.index("GetHeightCompat("))
        self.assertLess(direct_block.index("CheckDirectGround("), direct_block.index("IsInLineOfSightCompat("))
        self.assertLess(direct_block.index("CheckDirectLos("), path_idx)
        # Non-direct DoMove and DoWalk also check lead/bot queue capacity before CheckLeadMove pathfinds.
        non_direct = do_move[do_move.index("MoveCheck const check = CheckLeadMove("):]
        self.assertIn("h3::PreflightOrder(lead,", do_move[do_move.index("if (p.direct)"):])
        do_walk = function_body(run_orders, r"OrderAnswer DoWalk\([^)]*\)\s*\{")
        self.assertLess(do_walk.index("h3::PreflightOrder(bot,"), do_walk.index("CheckLeadMove("))

    def test_zero_confirmed_with_refusals_is_error_preserving_rows(self):
        reply_fn = function_body(self.pure, r"inline CmdOutcome ReadCmdReply\(std::vector<std::string> const& lines\)\s*\{")
        self.assertIn("confirmedCount == 0 && out.refused > 0", reply_fn)

    def test_run_is_routed_and_help_rows_are_gated(self):
        dispatch = function_body(self.cmd, r"bool Dispatch\(Player\* player, std::string_view rest\)\s*\{")
        self.assertIn('if (verb == "run")', dispatch)
        self.assertIn("cmdr::HandleRunCommand(player, AfterFirstWord(rest))", dispatch)
        self.assertLess(dispatch.index('if (verb == "run")'), dispatch.index('"unknown-verb"'))
        help_body = function_body(self.cmd, r"bool HandleHelp\(Player\* player, Caller const& caller\)\s*\{")
        self.assertIn(".bot run start [<plan>]", help_body)
        self.assertIn(".bot run pause|resume|stop", help_body)

    def test_run_uses_the_shared_engine_and_the_binding(self):
        handle = function_body(self.run_cmd, r"bool HandleRunCommand\(Player\* player, std::string_view tail\)\s*\{")
        self.assertIn("cmd::ResolveBinding(", handle)
        self.assertIn("cmd::BindingKindOf(", handle)
        # A start runs DriveStart (its JudgeRun is in the pure sequence, tested in test_player_commander.cpp); every other verb is judged here.
        self.assertIn("DriveStart(facts, player->GetGroup() != nullptr, ops)", handle)
        self.assertIn("JudgeRun(facts)", handle)
        self.assertLess(handle.index('if (verb == "start")'), handle.index("JudgeRun(facts)"))
        run_start = function_body(self.run_cmd, r"bool StartRun\(Player\* player, ObjectGuid leadGuid, std::vector<std::string> const& words, bool autoBound\)\s*\{")
        self.assertIn("run::PreflightStart(", run_start)
        self.assertIn("run::StartRun(", run_start)
        self.assertIn("run::StartPlayerLedRun(", run_start)
        self.assertIn("ReadFromWords(", run_start)
        self.assertIn("DungeonRun::ParseStartArgs(", function_body(self.run_cmd, r"bool ReadFromWords\(ai::DungeonPlan const& plan[^)]*\)\s*\{"))
        self.assertIn("ResolvePlan(", run_start)
        control = function_body(self.run_cmd, r"void ControlRun\(Player\* player, ObjectGuid leadGuid, std::string const& verb, std::vector<std::string> const& words\)\s*\{")
        self.assertIn("run::PreflightRunControl(", control)
        for call in ("run::StopRun(", "run::PauseRun(", "run::ResumeRun("):
            self.assertIn(call, control)
        # The game master's own run words are `unsupported`, never `unknown-verb`.
        self.assertIn("IsNonPlayerRunWord(verb)", handle)
        # The handler reads the live run table and the plan table, never a raw query or a core change.
        self.assertIn('#include "host/run/TbRun.h"', self.run_cmd)
        self.assertNotIn("SELECT", self.run_cmd)
        self.assertNotIn("PlayerbotAIConfig::instance()", self.run_cmd)

    def test_addon_run_mutations_share_the_player_handler(self):
        body = function_body(self.info, r"void HandlePlayerRunVerb\(Player\* requester, std::string_view args\)\s*\{")
        self.assertIn("player::cmdr::HandleRunCommand(requester, args)", body)
        self.assertIn("player::SetReplySink(&lines)", body)
        self.assertIn("player::SetReplySink(nullptr)", body)
        self.assertIn("HandlePlayerRunVerb(requester, args)", function_body(self.info, r"void HandleRun\(Player\* requester, std::string_view args\)\s*\{"))

    def test_addon_run_status_reads_a_remote_binding(self):
        body = function_body(self.info, r"void HandleRunStatus\(Player\* requester\)\s*\{")
        self.assertIn("cmd::ResolveBinding(requester->GetGUID(), lead, members)", body)
        self.assertIn('HandlePlayerRunVerb(requester, "status")', body)

    def test_run_rules_and_docs_are_pinned(self):
        self.assertIn("inline bool IsPlayerRunVerb(", self.pure)
        self.assertIn("inline RunDecision JudgeRun(", self.pure)
        self.assertIn("inline std::string PlayerRunVerbList(", self.pure)
        self.assertIn("bool HandleRunCommand(Player* player, std::string_view tail);", self.hdr)
        docs = read(ROOT / "docs" / "play" / "commands" / "commander.md")
        self.assertIn("### Player Runs (`.bot run`)", docs)
        self.assertIn(".bot run start [<plan>]", docs)
        self.assertIn("TBM:ACTION_ACK|run <verb>", docs)

    def test_view_is_one_binding_flag_and_the_cached_perception(self):
        # The verb runs the shared rule, then sets the flag of the caller's binding; every new binding starts off.
        view = function_body(self.handler, r"Outcome View\(Player\* player, std::string_view tail\)\s*\{")
        self.assertIn("cmd::ResolveBinding(player->GetGUID(), lead, members)", view)
        self.assertIn("JudgeView(modeValid, bound, Gates())", view)
        self.assertIn("ParseViewMode(", view)
        self.assertIn("cmd::SetCommanderView(player->GetGUID(), on)", view)
        dispatch = function_body(self.handler, r"bool HandleCommander\([^)]*\)\s*\{")
        self.assertIn("Emit(player, View(player, args))", dispatch)
        self.assertNotIn("not ported yet", self.handler)

        # The flag lives on the binding record (never in the saved row), the card and the telemetry carry it.
        self.assertIn("bool viewOn = false;", self.binding)
        self.assertIn("it->second.viewOn = on;", self.binding)
        self.assertIn("v.viewOn = meta->second.viewOn;", self.binding)
        self.assertIn("bool viewOn = false;", self.binding_pure)
        self.assertIn("b.viewOn = v.viewOn;", self.binding_pure)
        row = function_body(self.binding, r"L::Stored RowOf\(ObjectGuid commander, Meta const& m\)\s*\{")
        self.assertNotIn("viewOn", row)

        # The clock builds one frame per view-on binding from the cached values and sends it on the addon channel.
        feeds = read(SRC / "host" / "cmd" / "TbCmdFeeds.cpp")
        update = function_body(feeds, r"void UpdateView\(uint32 diff\)\s*\{")
        self.assertIn("ViewCommanders()", update)
        self.assertIn("sPlayerbotAIConfig.remoteCommanderViewMs", update)
        self.assertIn("cmd::ResolveBinding(commanderGuid, leadGuid, members)", update)
        self.assertIn("CV::BuildFrame(", update)
        self.assertIn("addon::Send(commander,", update)
        collect = function_body(feeds, r"void Collect\(Player\* lead, std::vector<Player\*> const& bots, CV::Snapshot& snapshot\)\s*\{")
        self.assertIn("ReadCachedGuidList(", collect)
        self.assertIn("GetLastOutcomeName()", collect)
        self.assertIn("HasCachedValue()", feeds)
        # ForeverCore's guid is 128 bits: the frame carries the module's 64-bit unit id, never a raw-guid call.
        self.assertIn("RawOf(guid)", feeds)
        self.assertNotIn("GetRawValue", feeds)
        self.assertIn("void UpdateView(uint32 diff);", read(SRC / "host" / "cmd" / "TbCmdFeeds.h"))
        self.assertIn("void UpdateView(uint32) {}", feeds)
        self.assertIn("TortoiseBots::cmd::UpdateView(diff);", self.scripts)
        self.assertIn("bool SetCommanderView(ObjectGuid commander, bool on);", self.binding_hdr)
        self.assertIn("std::vector<ObjectGuid> ViewCommanders();", self.binding_hdr)
        self.assertIn("bool SetCommanderView(ObjectGuid, bool) { return false; }", self.binding)


MUTANTS = [
    # R3: a run verb is accepted with the run leader switched off
    ("run-surface-gate-dropped",
     '    if (!RC::RunSurfaceOn(facts.gates))\n        return fixed(RunRefusal::Disabled, "disabled", "The run leader is off (AiPlayerbot.DungeonSelfClear = 0).");',
     "    if (false)\n        return fixed(RunRefusal::Disabled, \"disabled\", \"\");"),
    # R3: a run verb is accepted with no binding
    ("run-binding-gate-dropped",
     '    if (!facts.bound)\n        return fixed(RunRefusal::NotBound, "not-bound",',
     "    if (false)\n        return fixed(RunRefusal::NotBound, \"not-bound\","),
    # R3: a Remote card runs with the remote commander switched off
    ("run-shape-gate-dropped",
     "    if (!RC::RunAllowed(facts.kind, facts.gates))",
     "    if (false)"),
    ("hire-fact-dropped",
     "return (member.hireOfCaller || member.fillOfCaller) && member.verdict == Verdict::NotYours;",
     "return member.fillOfCaller && member.verdict == Verdict::NotYours;"),
    # #1270: a fill bot of the caller's party is refused as not-yours
    ("fill-fact-dropped",
     "return (member.hireOfCaller || member.fillOfCaller) && member.verdict == Verdict::NotYours;",
     "return member.hireOfCaller && member.verdict == Verdict::NotYours;"),
    # #1270: a Remote bind takes a fill bot instead of refusing it
    ("remote-fill-accepted",
     "    if (facts.inPartyWord)\n        return nullptr;\n    for (std::size_t i = 0; i < facts.members.size(); ++i)\n        if (facts.members[i].fillOfCaller)",
     "    for (std::size_t i = 0; i < facts.members.size(); ++i)\n        if (facts.members[i].fillOfCaller)"),
    # a hire whose end is already queued taken in anyway: the drain deletes it on a later tick, after the bind was written
    ("ending-hire-bound",
     "if (facts.members[i].hireOfCaller && facts.members[i].pendingDismissal)",
     "if (false)"),
    ("remote-hire-accepted",
     "    if (facts.inPartyWord)\n        return nullptr;\n    for (std::size_t i = 0; i < facts.members.size(); ++i)\n        if (facts.members[i].hireOfCaller)",
     "    for (std::size_t i = 0; i < facts.members.size(); ++i)\n        if (facts.members[i].hireOfCaller)"),
    ("owner-check-lead-only",
     "for (std::size_t i = 0; i < facts.members.size(); ++i)\n        if (!MemberOwned(facts.members[i]))",
     "for (std::size_t i = 1; i < facts.members.size(); ++i)\n        if (!MemberOwned(facts.members[i]))"),
    ("bg-check-dropped", "if (facts.callerInBg || facts.leadInBg)", "if (false)"),
    ("remote-gate-uses-inparty",
     "RC::BindingKind const kind = facts.inPartyWord ? RC::BindingKind::InParty : RC::BindingKind::Remote;",
     "RC::BindingKind const kind = facts.inPartyWord ? RC::BindingKind::InParty : RC::BindingKind::InParty;"),
    ("unnamed-bot-skipped", "if (facts.inPartyWord && facts.unnamedBotInParty)", "if (false)"),
    ("already-bound-dropped", "if (facts.callerAlreadyBound)", "if (false)"),
    ("unbind-claims-a-refused-hold", "switch (facts.stay)", "switch (StayOutcome::Queued)"),
    ("unbind-acks-a-kept-row", "    if (facts.rowKept)\n        lines.push_back", "    if (false)\n        lines.push_back"),
    ("unbind-holds-a-reassigned-lead", "case StayOutcome::Elsewhere:", "case StayOutcome::Queued:"),
    # R2: a bound bot the caller does not own is ordered anyway
    ("owner-check-skipped", "        if (!MemberOwned(member))", "        if (false)"),
    # R2: a GameMaster-only `.tb cmd` word reaches players
    ("allowlist-open",
     "    for (std::string const& known : PlayerCmdVerbs())\n        if (verb == known)\n            return true;\n    return false;",
     "    return true;"),
    # #462: a `.tb` word a player does not own is reported as made up instead of `unsupported`
    ("non-player-word-list-emptied",
     '    static char const* const kWords[] = { "tele", "summon", "enter", "ritual", "scout", "master", "layout", "plan", "run" };',
     "    static char const* const kWords[] = { };"),
    # R2: the cursor anchor reaches the `.tb` pending request from `.bot`
    ("cursor-allowed", '    if (verb != "place")\n        return false;', "    if (false)\n        return false;"),
    # R2: the one-line error reply reads as an ok
    ("reply-error-as-ok", "if (sawError && !head && records == 0)", "if (false)"),
    # R2: a pending placement's cancellation line turns a running order into a refusal
    ("stray-error-refuses-an-order", "if (sawError && !head && records == 0)", "if (sawError)"),
    # R2: a result's words after its scope become part of the scope (`bot:Mage 1`)
    ("scope-takes-last-word", "out.result.find(' ')", "out.result.rfind(' ')"),
    # R2: a read head's payload (`state=`, `set=`, `method=`) is thrown away
    ("read-head-payload-dropped", 'if (status == "read" || status == "shown" || status == "ok")', "if (false)"),
    # R2: the ack counts the head's addressed bots, refused ones included, instead of the executor's confirmed count
    ("confirmed-count-ignored", "    if (confirmed)\n        out.count = confirmedCount;", "    if (false)\n        out.count = confirmedCount;"),
    # R2: the player and the addon are not told how many bots refused
    ("refused-count-dropped", "out.refused = CmdCountValue(refused->value);", "out.refused = 0;"),
    # R2 fix: a placement with zero confirmed bots and refusals is reported as ok instead of an error
    ("zero-confirmed-refusals-as-ok",
     "if (confirmed && confirmedCount == 0 && out.refused > 0)",
     "if (false)"),
    # R2 fix: per-commander tick budget collapsed into one shared slot so one commander starves others
    ("shared-tick-budget-pool",
     "return _budgets[commanderKey].TryBegin();",
     "return _budgets[0].TryBegin();"),
]


def run_unit(header_text):
    """Compile the real unit test against `header_text`; True when every check passes."""
    with tempfile.TemporaryDirectory() as tmp:
        holder = Path(tmp) / "host" / "player"
        holder.mkdir(parents=True)
        (holder / "TbPlayerCommanderPure.h").write_text(header_text)
        exe = Path(tmp) / "test_player_commander"
        built = subprocess.run(["g++", "-std=c++17", "-O0", "-I", tmp, "-I", str(SRC), "-I", str(ROOT), str(TEST), "-o", str(exe)],
                               capture_output=True, text=True)
        if built.returncode != 0:
            return False, built.stderr
        ran = subprocess.run([str(exe)], capture_output=True, text=True)
        return ran.returncode == 0, ran.stdout


if __name__ == "__main__":
    if os.environ.get("PLAYER_CMDR_MUTATE") == "1":
        header = read(PURE)
        ok, out = run_unit(header)
        if not ok:
            print(f"ERROR: the unmutated header fails its own test:\n{out}", file=sys.stderr)
            sys.exit(1)
        survivors = []
        for name, original, mutant in MUTANTS:
            if header.count(original) != 1:
                print(f"ERROR: {name}: anchor found {header.count(original)} times, expected 1", file=sys.stderr)
                sys.exit(1)
            passed, _ = run_unit(header.replace(original, mutant, 1))
            if passed:
                survivors.append(name)
            else:
                print(f"MUTATION CAUGHT: {name}")
        if survivors:
            print(f"ERROR: mutations survived: {survivors}", file=sys.stderr)
            sys.exit(1)
        sys.exit(0)
    unittest.main()
