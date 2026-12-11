#!/usr/bin/env python3
"""Carried combat baskets are revalidated, not drained (w26).

Engine::DoNextAction keeps a triggered action that lost its tick in the queue.
The queue used to carry stale buckets for up to ExpireActionTime, so next tick
a basket could run although the condition that queued it was gone: at every
fight start "invalid target" queued "select new target", "defend self" won and
fixed the target, and the stale "select new target" then cleared it again.
Draining the whole queue each tick is wrong too: a 5-30 s interval trigger
cannot re-push its handler, so the queued basket is the only carrier of that
work, and prerequisites, continuers, the totem stagger and pull chains span
ticks by design.

Each basket now records an origin and, for a trigger, its source trigger. After
triggers and defaults run and before the action loop, a basket from an earlier
tick is kept only while its source observation is still true; trigger baskets
whose source is inactive and default baskets this tick did not re-push are
dropped unexecuted. Commands and execution chains stay until expiry. Expiry is
millisecond-precise.

This test reads the engine/queue wiring from the sources and replays the queue
tick by tick for the nine cases of the w26 note. It also replays the prototype
drain, so the model fails the way the live traces did.

Run: python3 -m unittest tools/test_engine_queue_revalidation.py
"""

import re
import unittest
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STRATEGY = ROOT / "ai/playerbot/strategy"
ENGINE_CPP = STRATEGY / "Engine.cpp"
ENGINE_H = STRATEGY / "Engine.h"
QUEUE_CPP = STRATEGY / "Queue.cpp"
QUEUE_H = STRATEGY / "Queue.h"
ACTION_H = STRATEGY / "Action.h"
PROVENANCE_H = STRATEGY / "QueueProvenance.h"
TRIGGER_H = STRATEGY / "Trigger.h"
REACTION_CPP = STRATEGY / "ReactionEngine.cpp"
EXTERNAL_H = STRATEGY / "ExternalEventHelper.h"

# Origins, mirrored from QueueProvenance.h. Kept as strings so assertions read clearly.
TRIGGER = "trigger"
DEFAULT = "default"
COMMAND = "command"
PREREQUISITE = "prerequisite"
ALTERNATIVE = "alternative"
CONTINUER = "continuer"
AGAIN = "again"
TOTEM = "totem"
EXPLICIT = "explicit"
OBSERVES = {TRIGGER, DEFAULT, COMMAND, EXPLICIT}


def function_body(text, signature):
    start = text.index(signature)
    open_brace = text.index("{", start)
    depth = 0
    for i in range(open_brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace:i + 1]
    raise AssertionError("unbalanced body for " + signature)


