#!/usr/bin/env python3
"""Wiring pins for the spell-school switch (issue #48): the config order of a reload, the conf wording and the policy's gain
rule (round 1), and the cast the switch drives (round 2).

    python3 forever/tools/test_spell_school_wiring.py
    python3 forever/tools/test_spell_school_wiring.py --mutate   # apply each pin's mutation; exit 0 only when all are caught
"""
import re
import sys
import unittest
from pathlib import Path

FOREVER = Path(__file__).resolve().parent.parent
ROOT = FOREVER.parent

# The five caster classes with rows in school-nukes.csv: their class base strategy defines the rotation the switch must not
# reorder, and their class context registers the main nuke's action the switch borrows.
CASTER_CLASSES = {
    "mage": ("MageStrategy.cpp", "MageAiObjectContext.cpp"),
    "warlock": ("WarlockStrategy.cpp", "WarlockAiObjectContext.cpp"),
    "priest": ("PriestStrategy.cpp", "PriestAiObjectContext.cpp"),
    "druid": ("DruidStrategy.cpp", "DruidAiObjectContext.cpp"),
    "shaman": ("ShamanStrategy.cpp", "ShamanAiObjectContext.cpp"),
}

# The one row per kit the switch may rewrite: the kit's filler (default combat action), queued as "<spell> filler". Each entry is
# (strategy file under ai/playerbot/strategy, the filler row, the class context that registers it, the plain action it is built
# from). The switch is asked with the spec's main nuke; the shadow priest's filler is Mind Flay, standing in for Mind Blast.
FILLER_ROWS = {
    "warlock/AfflictionWarlockStrategy.cpp": ('new NextAction("shadow bolt filler", ACTION_IDLE)', "warlock", "shadow bolt", "CastShadowBoltAction"),
    "warlock/DemonologyWarlockStrategy.cpp": ('new NextAction("shadow bolt filler", ACTION_IDLE)', "warlock", "shadow bolt", "CastShadowBoltAction"),
    "warlock/DestructionWarlockStrategy.cpp": ('new NextAction("shadow bolt filler", 5.5f)', "warlock", "shadow bolt", "CastShadowBoltAction"),
    "priest/ShadowPriestStrategy.cpp": ('new NextAction("mind flay filler", ACTION_IDLE)', "priest", "mind flay", "CastMindFlayAction"),
    "druid/BalanceDruidStrategy.cpp": ('new NextAction("wrath filler", ACTION_IDLE)', "druid", "wrath", "CastWrathAction"),
    "shaman/ElementalShamanStrategy.cpp": ('new NextAction("lightning bolt filler", ACTION_IDLE)', "shaman", "lightning bolt", "CastLightningBoltAction"),
    "mage/FireMageStrategy.cpp": ('new NextAction("fireball filler", ACTION_IDLE)', "mage", "fireball", "CastFireballAction"),
    "mage/FrostMageStrategy.cpp": ('new NextAction("frostbolt filler", ACTION_IDLE)', "mage", "frostbolt", "CastFrostboltAction"),
    "mage/ArcaneMageStrategy.cpp": ('new NextAction("arcane missiles filler", ACTION_IDLE)', "mage", "arcane missiles", "CastArcaneMissilesAction"),
}

FOREVER_GUARD = "#if defined(TORTOISEBOTS_CORE_FOREVER) && TORTOISEBOTS_CORE_FOREVER"


