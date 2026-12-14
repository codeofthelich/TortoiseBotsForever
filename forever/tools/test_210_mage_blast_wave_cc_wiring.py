"""Wiring pins for Blast Wave's crowd-control interlock (#210).

CastBlastWaveAction bursts in a 10-yard circle around the mage, so its isUseful
asks the shared area guard (CcGuard::AreaSpellBlocked) about that circle: a
sheeped or sapped mob in it, a `.tb ignore` mob near it, or a protected
crowd-control mark in it (hostile or still neutral) holds the cast, and a clear area still casts. The same
verdict is what the spell-data cast-start guard returns, so an action and a
spell it does not describe cannot disagree about what a blast may touch.

The rules are proved by two standalone g++ tests, compiled and run here:
  tools/test_cc_area_guard_policy.cpp   the breakable-CC scan, its cylinder and radii
  tools/test_mage_blast_wave_guard.cpp  the three guard inputs at the burst
The pins below keep the action, the guard and the docs wired together, and pin
that a bot which does not know the spell never casts it (the shared cast check
refuses an id the spellbook does not hold, so an old-build mage cannot queue a
doomed Blast Wave; `.bot talents <bot> reset` is how it learns the spell).

Run:
  python3 -m unittest forever/tools/test_210_mage_blast_wave_cc_wiring.py
"""
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TVAL_H = (ROOT / "ai/playerbot/strategy/values/TargetValue.h").read_text()
TVAL_CPP = (ROOT / "ai/playerbot/strategy/values/TargetValue.cpp").read_text()
CAST_CPP = (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text()
MAGE = (ROOT / "ai/playerbot/strategy/mage/MageActions.h").read_text()
SPELLS_CPP = (ROOT / "ai/playerbot/PlayerbotAISpells.cpp").read_text()
TALENTS_H = (ROOT / "forever/src/host/TbTalentsPure.h").read_text()
BUILDS_CSV = (ROOT / "forever/data/waterys/talent-builds.csv").read_text()
MAGE_DOC = (ROOT / "docs/classes/mage.md").read_text()
TALENTS_DOC = (ROOT / "docs/play/commands/roster-and-hiring.md").read_text()
CPP_TESTS = (ROOT / "tools/test_cc_area_guard_policy.cpp",
             ROOT / "tools/test_mage_blast_wave_guard.cpp")


def block(text, start_marker, end_marker):
    start = text.index(start_marker)
    return text[start:text.index(end_marker, start)]


def blast_wave_body(mage):
    return block(mage, "class CastBlastWaveAction", "};")


def area_guard_body(tval_cpp):
    return block(tval_cpp, "bool CcGuard::AreaSpellBlocked(WorldObject* center, float radius",
                 "bool CcGuard::BreakableCcNear(WorldObject* center, float radius)")


def protected_enemy_body(tval_cpp):
    return block(tval_cpp,
                 "bool CcGuard::ProtectedEnemyNear(WorldObject* center, float radius, bool includeMarks, Unit* skip",
                 "bool CcGuard::ReadyCcMarkNear(WorldObject* center, float radius)")


def check_area_guard(tval_h, tval_cpp):
    if "bool AreaSpellBlocked(WorldObject* center, float radius, SpellInfo const* spell = nullptr);" not in tval_h:
        raise AssertionError("TargetValue.h must declare CcGuard::AreaSpellBlocked(center, radius, spell)")
    if "bool BreakableCcInArea(" in tval_h or "bool CcGuard::BreakableCcInArea(" in tval_cpp:
        raise AssertionError("the old breakable-CC-only spell scan must stay gone")
    body = area_guard_body(tval_cpp)
    if "IgnoredMobNear(center, radius)" not in body:
        raise AssertionError("AreaSpellBlocked must honour `.tb ignore`")
    if "BreakableCcNear(center, radius)" not in body:
        raise AssertionError("AreaSpellBlocked must read the breakable-CC sight list")
    if "ProtectedEnemyNear(center, radius, true, nullptr, spell)" not in body:
        raise AssertionError("AreaSpellBlocked must spare a protected CC mark, judged with the area spell")
    if ("ai::CcAreaCylinderContains(unit->GetExactDist2d(px, py)," not in tval_cpp
            or "unit->GetPositionZ() - pz, radius, unit->GetCombatReach())" not in tval_cpp):
        raise AssertionError("the breakable-CC scan must use the core's cylinder, not a 3D distance")
    if "unit->GetDistance(px, py, pz)" in tval_cpp:
        raise AssertionError("a 3D distance misses a sheep on a slope the spell can still hit")


def check_assigned_mark_guard(tval_cpp):
    # The reported opening pull: a crowd-control mark stands inside the burst
    # waiting for its Polymorph, but it is not fighting yet, so "attackers"
    # never lists it. A crowd-control order gives the mark to one bot and
    # clears it from the others, so the guard cannot read the caster's own
    # assignment either: it must walk the group's CC-mark icons.
    body = protected_enemy_body(tval_cpp)
    loop = body.index("for (ObjectGuid const& guid : attackers)")
    icons = body.find("group->GetTargetIcon(index)")
    if icons == -1:
        raise AssertionError("ProtectedEnemyNear must walk the group's CC-mark icons")
    if icons < loop:
        raise AssertionError("the group's CC marks must be checked outside the attackers list")
    if 'GetValue<Unit*>("rti cc target")->Get()' in body:
        raise AssertionError("the caster's own assignment misses a mark an order gave to another bot")
    if "IsCcMark(unit)" not in body:
        raise AssertionError("only a crowd-control mark icon counts, not every icon")
    if "sServerFacade.IsHostileTo(unit, bot)" in body:
        raise AssertionError("hostility alone skips an attackable neutral CC mark the burst can hit")
    if "CcMarkIconHoldsArea(IsCcMark(unit), bot->IsValidAttackTarget(unit, spell))" not in body:
        raise AssertionError("a mark holds the burst only when the caster's area spell can hit it")
    if ("CcMarkInAreaCylinder(center->IsWithinDistInMap(unit, radius, false), radius," not in body
            or "unit->GetPositionZ() - center->GetPositionZ()" not in body):
        raise AssertionError("a marked mob on another floor must not hold the burst")
    if "CcMarkBlocksArea(" not in body:
        raise AssertionError("an untouched mark must stay held while only marks fight elsewhere")
    if "IsOwnReadyCcMark(unit)" not in body:
        raise AssertionError("the caster's own mark it will CC must be spared inside the burst")
    if "CcAreaSpellBlocked(false, held, ownMark, ownMark && OnlyMarksLeftCached())" not in body:
        raise AssertionError("the mark verdict must keep the shared area policy")


def check_callers(cast_cpp, mage):
    if "return ccGuard.AreaSpellBlocked(center, radius, info);" not in cast_cpp:
        raise AssertionError("the spell-data cast-start guard must return the shared verdict for its spell")
    body = blast_wave_body(mage)
    if "CastMeleeAoeSpellAction::isUseful()" not in body:
        raise AssertionError("CastBlastWaveAction::isUseful must keep the base range gate")
    if ("ccGuard.AreaSpellBlocked(bot, radius, sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE))"
            not in body):
        raise AssertionError("CastBlastWaveAction::isUseful must read the shared area guard with its spell")


def check_known_spell_gate(mage, spells_cpp, talents_h, builds_csv):
    # The action adds no isPossible of its own: the shared cast check is the gate.
    if "isPossible" in blast_wave_body(mage):
        raise AssertionError("CastBlastWaveAction must not bypass the shared known-spell gate")
    if "SPELL_FAILED_NOT_KNOWN" not in spells_cpp or "if (!spellid)" not in spells_cpp:
        raise AssertionError("the shared cast check must refuse an unknown spell")
    # A fresh level-60 Fire build spends the Blast Wave talent, so the cc row's
    # spell is in the spellbook; an older build does not hold it and the gate above holds.
    if "{  8, 1,     32, 1, 0 }," not in talents_h:
        raise AssertionError("the Fire build must spend the Blast Wave talent")
    if "mage,fire,18,32,1,Blast Wave" not in builds_csv:
        raise AssertionError("the Fire build's CSV row must name Blast Wave")


def check_docs(mage_doc, talents_doc):
    if "`.tb ignore`" not in mage_doc or "10-yard burst" not in mage_doc:
        raise AssertionError("docs/classes/mage.md must say what holds Blast Wave")
    if ("already spent all its points keeps that build when a preset build changes, so "
            "`.bot talents <bot> reset` is how it picks up the new one") not in talents_doc:
        raise AssertionError("the talent page must say an old build needs the reset command")


class BlastWaveGuardTest(unittest.TestCase):
    def test_guard_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            for source in CPP_TESTS:
                exe = pathlib.Path(tmp) / source.stem
                subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
                                str(source), "-o", str(exe)],
                               check=True, capture_output=True, text=True)
                subprocess.run([str(exe)], check=True, capture_output=True, text=True)

    def test_wiring_intact(self):
        check_area_guard(TVAL_H, TVAL_CPP)
        check_assigned_mark_guard(TVAL_CPP)
        check_callers(CAST_CPP, MAGE)
        check_known_spell_gate(MAGE, SPELLS_CPP, TALENTS_H, BUILDS_CSV)
        check_docs(MAGE_DOC, TALENTS_DOC)

    def test_mutations_fail(self):
        with self.assertRaises(AssertionError):
            check_area_guard(TVAL_H.replace(
                "bool AreaSpellBlocked(WorldObject* center, float radius, SpellInfo const* spell = nullptr);",
                "bool AreaSpellBlocked(WorldObject* center, float radius);"), TVAL_CPP)
        with self.assertRaises(AssertionError):
            check_area_guard(TVAL_H, TVAL_CPP.replace("if (IgnoredMobNear(center, radius))", "if (false)"))
        with self.assertRaises(AssertionError):
            check_area_guard(TVAL_H, TVAL_CPP.replace("return ProtectedEnemyNear(center, radius, true, nullptr, spell);",
                                                      "return false;"))
        with self.assertRaises(AssertionError):
            check_area_guard(TVAL_H, TVAL_CPP.replace("ProtectedEnemyNear(center, radius, true, nullptr, spell)",
                                                      "ProtectedEnemyNear(center, radius, true, nullptr)"))
        with self.assertRaises(AssertionError):
            check_area_guard(TVAL_H, TVAL_CPP.replace(
                "unit->GetPositionZ() - pz, radius, unit->GetCombatReach())", "0.0f, radius)"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace("group->GetTargetIcon(index)", "ObjectGuid()"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace(
                "CcMarkIconHoldsArea(IsCcMark(unit), bot->IsValidAttackTarget(unit, spell))",
                "CcMarkIconHoldsArea(true, bot->IsValidAttackTarget(unit, spell))"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace(
                "!CcMarkIconHoldsArea(IsCcMark(unit), bot->IsValidAttackTarget(unit, spell))",
                "!sServerFacade.IsHostileTo(unit, bot) || !bot->IsValidAttackTarget(unit)"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace(
                "bot->IsValidAttackTarget(unit, spell)", "bot->IsValidAttackTarget(unit)"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace(
                "unit->GetPositionZ() - center->GetPositionZ()", "0.0f"))
        with self.assertRaises(AssertionError):
            check_assigned_mark_guard(TVAL_CPP.replace(
                "CcMarkBlocksArea(IsCcTarget(unit), sServerFacade.IsInCombat(unit), OnlyMarksLeftCached())",
                "IsHeldCcMark(unit)"))
        with self.assertRaises(AssertionError):
            check_callers(CAST_CPP, MAGE.replace(
                "ccGuard.AreaSpellBlocked(bot, radius, sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE))",
                "ccGuard.BreakableCcNear(bot, radius)"))
        with self.assertRaises(AssertionError):
            check_callers(CAST_CPP, MAGE.replace(
                "ccGuard.AreaSpellBlocked(bot, radius, sSpellMgr->GetSpellInfo(GetSpellID(), DIFFICULTY_NONE))",
                "ccGuard.AreaSpellBlocked(bot, radius)"))
        with self.assertRaises(AssertionError):
            check_known_spell_gate(MAGE.replace("bool isUseful() override\n        {\n            if (!CastMeleeAoeSpellAction",
                                                "bool isPossible() override { return true; }\n        bool isUseful() override\n        {\n            if (!CastMeleeAoeSpellAction"),
                                    SPELLS_CPP, TALENTS_H, BUILDS_CSV)
        with self.assertRaises(AssertionError):
            check_docs(MAGE_DOC, TALENTS_DOC.replace("keeps that build when a preset build changes", "ignores changes"))


if __name__ == "__main__":
    unittest.main()