class SourceWiringTest(unittest.TestCase):
    """The rules the simulation assumes must be the shipped ones."""

    def test_no_tick_start_drain(self):
        walk = function_body(ENGINE_CPP.read_text(), "bool Engine::DoNextAction(")
        self.assertNotIn("PROTOTYPE", walk)
        # The transition drain remains; the freshness rule runs as a sweep.
        self.assertIn("DrainQueue()", walk)
        self.assertIn("RevalidateQueue()", walk)
        self.assertEqual(walk.count("++tick;"), 1, "one tick counter increment per pass")

    def test_revalidation_runs_after_push_and_before_why_snapshot(self):
        walk = function_body(ENGINE_CPP.read_text(), "bool Engine::DoNextAction(")
        self.assertLess(walk.index("ProcessTriggers(minimal)"), walk.index("PushDefaultActions()"))
        self.assertLess(walk.index("PushDefaultActions()"), walk.index("RevalidateQueue()"))
        self.assertLess(walk.index("RevalidateQueue()"), walk.index("NoteTickStart("))

    def test_revalidation_rule(self):
        body = function_body(ENGINE_CPP.read_text(), "void Engine::RevalidateQueue(")
        self.assertIn("getLastSeenTick() >= tick", body)
        self.assertIn("Origin::Trigger", body)
        self.assertIn("source->IsActive()", body)
        self.assertIn("BasketSurvivesRevalidation(", body)
        # One IsActive() per source trigger per sweep.
        self.assertIn("std::unordered_map<Trigger*, bool> active", body)
        self.assertIn("active.emplace(", body)
        # RemoveIf drops the node and the basket, without running them.
        remove_if = function_body(QUEUE_H.read_text(), "void RemoveIf(")
        self.assertIn("delete basket->getAction()", remove_if)
        self.assertIn("delete basket;", remove_if)

    def test_basket_provenance_fields(self):
        action = ACTION_H.read_text()
        for member in ("origin", "source", "createdMs", "createdTick", "lastSeenTick"):
            self.assertIn(member, action)
        self.assertIn("BasketExpired(createdMs, nowMs, msecs)", action)
        self.assertIn("setLastSeenTick", action)
        self.assertNotIn("created = time(0)", action)

        provenance = PROVENANCE_H.read_text()
        for origin in ("Trigger", "Default", "Command", "Prerequisite", "Alternative",
                       "Continuer", "Again", "TotemRerun", "Explicit"):
            self.assertIn(origin, provenance)
        self.assertIn("return origin != Origin::Default;", provenance)

    def test_push_sites_carry_their_origin(self):
        engine = ENGINE_CPP.read_text()
        body = function_body(engine, "bool Engine::MultiplyAndPush(")
        self.assertIn("OriginFromPushType(pushType)", body)
        self.assertIn("WorldTimer::getMSTime()", body)
        self.assertIn("new ActionBasket(actionNode, k, skipPrerequisites, event, origin, nowMs, tick, source)", body)
        self.assertIn("Origin::TotemRerun", engine)
        self.assertIn("Origin::Explicit", function_body(engine, "bool Engine::QueueAction("))

    def test_trigger_handlers_carry_source_and_commands_are_marked(self):
        triggers = function_body(ENGINE_CPP.read_text(), "void Engine::ProcessTriggers(")
        self.assertIn("trigger->IsExternalEvent() ? \"command\" : \"trigger\", trigger", triggers)
        self.assertIn("externalEvent", TRIGGER_H.read_text())
        self.assertIn("externalEvent = false", function_body(TRIGGER_H.read_text(), "virtual void Reset()"))
        external = EXTERNAL_H.read_text()
        self.assertEqual(external.count("SetExternalEvent(true)"), 2,
                         "chat commands and packet handlers are orders")

    def test_merge_refreshes_seen_not_created(self):
        push = function_body(QUEUE_CPP.read_text(), "void Queue::Push(")
        self.assertIn("basket->setLastSeenTick(action->getCreatedTick());", push)
        self.assertIn("OriginObservesWorld(action->getOrigin())", push)
        self.assertIn("basket->setOrigin(action->getOrigin(), action->getSource());", push)
        self.assertNotIn("setCreated", push)
        self.assertNotIn("createdMs =", push)

    def test_expiry_is_milliseconds(self):
        remove = function_body(QUEUE_CPP.read_text(), "void Queue::RemoveExpired(")
        self.assertIn("WorldTimer::getMSTime()", remove)
        self.assertIn("basket->isExpired(nowMs, sPlayerbotAIConfig.expireActionTime)", remove)
        self.assertNotIn("expireActionTime / 1000", remove)

    def test_explicit_continuers_are_a_chain_not_a_default(self):
        execute = function_body(ENGINE_CPP.read_text(), "ActionResult Engine::ExecuteAction(")
        self.assertIn('MultiplyAndPush(action->getContinuers(), 0.0f, false, event, "cont")', execute)
        self.assertNotIn('getContinuers(), 0.0f, false, event, "default"', execute)
        self.assertIn('event, "cont"', function_body(ENGINE_CPP.read_text(), "bool Engine::DoNextAction("))

    def test_reaction_engine_revalidates(self):
        find = function_body(REACTION_CPP.read_text(), "bool ReactionEngine::FindReaction(")
        self.assertLess(find.index("ProcessTriggers(false)"), find.index("RevalidateQueue()"))
        self.assertEqual(find.count("++tick;"), 1)


@dataclass
class Basket:
    name: str
    relevance: float
    origin: str
    tick: int
    source: str = None
    created_ms: int = 0
    last_seen: int = 0
    skip: bool = False
    slot: int = 0


class SimQueue:
    """Queue::Push merge + tick-start revalidation, as the sources state them."""

    def __init__(self, drain=False):
        self.baskets = []
        self.tick = -1  # begin() opens tick 0
        self.now_ms = 0
        self.drain = drain
        self.dropped = []

    def begin(self, advance_ms=1000):
        self.tick += 1
        self.now_ms += advance_ms
        if self.drain:
            self.baskets.clear()  # the prototype drained before triggers ran

    def push(self, name, relevance, origin, source=None, skip=False, slot=0):
        for basket in self.baskets:
            if basket.name != name:
                continue
            if basket.relevance < relevance:
                basket.relevance = relevance
                basket.origin = origin
                basket.source = source
                basket.skip = skip
            if not skip:
                basket.skip = False
            if origin in OBSERVES:
                basket.last_seen = max(basket.last_seen, self.tick)
            return
        self.baskets.append(Basket(name, relevance, origin, self.tick, source,
                                   self.now_ms, self.tick, skip, slot))

    def revalidate(self, source_active):
        kept = []
        for basket in self.baskets:
            seen = basket.last_seen >= self.tick
            if seen:
                kept.append(basket)
            elif basket.origin == TRIGGER and source_active(basket.source):
                kept.append(basket)
            elif basket.origin != TRIGGER and basket.origin != DEFAULT:
                kept.append(basket)
            else:
                self.dropped.append(basket.name)
        self.baskets = kept

    def pop(self, name=None):
        if not self.baskets:
            return None
        best = max(self.baskets, key=lambda b: b.relevance)
        if name is not None:
            matches = [b for b in self.baskets if b.name == name]
            if not matches:
                return None
            best = max(matches, key=lambda b: b.relevance)
        self.baskets.remove(best)
        return best

    def expire(self, expire_ms=5000):
        self.baskets = [b for b in self.baskets
                        if not (expire_ms and self.now_ms - b.created_ms >= expire_ms)]

    def names(self):
        return [b.name for b in self.baskets]