def sources():
    out = {
        "scripts": (FOREVER / "src" / "TbScripts.cpp").read_text(),
        "conf": (FOREVER / "conf" / "tortoisebots.conf.dist").read_text(),
        "policy": (ROOT / "ai/playerbot/policy/combat/SpellSchoolChoicePolicy.h").read_text(),
        "host_h": (FOREVER / "src" / "host" / "TbSchool.h").read_text(),
        "host_cpp": (FOREVER / "src" / "host" / "TbSchool.cpp").read_text(),
        "triggers_h": (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.h").read_text(),
        "triggers_cpp": (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.cpp").read_text(),
        "spells_h": (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.h").read_text(),
        "spells_cpp": (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text(),
        "seam_h": (ROOT / "ai/playerbot/SchoolSwitchCast.h").read_text(),
        "seam_cpp": (ROOT / "ai/playerbot/PlayerbotAISpells.cpp").read_text(),
        "docs": (FOREVER / "docs" / "TB-COMMANDS.md").read_text(),
        "class_mage": (ROOT / "docs" / "classes" / "mage.md").read_text(),
        "engine": (ROOT / "ai/playerbot/strategy/Engine.cpp").read_text(),
        "queue": (ROOT / "ai/playerbot/strategy/Queue.cpp").read_text(),
    }
    for path in FILLER_ROWS:
        out["kit:" + path] = (ROOT / "ai/playerbot/strategy" / path).read_text()
    for cls, (strategy, context) in CASTER_CLASSES.items():
        out["strategy:" + cls] = (ROOT / "ai/playerbot/strategy" / cls / strategy).read_text()
        out["context:" + cls] = (ROOT / "ai/playerbot/strategy" / cls / context).read_text()
    return out


def member_body(text, signature):
    start = text.index(signature)
    end = text.index("\n    void ", start + len(signature))
    return text[start:end]


def function_body(text, signature, terminator="\n}"):
    start = text.index(signature)
    end = text.index(terminator, start + len(signature))
    return text[start:end]


def check_config_before_build(s):
    # A reload that turns the switch from 0 to 1 must resolve the spell names with the new value: BuildIndex asks
    # Enabled() and only then fills every school's spell id, so LoadConfig has to run first.
    body = member_body(s["scripts"], "void OnConfigLoad(bool reload) override")
    build_at = body.index("TortoiseBots::school::BuildIndex();")
    assert "TortoiseBots::school::LoadConfig();" in body[:build_at], \
        "a reload builds the index from the new switch value: LoadConfig must run before BuildIndex"
    assert "if (reload)" in body[:build_at], "the spell-school index is built in the reload branch"


def check_conf_says_points(s):
    conf = s["conf"]
    start = conf.index("#    TortoiseBots.SpellSchool.VulnerableMinPct")
    block = conf[start:conf.index("TortoiseBots.SpellSchool.VulnerableMinPct =", start)]
    assert "percentage points above the main school's taken percent" in block, \
        "the conf description must say the gain is added to the main school's percent, not a share of it"
    assert "in percent of the main school" not in block, "the relative wording describes a rule the code does not use"


def check_policy_adds_points(s):
    # The conf text above is only true while the rule adds the gain to the main school's own taken percent.
    assert "taken < mainTaken + minGainPct" in s["policy"], "PickSchool must add the gain as percentage points"


def check_policy_casts_in_the_main_slot(s):
    # Round 2's one step, pure and tested in test_spell_school_choice: a castable fallback takes the slot, otherwise the main
    # spell stays, unless the main school is immune and nothing can replace the cast (then the slot stands down).
    body = function_body(s["policy"], "inline SchoolCast CastChoice(bool mainImmune, bool fallbackCastable)")
    assert "if (fallbackCastable)\n            return kSchoolCastFallback;" in body, \
        "a castable fallback always takes the main nuke's slot"
    assert "return mainImmune ? kSchoolStepAside : kSchoolCastMain;" in body, \
        "with no fallback the main spell stays, unless its own school is immune: then the slot stands down"
    assert "kSchoolMemoMs = 250" in s["policy"], "one reading per bot stands for a quarter second"
    assert "nowMs - entryAtMs < kSchoolMemoMs" in s["policy"], "the memo expires; a wrapped millisecond counter stays fresh"


def check_host_hands_out_the_rows_spell(s):
    # Round 2 casts the row's own spell name, never a name rebuilt from the school word: a CSV row is the only authority on
    # which spell a school means. A row BuildIndex skipped (unknown name, a school the spell store disagrees with) adds no
    # school bit, so it can never be picked either.
    assert "std::string PickSpellName(Player const* bot, Unit const* target, int talentSpec);" in s["host_h"], \
        "TbSchool.h must declare the cast's pick (the spell name the engine resolves to the bot's best rank)"
    assert "bool IsMainNuke(Player const* bot, char const* spellName, int talentSpec);" in s["host_h"], \
        "TbSchool.h must declare the main-row test the switch borrows"
    assert "bool MainSchoolImmune(Player const* bot, Unit const* target, int talentSpec);" in s["host_h"], \
        "TbSchool.h must declare the immunity that stands a slot down"
    immune = function_body(s["host_cpp"], "bool MainSchoolImmune(Player const* bot, Unit const* target, int talentSpec)")
    assert "CachedPick(bot, target, talentSpec).mainImmune" in immune, \
        "the immunity answer rides the same memoised reading as the pick"
    assert "spec.spellName[row.school] = row.spell;" in s["host_cpp"], \
        "the index must keep the row's spell name for the cast"
    body = function_body(s["host_cpp"], "PickAnswer ComputePick(Player const* bot, Unit const* target, int talentSpec)")
    assert "if (!Enabled() || !bot || !target)" in body, "the pick reads nothing while the switch is off"
    assert "ai::SpecNameOfTalentSpec(bot->GetClass(), talentSpec)" in body, \
        "the spec comes from the engine's cached talent spec value, not from a per-tick talent scan"
    assert "entry.schools.knownMask == 0" in body, "a spec whose rows were all skipped has no pick"
    assert "entry.spellName[pick]" in body, "the answer is the row's spell name for the picked school"

    # One bot, one reading per short interval: the main nuke's cast check and its action log all ask in a tick. The lifetime and
    # the expiry rule are the pure policy's (tested in test_spell_school_choice).
    assert "return CachedPick(bot, target, talentSpec).spell;" in \
        function_body(s["host_cpp"], "std::string PickSpellName(Player const* bot, Unit const* target, int talentSpec)"), \
        "the public pick is the memoised answer's spell"
    cache = function_body(s["host_cpp"], "PickAnswer CachedPick(Player const* bot, Unit const* target, int talentSpec)")
    assert "g_picks" in cache and "ai::MemoFresh(" in cache, \
        "the pick is memoised per bot and answered from the memo while it is fresh"
    assert "UnitGuidKey(target->GetGUID())" in cache and "GetCounter()" not in cache, \
        "the memo key is the unit's whole guid: its counter repeats across players, creatures and their guid generators"
    assert "std::map<std::uint64_t, PickCacheEntry> g_picks" in s["host_cpp"] and "std::uint64_t target = 0;" in s["host_cpp"], \
        "a memo entry keeps the 64-bit ids it was made for"
    assert "ComputePick(bot, target, talentSpec)" in cache, "a cache miss asks the one true computation"
    assert ">= ai::kSchoolMemoMs" in cache, "the prune uses the same lifetime the freshness test does"
    compute = function_body(s["host_cpp"], "PickAnswer ComputePick(Player const* bot, Unit const* target, int talentSpec)")
    assert "mainImmune = (state.immuneMask & (1u << entry.schools.mainSchool)) != 0" in compute, \
        "one reading answers both the picked spell and the main school's immunity"
    assert s["host_cpp"].count("ClearPicks();") >= 2, \
        "a config reload and a new index must drop answers made with the old settings or names"

    main = function_body(s["host_cpp"], "bool IsMainNuke(Player const* bot, char const* spellName, int talentSpec)")
    assert "ai::SameSpellName(" in main, "the main-row test compares the row name case-insensitively with the action's spell"
    assert "mainSchool" in main, "the main row is the table's order-0 row"

    # The engine asks the main-row test of every cast action every tick, so a spec without rows is refused by one atomic read
    # (no index load, no mutex), and the published index is read lock-free because it is immutable.
    assert "std::atomic<std::uint64_t> g_specRows" in s["host_cpp"], \
        "the specs with rows are published as one atomic bit set"
    assert "g_specRows.store(specRows, std::memory_order_release)" in s["host_cpp"], \
        "a new index republishes the specs with rows"
    assert "bool SpecHasRows(int talentSpec)" in s["host_cpp"], "the early-out is one predicate"
    assert "!SpecHasRows(talentSpec)" in cache, "a healer or melee spec never touches the pick memo"
    assert "!SpecHasRows(talentSpec)" in main, "a healer or melee spec never touches the index"
    assert "std::atomic_load(&g_index)" in s["host_cpp"], "a map-thread reader takes no index lock"
    assert "std::atomic_store(&g_index, std::move(index))" in s["host_cpp"], "the publish is the atomic store of a whole index"
    assert "g_indexMutex" not in s["host_cpp"], "the immutable index needs no mutex"


def check_engine_seam_is_the_one_guarded_place(s):
    # The Turtle build compiles the caller and has no host: all host access sits in one engine seam (ai/playerbot/
    # SchoolSwitchCast.h, implemented in PlayerbotAISpells.cpp) whose guarded block is the only reach into the host, and the
    # answer without it is "cast the action's own spell".
    assert "SchoolCast SchoolSwitchCasts(PlayerbotAI* ai, Unit* target, std::string const& spellName, std::string& fallback);" \
        in s["seam_h"], "the seam declares the one cast decision"
    assert "CastChoice(" in s["seam_cpp"], "the decision itself is the pure policy's"
    body = function_body(s["seam_cpp"], "SchoolCast SchoolSwitchCasts(PlayerbotAI* ai, Unit* target, std::string const& spellName, std::string& fallback)")
    assert "TortoiseBots::school::IsMainNuke(" in body, "only the spec's main nuke is offered the switch"
    assert "TortoiseBots::school::PickSpellName(" in body, "the seam asks the host for the picked spell"
    assert "ai->CanCastSpell(pick, target, 0, nullptr, false, false, false, &probe)" in body, \
        "the picked spell must pass the ordinary cast checks now, or the main nuke keeps the slot"
    assert "TortoiseBots::school::MainSchoolImmune(" in body, \
        "the step-aside needs the target's immunity, never a gain-only pick"

    # No caller reaches the host itself: the base cast action asks the seam.
    for key in ("triggers_cpp", "spells_cpp"):
        assert "TortoiseBots::school::" not in s[key], "%s must ask the seam, not the host" % key
        assert '#include "host/TbSchool.h"' not in s[key], "%s must not include the host" % key


def check_no_school_row_outranks_upkeep(s):
    # The team rule: this feature picks a school, it does not reorder a rotation that belongs to another owner. It therefore
    # owns no trigger and no row at all: a "school nuke" row above the upkeep/proc rows was the original defect. If a row ever
    # comes back, it must sit at the main nuke's own priority, never above an upkeep row, and this pin is what fails first.
    for path in sorted((ROOT / "ai" / "playerbot" / "strategy").rglob("*.cpp")):
        text = path.read_text()
        for needle in ('"school nuke"', '"school switch"'):
            assert needle not in text, \
                "%s adds a row for the spell-school switch; the spec's main nuke own slot carries it" % path.name

    # The class kits and contexts carry no registration for a switch row either.
    for cls in CASTER_CLASSES:
        assert '"school switch"' not in s["strategy:" + cls] and '"school nuke"' not in s["strategy:" + cls], \
            "%s's kit must not add a switch row" % cls
        ctx = s["context:" + cls]
        assert 'creators["school switch"]' not in ctx and 'creators["school nuke"]' not in ctx, \
            "%s's context must not register a switch trigger or action" % cls
    assert "class SchoolSwitchTrigger" not in s["triggers_h"], "no switch trigger exists"
    assert "CastSchoolNukeAction" not in s["spells_h"] + s["spells_cpp"], "no switch action exists"

    # Every spec's order-0 spell still has its own action: that action is the slot the switch borrows, so a rename or a lost
    # creator silently disables the whole feature.
    rows = (FOREVER / "data" / "combat" / "school-nukes.csv").read_text().splitlines()
    class_of = {"mage": "mage", "warlock": "warlock", "priest": "priest", "druid": "druid", "shaman": "shaman"}
    for line in rows:
        if not line or line.startswith("#") or line.startswith("class,"):
            continue
        cls, _spec, _school, spell, order = line.split(",")
        if order != "0":
            continue
        key = spell.lower()
        ctx = s["context:" + class_of[cls]]
        lines = [l for l in ctx.splitlines() if 'creators["%s"]' % key in l]
        assert any("new Cast" in l and "Action(ai)" in l for l in lines), \
            "%s's context must still register an action for the main-row spell '%s'" % (cls, spell)


def check_action_keeps_the_base_gates(s):
    # The picked spell keeps every gate of a normal cast: the action swaps its own name to the picked spell (the engine resolves
    # the bot's best rank of it), then runs the base checks, so range/reach, power, cooldown, the target's school immunity, the
    # CC-splash and skip-spell gates all apply to the spell actually cast.
    assert "bool RefreshSchoolSwitch();" in s["spells_h"], "the base cast action carries the switch"
    assert "std::string const mainSpellName;" in s["spells_h"], \
        "the action keeps the kit's own spell name, so a keep restores it"
    assert "bool schoolSwitchSwapped = false;" in s["spells_h"], \
        "only a name this switch put there is put back: blessings, aspects and stings rename themselves"
    assert ", mainSpellName(spell)" in s["spells_cpp"], "the constructor records the kit's own spell"
    body = function_body(s["spells_cpp"], "bool CastSpellAction::RefreshSchoolSwitch()")
    assert "SchoolSwitchCasts(ai, GetTarget(), schoolMainNuke, fallback)" in body, \
        "the seam decides for the current target and the spec's main nuke (never a name the action set itself)"
    assert "if (cast == kSchoolCastFallback)" in body and "SetSpellName(fallback);" in body, \
        "the fallback goes through the base name resolution (best rank) and the base checks run on it"
    assert "if (schoolSwitchSwapped)" in body and "SetSpellName(mainSpellName);" in body, \
        "a previous pick never leaks into the next check"
    assert "return cast != kSchoolStepAside;" in body, "an immune main school with no replacement stands the slot down"

    for method, following in (("isUseful", "if (FankrissBlocksAoe"),
                              ("isPossible", 'if (spellName == "mount")'),
                              ("Execute", "if (bot->GetMapId() == 533")):
        fn = function_body(s["spells_cpp"], "bool CastSpellAction::%s(" % method)
        head = "{\n    if (!RefreshSchoolSwitch())\n        return false;\n    " + following
        assert head in fn, "CastSpellAction::%s must settle the slot first and then run on the spell it picked" % method


def check_only_the_filler_swaps(s):
    # The team rule: this feature must not change which spell any non-filler row casts or when it fires. The shared cast action
    # therefore never swaps by itself: only an instance marked by AsSchoolFiller asks the switch, and only the kit's filler row
    # (the default combat action, queued as "<spell> filler") is built that way.
    body = function_body(s["spells_cpp"], "bool CastSpellAction::RefreshSchoolSwitch()")
    guard = "if (!schoolFiller)\n        return true;"
    assert guard in body, "an action that is not marked as a filler is answered keep before the switch is asked"
    assert body.index(guard) < body.index("SchoolSwitchCasts("), "the filler mark is tested before the switch is asked"
    assert "CastSpellAction* AsSchoolFiller(" in s["spells_h"], "the action can be marked as its kit's filler"
    assert "    public:\n        // Issue #48: marks this action instance" in s["spells_h"], \
        "the marker is public: the contexts' creators call it (a protected one fails the build)"
    assert "bool schoolFiller = false;" in s["spells_h"], "an action is a plain action until it is marked"

    # (a) the swap-enabled action is referenced only by the filler row of each kit, and (b) every other row naming the main nuke
    # is the plain action: no strategy file outside the nine default rows names a "<spell> filler" row, and the marker is
    # applied in exactly the seven creators below, each next to its plain creator.
    expected = {path: row for path, (row, _cls, _spell, _action) in FILLER_ROWS.items()}
    for path in sorted((ROOT / "ai" / "playerbot").rglob("*.cpp")) + sorted((ROOT / "ai" / "playerbot").rglob("*.h")):
        text = path.read_text()
        rel = str(path.relative_to(ROOT / "ai/playerbot/strategy")) if "strategy" in path.parts else path.name
        named = [m for m in re.findall(r'NextAction\("([^"]* filler)"', text)]
        if rel in expected:
            assert len(named) == 1 and ('NextAction("%s"' % named[0]) in expected[rel], \
                "%s must name its filler row once and nothing else filler" % rel
        else:
            assert not named, "%s names a filler row; only the kit's default row may" % rel
    for path, (row, cls, spell, action) in FILLER_ROWS.items():
        kit = s["kit:" + path]
        assert row in kit, "%s: the kit's default row is the filler row" % path
        ctx = s["context:" + cls]
        plain = [l for l in ctx.splitlines() if 'creators["%s"] = ' % spell in l and ("new %s(ai)" % action) in l]
        filler = [l for l in ctx.splitlines() if 'creators["%s filler"]' % spell in l]
        assert plain and all("AsSchoolFiller" not in l for l in plain), \
            "%s: the plain '%s' action must not swap, every proc/debuff/cooldown row uses it" % (cls, spell)
        assert len(filler) == 1 and ("(new %s(ai))->AsSchoolFiller(" % action) in filler[0], \
            "%s: '%s filler' is the plain action's class marked as the filler" % (cls, spell)
    marked = sum(s["context:" + cls].count("->AsSchoolFiller(") for cls in CASTER_CLASSES)
    assert marked == 7, "the marker is applied in exactly the seven filler creators, not %d" % marked
    for path in sorted((ROOT / "ai" / "playerbot" / "strategy").rglob("*.cpp")):
        if path.name.endswith("AiObjectContext.cpp"):
            continue
        assert "AsSchoolFiller(" not in path.read_text() or path.name == "GenericSpellActions.cpp", \
            "%s marks an action as a filler; only the contexts' filler creators may" % path.name

    # The shadow priest's rows: Mind Blast keeps its ACTION_HIGH cooldown row as the plain action (it re-armed every GCD with a
    # fallback in it), and the filler stands in for Mind Blast when the switch is asked.
    priest = s["strategy:priest"]
    shadow = s["kit:priest/ShadowPriestStrategy.cpp"]
    assert 'NextAction("mind blast", ACTION_HIGH)' in shadow, "the Mind Blast cooldown row is the plain action"
    assert "mind blast filler" not in shadow + priest, "no Mind Blast row may switch"
    assert '(new CastMindFlayAction(ai))->AsSchoolFiller("mind blast")' in s["context:priest"], \
        "the shadow priest filler asks the switch with the spec's main nuke, Mind Blast"
    # The other kits' proc / debuff rows, by name: they stay plain.
    assert 'NextAction("shadow bolt", ACTION_HIGH + 2)' in s["strategy:warlock"], "the Nightfall row is the plain action"
    assert 'NextAction("wrath", ACTION_HIGH + 3)' in s["kit:druid/BalanceDruidStrategy.cpp"], "the Eclipse row is the plain action"
    assert 'NextAction("fireball", ACTION_NORMAL + 1)' in s["kit:mage/FireMageStrategy.cpp"], "the Fireball debuff row is the plain action"

    # The filler row's node is the plain action's node under its own name, so alternatives (wand, Smite) survive.
    assert 'constexpr char const* kSchoolFillerSuffix = " filler";' in s["policy"], "the filler suffix is the policy's"
    assert "SchoolFillerBase(name)" in s["engine"] and "new ActionNode(*plain, name)" in s["engine"], \
        "the engine builds a filler row's node from the plain action's node"


def check_filler_keeps_its_turn(s):
    # The switch's filler row casts a different spell from its plain row, so one queue entry cannot hold both: the plain row
    # would own the tick and the filler (the only row that asks the switch) would never run - the live case of a fire mage that
    # read pick=frost and cast nothing, because its Fireball row could not land. With the switch on the filler keeps its own
    # entry; with it off the two are the same cast and share one entry, exactly as dev's merge by name had them.
    body = function_body(s["queue"], "ActionBasket* Queue::Push(")
    assert "inline std::string_view QueueEntry(std::string_view name, bool switchOn)" in s["policy"], \
        "the policy defines the queue entry the switch state decides"
    assert "if (switchOn)\n            return name;" in s["policy"], \
        "with the switch on a filler row keeps its own entry"
    assert "bool const switchOn = SchoolSwitchOn();" in body, "Push asks the seam once"
    assert "std::string_view const entry = QueueEntry(name, switchOn);" in body, "Push compares queue entries, not row names"
    assert "if (entry != QueueEntry(queued->getAction()->getName(), switchOn))" in body, \
        "one basket per spell while the switch is off: \"shadow bolt filler\" merges into the queued \"shadow bolt\""
    merge = function_body(s["queue"], "static void MergeIntoEntry(")
    assert "basket->setAction(action->getAction());" in merge, \
        "when the higher-relevance request is the plain row, its action is the one the entry runs"
    assert "TORTOISEBOTS_CORE_FOREVER" not in body, \
        "the queue asks the seam: the key at 0 and the Turtle build keep dev's one-entry queue"
    assert body.count("actions.push_back(action);") == 1, "only the entry that was not merged is queued"
    assert body.index("std::string_view const entry = QueueEntry(name, switchOn);") < body.index("actions.push_back(action);"), \
        "the entry is resolved before the push"

    # The seam answer is the host's own key, and it is inert where the host is not built in.
    assert "bool SchoolSwitchOn();" in s["seam_h"], "the seam declares the switch state the queue asks"
    state = function_body(s["seam_cpp"], "bool SchoolSwitchOn()")
    assert "return TortoiseBots::school::Enabled();" in state, "the queue follows the key the rotation follows"

    # The docs: the filler's own turn, and the frost mage limit that still keeps its filler from running.
    assert "keeps a queue turn of its own" in s["docs"], \
        "the docs must state that the filler keeps its own queue turn while the switch is on"
    assert "Frostbolt row" in s["docs"] and "takes them all" in s["docs"], \
        "the docs must state the frost mage's Frostbolt row takes the filler's ticks"
    assert "immune to frost" in s["class_mage"], \
        "the mage page must state that only a frost-immune target lets the frost mage's filler switch school"
    assert "the Fireball row cannot land" in s["class_mage"], \
        "the mage page must state the fire mage casts the fallback while its Fireball row cannot land"


def check_one_basket_after_a_switch_reload(s):
    # The switch decides the entry, so a reload that flips the key leaves the same spell under two baskets: "<spell> filler"
    # from the on state and "<spell>" now. Push folds the later basket into the first before merging a request (the merge's own
    # higher-relevance rule), so one entry holds one basket again and the cast cannot be tried twice a tick while the stale
    # basket lives (Queue::RemoveExpired would drop it after its lifetime; the fold makes it immediate).
    body = function_body(s["queue"], "ActionBasket* Queue::Push(")
    assert "iter = actions.erase(iter);" in body, "a second basket for the entry is removed by the fold"
    # The fold goes through the push's own merge (MergeIntoEntry), which consumes the folded basket: it frees the basket,
    # and frees its node only when the entry did not take that node over (never leaked, never freed twice).
    merge = function_body(s["queue"], "static void MergeIntoEntry(")
    assert "MergeIntoEntry(basket, queued);" in body, "the fold merges the later basket with the push's own rule"
    assert "delete action;" in merge, "the folded basket is freed (never leaked)"
    assert "if (basket->getAction() != action->getAction())" in merge and "delete actionNode;" in merge, \
        "the node the fold takes over is not freed twice"
    assert body.index("iter = actions.erase(iter);") < body.index("actions.push_back(action);"), \
        "the fold runs before the request is queued"

    def push(baskets, name, rel, fold):
        entry = name.replace(" filler", "")
        if fold:
            owner, keep = None, []
            for basket in baskets:
                if basket[0].replace(" filler", "") != entry:
                    keep.append(basket)
                    continue
                if owner is None:
                    owner = basket
                    keep.append(basket)
                    continue
                if owner[1] < basket[1]:
                    owner[0], owner[1] = basket[0], basket[1]
                # the folded basket is dropped
            baskets[:] = keep
        for basket in baskets:
            if basket[0].replace(" filler", "") == entry:
                basket[1] = max(basket[1], rel)
                return
        baskets.append([name, rel])

    # The on state's two entries (the merged queue after a fight), then a reload to off and one tick that pushes both rows.
    folded = [["fireball", 11.0], ["fireball filler", -199.0]]
    push(folded, "fireball", 11.0, True)
    push(folded, "fireball filler", -199.0, True)
    assert len(folded) == 1, "one entry keeps one basket after the switch is turned off"

    # The model without the fold is the queue this check exists for: both pushes stop at the first matching basket and the
    # stale filler basket stays behind.
    stale = [["fireball", 11.0], ["fireball filler", -199.0]]
    push(stale, "fireball", 11.0, False)
    push(stale, "fireball filler", -199.0, False)
    assert len(stale) == 2, "the fold is what removes the second basket"


def check_docs_describe_the_cast(s):
    docs = s["docs"]
    block = docs[docs.index("## Spell-school switch read-out (#48)"):]
    assert "The switch replaces only the filler cast" in block, "the docs must say the switch replaces only the filler cast"
    assert "Every other row keeps the plain action" in block, "the docs must say proc, upkeep and cooldown rows never switch"
    assert "takes the main nuke's\nown slot" not in block, "the fallback takes the filler's slot, not every main-nuke row's"
    assert "adds one row" not in block, "the docs must not describe a rotation row the feature no longer adds"
    assert "`school nuke`" not in block, "the docs must not name an action the feature no longer has"
    assert "Mind Flay" in block and "Insect Swarm" in block and "Earth Shock" in block, \
        "the docs must name the same-school spells that keep casting into an immunity (the known limit)"
    assert "trigger that refuses a cast" in block and "Mind Blast" in block, \
        "the docs must say a row whose own trigger refuses the cast is not forced open (the shadow priest's immune case)"


MUTATIONS = {
    # An early BuildIndex, before the config load, is the bug this pin is about.
    "config_before_build": ("scripts", "        BotMgr::Instance().LoadConfig();\n",
                            "        BotMgr::Instance().LoadConfig();\n        TortoiseBots::school::BuildIndex();\n"),
    "conf_says_points": ("conf", "percentage points above the main school's taken percent",
                         "in percent of the main school's own taken percent"),
    "policy_adds_points": ("policy", "mainTaken + minGainPct", "mainTaken * (100 + minGainPct) / 100"),
    "policy_step_aside": ("policy", "return mainImmune ? kSchoolStepAside : kSchoolCastMain;", "return kSchoolCastMain;"),
    "memo_ttl": ("policy", "kSchoolMemoMs = 250", "kSchoolMemoMs = 0"),
    "memo_expiry": ("policy", "nowMs - entryAtMs < kSchoolMemoMs", "true"),
    "host_row_name": ("host_cpp", "spec.spellName[row.school] = row.spell;", 'spec.spellName[row.school] = "";'),
    "memo_used": ("host_cpp", "ai::MemoFresh(", "false ||"),
    "memo_key_guid": ("host_cpp", "UnitGuidKey(target->GetGUID())", "target->GetGUID().GetCounter()"),
    "early_out_pick": ("host_cpp", "if (!Enabled() || !bot || !target || !SpecHasRows(talentSpec))",
                       "if (!Enabled() || !bot || !target)"),
    "early_out_main": ("host_cpp", "if (!SpecHasRows(talentSpec))\n        return false;\n    char const* const spec",
                       "char const* const spec"),
    "atomic_index": ("host_cpp", "return std::atomic_load(&g_index);", "return g_index;"),
    "seam_castability": ("seam_cpp", "castable = ai->CanCastSpell(pick, target, 0, nullptr, false, false, false, &probe);",
                         "castable = true;"),
    "action_guard": ("spells_cpp", "    if (!RefreshSchoolSwitch())\n        return false;\n    if (FankrissBlocksAoe",
                     "    if (FankrissBlocksAoe"),
    "pick_restore": ("spells_cpp",
                     "    if (schoolSwitchSwapped)\n    {\n        SetSpellName(mainSpellName);\n        schoolSwitchSwapped = false;\n    }\n",
                     ""),
    "kit_row": ("strategy:mage", "    ClassStrategy::InitCombatTriggers(triggers);\n",
                "    ClassStrategy::InitCombatTriggers(triggers);\n"
                "    triggers.push_back(new TriggerNode(\n"
                '        "school switch",\n'
                '        NextAction::array(0, new NextAction("school nuke", ACTION_NORMAL + 4), NULL)));\n'),
    "context_row": ("context:mage",
                    '                creators["fireball"] = [](PlayerbotAI* ai) { return new FireballTrigger(ai); };\n',
                    '                creators["school switch"] = [](PlayerbotAI* ai) { return new SchoolSwitchTrigger(ai); };\n'
                    '                creators["fireball"] = [](PlayerbotAI* ai) { return new FireballTrigger(ai); };\n'),
    "docs_nuke": ("docs", "The switch replaces only the filler cast", "The switch replaces the main nuke"),
    # The round-2 defect: the shared action swapped for every row naming the main nuke.
    "swap_every_row": ("spells_cpp", "    if (!schoolFiller)\n        return true;\n", ""),
    "proc_row_swaps": ("context:warlock",
                       '                creators["shadow bolt"] = [](PlayerbotAI* ai) { return new CastShadowBoltAction(ai); };',
                       '                creators["shadow bolt"] = [](PlayerbotAI* ai) { return (new CastShadowBoltAction(ai))->AsSchoolFiller(); };'),
    "mind_blast_row_swaps": ("kit:priest/ShadowPriestStrategy.cpp", 'NextAction("mind blast", ACTION_HIGH)',
                             'NextAction("mind blast filler", ACTION_HIGH)'),
    "filler_row_lost": ("kit:mage/FireMageStrategy.cpp", 'new NextAction("fireball filler", ACTION_IDLE)',
                        'new NextAction("fireball", ACTION_IDLE)'),
    "engine_node": ("engine", "new ActionNode(*plain, name)", "new ActionNode(name)"),
    # The filler row's own queue entry: two baskets let it retry a plain row's failed cast after every other row.
    "queue_merge_off": ("queue", "if (entry != QueueEntry(queued->getAction()->getName(), switchOn))",
                        "if (entry != queued->getAction()->getName())"),
    "queue_node_kept": ("queue", "basket->setAction(action->getAction());", ""),
    "queue_entry_key": ("policy", "inline std::string_view QueueEntry(std::string_view name, bool switchOn)",
                        "inline std::string_view QueueEntryX(std::string_view name, bool switchOn)"),
    "queue_switch_ignored": ("queue", "std::string_view const entry = QueueEntry(name, switchOn);",
                             "std::string_view const entry = QueueEntry(name, false);"),
    "queue_fold_dropped": ("queue", "            iter = actions.erase(iter);\n", ""),
    "seam_switch_inert": ("seam_cpp", "return TortoiseBots::school::Enabled();", "return false;"),
    "docs_filler_turn": ("docs", "keeps a queue turn of its own", "shares its queue turn with the plain row"),
    "docs_frost_limit": ("docs", "takes them all", "there is no limit"),
    "mage_frost_limit": ("class_mage", "immune to frost", "vulnerable to another school"),
}

CHECKS = {
    "config_before_build": check_config_before_build,
    "conf_says_points": check_conf_says_points,
    "policy_adds_points": check_policy_adds_points,
    "policy_step_aside": check_policy_casts_in_the_main_slot,
    "memo_ttl": check_policy_casts_in_the_main_slot,
    "memo_expiry": check_policy_casts_in_the_main_slot,
    "host_row_name": check_host_hands_out_the_rows_spell,
    "memo_used": check_host_hands_out_the_rows_spell,
    "memo_key_guid": check_host_hands_out_the_rows_spell,
    "early_out_pick": check_host_hands_out_the_rows_spell,
    "early_out_main": check_host_hands_out_the_rows_spell,
    "atomic_index": check_host_hands_out_the_rows_spell,
    "seam_castability": check_engine_seam_is_the_one_guarded_place,
    "action_guard": check_action_keeps_the_base_gates,
    "pick_restore": check_action_keeps_the_base_gates,
    "kit_row": check_no_school_row_outranks_upkeep,
    "context_row": check_no_school_row_outranks_upkeep,
    "docs_nuke": check_docs_describe_the_cast,
    "swap_every_row": check_only_the_filler_swaps,
    "proc_row_swaps": check_only_the_filler_swaps,
    "mind_blast_row_swaps": check_only_the_filler_swaps,
    "filler_row_lost": check_only_the_filler_swaps,
    "engine_node": check_only_the_filler_swaps,
    "queue_merge_off": check_filler_keeps_its_turn,
    "queue_node_kept": check_filler_keeps_its_turn,
    "queue_entry_key": check_filler_keeps_its_turn,
    "queue_switch_ignored": check_filler_keeps_its_turn,
    "queue_fold_dropped": check_one_basket_after_a_switch_reload,
    "seam_switch_inert": check_filler_keeps_its_turn,
    "docs_filler_turn": check_filler_keeps_its_turn,
    "docs_frost_limit": check_filler_keeps_its_turn,
    "mage_frost_limit": check_filler_keeps_its_turn,
}


class SpellSchoolWiring(unittest.TestCase):
    def test_config_before_build(self):
        check_config_before_build(sources())

    def test_conf_says_points(self):
        check_conf_says_points(sources())

    def test_policy_adds_points(self):
        check_policy_adds_points(sources())

    def test_policy_casts_in_the_main_slot(self):
        check_policy_casts_in_the_main_slot(sources())

    def test_host_row_name(self):
        check_host_hands_out_the_rows_spell(sources())

    def test_engine_seam(self):
        check_engine_seam_is_the_one_guarded_place(sources())

    def test_no_school_row_outranks_upkeep(self):
        check_no_school_row_outranks_upkeep(sources())

    def test_filler_keeps_its_turn(self):
        check_filler_keeps_its_turn(sources())

    def test_one_basket_after_a_switch_reload(self):
        check_one_basket_after_a_switch_reload(sources())

    def test_action_keeps_the_base_gates(self):
        check_action_keeps_the_base_gates(sources())

    def test_only_the_filler_swaps(self):
        check_only_the_filler_swaps(sources())

    def test_docs_nuke(self):
        check_docs_describe_the_cast(sources())


def mutate():
    caught = 0
    for name, (key, old, new) in MUTATIONS.items():
        mutated = sources()
        if old not in mutated[key]:
            print("mutation %s: no longer applies" % name, file=sys.stderr)
            return 1
        mutated[key] = mutated[key].replace(old, new, 1)
        try:
            CHECKS[name](mutated)
        except (AssertionError, ValueError):
            caught += 1
            print("mutation %s: caught" % name)
        else:
            print("mutation %s: SURVIVED" % name, file=sys.stderr)
    print("%d/%d mutations caught" % (caught, len(MUTATIONS)))
    return 0 if caught == len(MUTATIONS) else 1


if __name__ == "__main__":
    if "-h" in sys.argv or "--help" in sys.argv:
        print("usage: test_spell_school_wiring.py [--mutate] [unittest options]\n"
              "  --mutate  apply each source mutation and require its check to fail (exit 0 when all are caught)\n")
    if "--mutate" in sys.argv:
        sys.exit(mutate())
    unittest.main()
