#!/usr/bin/env python3
"""Wiring pins for the player role/spec/talents commands.

The pure word rule is compiled and checked by tools/test_player_role.cpp; this file pins what a source test can:
the player role command reaches the GameMaster path's own write (h3::ApplyRoleSpec), that write stores the role and the
spec tab before one kit rebuild, a spec-only write leaves the role alone, the respec clears the combat config only when it
can spend a point, and the addon channel advertises both verbs.

Run: python3 -m unittest tools/test_player_role_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ORDERS = ROOT / "forever/src/host/TbOrders.cpp"
GROUPFINDER = ROOT / "forever/src/host/TbHostGroupFinder.cpp"
ORDER_API = ROOT / "forever/src/host/TbOrdersApi.h"
PLAYER = ROOT / "forever/src/host/player/TbPlayerCmd.cpp"
TALENTS = ROOT / "forever/src/host/TbTalents.cpp"
ADDON_PURE = ROOT / "forever/src/host/TbAddonVerbsPure.h"
ADDON_VERBS = ROOT / "forever/src/host/TbAddonVerbs.cpp"


def read(path):
    return path.read_text()


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end() - 1)
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class RoleWiring(unittest.TestCase):
    def setUp(self):
        self.orders = read(ORDERS)
        self.api = read(ORDER_API)
        self.player = read(PLAYER)
        self.talents = read(TALENTS)

    def test_api_declares_the_one_write(self):
        self.assertIn("struct RoleSpecWrite", self.api)
        for field in ("bool roleSet = false;", "uint8 role = 0;", "int8 specTab = -2;"):
            self.assertIn(field, self.api)
        self.assertIn("bool ApplyRoleSpec(Player* bot, RoleSpecWrite const& write, bool& engineNow, std::string& code, std::string& detail);", self.api)

    def test_apply_writes_role_and_spec_before_one_kit_rebuild(self):
        body = function_body(self.orders, r"bool ApplyRoleSpec\(Player\* bot, RoleSpecWrite const& write[^)]*\)\s*\{")

        def at(text):
            self.assertIn(text, body)
            return body.index(text)

        settle = at("SettleRoleSpecOrder(")
        plan = at("PlanTankOrder(")
        role = at("if (eff.roleSet)")
        stored = at("PlayerbotAIStorage::Instance().SetPlayerForcedRole(guid, eff.role);")
        spec = at("PlayerbotAIStorage::Instance().SetPlayerForcedSpecTab(guid, eff.specTab);")
        kit = at("ApplyKit(ai, eff.roleSet ? eff.role : ai->GetForcedRole(), eff.roleSet);")
        refit = at("autogear::RefitRecordedGearMode(bot);")
        self.assertLess(settle, plan, "the role/spec order settles before the tank-kit refusal and the writes")
        self.assertLess(plan, role, "the tank-kit refusal comes before a role is stored")
        self.assertLess(role, stored)
        self.assertLess(stored, spec, "the role is stored before the spec tab")
        self.assertLess(spec, kit, "one kit rebuild after both stores")
        self.assertLess(kit, refit, "the gear refit follows the kit rebuild")
        # A real player has no bot kit: the tank rule and the role map are for bot characters.
        self.assertIn("bool const hostBot = BotMgr::Instance().IsBot(guid);", body)
        self.assertIn("eff.roleSet && hostBot", body)
        self.assertIn("if (hostBot)", body)
        self.assertIn("PlayerbotAIStorage::Instance().GetPlayerLastingRole(guid)", body,
                      "the settle needs the lasting role: a spec order onto another tree rewrites the tank role the protection order gave")
        self.assertIn("PlayerbotAIStorage::Instance().GetPlayerForcedRole(guid)", body,
                      "the settle writes the active role only while it is that tank (a run's temporary role stays active)")
        self.assertIn('code = "temporary-role";', body)
        self.assertLess(body.index('code = "temporary-role";'), body.index("SettleRoleSpecOrder("),
                        "a spec order is refused before it settles on a bot whose role a run or a fill holds")
        # #1029 follow-up #5: the guard asks the holders directly, so a run leader whose lasting role is already tank is refused too.
        self.assertIn("SpecWriteRefused(", body)
        self.assertIn("RoleHeldByFeature(bot)", body)
        holds = function_body(self.orders, r"bool RoleHeldByFeature\(Player\* bot\)\s*\{")
        self.assertIn("FillHoldsBot", holds)
        self.assertIn("ListingHoldsBot", holds)
        self.assertIn("IsCrewMember", holds)
        self.assertIn("LiveRunMember(", holds)
        self.assertNotIn("rec->stopped", holds)
        # No engine: the stored values wait for the first tick, and the strategy snapshots are invalidated. A role-only write
        # carries no spec change, so it must invalidate them too (#5).
        self.assertIn("ai::slice::aistore::InvalidateStrategySnapshots(guid.GetCounter());", body)
        self.assertIn("else if (hostBot && (specChanged || eff.roleSet))", body)
        # The gear mode is refitted only when the tab really changed, so a bare role does not re-gear a hire.
        self.assertIn("bool const specChanged = eff.specTab >= -1 && eff.specTab != oldSpecTab;", body)
        self.assertIn("if (specChanged)\n            autogear::RefitRecordedGearMode(bot);", body)

    def test_lasting_role_release_drops_the_tank_stance_before_the_rebuild(self):
        # A lasting `none` returns the bot to its own role, but the ordered tank kit leaves the warrior in Defensive
        # Stance and HasTankSignal reads the stance as a tank: the aura goes before the rebuild, or the rebuild reads
        # the old tank and builds the protection kit again (which the next tick keeps).
        body = function_body(self.orders, r"bool ApplyRoleSpec\(Player\* bot, RoleSpecWrite const& write[^)]*\)\s*\{")
        self.assertIn("bot->RemoveAurasDueToSpell(71);", body)
        self.assertLess(body.index("bot->RemoveAurasDueToSpell(71);"),
                        body.index("ApplyKit(ai, eff.roleSet ? eff.role : ai->GetForcedRole(), eff.roleSet);"),
                        "the tank stance is dropped before the kit rebuild reads the automatic role")
        self.assertIn("if (eff.roleSet && eff.lasting && eff.role == 0 && hostBot && bot->GetClass() == CLASS_WARRIOR &&", body)
        self.assertIn("DefaultSpecRole(unsigned(bot->GetClass()), bot->GetLevel(), AiFactory::GetPlayerSpecTab(bot))", body,
                      "a protection warrior's own talents keep the tank read, so its stance is not dropped")
        # The shield alone is the starter tank's read; from Defensive Stance's level the stance is the tank read.
        factory = read(ROOT / "forever/src/slice/SliceAiFactory.cpp")
        self.assertIn("hybrid::WarriorShieldIsTankSignal(player->GetLevel())", factory)

    def test_gm_paths_share_the_write(self):
        role = function_body(self.orders, r"bool SetBotRole\(Player\* bot, uint8 role[^)]*\)\s*\{")
        self.assertIn("ApplyRoleSpec(bot, write, engineNow, code, detail)", role)
        self.assertIn("ai->SetMovementStrategy(\"follow\");", role)
        queued = self.orders[self.orders.index('if (o.verb == "role")'):self.orders.index('if (o.verb == "rekit")')]
        self.assertIn("ApplyRoleSpec(bot, write, engineNow, code, detail)", queued)
        spec = self.orders[self.orders.index('if (o.verb == "spec")'):self.orders.index("// ---- O6:")]
        self.assertIn("ApplyRoleSpec(bot, write, engineNow, code, detail)", spec)
        self.assertIn("write.specTab = int8(std::atoi(o.arg.c_str()));", spec)

    def test_spec_without_an_engine_settles_through_apply_role_spec(self):
        # `.tb spec` on a bot with no brain must settle the tab against the stored role (a lasting dps role plus a protection tab
        # becomes the tank order); a direct tab write skips that and leaves the two disagreeing.
        body = function_body(self.orders, r"bool HandleSpec\([^)]*\)\s*\{")
        self.assertNotIn("SetPlayerForcedSpecTab", body, "`.tb spec` must not write the tab directly")
        no_engine = body[body.index("if (!ai)"):body.index("Order order;", body.index("if (!ai)"))]
        self.assertIn("RoleSpecWrite write;", no_engine)
        self.assertIn("write.specTab = int8(tab);", no_engine)
        self.assertNotIn("write.roleSet", no_engine, "a spec write names no role: the protection tab becomes the tank order in the settle")
        self.assertNotIn("write.lasting", no_engine)
        self.assertIn("ApplyRoleSpec(bot, write, engineNow, code, detail)", no_engine)
        self.assertIn('rec.S("status", "refused").S("code", code).T("msg", detail);', no_engine)

    def test_role_spec_word_waits_while_a_feature_holds_the_role(self):
        # #1029 follow-up: `.bot role <bot> <spec word>` rebuilds the kit, so it is refused while a run, fill or finder group holds
        # the role; a bare role word stays allowed. The check runs after the word parses and before the write.
        role = function_body(self.player, r"bool HandleRoleVerb\([^)]*\)\s*\{")
        call = "RoleSpecWordRefused(self, parsed.isSpec, h3::RoleHeldByFeature(bot))"
        self.assertIn(call, role)
        self.assertLess(role.index(call), role.index("h3::ApplyRoleSpec("),
                        "a held spec word is refused before the write")
        self.assertIn('"temporary-role"', role)
        self.assertIn("bool RoleHeldByFeature(Player* bot);", self.api)

    def test_player_commands_route_and_parse_before_writing(self):
        self.assertIn('if (verb == "role")', self.player)
        self.assertIn('if (verb == "talents")', self.player)
        role = function_body(self.player, r"bool HandleRoleVerb\([^)]*\)\s*\{")
        self.assertIn("ParseRoleWord(unsigned(bot->GetClass()), wordText)", role)
        self.assertLess(role.index("ParseRoleWord"), role.index("ApplyRoleSpec"), "a refused word changes nothing")
        self.assertIn("RoleWordError::NoSuchSpec", role)
        self.assertIn('"no-spec"', role)
        self.assertIn('"bad-role"', role)
        self.assertIn("DecideOwnerOrHirer(caller, FactsOf(player, bot, scope))", role)
        talents = function_body(self.player, r"bool HandleTalentsVerb\([^)]*\)\s*\{")
        self.assertIn("talents::Apply(bot, reset)", talents)
        self.assertIn('"respec-failed"', talents)

    def test_respec_drops_the_spent_entries_and_keeps_the_spec_tab(self):
        # The core validates rank-0 entries too (row gates and parent edges), so a respec must erase the spent entries,
        # not zero them; forever/tools/test_talents.cpp models that rule against the policy. The tab is picked before
        # the entries go, so the re-spend stays in the spec the bot already played.
        self.assertIn("RespecKeepsEntry(entry.GrantedRanks)", self.talents)
        self.assertIn("std::erase_if(working.Entries", self.talents)
        self.assertLess(self.talents.index("countTabs(working);"), self.talents.index("std::erase_if(working.Entries"))
        self.assertLess(self.talents.index("PickSpecTabForBot("), self.talents.index("std::erase_if(working.Entries"))
        self.assertLess(self.talents.index("std::erase_if(working.Entries"), self.talents.index("entry.Rank = 0;"))
        self.assertIn("if (report.applied > 0)", self.talents)
        self.assertIn("report.respecced = reset;", self.talents)
        self.assertIn("TalentsReport Apply(Player* bot, bool reset)", self.talents)
        self.assertIn("autogear::RefitRecordedGearMode(bot);", self.talents)

    def test_group_finder_listing_holds_a_group_a_player_took_over(self):
        # A player join sets live=false but keeps the members until he leaves: the listing is no longer live, yet the group it
        # became still holds the bot's role.
        body = function_body(read(GROUPFINDER), r"bool ListingHoldsBot\(ObjectGuid const& guid\)\s*\{")
        self.assertIn("listing.members", body)
        self.assertNotIn("listing.live", body)

    def test_whisper_word_is_registered(self):
        context = read(ROOT / "forever/src/slice/SliceAiObjectContext.cpp")
        self.assertIn('creators["talents"] = [](PlayerbotAI* ai) { return new ChangeTalentsAction(ai); };', context)
        self.assertIn('creators["talents"] = [](PlayerbotAI* ai) { return new ChatCommandTrigger(ai, "talents"); };', context)
        self.assertIn("ai/playerbot/strategy/actions/ChangeTalentsAction.cpp",
                      read(ROOT / "forever/SLICE-W4.txt"))

    def test_addon_advertises_both_verbs(self):
        pure = read(ADDON_PURE)
        self.assertIn('word == "role" || word == "talents"', pure)
        verbs = read(ADDON_VERBS)
        for verb in ("role", "talents"):
            self.assertIn(f'addon::RegisterVerb("{verb}",', verbs)


if __name__ == "__main__":
    unittest.main()
