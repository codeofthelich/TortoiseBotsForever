---
id: developers-adr-0003
title: "ADR 0003: Pinned to ForeverCore releases; the core author's bots stay off"
category: developers
summary: "The module follows ForeverCore release by release (pinned on forever) and refuses to build next to PlayerbotV2."
tags: [adr, forevercore, release, playerbotv2]
relates_to:
  - developers-adr-index
---

# Pinned to ForeverCore releases; the core author's bots stay off

## Context

ForeverCore moves quickly, and its author ships his own bot module (PlayerbotV2) in the same core. Both modules hook the
same player and session events and both answer `.bot`.

## Decision

- The module is tested against one ForeverCore release at a time; the pin moves per release (0.1.41.2 today), not per commit. It sits on the core's `forever` branch (2026-12-04; from 0.1.39 until then it sat on the core author's `forever-bots` branch at his request).
- PlayerbotV2 stays off: the build stops with an error when both are switched on (`CMakeLists.txt`, guarded by `forever/tools/test_playerbot_v2_guard.py`).

## Considered Options

- Track the core branch head: rejected, server owners would run combinations nobody tested.
- Run both bot modules side by side: open design question (#185), not to be switched on before it is designed (one owner of `.bot`, separate accounts, never mixed groups).

## Consequences

- A core release that changes behaviour the module relies on needs a pin-move PR with a live check before server owners update.
