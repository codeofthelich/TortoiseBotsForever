---
id: developers-strategy-engine
title: Strategy Engine & Action Scheduling
category: developers
summary: The PlayerbotAI decision cycle, registered keys, action relevance, failure backoff, and the host tick that schedules player-owned bots ahead of the pool.
tags: [architecture, engine, ai, triggers, actions, strategies, scheduling]
relates_to:
  - developers-architecture
  - developers-donor-hierarchy
  - developers-host-api
---

# Strategy Engine & Action Scheduling

TortoiseBots runs PlayerbotAI, an action-scheduling engine derived from Playerbots. Bot behavior emerges from composable **strategies**, **triggers**, **actions** and **multipliers** rather than a monolithic behavior tree.

The engine exists only in the `TORTOISEBOTS_SLICE1` build, which compiles the `ai/playerbot` files listed in `forever/SLICE-W4.txt`. The `.tb` test commands can start a bot without an engine, but it then only follows, assists and stands: no decisions, no chat commands, no strategies.

## Registrations are the contract

The engine skips a key that is not registered. On the Forever build the registry is the generated `forever/src/slice/SliceAiObjectContext.cpp`: only the keys listed in `forever/tools/slice_gen_context.py` exist, even when `ai/playerbot` contains the class. Class contexts (warrior, priest, mage, rogue, druid, paladin, shaman, hunter, warlock) add their own keys on top of that constructor.

The generator's comments state which keys each slice leaves out and why. When a behavior seems missing, check the key list before reading the action class.

## The execution cycle

```mermaid
flowchart TD
    Tick["PlayerbotAI::UpdateAI (world tick; its own delay may skip work)"] --> TrigEval["Trigger evaluation"]
    TrigEval -->|"condition met"| ActiveTrigs["Active triggers push actions"]
    TrigEval -->|"nothing fired"| DefAction["Strategy default actions"]
    ActiveTrigs --> RelCalc["Relevance per NextAction (ActionPriority rungs)"]
    DefAction --> RelCalc
    RelCalc --> Mults["Multipliers (threat, conserve mana, flee, ...)"]
    Mults --> Basket["Action basket (priority queue)"]
    Basket --> Backoff{"failure backoff?"}
    Backoff -->|"yes"| Skip["dropped (no execution, no prerequisites)"]
    Backoff -->|"no"| Exec["Execute the highest-relevance possible action"]
    Exec -->|"success"| Done["Action completed; continuers queued"]
    Exec -->|"failure"| Fail["recorded; ActionFailureBackoff grows the retry delay"]
```

A *minimal* tick processes triggers normally but defers queue entries whose relevance is below 100 instead of executing them; the basket stays intact for the next full turn.

## Carried baskets and freshness

Only one action consumes a turn, so the rest of a tick's baskets wait in the queue for the next tick. A trigger checks on its own interval (`checkInterval`, 2–30 s for most combat rows), so the queued basket, not the trigger, is often the only carrier of that work.

Each basket records why it was queued: a trigger observation (with its source trigger), a strategy default, an owner command, or a link in an execution chain (prerequisite, alternative, continuer, totem stagger). After triggers and defaults are evaluated and before the action loop, a basket from an earlier tick is revalidated:

- **Trigger** baskets stay only while the source trigger still reports `IsActive()`; otherwise they are dropped unexecuted. The active result is cached per trigger for that sweep.
- **Default** baskets stay only if this tick's default pass re-pushed them.
- **Command** and **Explicit** baskets, and the execution-chain baskets, stay until the millisecond expiry (`AiPlayerbot.ExpireActionTime`, default 5000 ms). They are orders or work already chosen, not observations of the world.

A fresh request that merges into an existing basket refreshes when it was last seen but not its creation time, so expiry remains the entry's hard cap. The `.bot why` trace snapshots the queue after this revalidation, so a dropped stale basket is never reported as a candidate.


## Module pass and world-tick scheduling

The module drives every bot from one pass on the world thread: `BotMgr::Update`, called from `WorldScript::OnBeforeMapsUpdate` at the start of a world tick. The pass has two ordered phases:

