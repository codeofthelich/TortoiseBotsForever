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
CHAINS = {PREREQUISITE, ALTERNATIVE, CONTINUER, AGAIN}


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

    def test_chain_request_takes_a_trigger_entry(self):
        push = function_body(QUEUE_CPP.read_text(), "static void MergeIntoEntry(")
        # It is the else-branch of the relevance comparison (the lost-relevance case), and the entry takes the
        # chain's origin and seen tick; a quiet observation also loses its relevance and event to the chain.
        m = re.search(r"\}\s*(?://[^\n]*\s*)*else if \(ChainTakesEntry\(basket->getOrigin\(\), action->getOrigin\(\)\)\)"
                      r"\s*\{(.*?)\n    \}", push, re.S)
        self.assertIsNotNone(m, "the takeover must be the else of `entryRelevance < action->getRelevance()`")
        self.assertIn("if (!orderKeepsEntry && entryRelevance < action->getRelevance())", push[:m.start()])
        takeover = m.group(1)
        for call in ("basket->setCreatedMs(action->getCreatedMs());", "basket->setRelevance(action->getRelevance());", "basket->setEvent(action->getEvent());",
                     "basket->setOrigin(action->getOrigin(), action->getSource());",
                     "basket->setLastSeenTick(action->getCreatedTick());"):
            self.assertIn(call, takeover)
        # The entry's rank is this tick's observation: it keeps the rank and event as the tick's loan; only a rank from
        # an earlier tick is demoted to the chain's own relevance and event.
        guard = re.search(r"if \(basket->getRankTick\(\) >= action->getCreatedTick\(\)\)\s*\{", takeover)
        self.assertIsNotNone(guard, "the takeover demotes only a rank older than the chain's request")
        self.assertIn("basket->markLoan(", takeover[guard.end():])
        self.assertIn("basket->setRelevance(action->getRelevance());", takeover[guard.end():])
        self.assertIn("basket->setEvent(action->getEvent());", takeover[guard.end():])
        self.assertIn("basket->setRankTick(action->getCreatedTick());", takeover[guard.end():])
        # A borrowed push carries the lender's rank and event for the tick only: an entry already on loan keeps its loan.
        self.assertIn("bool const borrowedIntoLoan = action->isBorrowed() && basket->isLent();", push)
        self.assertIn("if (borrowedIntoLoan)\n                basket->lend(action->getRelevance(), action->getEvent(), action->getCreatedTick());", push)
        self.assertIn("inline bool ChainTakesEntry(", PROVENANCE_H.read_text())
        # Ownership never moves back to a trigger: the outranking branch guards its setOrigin.
        self.assertIn("if (!EntryKeepsChainOwnership(basket->getOrigin(), action->getOrigin()))\n"
                      "            basket->setOrigin(action->getOrigin(), action->getSource());", push)
        # The lent boost: a trigger/default lends relevance and event, and a tick without the refresh restores the
        # chain's own (Engine::RevalidateQueue); duplicate folding goes through the same merge as a push.
        self.assertIn("basket->lend(action->getRelevance(), action->getEvent(), action->getCreatedTick());", push)
        # A loan lasts the tick that lent it: a later tick's first push ends it before ranking, and a non-lending
        # owner (chain, order) that replaces it drops the snapshot.
        self.assertIn("basket->getLentTick() < action->getCreatedTick()", push)
        self.assertLess(push.index("basket->restoreLent();"), push.index("if (!orderKeepsEntry && entryRelevance < action->getRelevance())"))
        self.assertIn("basket->clearLent();", push)
        # A prerequisite retry of a lent entry carries the loan (both PushAgain sites), and the reload fold ends a
        # folded basket's loan before merging it.
        engine = function_body(ENGINE_CPP.read_text(), "bool Engine::DoNextAction(")
        # One helper carries the loan for every push made from a lent entry: the retry (twice), the prerequisites and
        # both alternative paths; a borrowed push stands for the chain's own rank and event.
        self.assertIn("queue.MarkLoan(pushInfo, pushRel, fallbackRel, ownEvent, tick);", engine)
        self.assertEqual(engine.count("pushWithLoan("), 5)
        self.assertEqual(engine.count('"alt");'), 2)
        self.assertIn("pushedFallbackEvent = &ownEvent;", engine)
        self.assertEqual(function_body(ENGINE_CPP.read_text(), "bool Engine::MultiplyAndPush(NextAction** actions").count("setBorrowed("), 1)
        self.assertIn("basket->noteOwnRequest(action->getFallbackRelevance(), action->getFallbackEvent());",
                      function_body(QUEUE_CPP.read_text(), "static void MergeIntoEntry("))
        # Only the entry this push created or raised, not already on loan, takes the loan.
        mark = function_body(QUEUE_CPP.read_text(), "void Queue::MarkLoan(")
        self.assertIn("info.onLoan", mark)
        self.assertIn("entry->getRelevance() != pushedRelevance", mark)
        # A created entry stands for the chain's own request whatever rank it took: the loan is marked even below it.
        self.assertNotIn("pushedRelevance > ownRelevance", mark)
        # The push record names its entry by id, not by address: a fold can free an entry mid-batch (the school switch
        # flipped) and a later basket of that batch can be handed the same address.
        self.assertIn("basket->getEntryId() == info.entryId", mark)
        self.assertNotIn("info.entry =", mark)
        self.assertIn("info->entryId = basket->getEntryId();",
                      function_body(QUEUE_CPP.read_text(), "ActionBasket* Queue::Push("))
        self.assertIn("info->entryId = action->getEntryId();",
                      function_body(QUEUE_CPP.read_text(), "ActionBasket* Queue::Push("))
        self.assertIn("uint64_t entryId", ACTION_H.read_text())
        self.assertIn("inline uint64_t NextEntryId()", PROVENANCE_H.read_text())
        queue_push = function_body(QUEUE_CPP.read_text(), "static void MergeIntoEntry(")
        # An order ranks against the chain's own relevance and ends the loan only when it outranks it.
        self.assertIn("bool const order = IsOrderOrigin(action->getOrigin());", queue_push)
        self.assertIn("if (basket->isLent() && order && basket->getOwnRelevance() < action->getRelevance())", queue_push)
        self.assertIn("inline bool IsOrderOrigin(", PROVENANCE_H.read_text())
        # A borrowed push whose own request ranks no higher than an order leaves the order's entry, event and origin.
        self.assertIn("bool const orderKeepsEntry = action->isBorrowed() && IsOrderOrigin(basket->getOrigin()) &&",
                      queue_push)
        # An owner (chain, command, order) ranks against the entry's own request, never the loan standing in for it.
        self.assertIn("bool const owner = !lender && !action->isBorrowed();", queue_push)
        self.assertIn("float const entryRelevance = (owner && basket->isLent()) ? basket->getOwnRelevance() : basket->getRelevance();",
                      queue_push)
        self.assertIn("if (!orderKeepsEntry && entryRelevance < action->getRelevance())", queue_push)
        # A borrowed push whose chain's own request outranks the entry's keeps it: as the chain's own fallback, or, on an
        # order's entry, as an explicit takeover that moves rank, event and origin together.
        self.assertIn("bool const entryWasOrder = IsOrderOrigin(basket->getOrigin());", queue_push)
        self.assertIn("basket->markLoan(action->getFallbackRelevance(), action->getFallbackEvent(), action->getCreatedTick());",
                      queue_push)
        takeover = queue_push[queue_push.index("action->getFallbackRelevance() > (basket->isLent()"):]
        self.assertIn("if (entryWasOrder)", takeover)
        self.assertIn("basket->setRelevance(action->getFallbackRelevance());", takeover)
        self.assertIn("basket->setOrigin(action->getOrigin(), action->getSource());", takeover)
        # A raised entry falls back to the stronger of its prior own request and the borrowed push's.
        self.assertIn("if (info.priorRelevance < ownRelevance)\n            entry->markLoan(ownRelevance, ownEvent, tick);",
                      mark)
        self.assertIn("else\n            entry->markLoan(info.priorRelevance, info.priorEvent, tick);", mark)
        # A request borrowed from another lent entry lends its rank and event, it never takes them as the entry's own.
        self.assertIn("if (borrowedIntoLoan)", queue_push)
        fold_body = function_body(QUEUE_CPP.read_text(), "ActionBasket* Queue::Push(")
        self.assertLess(fold_body.index("queued->restoreLent();"), fold_body.index("MergeIntoEntry(basket, queued);"))
        queue = QUEUE_CPP.read_text()
        fold = function_body(queue, "ActionBasket* Queue::Push(")
        self.assertIn("MergeIntoEntry(basket, queued);", fold)
        self.assertIn("MergeIntoEntry(basket, action);", fold)
        revalidate = function_body(ENGINE_CPP.read_text(), "void Engine::RevalidateQueue(")
        self.assertIn("basket->isLent() && basket->getLentTick() < tick", revalidate)
        self.assertIn("basket->restoreLent();", revalidate)
        self.assertLess(revalidate.index("basket->restoreLent();"), revalidate.index("BasketSurvivesRevalidation"))
        self.assertIn("inline bool EntryKeepsChainOwnership(", PROVENANCE_H.read_text())

    def test_merge_refreshes_seen_not_created(self):
        push = function_body(QUEUE_CPP.read_text(), "static void MergeIntoEntry(")
        self.assertIn("basket->setLastSeenTick(action->getCreatedTick());", push)
        self.assertIn("OriginObservesWorld(action->getOrigin())", push)
        # An observation at a trigger/default entry's own rank also makes that rank this tick's, with its fresh
        # event and provenance; orders and totem reruns keep their own event on a tie.
        self.assertNotIn("!IsChainOrigin(basket->getOrigin()) && action->getRelevance() >= basket->getRelevance()", push)
        self.assertIn("if ((basket->getOrigin() == Origin::Trigger || basket->getOrigin() == Origin::Default) &&", push)
        self.assertIn("basket->setRankTick(action->getRankTick());", push)
        refresh = push[push.index("if (OriginObservesWorld(action->getOrigin()))"):]
        self.assertIn("basket->getRankTick() < action->getRankTick()", refresh)
        self.assertIn("IsOrderOrigin(action->getOrigin())", refresh)
        self.assertIn("basket->setRankTick(action->getRankTick());", refresh)
        self.assertIn("basket->setOrigin(action->getOrigin(), action->getSource());", refresh)
        self.assertIn("basket->setOrigin(action->getOrigin(), action->getSource());", push)
        self.assertNotIn("setCreatedTick", push)
        self.assertNotIn("createdMs =", push)
        # The expiry clock restarts only on a chain takeover (the outranking one, the one below a trigger entry, and the
        # one that takes an order's entry), never on a trigger/default observation.
        self.assertEqual(push.count("setCreatedMs("), 3)
        self.assertIn("basket->setCreatedMs(action->getCreatedMs());", push)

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
    rank_tick: int = 0
    skip: bool = False
    slot: int = 0
    lent: bool = False
    own_relevance: float = 0
    lent_tick: int = -1
    event: str = None
    own_event: str = None
    own_tick: int = 0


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

    def push(self, name, relevance, origin, source=None, skip=False, slot=0, event=None, borrowed=None):
        lender = origin in (TRIGGER, DEFAULT)
        order = origin in (COMMAND, EXPLICIT)
        for basket in self.baskets:
            if basket.name != name:
                continue
            was_order = basket.origin in (COMMAND, EXPLICIT)
            if basket.lent and (basket.lent_tick < self.tick or (order and basket.own_relevance < relevance)):
                # a loan lasts the tick that lent it; an order ranks against the chain's own relevance, not the loan's,
                # so only an order that outranks it ends the loan
                basket.relevance, basket.event, basket.rank_tick = basket.own_relevance, basket.own_event, basket.own_tick
                basket.lent = False
            note_rel, note_event = borrowed if borrowed else (relevance, event)  # a borrowed push notes its fallback
            if not lender and basket.lent and basket.own_relevance < note_rel:
                basket.own_relevance, basket.own_event = note_rel, note_event
            # A borrowed push (from a lent entry) carries the lender's rank and event for this tick: an entry already
            # on loan ranks at it and keeps its loan, so nothing of the borrowed pair becomes its own.
            borrowed_into_loan = borrowed is not None and basket.lent
            # An owner (chain, command, order) ranks against the entry's own request, never a loan standing in for it;
            # a borrowed push only lends its rank for the tick.
            owner = not lender and borrowed is None
            rank_against = basket.own_relevance if (owner and basket.lent) else basket.relevance
            if borrowed and basket.origin in (COMMAND, EXPLICIT) and borrowed[0] <= basket.relevance:
                # a borrowed push ranks no claim on an order: it keeps the entry, its event and its origin
                if not skip:
                    basket.skip = False
                if origin in OBSERVES:
                    basket.last_seen = max(basket.last_seen, self.tick)
                return
            if rank_against < relevance:
                if origin in CHAINS and basket.origin in (TRIGGER, DEFAULT):
                    basket.created_ms = self.now_ms  # the chain's own request time starts the expiry clock
                if basket.origin in CHAINS and lender:
                    if not basket.lent:  # the trigger lends its relevance; the chain's own is kept aside
                        basket.own_relevance, basket.own_event = basket.relevance, basket.event
                        basket.own_tick, basket.lent = basket.rank_tick, True
                    basket.relevance, basket.event, basket.lent_tick = relevance, event, self.tick
                    basket.rank_tick = self.tick
                elif borrowed and basket.lent:
                    # another chain's borrowed request only lends its rank and event for this tick
                    basket.relevance, basket.event, basket.lent_tick = relevance, event, self.tick
                    basket.rank_tick = self.tick
                else:
                    basket.relevance, basket.event, basket.rank_tick = relevance, event, self.tick
                    if not borrowed_into_loan:
                        basket.lent = False  # a non-lending owner replaced the loan: its payload and rank stay
                if not (basket.origin in CHAINS and lender):
                    basket.origin = origin
                    basket.source = source
                basket.skip = skip
            elif origin in CHAINS and basket.origin in (TRIGGER, DEFAULT):
                # Queue::Push: a chain request takes a trigger/default entry whatever the relevance.
                basket.created_ms = self.now_ms
                if basket.rank_tick >= self.tick:
                    # The entry's rank is this tick's observation: it holds as the tick's loan, the chain's own
                    # request is saved aside and comes back on the next sweep.
                    own_rel, own_ev = borrowed if borrowed else (relevance, event)
                    basket.own_relevance, basket.own_event, basket.own_tick = own_rel, own_ev, self.tick
                    basket.lent, basket.lent_tick, basket.rank_tick = True, self.tick, self.tick
                else:
                    basket.relevance, basket.event, basket.rank_tick = relevance, event, self.tick
                    basket.lent = False
                basket.origin = origin
                basket.source = source
                basket.last_seen = max(basket.last_seen, self.tick)
            # A borrowed push is its chain's own request behind this tick's rank: when it outranks the entry's own, the
            # entry keeps it, so a downranked push that lost this tick is not dropped when its loan ends. A chain entry
            # resumes it once the loan ends; an order's entry is handed to the chain now, rank, event and origin
            # together, so the expiry never leaves the order running the chain's payload.
            if borrowed and borrowed[0] > (basket.own_relevance if basket.lent else basket.relevance):
                if was_order:
                    basket.relevance, basket.event = borrowed
                    basket.created_ms = self.now_ms
                    basket.origin, basket.source = origin, source
                    basket.lent = False
                else:
                    basket.origin, basket.source = origin, source
                    basket.own_relevance, basket.own_event = borrowed
                    basket.own_tick = self.tick
                    basket.lent, basket.lent_tick, basket.rank_tick = True, self.tick, self.tick
            if not skip:
                basket.skip = False
            if origin in OBSERVES:
                basket.last_seen = max(basket.last_seen, self.tick)
                if (basket.origin in (TRIGGER, DEFAULT) and relevance >= basket.relevance and
                        (basket.rank_tick < self.tick or origin in (COMMAND, EXPLICIT))):
                    # a newer tick's observation (or an order) refreshes event, rank and provenance together;
                    # same-tick equal-rank triggers keep the earlier-registered source
                    basket.event, basket.rank_tick = event, self.tick
                    basket.origin, basket.source = origin, source
            return
        self.baskets.append(Basket(name, relevance, origin, self.tick, source,
                                   self.now_ms, self.tick, skip=skip, slot=slot, event=event,
                                   rank_tick=self.tick))

    def fold(self, survivor, folded):
        """Queue::Push's duplicate fold: the survivor keeps the newer sighting of the two."""
        a = next(b for b in self.baskets if b.name == survivor)
        b = next(b for b in self.baskets if b.name == folded)
        self.baskets.remove(b)
        a.last_seen = max(a.last_seen, b.last_seen)

    def push_from_loan(self, name, relevance, origin, event, own_relevance, own_event):
        """A push made from a lent entry (Engine::DoNextAction) and Queue::MarkLoan's rule: only the entry this push
        created or raised, not already on loan, takes the loan; a raised entry falls back to its own prior state."""
        before = [b for b in self.baskets if b.name == name]
        info = None
        if before:
            b = before[0]
            info = dict(on_loan=b.lent and b.lent_tick >= self.tick, chain=b.origin in CHAINS,
                        relevance=b.own_relevance if b.lent else b.relevance,
                        event=b.own_event if b.lent else b.event)
        self.push(name, relevance, origin, event=event, borrowed=(own_relevance, own_event))
        basket = [b for b in self.baskets if b.name == name][0]
        if (info and info["on_loan"]) or basket.lent or basket.origin not in CHAINS or basket.relevance != relevance:
            return
        if info is None or not info["chain"]:
            # Every push made from a lent entry is borrowed, so the entry falls back to the lending chain's own
            # request whatever rank the push used, also below it (a multiplier's retry).
            basket.own_relevance, basket.own_event, basket.own_tick = own_relevance, own_event, self.tick
            basket.lent, basket.lent_tick, basket.rank_tick = True, self.tick, self.tick
        elif relevance > info["relevance"]:
            # the entry falls back to the stronger own request: its prior one, or the borrowed push's
            if info["relevance"] < own_relevance:
                basket.own_relevance, basket.own_event, basket.own_tick = own_relevance, own_event, self.tick
            else:
                basket.own_relevance, basket.own_event, basket.own_tick = info["relevance"], info["event"], self.tick
            basket.lent, basket.lent_tick, basket.rank_tick = True, self.tick, self.tick

    def revalidate(self, source_active):
        kept = []
        for basket in self.baskets:
            seen = basket.last_seen >= self.tick
            if basket.lent and basket.lent_tick < self.tick:  # only the tick that lent it keeps the loan
                basket.relevance, basket.event, basket.lent = basket.own_relevance, basket.own_event, False
                basket.rank_tick = basket.own_tick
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

    def test_fold_keeps_the_newer_seen_tick(self):
        """Case 6b: folding an older duplicate never rewinds the survivor's sighting."""
        push = function_body(QUEUE_CPP.read_text(), "ActionBasket* Queue::Push(")
        self.assertIn("basket->setLastSeenTick(std::max(basket->getLastSeenTick(), queuedSeen));", push)
        sim = SimQueue()
        sim.begin()
        sim.push("starfire filler", 40, TRIGGER, source="filler")
        sim.push("starfire", 30, TRIGGER, source="starfire")
        sim.begin()
        sim.push("starfire filler", 40, TRIGGER, source="filler")  # re-observed this tick
        sim.fold("starfire filler", "starfire")                     # the folded basket is older
        sim.revalidate(lambda src: False)                            # both triggers quiet
        self.assertEqual(sim.names(), ["starfire filler"], "the survivor's own sighting keeps it")

    def test_continuer_merge_into_trigger_entry_survives_quiet_trigger(self):
        """Trigger T pushes A(30)+B(30); A runs, its continuer B(10) merges and loses on relevance;
        next tick T is inactive: B is kept and runs (the stand-pull opening, "pull start" -> "pull action")."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull start", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        self.assertEqual(sim.pop("pull start").name, "pull start")  # runs, clears its own condition
        sim.push("pull action", 10, CONTINUER)                     # follow-on merges into the trigger entry
        entry = sim.baskets[0]
        self.assertEqual(entry.origin, CONTINUER)
        # The trigger's 30 was seen again this tick, so it holds as the tick's loan; the chain's own 10 is set aside.
        self.assertEqual((entry.relevance, entry.own_relevance), (30, 10))
        self.assertTrue(entry.lent)
        sim.begin()
        sim.revalidate(lambda src: False)                           # the pull trigger is quiet now
        self.assertEqual(entry.relevance, 10, "the chain's own relevance is back")
        self.assertFalse(entry.lent)
        self.assertEqual(sim.names(), ["pull action"])
        self.assertEqual(sim.dropped, [])
        self.assertEqual(sim.pop().name, "pull action")

    def test_retained_chain_entry_does_not_outrank_cleanup(self):
        """The pull target reaches melee before the retained "pull action" runs: the pull-end cleanup queued at
        the trigger's rank runs first instead of losing a tie to the older retained entry."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull start", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.pop("pull start")
        sim.push("pull action", 10, CONTINUER)
        sim.begin()
        sim.push("pull end", 30, TRIGGER, source="pull end")
        sim.revalidate(lambda src: src == "pull end")
        self.assertEqual(sim.pop().name, "pull end")
        self.assertEqual(sim.names(), ["pull action"])

    def test_chain_takeover_restarts_the_expiry_clock(self):
        """Codex r2: "pull start" is delayed to the end of the trigger entry's five seconds; it merges "pull action"
        into the old entry and ends the turn. The chain's own request time starts the clock, so the sweep keeps it."""
        sim = SimQueue()
        sim.begin(advance_ms=0)
        sim.push("pull start", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.begin(advance_ms=4990)
        sim.pop("pull start")
        sim.push("pull action", 10, CONTINUER)
        sim.begin(advance_ms=20)  # past the original 5000 ms cap, 20 ms after the chain asked
        sim.revalidate(lambda src: False)
        sim.expire()
        self.assertEqual(sim.names(), ["pull action"])
        # A trigger observation that merges still keeps the original cap.
        sim = SimQueue()
        sim.begin(advance_ms=0)
        sim.push("fire blast", 20, TRIGGER, source="fire spells locked")
        sim.begin(advance_ms=4990)
        sim.push("fire blast", 5, TRIGGER, source="fire spells locked")
        sim.begin(advance_ms=20)
        sim.expire()
        self.assertEqual(sim.names(), [])

    def test_trigger_refresh_does_not_erase_chain_ownership(self):
        """Codex r3: takeover, a higher-priority trigger refresh, a turn spent on other work, then the trigger goes
        quiet before the chain ran: the entry is still the chain's and survives."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull start", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.pop("pull start")
        sim.push("pull action", 10, CONTINUER)
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start")  # refresh outranks the chain's relevance
        self.assertEqual(sim.baskets[0].origin, CONTINUER, "ownership never moves back to the trigger")
        sim.revalidate(lambda src: True)
        sim.push("other work", 40, TRIGGER, source="other")
        self.assertEqual(sim.pop().name, "other work")             # another action consumes the turn
        sim.begin()
        sim.revalidate(lambda src: False)                          # the trigger is quiet before the chain ran
        self.assertEqual(sim.names(), ["pull action"])
        self.assertEqual(sim.dropped, [])
        # An entry no chain touched is still the trigger's and still dropped.
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual(sim.names(), [])

    def test_low_chain_request_keeps_the_rank_seen_this_tick(self):
        """A shared walk-up ("reach melee") a trigger asks for at a high rank and a low action also pushes as a
        prerequisite at +0.02 keeps the observation's rank and event for its tick; the chain owns the entry and its
        own rank and event are what remains once the observation is no longer this tick's."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach melee", 40, TRIGGER, source="reach", event="trigger target")
        sim.push("reach melee", 10.02, PREREQUISITE, event="cast target")
        entry = sim.baskets[0]
        self.assertEqual(entry.origin, PREREQUISITE, "the chain owns the entry")
        self.assertEqual((entry.relevance, entry.event), (40, "trigger target"),
                         "the rank and event the entry was seen with this tick are kept")
        self.assertEqual((entry.own_relevance, entry.own_event), (10.02, "cast target"),
                         "the chain's own request is kept aside")
        # Next tick with the trigger quiet: the chain's own rank and event, exactly as a takeover of a quiet entry.
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((entry.relevance, entry.event), (10.02, "cast target"))
        self.assertEqual(entry.origin, PREREQUISITE)
        self.assertEqual(sim.names(), ["reach melee"])
        # While the trigger keeps re-observing, its rank and event hold every tick.
        sim.begin()
        sim.push("reach melee", 40, TRIGGER, source="reach", event="trigger target")
        sim.revalidate(lambda src: True)
        self.assertEqual((entry.relevance, entry.event), (40, "trigger target"))
        self.assertEqual(entry.origin, PREREQUISITE)

    def test_quiet_trigger_entry_still_loses_its_rank_to_the_chain(self):
        """An observation from an earlier tick is quiet: the chain's rank and event replace the entry's at once."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach melee", 40, TRIGGER, source="reach", event="trigger target")
        sim.begin()
        sim.push("reach melee", 10.02, PREREQUISITE, event="cast target")
        entry = sim.baskets[0]
        self.assertEqual((entry.relevance, entry.event), (10.02, "cast target"))
        self.assertEqual(entry.origin, PREREQUISITE)
        self.assertFalse(entry.lent)

    def test_weaker_observation_does_not_make_the_trigger_rank_current(self):
        """A weaker trigger request re-observes the entry without giving it a new rank: a chain request in the same
        tick must not take the older rank and event for this tick's."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach melee", 50, TRIGGER, source="reach", event="old target")
        sim.begin()
        sim.push("reach melee", 20, TRIGGER, source="reach", event="new target")  # weaker: no rank change
        entry = sim.baskets[0]
        self.assertEqual((entry.relevance, entry.event), (50, "old target"))
        self.assertEqual(entry.last_seen, sim.tick, "the observation is this tick's")
        self.assertEqual(entry.rank_tick, 0, "but the rank it kept is not")
        sim.push("reach melee", 30, PREREQUISITE, event="cast target")
        self.assertEqual((entry.relevance, entry.event), (30, "cast target"))
        self.assertEqual(entry.origin, PREREQUISITE)
        self.assertFalse(entry.lent)

    def test_borrowed_push_borrows_the_tick_without_keeping_it(self):
        """Another chain's lent prerequisite can outrank an entry that is already on loan this tick: the entry ranks
        at the borrowed rank and event for this tick, keeps its loan, and its own request is what the sweep restores."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 10, PREREQUISITE, event="chain-b")
        sim.push("reach pull", 40, TRIGGER, source="other", event="lent-b")  # destination on loan: own 10 / lent 40
        self.assertTrue(sim.baskets[0].lent)
        sim.push_from_loan("reach pull", 50.02, PREREQUISITE, "lent-a", 12.0, "chain-a")  # outranks the loan
        entry = sim.baskets[0]
        self.assertEqual((entry.relevance, entry.event), (50.02, "lent-a"), "the borrowed rank runs this tick")
        self.assertTrue(entry.lent, "the destination keeps its loan, so the borrowed pair is not its own")
        self.assertEqual((entry.own_relevance, entry.own_event), (12.0, "chain-a"),
                         "the borrowed request's own fallback is what is noted")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((entry.relevance, entry.event), (12.0, "chain-a"))
        self.assertFalse(entry.lent)

    def test_equal_rank_refresh_takes_the_fresh_event_with_the_rank(self):
        """A trigger that re-pushes its own rank carries a fresh event: the entry adopts both, so a weaker chain
        request in the same tick keeps today's payload rather than the previous observation's."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach melee", 50, TRIGGER, source="reach", event="old target")
        sim.begin()
        sim.push("reach melee", 50, TRIGGER, source="reach", event="new target")
        entry = sim.baskets[0]
        self.assertEqual((entry.relevance, entry.event), (50, "new target"))
        self.assertEqual(entry.rank_tick, sim.tick)
        sim.push("reach melee", 30, PREREQUISITE, event="cast target")
        self.assertEqual((entry.relevance, entry.event), (50, "new target"))
        self.assertEqual((entry.own_relevance, entry.own_event), (30, "cast target"))

    def test_borrowed_retry_below_the_fallback_still_carries_the_loan(self):
        """A retry whose rank a multiplier cut below the chain's own rank still carries the loan: the sweep restores
        the chain's own rank and event instead of leaving the borrowed payload past its tick."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        entry = sim.baskets[0]
        own_relevance, own_event = entry.own_relevance, entry.own_event
        sim.pop("pull action")                                              # popped at the lent rank
        sim.push_from_loan("pull action", 5, AGAIN, "lent", own_relevance, own_event)  # cut to 5 by a multiplier
        retry = sim.baskets[0]
        self.assertEqual((retry.relevance, retry.event), (5, "lent"))
        self.assertTrue(retry.lent, "the retry still stands for the chain's own request")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((retry.relevance, retry.event), (10, "chain"))

    def test_lent_priority_ends_with_the_lender(self):
        """Codex r4: a cleanup ranked between the chain (10) and the trigger's refresh (30) runs first once the
        refresh stops; while the trigger keeps re-pushing, its rank holds."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull start", 30, TRIGGER, source="pull start")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.pop("pull start")
        sim.push("pull action", 10, CONTINUER)
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start")  # lends 30
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.baskets[0].relevance, 30)
        sim.push("pull end", 20, TRIGGER, source="pull end")
        sim.begin()                                                 # no refresh this tick
        sim.push("pull end", 20, TRIGGER, source="pull end")
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.baskets[0].relevance, 10, "the chain's own relevance is back")
        self.assertFalse(sim.baskets[0].lent)
        self.assertEqual(sim.pop().name, "pull end")
        self.assertEqual(sim.names(), ["pull action"])

    def test_weaker_request_does_not_keep_a_stale_loan(self):
        """Codex r5: the lender goes quiet; a weaker request (15) of a later tick must not inherit the stale 30
        or its event: it ranks against the chain's own 10 and the entry falls back."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="old")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")  # lends 30
        self.assertEqual((sim.baskets[0].relevance, sim.baskets[0].event), (30, "lent"))
        sim.begin()                                                              # the lender is quiet
        sim.push("pull action", 15, TRIGGER, source="other", event="weaker")
        sim.revalidate(lambda src: True)
        self.assertEqual((sim.baskets[0].relevance, sim.baskets[0].event), (15, "weaker"))
        sim.begin()                                                              # and it lends only this tick too
        sim.revalidate(lambda src: False)
        self.assertEqual((sim.baskets[0].relevance, sim.baskets[0].event), (10, "chain"))  # never the stale 30
        self.assertEqual(sim.baskets[0].origin, CONTINUER)

    def test_equal_priority_refresh_carries_the_new_event(self):
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent-1")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent-2")  # same priority, new event
        self.assertEqual(sim.baskets[0].event, "lent-2")
        self.assertEqual(sim.baskets[0].lent_tick, sim.tick)

    def test_explicit_order_survives_the_loan_ending(self):
        """Codex r5: an explicit order outranks a chain entry that holds a loan, between ticks, and nothing
        re-pushes the trigger: the order's event and priority survive revalidation."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push("pull action", 50, EXPLICIT, event="order")
        self.assertEqual(sim.baskets[0].origin, EXPLICIT)
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((sim.baskets[0].relevance, sim.baskets[0].event), (50, "order"))
        self.assertEqual(sim.baskets[0].origin, EXPLICIT)
        # An order that ranks below the loan but above the chain is what the entry falls back to.
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push("pull action", 20, EXPLICIT, event="order")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((sim.baskets[0].relevance, sim.baskets[0].event), (20, "order"))

    def test_prerequisite_retry_keeps_the_one_tick_loan(self):
        """Codex r6: a lent entry (30, trigger event) pops, queues its prerequisite and requeues itself; the
        prerequisite uses the tick, the lender is absent next tick: the retry ranks at the chain's own 10 with the
        chain's event, not at the borrowed 30 with the old trigger payload."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        lent = sim.baskets[0]
        own_relevance, own_event = lent.own_relevance, lent.own_event
        self.assertEqual((own_relevance, own_event), (10, "chain"))
        sim.pop("pull action")                                       # popped at the lent rank
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", own_relevance + 0.02, own_event)
        sim.push_from_loan("pull action", 30.01, AGAIN, "lent", own_relevance, own_event)
        self.assertEqual(sim.pop("reach pull").name, "reach pull")   # the prerequisite consumes the tick
        sim.begin()                                                  # the lender is absent
        sim.revalidate(lambda src: False)
        retry = sim.baskets[0]
        self.assertEqual((retry.name, retry.relevance, retry.event), ("pull action", 10, "chain"))
        self.assertEqual(retry.origin, AGAIN)

    def test_requeue_below_the_fallback_carries_the_loan(self):
        """MarkLoan marked a loan only when the push ranked above the chain's own. A lent action whose multiplier
        leaves a tenth of its relevance, requeued at that rank (Engine's "relevance changed, try again"), is still
        borrowed: left unmarked, the entry kept the lender's rank and event as its own for the rest of its expiry."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-a")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-b")
        own_relevance, own_event = sim.baskets[0].own_relevance, sim.baskets[0].own_event
        self.assertEqual((own_relevance, own_event), (10, "chain"))
        sim.pop("pull action")                                       # runs at the lent 30 / target-b
        sim.push_from_loan("pull action", 1, AGAIN, "target-b", own_relevance, own_event)
        retry = sim.baskets[0]
        self.assertEqual((retry.relevance, retry.event), (1, "target-b"), "this tick it ranks at the reduced rank")
        self.assertTrue(retry.lent, "the requeue carries the loan")
        sim.begin()                                                  # the lender is quiet
        sim.revalidate(lambda src: False)
        self.assertEqual((retry.relevance, retry.event), (10, "chain"))
        self.assertFalse(retry.lent)
        self.assertEqual(retry.origin, AGAIN)

    def test_weaker_order_does_not_erase_a_stronger_chain_on_a_downranked_loan(self):
        """A multiplier leaves the lent entry at 1 for this tick with the chain's own 10 as the
        fallback; an explicit order at 5 arrives before the tick ends. The loan is not the chain's claim, so an order
        ranking under the chain leaves the entry, its rank, event, origin and loan alone; the next tick is the chain's."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-a")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-b")
        sim.pop("pull action")                                       # runs at the lent 30 / target-b
        sim.push_from_loan("pull action", 1, AGAIN, "target-b", 10, "chain")   # the multiplier's tenth
        retry = sim.baskets[0]
        self.assertEqual((retry.relevance, retry.own_relevance, retry.lent), (1, 10, True))
        sim.push("pull action", 5, EXPLICIT, event="order")
        self.assertEqual((retry.relevance, retry.event, retry.origin), (1, "target-b", AGAIN))
        self.assertTrue(retry.lent, "an order under the chain's own request leaves the loan standing")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((retry.relevance, retry.event), (10, "chain"))
        self.assertFalse(retry.lent)

    def test_downranked_borrowed_push_keeps_the_stronger_chain_request(self):
        """Chain B holds the walk-up action at 5; chain A's lent entry pushes it at 1 (a multiplier's
        tenth) with A's own 10 as the fallback. The push loses this tick, but the entry must not drop A's stronger
        request with it: it keeps 10 and A's event as its own, and revalidation puts them back."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 5, PREREQUISITE, event="chain-b")
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain-a")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push_from_loan("reach pull", 1, PREREQUISITE, "lent", 10, "chain-a")
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (5, "chain-b"), "the downranked push loses this tick")
        self.assertTrue(reach.lent, "the entry holds A's stronger request as its own")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((reach.relevance, reach.event), (10, "chain-a"))
        self.assertFalse(reach.lent)

    def test_weaker_chain_request_does_not_erase_a_stronger_chain_on_a_downranked_loan(self):
        """The entry's chain asked for it at 10 but holds a multiplier's tenth (1) for this tick; a second chain asks
        again at 5. The loan is not the claim the weaker chain ranks against: it loses, and the entry keeps the loan,
        the saved rank 10 and the original event until the loan ends."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-a")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="target-b")
        sim.pop("pull action")                                       # runs at the lent 30 / target-b
        sim.push_from_loan("pull action", 1, AGAIN, "target-b", 10, "chain")   # the multiplier's tenth
        retry = sim.baskets[0]
        sim.push("pull action", 5, CONTINUER, event="weaker")        # between the loan and the saved 10
        self.assertEqual((retry.relevance, retry.event), (1, "target-b"))
        self.assertEqual((retry.own_relevance, retry.own_event), (10, "chain"))
        self.assertTrue(retry.lent, "a chain request under the saved rank leaves the loan standing")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((retry.relevance, retry.event), (10, "chain"))

    def test_loan_expiry_never_hands_a_player_order_to_a_chain(self):
        """An explicit order holds the entry at 5; a lent entry's downranked push (1) carries its chain's own 10. The
        chain's request outranks the order, so it takes the entry now: rank, event and origin move together, and the
        expiry never leaves an order's entry running the chain's payload."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 5, EXPLICIT, event="order")
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push_from_loan("reach pull", 1, PREREQUISITE, "lent", 10, "chain")
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (10, "chain"), "the stronger chain takes it now")
        self.assertEqual(reach.origin, PREREQUISITE)
        self.assertFalse(reach.lent)
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((reach.relevance, reach.event), (10, "chain"))
        self.assertEqual(reach.origin, PREREQUISITE)

    def test_prerequisite_left_queued_does_not_keep_the_lender_rank(self):
        """Codex r7: a prerequisite queued from a lent entry and left queued across the tick boundary ranks at the
        chain's own rank (+0.02) with the chain's event once the lender is quiet."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        own_relevance, own_event = sim.baskets[0].own_relevance, sim.baskets[0].own_event
        sim.pop("pull action")
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", own_relevance + 0.02, own_event)
        sim.begin()                                                  # nothing ran it; the lender is quiet
        sim.revalidate(lambda src: False)
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (10.02, "chain"))
        self.assertEqual(reach.origin, PREREQUISITE)

    def test_prerequisite_does_not_overwrite_another_chains_entry(self):
        """Opus M1: two chains queue the same walk-up action. Chain B's entry holds it at a higher rank; the lent
        entry's prerequisite push must not put B's entry on loan (B's rank and event survive the next tick)."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 40, PREREQUISITE, event="chain-b")     # another chain's, higher than the lent rank
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain-a")
        sim.begin()
        sim.push("reach pull", 40, PREREQUISITE, event="chain-b")
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        own_relevance, own_event = sim.baskets[1].own_relevance, sim.baskets[1].own_event
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", own_relevance + 0.02, own_event)
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertFalse(reach.lent, "the entry that kept its higher rank is not ours to put on loan")
        sim.begin()
        sim.revalidate(lambda src: False)
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (40, "chain-b"))

    def test_prerequisite_raising_a_quiet_chains_entry_falls_back_to_its_prior_state(self):
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 12, PREREQUISITE, event="chain-b")     # another chain's entry, below the lent rank
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain-a")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", 10.02, "chain-a")
        sim.begin()
        sim.revalidate(lambda src: False)
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (12, "chain-b"))

    def test_borrowed_boost_does_not_replace_a_stronger_order(self):
        """Codex r10 HIGH: an explicit order ranks at 20; a lent entry pushes the same walk-up action at 30.02 with
        an underlying rank of 10.02. The loan is no claim on the order: it keeps its rank, event and origin, and the
        next tick has nothing to put back because nothing was ever marked on it."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 20, EXPLICIT, event="order")
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", 10.02, "chain")
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (20, "order"))
        self.assertEqual(reach.origin, EXPLICIT)
        self.assertFalse(reach.lent, "an order's entry is never lent")
        sim.begin()
        sim.revalidate(lambda src: False)
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (20, "order"))
        self.assertEqual(reach.origin, EXPLICIT)

    def test_borrowed_raise_keeps_the_stronger_chains_fallback(self):
        """Codex r10 MEDIUM: chain B's entry holds the walk-up action at 12; chain A's lent entry pushes it at 30.02
        with an underlying rank of 20.02. The destination falls back to the stronger request (20.02, chain A's
        event), not to B's weaker 12, once the loan ends."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 12, PREREQUISITE, event="chain-b")
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain-a")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent", 20.02, "chain-a")
        reach = [b for b in sim.baskets if b.name == "reach pull"][0]
        self.assertEqual((reach.relevance, reach.event), (30.02, "lent"), "the borrowed rank lends this tick")
        self.assertTrue(reach.lent)
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((reach.relevance, reach.event), (20.02, "chain-a"))
        self.assertFalse(reach.lent)

    def test_two_lent_chains_share_a_prerequisite_across_a_tick(self):
        """Codex r9: the destination is already lent (own 10, lent 40) when another lent chain's prerequisite (30.02)
        merges in; only that chain's own fallback may update the destination's saved state, never the borrowed rank."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 10, PREREQUISITE, event="chain-b")
        sim.push("reach pull", 40, TRIGGER, source="other", event="lent-b")       # destination on loan: own 10 / 40
        self.assertTrue(sim.baskets[0].lent)
        sim.push_from_loan("reach pull", 30.02, PREREQUISITE, "lent-a", 10.0, "chain-a")  # chain A's fallback is 10
        sim.begin()
        sim.revalidate(lambda src: False)
        reach = sim.baskets[0]
        self.assertEqual((reach.relevance, reach.event), (10, "chain-b"))

    def test_borrowed_request_outranking_a_lent_entry_keeps_the_loan_one_tick(self):
        """Opus M2: chain B's lent entry (40) pushes a shared prerequisite (40.02) into chain A's entry, which holds
        this tick's loan at 30. The borrowed rank and event lend for the tick; next tick the entry is back at its own."""
        sim = SimQueue()
        sim.begin()
        sim.push("reach pull", 12, CONTINUER, event="chain-a")
        sim.push("reach pull", 30, TRIGGER, source="pull start", event="lent-a")  # chain A's entry on loan
        sim.push("pull action", 10, CONTINUER, event="chain-b")
        sim.push("pull action", 40, TRIGGER, source="other", event="lent-b")      # chain B on loan at 40
        own_b, own_event = sim.baskets[1].own_relevance, sim.baskets[1].own_event
        self.assertEqual((own_b, own_event), (10, "chain-b"))
        self.assertTrue(sim.baskets[0].lent)
        sim.push_from_loan("reach pull", 40.02, PREREQUISITE, "lent-b", own_b + 0.02, own_event)
        reach = sim.baskets[0]
        self.assertEqual((reach.relevance, reach.event), (40.02, "lent-b"))
        self.assertTrue(reach.lent, "the borrowed push lends the entry, it does not take its rank as its own")
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((reach.relevance, reach.event), (12, "chain-a"))
        self.assertFalse(reach.lent)

    def test_alternative_from_a_lent_entry_carries_the_loan(self):
        """Codex r9: an alternative queued from a lent entry and left queued after the lender goes quiet ranks at the
        chain's own rank (+0.03) with the chain's event."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        own_relevance, own_event = sim.baskets[0].own_relevance, sim.baskets[0].own_event
        sim.pop("pull action")
        sim.push_from_loan("wand", 30.03, ALTERNATIVE, "lent", own_relevance + 0.03, own_event)
        sim.begin()
        sim.revalidate(lambda src: False)
        wand = [b for b in sim.baskets if b.name == "wand"][0]
        self.assertEqual((wand.relevance, wand.event), (10.03, "chain"))

    def test_order_below_the_loan_takes_ownership(self):
        """Codex r7: an explicit order (20) between the chain (10) and the loan (30) takes the entry while the
        trigger keeps refreshing; the trigger's next refresh does not borrow a chain-owned entry again."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push("pull action", 20, EXPLICIT, event="order")
        basket = sim.baskets[0]
        self.assertEqual((basket.origin, basket.relevance, basket.event, basket.lent), (EXPLICIT, 20, "order", False))
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="fresh")  # the trigger outranks the order
        self.assertEqual(sim.baskets[0].origin, TRIGGER)
        sim.revalidate(lambda src: True)
        self.assertEqual(sim.baskets[0].event, "fresh")

    def test_order_below_the_chain_own_does_not_end_the_loan(self):
        """Opus L6: an explicit order (5) below the chain's own (10) merges while the entry holds this tick's loan
        (30); the order loses, so the loan stands and the next tick restores the chain's own rank and event."""
        sim = SimQueue()
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="first")
        sim.push("pull action", 10, CONTINUER, event="chain")
        sim.begin()
        sim.push("pull action", 30, TRIGGER, source="pull start", event="lent")
        sim.push("pull action", 5, EXPLICIT, event="order")
        basket = sim.baskets[0]
        self.assertEqual((basket.relevance, basket.event, basket.lent), (30, "lent", True))
        self.assertEqual(basket.origin, CONTINUER)
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual((basket.relevance, basket.event), (10, "chain"))
        self.assertFalse(basket.lent)

    def test_stale_trigger_only_entry_is_still_dropped(self):
        """Only an entry nothing but a stale trigger wants is dropped (the w26 protection stays)."""
        sim = SimQueue()
        sim.begin()
        sim.push("select new target", 30, TRIGGER, source="invalid target")
        sim.push("pull action", 30, TRIGGER, source="pull start")
        sim.push("pull action", 10, CONTINUER)
        sim.begin()
        sim.revalidate(lambda src: False)
        self.assertEqual(sim.names(), ["pull action"])
        self.assertEqual(sim.dropped, ["select new target"])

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

    def test_automation_tie_keeps_ordered_events(self):
        """An equal-relevance trigger/default refresh must not replace an order's or totem retry's event."""
        sim = SimQueue()
        sim.begin()
        sim.push("totem drop", 20, TOTEM, event="totem drop")
        sim.push("totem drop", 20, TRIGGER, source="automatic totem", event="auto totem")
        basket = sim.baskets[0]
        self.assertEqual((basket.event, basket.origin, basket.source), ("totem drop", TOTEM, None))
        sim.push("staff strike", 30, COMMAND, event="order")
        sim.push("staff strike", 30, TRIGGER, source="auto", event="auto")
        self.assertEqual((sim.baskets[1].event, sim.baskets[1].origin), ("order", COMMAND))
        sim.push("moonfire", 30, EXPLICIT, event="explicit")
        sim.push("moonfire", 30, DEFAULT, event="default")
        self.assertEqual((sim.baskets[2].event, sim.baskets[2].origin), ("explicit", EXPLICIT))

    def test_equal_rank_refresh_moves_the_trigger_source(self):
        """A later tick's equal-rank trigger refresh replaces the event and its source together, so revalidation checks the new one."""
        sim = SimQueue()
        sim.begin()
        sim.push("shadowburn", 60, TRIGGER, source="target critical health", event="crit")
        sim.begin()
        sim.push("shadowburn", 60, TRIGGER, source="very often", event="often")
        basket = sim.baskets[0]
        self.assertEqual((basket.event, basket.source), ("often", "very often"))
        sim.begin()
        sim.revalidate(lambda src: src == "target critical health")
        self.assertEqual(sim.dropped, ["shadowburn"], "the old source must not keep the refreshed event alive")
        sim = SimQueue()
        sim.begin()
        sim.push("shadowburn", 60, TRIGGER, source="target critical health", event="crit")
        sim.begin()
        sim.push("shadowburn", 60, TRIGGER, source="very often", event="often")
        sim.begin()
        sim.revalidate(lambda src: src == "very often")
        self.assertEqual(sim.names(), ["shadowburn"])
        self.assertEqual(sim.baskets[0].event, "often")
        # A default refresh at the same rank also takes its origin with the event.
        sim.push("shadowburn", 60, DEFAULT, event="default")
        self.assertEqual((sim.baskets[0].origin, sim.baskets[0].source), (DEFAULT, None))

    def test_same_tick_equal_rank_trigger_collision_keeps_first_source(self):
        """Same-tick equal-rank trigger collisions stay first-wins so long-stuck rescue keeps precedence over plain stuck."""
        class_cpp = (STRATEGY / "generic/ClassStrategy.cpp").read_text()
        init_combat = function_body(class_cpp, "void ClassStrategy::InitCombatTriggers(")
        self.assertLess(init_combat.index('"combat long stuck"'), init_combat.index('"combat stuck"'))
        self.assertIn("ACTION_IDLE + 0.1f", init_combat)

        # Even at identical relevance, same-tick collisions keep the earlier-registered trigger's event and source.
        sim = SimQueue()
        sim.begin()
        sim.push("unstuck", 1.0, TRIGGER, source="combat long stuck", event="combat long stuck")
        sim.push("unstuck", 1.0, TRIGGER, source="combat stuck", event="combat stuck")
        basket = sim.baskets[0]
        self.assertEqual((basket.event, basket.source), ("combat long stuck", "combat long stuck"))
        sim.begin()
        sim.revalidate(lambda src: src == "combat long stuck")
        self.assertEqual(sim.names(), ["unstuck"])
        self.assertEqual(sim.baskets[0].event, "combat long stuck")

        # An earlier tick's plain stuck entry is replaced on the new tick by the first trigger, then kept against the second.
        sim = SimQueue()
        sim.begin()
        sim.push("unstuck", 1.0, TRIGGER, source="combat stuck", event="combat stuck")
        sim.begin()
        sim.push("unstuck", 1.0, TRIGGER, source="combat long stuck", event="combat long stuck")
        sim.push("unstuck", 1.0, TRIGGER, source="combat stuck", event="combat stuck")
        self.assertEqual((sim.baskets[0].event, sim.baskets[0].source), ("combat long stuck", "combat long stuck"))
        sim.begin()
        sim.revalidate(lambda src: src == "combat stuck")
        self.assertEqual(sim.dropped, ["unstuck"], "the overwritten plain stuck source must not keep long-stuck alive")

        # An explicit order still overrides an equal-rank trigger in the same tick.
        sim = SimQueue()
        sim.begin()
        sim.push("unstuck", 1.0, TRIGGER, source="combat stuck", event="combat stuck")
        sim.push("unstuck", 1.0, COMMAND, event="order")
        self.assertEqual((sim.baskets[0].origin, sim.baskets[0].event, sim.baskets[0].source),
                         (COMMAND, "order", None))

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