class CarriedBasketTest(unittest.TestCase):
    def test_interval_trigger_runs_on_the_next_tick(self):
        """Case 1: a 5 s trigger's action must not wait for the next check."""
        for drain, expected in ((False, 1), (True, 5)):
            sim = SimQueue(drain=drain)
            # Tick 0: A fires (relevance 10), B (20) is valid and consumes the tick.
            sim.begin()
            sim.push("A action", 10, TRIGGER, source="A")
            sim.push("B action", 20, TRIGGER, source="B")
            sim.revalidate(lambda src: True)
            self.assertEqual(sim.pop().name, "B action")
            # Tick 1: A is not due for its check, B is gone. Only the carried basket has A.
            sim.begin()
            sim.revalidate(lambda src: src == "A")
            ran = sim.pop()
            got = ran.name if ran else None
            if expected == 1:
                self.assertEqual(got, "A action", "carried trigger basket must run next tick")
                self.assertEqual(sim.tick, 1)
            else:
                self.assertIsNone(got, "prototype drain lost the deferred work")
            # Tick 5: the interval has elapsed and A fires again.
            for _ in range(4):
                sim.begin()
                sim.revalidate(lambda src: src == "A")
                sim.pop()
            sim.begin()
            sim.push("A action", 10, TRIGGER, source="A")
            sim.revalidate(lambda src: src == "A")
            self.assertEqual(sim.pop().name, "A action")

    def test_condition_clears_before_the_next_check(self):
        """Case 2: drop the stale basket and let unrelated work through."""
        sim = SimQueue()
        sim.begin()
        sim.push("select new target", 90, TRIGGER, source="invalid target")
        sim.push("defend self", 92, TRIGGER, source="defend self")
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.pop().name, "defend self")
        sim.begin()
        sim.push("follow", 10, TRIGGER, source="follow")
        sim.revalidate(lambda src: src == "follow")  # invalid target is false now
        self.assertEqual(sim.names(), ["follow"], "stale select-target was dropped")
        self.assertEqual(sim.dropped, ["select new target"])
        self.assertEqual(sim.pop().name, "follow")

    def test_reach_then_cast_chain_survives(self):
        """Case 3: the prerequisite consumes tick 0, the parent casts on tick 1."""
        sim = SimQueue()
        sim.begin()
        sim.push("melee", 30, TRIGGER, source="melee trigger")
        sim.revalidate(lambda src: src == "melee trigger")
        parent = sim.pop("melee")
        # Engine: queue the walk at relevance + 0.02, re-queue the parent at
        # + 0.01 marked skip-prerequisites, run the walk (it consumes the tick).
        sim.push("reach melee", parent.relevance + 0.02, PREREQUISITE)
        sim.push("melee", parent.relevance + 0.01, AGAIN, skip=True)
        self.assertEqual(sim.pop().name, "reach melee")
        sim.begin()
        sim.revalidate(lambda src: True)  # trigger is not due; no fresh melee request
        carried = sim.pop()
        self.assertEqual(carried.name, "melee")
        self.assertTrue(carried.skip)

        # The prototype would have deleted the parent before it ran.
        drained = SimQueue(drain=True)
        drained.begin()
        drained.push("melee", 30, TRIGGER, source="melee trigger")
        drained.revalidate(lambda src: True)
        drained.pop("melee")
        drained.push("reach melee", 30.02, PREREQUISITE)
        drained.push("melee", 30.01, AGAIN, skip=True)
        drained.pop("reach melee")
        drained.begin()
        drained.revalidate(lambda src: True)
        self.assertIsNone(drained.pop(), "prototype loses the cast after its walk")

    def test_totem_four_slot_stagger(self):
        """Case 4: all four slots land across ticks, one per 4 s stagger."""
        for drain, expected in ((False, 4), (True, 1)):
            sim = SimQueue(drain=drain)
            slots = ["air totem", "earth totem", "water totem", "fire totem"]
            sim.begin()
            for name in slots:
                sim.push(name, 100, EXPLICIT)
            placed = []
            last_place_ms = None
            for _ in range(20):
                sim.revalidate(lambda src: True)
                basket = sim.pop()
                if basket is None:
                    sim.expire()
                    sim.begin()
                    continue
                if last_place_ms is not None and sim.now_ms - last_place_ms < 4000:
                    # CastTotemAction::isUseful: refuse within 4 s. The engine
                    # re-queues the basket as TotemRerun with decayed relevance.
                    sim.push(basket.name, basket.relevance - 1, TOTEM, skip=basket.skip,
                             slot=basket.slot)
                else:
                    placed.append(basket.name)
                    last_place_ms = sim.now_ms
                sim.expire()
                sim.begin()
            self.assertEqual(len(placed), expected, placed)
            self.assertEqual(placed[0], slots[0])
            if expected == 4:
                self.assertEqual(sorted(placed), sorted(slots))

    def test_command_survives_a_consumed_tick(self):
        """Case 5: an explicit order is not stale trigger state."""
        for origin in (COMMAND, EXPLICIT):
            sim = SimQueue()
            sim.begin()
            sim.push("totem drop", 100, origin)
            sim.push("defend self", 120, TRIGGER, source="defend self")
            sim.revalidate(lambda src: True)
            self.assertEqual(sim.pop().name, "defend self")
            self.assertEqual(sim.names(), ["totem drop"])
            sim.begin()
            sim.revalidate(lambda src: False)  # no trigger fires this tick
            self.assertEqual(sim.pop().name, "totem drop")

    def test_merge_refreshes_seen_not_created(self):
        """Case 6: lower-relevance fresh request keeps the entry alive one tick."""
        sim = SimQueue()
        sim.begin()
        sim.push("fire blast", 20, TRIGGER, source="fire spells locked")
        original = sim.baskets[0]
        created_ms = original.created_ms
        created_tick = original.tick
        sim.begin()
        sim.push("fire blast", 5, TRIGGER, source="fire spells locked")  # loses on relevance
        merged = sim.baskets[0]
        self.assertEqual(merged.last_seen, 1, "a fresh request re-observes the entry")
        self.assertEqual(merged.created_ms, created_ms)
        self.assertEqual(merged.tick, created_tick)
        self.assertEqual(merged.origin, TRIGGER)
        # Tick 2 with the source gone: dropped.
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual(sim.names(), [])
        # Same merge with the source still active: kept.
        sim = SimQueue()
        sim.begin()
        sim.push("fire blast", 20, TRIGGER, source="fire spells locked")
        sim.begin()
        sim.push("fire blast", 5, TRIGGER, source="fire spells locked")
        sim.begin()
        sim.revalidate(lambda src: src == "fire spells locked")
        self.assertEqual(sim.names(), ["fire blast"])

    def test_millisecond_expiry_boundary(self):
        """Case 7: ms precision, not whole-second truncation."""
        sim = SimQueue()
        sim.begin()
        sim.push("idle", 10, AGAIN)
        created = sim.baskets[0].created_ms
        sim.now_ms = created + 5000 - 1
        sim.expire()
        self.assertEqual(sim.names(), ["idle"])
        sim.now_ms = created + 5000
        sim.expire()
        self.assertEqual(sim.names(), [])

    def test_reaction_command_behind_a_reaction(self):
        """Case 8: commands survive a running reaction; stale reactions do not."""
        sim = SimQueue()
        sim.begin()
        # Tick 0: the command and a reaction are queued; the reaction is the
        # more relevant entry and starts, so the command waits behind it.
        sim.push("escort command", 100, COMMAND)
        sim.push("fear reaction", 120, TRIGGER, source="fear aura")
        sim.push("reaction follow-up", 80, TRIGGER, source="fear aura")
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.pop().name, "fear reaction")
        # The reaction runs for three ticks and FindReaction returns early:
        # no revalidation happens, the queue is untouched.
        for _ in range(3):
            sim.begin()
        self.assertEqual(sim.names(), ["escort command", "reaction follow-up"])
        # Reaction over. The command is an order, the carried reaction basket
        # is not: one runs, the other is dropped.
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual(sim.names(), ["escort command"])
        self.assertIn("reaction follow-up", sim.dropped)
        self.assertEqual(sim.pop().name, "escort command")

    def test_stale_default_is_replaced_by_the_fresh_one(self):
        """Case 9: defaults that are no longer offered do not accumulate."""
        sim = SimQueue()
        sim.begin()
        sim.push("old default", -200, DEFAULT)
        sim.begin()
        sim.push("fresh default", -200, DEFAULT)  # PushDefaultActions this tick
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.names(), ["fresh default"])
        self.assertEqual(sim.dropped, ["old default"])


if __name__ == "__main__":
    unittest.main()