1. **Bots with a master first.** A bot with a master (a real player or a bot leader), or an owned alt of a player, is visited whole on every pass and is never cut by the budget: a player waits on its reactions.
2. **The pool second, by due time** (`runtime/BotTurnScheduler.h`, TB's turn queue). A pool bot is due again when its AI asked to think, but never later than its situation allows: in combat 400 ms, dead or in a battleground 1 s, otherwise 3 s. A change of situation (pulled into combat, died, started a teleport) makes it due at once. The due bots run most overdue first relative to that tolerance, so under load a fight never waits behind a questing walk; a bot the budget did not reach only gets later and climbs the order.

   A bot whose own AI delay has not run out is due only because that situation cap is shorter than the delay (400 ms against a 1.6 s ability): that turn is a poll and cannot decide anything. Ready bots run first; a poll spends no budgeted turn and does not move the bot's next due time, so it is served on the first pass after its delay expires. A poll still runs the engine update at its situation's cadence (or at once on a situation change) — combat and meal wake-ups, facing, reactions, queued cast results and chat lines — but not the host's per-visit work; it decides only if a wake-up cleared the delay. Bots with a master or an owner are outside the queue and keep running whole every pass.

The budget engages only while the previous world tick ran longer than `AiPlayerbot.PoolBudgetWhenTickOverMs` (default 0 = every tick). `AiPlayerbot.PoolTickBudgetUs` and `AiPlayerbot.CombatTickBudgetUs` are its ceilings, and the `AiPlayerbot.TargetWorldTickMs` controller reclaims the full ceilings on healthy ticks. The engine config is read through `engine::ReadTickBudgetConfig`, so the operator keeps TB's key names.

Each visited bot gets the time since *its own* last turn, not one world tick, so a skipped bot does not stretch its think cadence, retries or cast delays. The host tracker (500 ms) runs the module's own bookkeeping (death/ghost checks, entry jobs, master-away grace); the engine then runs `PlayerbotAI::UpdateAI` with that elapsed time.

Every ~30 s of tick time the pass writes one `BOTPERF` line to the module log with the fleet counts and budget figures, plus the pathing calls of its slowest pass and the pass that held the world thread longest. `.tb perf` prints the same figures.

## Core building blocks

| Component | Responsibility | Registered examples |
| :--- | :--- | :--- |
| **Strategy** | High-level posture or intent container; registers triggers, actions and defaults | `close` (melee combat), `ranged`, `threat`, `dead`, `grind`, `chat`, `flee`, `conserve mana` |
| **Trigger** | Boolean context check, re-evaluated every turn | `critical health`, `low mana`, `medium health`, `target critical health`, `combat start`, `enemy out of melee` |
| **Action** | Concrete world interaction or spell cast; returns success | `reach party member to heal`, `reach spell`, `food`/`drink`, `healing potion`, `interrupt current spell` |
| **Multiplier** | Scales an action's relevance (including to zero) | `ThreatMultiplier`, `ConserveManaMultiplier`, `FleeMultiplier` |
| **Backoff** | Anti-looping failure throttling | `ActionFailureBackoff` in `strategy/ActionFailureBackoff.h`, owned by `Engine.h` |

The failure backoff keys one entry by action, source, target, destination and result. Repeated failures double the delay (base, 2x, 4x, 8x, 16x, capped at a maximum). Success clears the entry; map changes and explicit commands clear it through the engine. Its time and cap come from the engine's own configuration.

## Action relevance tiers

Relevance is an unbounded float per `NextAction`; conventional rungs come from the `ActionPriority` enum:

`ACTION_IDLE` (1), `ACTION_DEFAULT` (5), `ACTION_NORMAL` (10), `ACTION_HIGH` (20), `ACTION_MOVE` (30), `ACTION_INTERRUPT` (40), `ACTION_DISPEL` (50), `ACTION_LIGHT_HEAL` (60), `ACTION_MEDIUM_HEAL` (70), `ACTION_CRITICAL_HEAL` (80), `ACTION_EMERGENCY` (90), `ACTION_PASSTROUGH` (100).

Typical occupants: rotational DPS around `NORMAL`/`HIGH` (10–20), movement at `MOVE` (30), interrupts at `INTERRUPT` (40), heals climbing `LIGHT`/`MEDIUM`/`CRITICAL` (60/70/80), emergencies at `EMERGENCY` (90), passthrough overrides at 100. Strategies add small offsets (for example `ACTION_NORMAL + 3`) to order within a rung.

## Where the engine meets the host

The host hands the engine a bot's session packets, chat lines, teleports, knockbacks and the elapsed time; see [host-api.md](host-api.md) for the seam and its thread rules. Campaign behaviour (pool, errands, guild orders, mail, auction house, LFG fill) lives in the module's host services and does not enter the engine's strategy graph.
