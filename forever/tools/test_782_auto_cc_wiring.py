"""Wiring pins for the automatic crowd control's host glue (#782): a run marks a pack from the families the party's own
spell books carry, and nothing of it runs while AiPlayerbot.DungeonRunAutoCc is off.

forever/tools/test_run_cc_glue.cpp proves the pure class -> family mapping; tools/test_dungeon_run_policy.cpp proves the
policy's pick order and threshold; forever/tools/test_run_flee_room.cpp proves the fear families' room. The pins here
prove the glue no standalone test can run:

  * the reader copies the key's three values into the config (the facts half owns the rest);
  * with the key on, a member's `cc` is the family its class carries and a rogue's `canSap` also needs a real master;
  * the lead's selection and the map's kill_first / linked_death entries reach the facts;
  * held auras, the soonest hold and immunities are read for every family with the key on, and for Polymorph only with
    it off;
  * the threshold's code default and the shipped template agree, and it marks a pack of three.

Run: python3 -m unittest forever/tools/test_782_auto_cc_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "forever" / "src"


def text(rel):
    return (SRC / rel).read_text()


def block(source, marker, end_marker):
    start = source.index(marker)
    end = source.index(end_marker, start)
    return source[start:end]


class AutoCcGlue(unittest.TestCase):
    def test_the_reader_copies_the_three_keys(self):
        facts = text("host/run/TbRunFacts.cpp")
        config = block(facts, "fx::Config ReadConfig()", "// ---- crowd control")
        self.assertIn("c.autoCc = sPlayerbotAIConfig.dungeonRunAutoCc;", config)
        self.assertIn("c.autoCcAbove = sPlayerbotAIConfig.dungeonRunAutoCcAbove;", config)
        self.assertIn("c.autoCcRisky = sPlayerbotAIConfig.dungeonRunAutoCcRisky;", config)

    def test_the_facts_half_applies_the_keys_and_gates_the_risky_families(self):
        pure = text("host/run/TbRunFactsPure.h")
        apply = block(pure, "inline void ApplyConfig(", "// ---- the run cc families")
        self.assertIn("f.autoCc = c.autoCc;", apply)
        self.assertIn("f.autoCcAbove = c.autoCcAbove;", apply)
        self.assertIn("f.autoCcRisky = c.autoCc && c.autoCcRisky;", apply)
        self.assertNotIn("f.autoCc = false;", apply)

    def test_a_member_carries_the_families_its_class_knows_only_with_the_key(self):
        facts = text("host/run/TbRunFacts.cpp")
        member = block(facts, "MemberFact& m = e.fact;", "m.offPlanMap =")
        self.assertIn("m.polymorph = cls == CLASS_MAGE && KnowsPolymorph(bot);", member)
        self.assertIn("if (f.autoCc)", member)
        self.assertIn("m.cc = KnownRunCc(bot, c);", member)
        self.assertIn("m.canSap = (m.cc & DungeonRun::CcBit(DungeonRun::CcFamily::Sap))", member)
        self.assertIn("memberAi->HasRealPlayerMaster()", member)
        self.assertIn('!memberAi->HasStrategy("no sap", BotState::BOT_STATE_NON_COMBAT)', member)
        self.assertIn("petTemplate->family == CREATURE_FAMILY_SUCCUBUS", member)
        # The key off leaves the member facts as they were before the port.
        self.assertNotIn("m.cc = 0;\n        m.canSap = false;", member)

    def test_the_lead_selection_and_the_tactics_entries_reach_the_facts(self):
        facts = text("host/run/TbRunFacts.cpp")
        read = block(facts, "    c.autoCc = f.autoCc;", "    if (f.anyInCombat)")
        self.assertIn("ObjectGuid const selected = c.lead->GetTarget();", read)
        self.assertIn("f.leadTargetGuid = c.H(selected);", read)
        self.assertIn("f.bossTacticNoCc = ai::GetBossTactics().NoCcEntries(c.lead->GetMapId());", read)
        self.assertIn("#include \"playerbot/BossTacticsMgr.h\"", facts)

    def test_every_family_is_read_only_with_the_key_on(self):
        facts = text("host/run/TbRunFacts.cpp")
        held = block(facts, "bool RunCcHeld(Unit const* unit, bool autoCc)", "template <std::size_t N>\nvoid SoonestAuraMs")
        self.assertIn("if (!autoCc)", held)
        for family in ("kShackleUndeadSpells", "kBanishSpells", "kSapSpells", "kHibernateSpells",
                       "kFreezingTrapAuras", "kSeductionSpells", "kRepentanceSpells", "kFearSpells",
                       "kScareBeastSpells"):
            self.assertIn("DungeonRun::" + family, held)
        remaining = block(facts, "uint32 RunCcRemainingMs(", "// CcBit of every run family")
        self.assertIn("if (!autoCc)\n        return remain;", remaining)
        immune = block(facts, "uint32 RunCcImmune(", "// What a Polymorph order needs")
        self.assertIn("if (!autoCc && entry.family != DungeonRun::CcFamily::Polymorph)", immune)
        self.assertIn("unit->GetMechanicImmunityMask()", immune)
        # Every observation carries the key's state into the three reads.
        for call in ("o.polymorphed = RunCcHeld(creature, c.autoCc);",
                     "e.polymorphed = RunCcHeld(other, c.autoCc);",
                     "u.polymorphed = RunCcHeld(attacker, c.autoCc);"):
            self.assertIn(call, facts)

    def test_the_spell_book_is_read_once_per_five_seconds(self):
        facts = text("host/run/TbRunFacts.cpp")
        read = block(facts, "uint32 KnownRunCc(Player* bot, Ctx& c)", "// ---- paths")
        self.assertIn("if (read.atMs && c.nowMs - read.atMs < 5000)", read)
        self.assertIn("fx::KnownRunCcForClass(bot->GetClass()", read)
        self.assertIn("bot->HasSpell(spell)", read)
        state = block(facts, "struct CcKnownRead", "constexpr size_t kMaxStates")
        self.assertIn("std::map<ObjectGuid, CcKnownRead> ccKnown;", state)

    def test_the_fear_room_is_read_by_a_nearby_scan(self):
        pure = text("host/run/TbRunFactsPure.h")
        # One scan for the pull step's units (the step's own entries never close the room) and one for the fight's
        # attackers (the fight's own units never do).
        self.assertIn("if (step->kind == ai::PlanStepKind::Pull && f.autoCc && f.autoCcRisky && !f.units.empty())", pure)
        self.assertIn("bool const read = w.NearbyHostiles(step->x, step->y, step->z, "
                      "step->radius + kRunCcFleeRoomYd + 1.0f, nearby);", pure)
        self.assertIn("FillFleeRoomForPack(f, step->x, step->y, step->z, step->radius, nearby, read);", pure)
        self.assertIn("float const scanRadius = std::min(farthest, 120.0f) + kRunCcFleeRoomYd + 1.0f;", pure)
        self.assertIn("FillFleeRoomForFight(f, lead.x, lead.y, lead.z, scanRadius, nearby, read);", pure)
        pack = block(pure, "inline void FillFleeRoomForPack(", "// The room of the fight's attackers")
        self.assertIn("if (!f.autoCc || !f.autoCcRisky)", pack)
        # The pack is the step's own reads and its own DB spawns, not its entries (two packs may share one).
        self.assertIn("for (std::vector<UnitFact> const* const list : {&f.units, &f.patrollers, &f.packResidue})", pack)
        self.assertIn("other.hasSpawn && Dist3(other.spawnX, other.spawnY, other.spawnZ, x, y, z)", pack)
        self.assertNotIn("other.entry", pack)
        self.assertIn("u.fleeRoomYd = FearRoomFor(f, u, nearby, own, read);", pack)
        fight = block(pure, "inline void FillFleeRoomForFight(", "// The boss step's own spawn row")
        self.assertIn("if (!f.autoCc || !f.autoCcRisky)", fight)
        self.assertIn("pack.insert(u.guid);", fight)
        self.assertIn("Dist3(u.x, u.y, u.z, x, y, z) + DungeonRun::kRunCcFleeRoomYd <= scanRadius", fight)
        self.assertIn("u.fleeRoomYd = covered ? FearRoomFor(f, u, nearby, own, read) : -1.0f;", fight)
        # The glue answers the scan from the map; an unloaded grid or a cut list is not a read.
        facts = text("host/run/TbRunFacts.cpp")
        scan = block(facts, "bool NearbyHostiles(float x, float y, float z", "// ---- S9")
        self.assertIn("if (!_c.map || !GridsLoadedAround(_c.map, x, y, range))", scan)
        grid = block(facts, "bool GridsLoadedAround(", "// The fear room's scan")
        self.assertIn("for (float const dx : {-range, range})", grid)
        self.assertIn("for (float const dy : {-range, range})", grid)
        self.assertIn("if (!map->IsGridLoaded(x + dx, y + dy))", grid)
        self.assertIn("return false;", grid)
        # ServerFacade::IsFriendlyTo takes mutable units.
        near = block(facts, "struct FleeRoomHostileNear", "// The rescue teleport")
        self.assertIn("Unit* lead = nullptr;", near)
        self.assertIn("sServerFacade.IsFriendlyTo(unit, lead)", near)
        self.assertIn("Cell::VisitAllObjects(x, y, _c.map, searcher, range);", scan)
        self.assertIn("o.hasSpawn = true;", scan)
        self.assertIn("data->spawnPoint.GetPositionX()", scan)
        self.assertIn("return false;       // a cut list", scan)
        # A stored fear hold goes out again only on a fresh room and the risky key.
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("inline bool RunCcHoldAllowed(const Facts& f, const UnitFact& u, CcFamily family)", policy)
        self.assertIn("!RunCcHoldAllowed(f, *u, entry->second.family)", policy)
        self.assertIn("!RunCcHoldAllowed(f, *u, entry.second.family)", policy)
        self.assertIn("!RunCcHoldAllowed(f, *held, hold->second.family)", policy)

    def test_the_threshold_marks_a_pack_of_three_and_the_template_agrees(self):
        config = (ROOT / "ai" / "playerbot" / "PlayerbotAIConfig.cpp").read_text()
        self.assertIn('config.GetIntDefault("AiPlayerbot.DungeonRunAutoCcAbove", 2)', config)
        conf = (ROOT / "forever" / "conf" / "aiplayerbot.conf.dist").read_text()
        self.assertIn("AiPlayerbot.DungeonRunAutoCcAbove = 2", conf)
        self.assertIn("AiPlayerbot.DungeonRunAutoCc = 1", conf)   # #1296: on by default in dungeons
        policy = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
        self.assertIn("std::uint32_t autoCcAbove = 2;", policy)


if __name__ == "__main__":
    unittest.main()
