"""Holy paladin combat seal row: ranged healers pay no seal GCD (spec 02).

The Holy combat row must name `"seal in melee"`, a SealTrigger that also
requires melee reach on the current target, so a holy paladin healing from
range never recasts Seal of Wisdom between Judgement-upkeep seals. Ret keeps
the bare `"seal"` row; Prot uses its own `"prot seal of righteousness"` /
`"prot seal of wisdom"` pair (AiPlayerbot.ProtPaladinDungeonWisdom). The holy
melee-weave rows (AiPlayerbot.HolyPaladinMeleeWeave) must exist without the
dead Crusader Strike row. The medium self and party rows are symmetric on
`"holy light"` / `"holy light on party"` with pace-aware fast-damage rows for
Flash of Light, and the 70-90 % top-up rows prefer downranked Holy Light with
Flash of Light fallback and pace-aware fast-damage Flash of Light.

Run: python3 -m unittest tools/test_holy_paladin_heal_band_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
STRATEGY = ROOT / "ai/playerbot/strategy/paladin/HolyPaladinStrategy.cpp"
STRATEGY_H = ROOT / "ai/playerbot/strategy/Strategy.h"
TRIGGERS_H = ROOT / "ai/playerbot/strategy/paladin/PaladinTriggers.h"
TRIGGERS_CPP = ROOT / "ai/playerbot/strategy/paladin/PaladinTriggers.cpp"
CONTEXT = ROOT / "ai/playerbot/strategy/paladin/PaladinAiObjectContext.cpp"
RET = ROOT / "ai/playerbot/strategy/paladin/RetributionPaladinStrategy.cpp"
PROT = ROOT / "ai/playerbot/strategy/paladin/ProtectionPaladinStrategy.cpp"

ROW = re.compile(
    r'TriggerNode\(\s*"([^"]+)",\s*NextAction::array\(0, new NextAction\("([^"]+)", ([^)]+)\), NULL\)\)'
)

HEAL_ROW = re.compile(r'TriggerNode\(\s*"([^"]+)",\s*NextAction::array\(0,(.*?)NULL\)\)\);', re.S)
ENTRY = re.compile(r'new NextAction\("([^"]+)",\s*([^)]+)\)')
ACTION_VALUE = {name: int(v) for name, v in re.findall(r"(ACTION_\w+)\s*=\s*(\d+)", STRATEGY_H.read_text())}


def method_body(path, cls, method):
    """Body of `void <cls>::<method>(...)` (brace-matched)."""
    text = path.read_text()
    start = text.index("void %s::%s" % (cls, method))
    open_brace = text.index("{", start)
    depth = 0
    for i in range(open_brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace:i + 1]
    raise AssertionError("unbalanced braces in %s::%s" % (cls, method))


def rows(body):
    return [(m.group(1), m.group(2), m.group(3).strip()) for m in ROW.finditer(body)]


def ranked_actions(body):
    """(trigger, action, relevance) for every action in every trigger row."""
    out = []
    for m in HEAL_ROW.finditer(body):
        for action, expr in ENTRY.findall(m.group(2)):
            value = re.sub(r"ACTION_\w+", lambda n: str(ACTION_VALUE[n.group(0)]), expr)
            value = re.sub(r"(\d)f\b", r"\1", value)
            out.append((m.group(1), action, eval(value)))
    return out


class HolyPaladinHealBandWiringTest(unittest.TestCase):
    def test_medium_band_symmetric_holy_light_and_pace_flash(self):
        combat = rows(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        self.assertIn(("medium health", "holy light", "ACTION_MEDIUM_HEAL"), combat)
        self.assertIn(("party member medium health", "holy light on party",
                       "ACTION_MEDIUM_HEAL"), combat)
        self.assertIn(("medium fast damage", "flash of light", "ACTION_MEDIUM_HEAL + 0.5f"), combat)
        self.assertIn(("party member medium fast damage", "flash of light on party",
                       "ACTION_MEDIUM_HEAL + 2"), combat)

    def test_medium_band_single_row_per_trigger(self):
        combat = rows(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        for trigger in ("medium health", "party member medium health"):
            self.assertEqual(sum(1 for t, _, _ in combat if t == trigger), 1, trigger)

    def test_almost_full_prefers_holy_light_with_flash_fallback_and_pace(self):
        ranked = ranked_actions(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        for trigger, hl, fol, fast_trigger, fast_prio in (
                ("almost full health", "holy light", "flash of light",
                 "almost full fast damage", ACTION_VALUE["ACTION_LIGHT_HEAL"] + 1),
                ("party member almost full health", "holy light on party", "flash of light on party",
                 "party member almost full fast damage", ACTION_VALUE["ACTION_LIGHT_HEAL"] + 2)):
            relevance = {action: value for t, action, value in ranked if t == trigger}
            self.assertIn(hl, relevance, trigger)
            self.assertIn(fol, relevance, trigger)
            self.assertEqual(relevance[hl], ACTION_VALUE["ACTION_LIGHT_HEAL"], trigger)
            self.assertEqual(relevance[fol], ACTION_VALUE["ACTION_LIGHT_HEAL"] - 1, trigger)
            fast = {action: value for t, action, value in ranked if t == fast_trigger}
            self.assertEqual(fast.get(fol), fast_prio, fast_trigger)
            self.assertGreater(fast[fol], relevance[hl], fast_trigger)

    def test_pace_triggers_registered_and_self_heals_downrank(self):
        ctx = CONTEXT.read_text()
        for name in ("medium fast damage", "party member medium fast damage",
                     "almost full fast damage", "party member almost full fast damage"):
            self.assertIn('creators["%s"]' % name, ctx)
        actions = (ROOT / "ai/playerbot/strategy/paladin/PaladinActions.h").read_text()
        for cls in ("CastHolyLightAction", "CastFlashOfLightAction"):
            start = "class %s : public CastSelfHealAction" % cls
            self.assertIn(start, actions, cls)

    def test_non_combat_medium_prefers_holy_light_with_flash_fallback(self):
        noncombat = ranked_actions(method_body(STRATEGY, "HolyPaladinStrategy", "InitNonCombatTriggers"))
        for trigger, efficient, fallback in (
                ("medium health", "holy light", "flash of light"),
                ("party member medium health", "holy light on party", "flash of light on party")):
            relevance = {action: value for t, action, value in noncombat if t == trigger}
            self.assertIn(efficient, relevance, trigger)
            self.assertIn(fallback, relevance, trigger)
            self.assertEqual(relevance[efficient], ACTION_VALUE["ACTION_HIGH"], trigger)
            self.assertEqual(relevance[fallback], ACTION_VALUE["ACTION_HIGH"] - 1, trigger)

    def test_holy_seal_row_needs_melee(self):
        combat = rows(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        self.assertIn(("seal in melee", "seal of wisdom", "ACTION_NORMAL + 2"), combat)
        self.assertFalse(any(trigger == "seal" for trigger, _, _ in combat), "bare seal row")

    def test_seal_in_melee_trigger_checks_reach(self):
        decl = TRIGGERS_H.read_text()
        self.assertRegex(decl, r"class SealInMeleeTrigger\s*:\s*public SealTrigger")
        impl = TRIGGERS_CPP.read_text()
        start = impl.index("SealInMeleeTrigger::IsActive")
        open_brace = impl.index("{", start)
        depth = 0
        for i in range(open_brace, len(impl)):
            if impl[i] == "{":
                depth += 1
            elif impl[i] == "}":
                depth -= 1
                if depth == 0:
                    body = impl[open_brace:i + 1]
                    break
        else:
            self.fail("unbalanced braces in SealInMeleeTrigger::IsActive")
        self.assertIn("SealTrigger::IsActive()", body)
        self.assertIn("bot->IsWithinMeleeRange(target)", body)
        self.assertIn('"current target"', body)

    def test_seal_in_melee_trigger_registered(self):
        self.assertIn('"seal in melee"', CONTEXT.read_text())

    def test_ret_prot_keep_bare_seal(self):
        for path, cls, seal in ((RET, "RetributionPaladinStrategy", "seal"),
                                (PROT, "ProtectionPaladinStrategy", "prot seal of righteousness")):
            combat = rows(method_body(path, cls, "InitCombatTriggers"))
            self.assertTrue(any(trigger == seal for trigger, _, _ in combat), path.name)

    def test_light_vigil_stays_below_every_health_band_heal(self):
        # Light's Vigil is a setup buff on the tank: a heal that is due on the
        # same tick must take the cast, as Blessing of Freedom on a rooted tank
        # does. The row can therefore never sit in or above the light-heal band.
        ranked = ranked_actions(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        vigil = [value for trigger, action, value in ranked if action == "light's vigil on tank"]
        self.assertEqual(1, len(vigil), "light's vigil on tank row")
        health_band = [value for trigger, action, value in ranked
                       if trigger in ("low health", "party member low health",
                                      "medium health", "party member medium health",
                                      "almost full health", "party member almost full health")]
        self.assertTrue(health_band, "health-band heal rows")
        self.assertLess(vigil[0], min(health_band),
                        "a heal due on the same tick must outrank the vigil setup cast")

        # The cure strategy's rescue cast on a rooted tank sits one band below the
        # heals too; the setup buff must not tie with it, or the tick's winner is
        # whatever the merged trigger list happens to hold first.
        cure = ranked_actions(method_body(STRATEGY, "HolyPaladinCureStrategy", "InitCombatTriggers"))
        freedom = [value for trigger, action, value in cure if action == "blessing of freedom on tank"]
        self.assertEqual(1, len(freedom), "blessing of freedom on tank row")
        self.assertLess(vigil[0], freedom[0],
                        "a rooted tank's freedom cast must outrank the vigil setup cast")

    def test_heal_bands_unchanged(self):
        combat = rows(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        self.assertIn(("party member medium health", "holy light on party",
                       "ACTION_MEDIUM_HEAL"), combat)
        ranked = ranked_actions(method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers"))
        topup = {action: value for t, action, value in ranked if t == "party member almost full health"}
        self.assertEqual(topup.get("holy light on party"), ACTION_VALUE["ACTION_LIGHT_HEAL"])
        self.assertEqual(topup.get("flash of light on party"), ACTION_VALUE["ACTION_LIGHT_HEAL"] - 1)

    def test_holy_weave_rows(self):
        body = method_body(STRATEGY, "HolyPaladinStrategy", "InitCombatTriggers")
        self.assertIn("if (sPlayerbotAIConfig.holyPaladinMeleeWeave)", body)
        combat = rows(body)
        self.assertIn(("holy melee weave reach", "reach melee", "ACTION_MOVE"), combat)
        self.assertIn(("holy melee weave attack", "holy melee attack", "ACTION_NORMAL + 1"), combat)
        self.assertIn(("holy strike", "holy strike in reach", "ACTION_NORMAL + 5"), combat)
        # No paladin on ForeverCore learns Crusader Strike: the old row is gone.
        self.assertFalse(any(trigger == "crusader strike" for trigger, _, _ in combat))

    def test_prot_seal_rows(self):
        body = method_body(PROT, "ProtectionPaladinStrategy", "InitCombatTriggers")
        combat = rows(body)
        self.assertIn(("prot seal of wisdom", "seal of wisdom", "ACTION_NORMAL + 4"), combat)
        self.assertIn(("prot seal of righteousness", "seal of righteousness",
                       "ACTION_NORMAL + 2"), combat)
        self.assertFalse(any(trigger in ("seal", "medium mana") for trigger, _, _ in combat))

    def test_weave_and_prot_creators_registered(self):
        ctx = CONTEXT.read_text()
        for name in ("holy melee weave reach", "holy melee weave attack",
                     "holy strike in reach", "holy melee attack",
                     "prot seal of wisdom", "prot seal of righteousness"):
            self.assertIn('creators["%s"]' % name, ctx)

    def test_range_trigger_holds_ground_for_weave(self):
        text = (ROOT / "ai/playerbot/strategy/triggers/RangeTriggers.h").read_text()
        self.assertIn("sPlayerbotAIConfig.holyPaladinMeleeWeave", text)
        self.assertIn("HolyMeleeWeaveAllowed", text)

    def test_judgement_upkeep_tank_backfill_wired(self):
        impl = TRIGGERS_CPP.read_text()
        self.assertIn("tankMayOwnWisdom", impl)
        self.assertIn("sPlayerbotAIConfig.protPaladinDungeonWisdom", impl)

    def test_config_keys_present(self):
        source = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
        template = (ROOT / "forever/conf/aiplayerbot.conf.dist").read_text()
        generated = (ROOT / "forever/conf/aiplayerbot.conf.dist").read_text()
        for key in ("AiPlayerbot.HolyPaladinMeleeWeave",
                    "AiPlayerbot.ProtPaladinDungeonWisdom"):
            self.assertIn(key, source)
            self.assertIn(key + " = 1", template)
            self.assertIn(key + " = 1", generated)

if __name__ == "__main__":
    unittest.main()
