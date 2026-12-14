"""Piercing Howl: a live talent reset arms a cached action on the same tick, and refusals still dispatch the fallback.

The action is a cached singleton and resolves its spell id at construction.
An existing Fury bot on the older managed build evaluated it before it had
the talent, so the cached id is 0, and the "spell id" value caches its
lookup for 10 s too. `.bot talents reset` teaches the spell without
rebuilding the action or dropping that cache: the knowledge check must read
the spellbook, and the id must be resolved before the base usefulness check,
whose shared area guard (ignore orders, assigned/pending CC, breakable CC)
reads the action's id. The engine asks isUseful() before isPossible(), so a
refresh done only in isPossible() lets the first cast after the reset skip
the guard.

The engine queues a node's alternatives only after an impossible action, so
a Howl the warrior cannot cast must be impossible, never useless: an
untalented warrior, or one whose Howl the area guard vetoes beside an
ignored or crowd-controlled enemy, must still fall back to Hamstring in a
dungeon. In a raid the policy's Skip and the same guard keep the row
useless, so the 30-yd Hamstring walk never runs.

The engine also pushes a node's prerequisites before it asks isPossible(),
so the inherited "reach melee" step would walk toward the cast target
before the guard could refuse the Howl. The Howl is point-blank and queues
no reach step: a vetoed Howl falls back on the same tick, without moving.
Its cast target is the runner the gate picked, never the current combat
target: the area is centred on the warrior, so only the runner's own
distance decides whether the cast reaches. Measured against the current
target, a runner already inside the radius could be refused and the raid
Hamstring fallback would then walk.

This extracts the production bodies from WarriorActions.h and runs them
against doubles, like the tank threat slice test.

Run: python3 -m unittest tools/test_warrior_howl_relearn.py
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


def body(text, marker):
    start = text.index('{', text.index(marker))
    end, depth = start + 1, 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


HOWL_CPP = r'''
#include <cassert>
#include <iostream>
#include <string>
#include <vector>
#include "playerbot/policy/combat/RaidSnarePolicy.h"
using uint32 = unsigned;
using ai::HowlGate;
using ai::PIERCING_HOWL_RADIUS_YD;

// The "spell id" value: CalculatedValue caches its lookup for 10 s.
struct SpellIdValue {
    bool* learned = nullptr;
    uint32 cached = 0;
    bool resolved = false;

    uint32 Get()
    {
        if (!resolved)
        {
            resolved = true;
            cached = *learned ? 12323u : 0u;
        }
        return cached;
    }
    void Reset() { resolved = false; cached = 0; }
};

struct Value {
    SpellIdValue* impl = nullptr;
    void Reset() { impl->Reset(); }
};

struct Context {
    SpellIdValue spellId;
    Value value;
    Context() { value.impl = &spellId; }
    template <class T> Value* GetValue(const char*, const char*) { return &value; }
};

struct Group {
    bool raid = false;
    bool isRaidGroup() const { return raid; }
};

struct Bot {
    bool* learned = nullptr;
    Group* group = nullptr;
    Group* GetGroup() { return group; }
    bool HasSpell(uint32) { return *learned; }
};

struct AI {
    bool learned = false;
    Bot bot;
    Context ctx;
    AI() { bot.learned = &learned; ctx.spellId.learned = &learned; }
    Context* GetAiObjectContext() { return &ctx; }
    uint32 SpellId(const char*) { return ctx.spellId.Get(); }
};

struct ChatHelper { static std::vector<uint32> SpellIds(const char*) { return { 12323u }; } };

// The cached action: the spell id from construction, and a base usefulness
// check whose shared area guard reads that id (BreaksCcInArea in
// GenericSpellActions.cpp), vetoing an enemy area beside an ignored or
// protected mob. The possibility check measures the reach of the action's
// cast target: "snare target" is the runner the gate picked, anything else
// the current combat target, which may stand far away.
struct CastMeleeDebuffSpellAction {
    AI* ai = nullptr;
    Bot* bot = nullptr;
    uint32 spellId = 0;
    float range = 8.0f;
    bool ignoredInArea = false;
    bool castable = true;                 // rage, cooldown, school lock
    float currentTargetDistance = 40.0f;  // around a corner
    float snareDistance = 9.0f;           // the runner inside the area
    uint32 guardId = 0;

    void SetSpellName(const char*, const char*, bool)
    {
        spellId = ai->SpellId("piercing howl");
        range = 1.5f;
    }
    uint32 GetSpellID() const { return spellId; }
    virtual std::string GetTargetName() { return "current target"; }
    virtual std::string GetTargetQualifier() { return ""; }
    virtual bool isPossible()
    {
        float const distance = GetTargetName() == "snare target" ? snareDistance : currentTargetDistance;
        return spellId != 0 && distance <= range && castable;
    }
    virtual bool isUseful()
    {
        guardId = spellId;
        return !(spellId && ignoredInArea);
    }
    // The inherited melee reach prerequisite of every other melee debuff.
    virtual std::string GetReachActionName() { return "reach melee"; }
    bool HasReachAction() { return !GetReachActionName().empty(); }
};

struct HowlAction : CastMeleeDebuffSpellAction {
    HowlAction() HOWL_CTOR
    HowlGate gate = HowlGate::Cast;
    std::vector<uint32> howlIds;
    int reachMoves = 0;
    bool isUseful() override HOWL_USEFUL
    bool isPossible() override HOWL_POSSIBLE
    std::string GetTargetName() override HOWL_TARGET
    std::string GetTargetQualifier() override HOWL_QUALIFIER
    std::string GetReachActionName() override HOWL_REACH
    HowlGate Gate() { return gate; }
    bool InRaid() HOWL_INRAID
    bool RefreshHowl() HOWL_REFRESH
    bool KnowsHowl() HOWL_KNOWS
};

// The engine expands and pushes a node's prerequisites before it asks
// isPossible() (Engine.cpp: MultiplyAndPush(getPrerequisites()) precedes the
// possibility check). A "reach melee" prerequisite therefore wins the tick
// and walks toward the cast target. An impossible node then queues its
// alternative, Hamstring, whose own reach prerequisite walks toward the
// snare target.
enum class Dispatch { Cast, FallBack, Dropped, Move };

Dispatch Route(HowlAction& action, int* hamstringReachMoves = nullptr)
{
    if (!action.isUseful())
        return Dispatch::Dropped;
    if (action.HasReachAction())
    {
        ++action.reachMoves;
        return Dispatch::Move;
    }
    if (!action.isPossible())
    {
        if (hamstringReachMoves)
            ++*hamstringReachMoves;
        return Dispatch::FallBack;
    }
    return Dispatch::Cast;
}

struct Arena {
    AI ai;
    Group group;
    HowlAction action;
    int hamstringReachMoves = 0;

    explicit Arena(bool raid = false)
    {
        group.raid = raid;
        ai.bot.group = &group;
        action.ai = &ai;
        action.bot = &ai.bot;
    }
};

int main()
{
    // An untalented warrior in a dungeon: the policy's FallBack reaches
    // isPossible and leaves the node impossible, so its Hamstring
    // alternative runs. A useless isUseful here dropped the node and the
    // fallback together.
    {
        Arena arena;
        arena.action.gate = HowlGate::FallBack;

        assert(Route(arena.action) == Dispatch::FallBack);
        assert(arena.action.spellId == 0);
    }

    // The same warrior in a raid: the policy's Skip keeps the row useless, so
    // the engine runs no 30-yd Hamstring walk.
    {
        Arena arena(true);
        arena.action.gate = HowlGate::Skip;

        assert(!arena.action.isUseful());
        assert(Route(arena.action) == Dispatch::Dropped);
    }

    // A trained warrior in a dungeon whose Howl the shared area guard vetoes
    // because an ignored or crowd-controlled enemy stands in the blast: the
    // cast is impossible, not useless, so Hamstring's own targeting and
    // safety handle the runner. The guard reads the resolved spell id.
    //
    // The current target is around a corner 40 yd off; the snare unit the
    // row was armed for is the runner 9 yd from the warrior. A reach
    // prerequisite walks toward the current target, never the snare unit, so
    // one here would spend the tick before isPossible ever refused the Howl.
    // The point-blank Howl queues no reach step: the refusal lands first and
    // Hamstring's walk is the only movement.
    {
        Arena arena;
        arena.ai.learned = true;
        arena.action.gate = HowlGate::Cast;
        arena.action.ignoredInArea = true;

        assert(arena.action.isUseful());
        assert(!arena.action.HasReachAction());
        assert(Route(arena.action) == Dispatch::FallBack);
        assert(arena.action.reachMoves == 0);
        assert(arena.action.guardId == 12323);
    }

    // The same veto in a raid keeps the row useless: no Hamstring walk.
    {
        Arena arena(true);
        arena.ai.learned = true;
        arena.action.gate = HowlGate::Cast;
        arena.action.ignoredInArea = true;

        assert(!arena.action.isUseful());
        assert(Route(arena.action) == Dispatch::Dropped);
        assert(arena.action.guardId == 12323);
    }

    // A clean cast in either group shape.
    {
        Arena dungeon;
        dungeon.ai.learned = true;
        dungeon.action.gate = HowlGate::Cast;
        assert(Route(dungeon.action) == Dispatch::Cast);

        Arena raid(true);
        raid.ai.learned = true;
        raid.action.gate = HowlGate::Cast;
        assert(Route(raid.action) == Dispatch::Cast);
    }

    // The engine asks isUseful() before isPossible(): the lookup cached a 0
    // before the reset, so the very first evaluation after it taught the
    // spell must resolve the id and cast, not wait for the 10 s window.
    {
        Arena arena;
        arena.action.gate = HowlGate::Cast;

        assert(arena.ai.SpellId("piercing howl") == 0);   // lookup cached before the reset
        arena.ai.learned = true;
        assert(arena.ai.SpellId("piercing howl") == 0);   // still inside the window
        assert(Route(arena.action) == Dispatch::Cast);
        assert(arena.action.spellId == 12323);
        assert(arena.action.range == 10.0f);   // the Howl's own area
    }

    // A later reset that spends the points elsewhere stands the row down on
    // that tick although the action still holds the spell id. Dungeon: the
    // Hamstring fallback still runs. Raid: nothing runs.
    {
        Arena dungeon;
        dungeon.ai.learned = true;
        assert(dungeon.action.isPossible());
        dungeon.action.gate = HowlGate::FallBack;

        dungeon.ai.learned = false;
        assert(Route(dungeon.action) == Dispatch::FallBack);

        Arena raid(true);
        raid.ai.learned = false;
        raid.action.gate = HowlGate::Skip;
        assert(Route(raid.action) == Dispatch::Dropped);
    }

    // A bot that never learns the talent offers the fallback in a dungeon and
    // resolves nothing.
    {
        Arena arena;
        arena.action.gate = HowlGate::FallBack;

        assert(!arena.action.isPossible());
        assert(arena.action.spellId == 0);
        assert(arena.action.range == 10.0f);   // the Howl's own area
        assert(Route(arena.action) == Dispatch::FallBack);
    }

    // A raid warrior with a nearby runner and a distant current target: the
    // runner the gate reads is the cast target, so the area is what must
    // reach, not the current combat target. Measured against that target,
    // the reach check refused a Howl whose runner already stood inside the
    // radius, and the engine then queued Hamstring and its reach walk.
    {
        Arena arena(true);
        arena.ai.learned = true;
        arena.action.gate = HowlGate::Cast;
        arena.action.currentTargetDistance = 40.0f;   // around a corner
        arena.action.snareDistance = 9.0f;            // the fleeing runner beside us

        assert(arena.action.GetTargetName() == "snare target");
        assert(arena.action.GetTargetQualifier() == "hamstring");
        assert(arena.action.isUseful());
        assert(Route(arena.action, &arena.hamstringReachMoves) == Dispatch::Cast);
        assert(arena.hamstringReachMoves == 0);
    }

    // The same raid shape with the Howl uncastable (no rage, cooldown): the
    // row is useless, not impossible, so no Hamstring alternative is queued
    // and no reach walk follows.
    {
        Arena arena(true);
        arena.ai.learned = true;
        arena.action.gate = HowlGate::Cast;
        arena.action.castable = false;

        assert(!arena.action.isUseful());
        assert(Route(arena.action, &arena.hamstringReachMoves) == Dispatch::Dropped);
        assert(arena.hamstringReachMoves == 0);
    }

    // A dungeon keeps the Hamstring fallback when the Howl cannot cast.
    {
        Arena dungeon;
        dungeon.ai.learned = true;
        dungeon.action.gate = HowlGate::Cast;
        dungeon.action.castable = false;

        assert(Route(dungeon.action, &dungeon.hamstringReachMoves) == Dispatch::FallBack);
        assert(dungeon.hamstringReachMoves == 1);
    }

    std::cout << "howl relearn PASS\n";
    return 0;
}
'''


class HowlRelearnTest(unittest.TestCase):
    @unittest.skipUnless(subprocess.run(['bash', '-c', 'command -v g++'], capture_output=True).returncode == 0,
                         'g++ unavailable')
    def test_reset_learns_the_spell_for_the_cached_action(self):
        root = Path(os.environ.get('TANK_SOURCE_ROOT', Path(__file__).resolve().parents[1]))
        actions = (root / 'ai/playerbot/strategy/warrior/WarriorActions.h').read_text()
        howl = actions.split('class CastPiercingHowlAction', 1)[1]
        cpp = HOWL_CPP
        for marker, name in (
                ('CastPiercingHowlAction(PlayerbotAI* ai)', 'HOWL_CTOR'),
                ('bool isUseful() override', 'HOWL_USEFUL'),
                ('bool isPossible() override', 'HOWL_POSSIBLE'),
                ('std::string GetTargetName() override', 'HOWL_TARGET'),
                ('std::string GetTargetQualifier() override', 'HOWL_QUALIFIER'),
                ('std::string GetReachActionName() override', 'HOWL_REACH'),
                ('bool InRaid()', 'HOWL_INRAID'),
                ('bool RefreshHowl()', 'HOWL_REFRESH'),
                ('bool KnowsHowl()', 'HOWL_KNOWS')):
            cpp = cpp.replace(name, body(howl, marker))
        with tempfile.TemporaryDirectory() as temp:
            source, exe = Path(temp) / 'test.cpp', Path(temp) / 'test'
            source.write_text(cpp)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', str(root / 'ai'),
                            str(source), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
