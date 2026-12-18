---
id: developers-architecture
title: Architecture Invariants & Core Boundaries
category: developers
summary: "How the TortoiseBots module sits on ForeverCore: optional build, module-owned bot sessions, script hooks, and world-thread ownership."
tags: [architecture, invariants, core, sessions, modularity]
relates_to:
  - developers-strategy-engine
  - developers-donor-hierarchy
  - developers-host-api
---

# Architecture Invariants & Core Boundaries

TortoiseBots is an optional module for ForeverCore (a TrinityCore-based core). The core builds and runs without it; everything bot-specific lives in the module.

## Architectural Boundaries

```mermaid
flowchart TD
    subgraph Core ["ForeverCore"]
        Tick["World tick"]
        Hooks["ScriptMgr hooks<br/>WorldScript / PlayerScript / UnitScript /<br/>GroupScript / ServerScript / CommandScript"]
        Session["WorldSession<br/>(isBot flag, no socket)"]
    end

    subgraph Module ["TortoiseBots module<br/>forever/src + slice files"]
        BotMgr["BotMgr<br/>(records, sessions, lifecycle)"]
        BotSession["BotSession : WorldSession"]
        Brain["Engine brain<br/>(PlayerbotAI, slice build)"]
        Host["Host services<br/>(forever/src/host)"]
    end

    Tick --> Hooks
    Hooks --> BotMgr
    BotMgr --> BotSession
    BotSession --> Session
    BotMgr --> Brain
    BotMgr --> Host
```

The module is built by this repository's root CMake (`BUILD_TORTOISEBOTS=1`). The bot engine is a separate option, `TORTOISEBOTS_SLICE1`, which adds the `ai/playerbot` files listed in `forever/SLICE-W4.txt`.

## The four invariants

| Invariant | Rule | How the build enforces it |
| :--- | :--- | :--- |
| **1. Optional module** | The core compiles and runs with `BUILD_TORTOISEBOTS=0`. Bot AI, commands and host services never enter core source. | CMake returns early when the option is off; module sources live under `forever/src`. |
| **2. No bot AI in the core** | The core owns sessions, maps, spells and packets; the module owns bot records, decisions and strategies. The core's bot-specific surface is the session `isBot` flag and the generic accommodations that read it. | Module-only sources; the core is unmodified apart from the public script and session API. |
| **3. Module-owned bot sessions** | A bot is a `TortoiseBots::BotSession`, a `WorldSession` subclass constructed with the core's `isBot` flag. It logs in through the normal character load, has no socket, and drops everything the server sends except the cast-result packets the engine reads. | `BotSession` uses only public `WorldSession` members; the core writes `online` state per character for bot sessions. |
| **4. One world thread** | Bot records, AI objects, strategy graphs and host services are touched on the world thread only. Hooks that can run elsewhere queue a copy and the world tick drains it. | `BotMgr::Update` runs from `WorldScript::OnBeforeMapsUpdate`; the addon channel has its own queue. |

The build also refuses to configure with the core's own PlayerbotV2 module enabled: two bot systems would register two `.bot` command sets and two session drivers.

## 1. Optional module

`CMakeLists.txt` declares `BUILD_TORTOISEBOTS` (default off) and returns immediately when it is off. The module target is a static library built from `forever/src`; the slice build adds the engine files from `forever/SLICE-W4.txt`, the replaced factory/context sources, and the trace, decision-capture and combat-monitor runtime units.

## 2. No bot AI in the core

The core knows a session can have no socket and that a player can be driven by a module; it does not know what a bot decides. There is no `WorldSession::GetBot()`, no `Player::m_bot`, no `sPlayerBotMgr` and no `PlayerBotEntry` anywhere in the core source.

The `isBot` flag is read by generic mechanics that must treat a socketless actor correctly, not by bot AI: session teardown and `online` bookkeeping, the group rolecheck/repop participants, battleground queue accounting, achievements, pet handling, death recap, and auto-equipping of new bags. Anything the engine needs from the world arrives through script hooks, public `Player`/`Unit` APIs, or the module's own compat layer.

## 3. Module-owned bot sessions

`BotSession` is a normal `WorldSession` created with the core's `isBot` flag. It:

- starts the ordinary character load (`LoginQueryHolder`) and enters the world through `HandlePlayerLogin`;
- sends nothing and keeps nothing the server sends, except `SMSG_SPELL_FAILURE`, `SMSG_CAST_FAILED` and `SMSG_SPELL_DELAYED` for the bot's own cast, copied into a bounded queue for the engine, and the guild offers (`SMSG_GUILD_INVITE` for an owned alt, `SMSG_PETITION_SHOW_SIGNATURES` for any bot whose offer sink is on), copied into the host's slot for the world tick;
- has no socket, so the core skips socket teardown and the account-level `online` write, and clears only that character's online flag;
- is owned by the module's `BotMgr`, not by the core's session map.

`BotMgr::Login` refuses a second session on the same game account (owned bots of one Battle.net account may share a game account under the stated conditions). A bot is also logged out when the account's real session begins loading, so an owner reclaiming the character keeps it.

## 4. One world thread

The host tick is `WorldScript::OnBeforeMapsUpdate`: it calls `BotMgr::Update` and then the pool, battleground, dashboard and (in the slice build) run/feed/trace services. Bots with a master and owned bots are visited first and whole; the rest form a turn queue that the per-tick budget may cut. Bot sessions that are still loading, teleporting or logging out are never cut.

The dashboard run feed takes step coordinates from the run’s in-memory dungeon plan. The 3D viewer uses the reported world height to choose a floor, so the sender needs no terrain query.

Player-facing entry points:

| Entry | Thread and handling |
| :--- | :--- |
| `.bot` command | `PlayerScript::OnCommand`, inline on the world thread (chat opcodes are thread-unsafe and run there). It refuses without the engine or with the module off, and the core then answers the word normally. |
| TBM addon message | `PlayerScript::OnAddonMessageSent` copies the requester key and text into a bounded queue (never a `Player` or session pointer); a separate world `OnUpdate` script drains it. Bots cannot drive the channel. |
| Bot chat (whispers/party) | `PlayerScript::OnChat` (`host/chat/TbChatIn.cpp`) hands a copy to the bot's inbox; the world tick drains the arrivals before the bot pass and the engine reads them on its next turn. |
| Player text emote at a bot | `PlayerScript::OnTextEmote` (`host/TbEmoteIn.cpp`) keeps a targeted emote within emote range and raises the bot's `receive text emote` trigger with the packet a client would receive; the engine's `emote` action answers. |
| Failed buy/equip | `BotSession::SendPacket` copies the core's `SMSG_BUY_FAILED` / `SMSG_INVENTORY_CHANGE_FAILURE` into a bounded queue; the default strategy's tell triggers read it on the world thread (`host/TbFeedback.h`) and whisper the master. |
| `.tb` console/GM command | `CommandScript` table in `forever/src/TbScripts.cpp`; each handler validates the caller and reads live state through the public API. |
| Cast result | `BotSession::SendPacket` may be called from any sending thread; it only touches the cast-result queue's mutex and counters. The engine drains it on the world thread. |

## Lifecycle and shutdown

`OnUnitDeath` runs before the core changes the dying unit's death state. It cancels a pending pet load on the bot's update thread, using only the dying bot and its attached pet. The pending database callback owns the pet object and disposes of it after cancellation.

`BotMgr` owns every bot record and session. Logout paths drop the engine brain before the `Player` is deleted, because the legacy engine holds a `Player` pointer. At server shutdown the module saves and logs out every bot while the world is still up. A bot whose master logs out waits for the configured grace period, then logs out; an owned bot leaves with its owner instead of waiting. The dead-to-alive transition in `BotMgr::TrackLife` is also where the post-revive rescue runs (`relocate::PostRevive`, rules in `ai/playerbot/policy/death/RelocationPolicy.h`): it moves a masterless bot that keeps dying where it cannot survive, and sends a stranded sub-10 bot home.

## Policy headers by domain

Pure decision rules live in `*Policy.h` headers grouped by domain: `ai/playerbot/policy/<domain>/` for bot-AI rules (ah, bg, class, combat, death, dungeon, gear, group, guild, heal, item, loot, move, profession, pull, quest, raid, rpg, town, travel, world) and `runtime/policy/<domain>/` for lifecycle/service rules (ah, class, guild, hire, infra, lfg, movement, pet, provision, pvp). Includes use paths relative to the existing include roots (for example `playerbot/policy/travel/TravelRoutePolicy.h`), so no new include directory is needed.

## Onyxia observer

The opt-in Onyxia observer is a module host service (`forever/src/host/TbOnyxia`), not a core boss-script change. It exists only in the slice build and only while a GM starts it with `.tb onyxia`; observations and watches are cleared independently for each bot and instance. Its core-free phase policy is covered by `tools/test_forever_onyxia.cpp`.

## Raid groups

Forever raid groups are module-only: the host converts and seats through the core's public `Group` API, and the raid layout reuses the plain-data `runtime/RaidLayoutPolicy.h` unchanged (`forever/docs/RAID-GROUPS.md`).

## Run rituals

A run's `ritual` step (summoning-ritual altars such as Uldaman's, #872) is a module host task in the slice build (`forever/src/host/run/TbRunTasks.cpp`, rules in `TbRunRitualPure.h`, covered by `forever/tools/test_run_tasks.cpp`). Between world ticks it keeps only GUIDs, run/step identity and plain observations. Participant reservations exclude player autofill while allowing approach movement; the AI hold starts only at the altar. A token identifies the reservation, so cancellation cannot release a newer owner's hold. Every tick rechecks roster ownership, instance and explicit-order sequence. Pause, stop or step change releases the task's reservations and its own movement/casts, and a newer explicit order wins. The task starts only from an encounter at rest (NOT_STARTED, or a FAIL the script keeps), and only the instance event starting counts as success. No core changes or background world access are involved.

## Related boundaries

Player-facing boundaries, gameplay quirks and project non-goals are catalogued in [Known Limitations & Quirks](../play/known-limitations.md).

Placement order lifetime: a successful `guard` cancels queued automatic walk-backs and replaces the hold; a failed guard keeps it. `resume` waits for its own follow result even when another order is queued. A failed follow keeps the placement and tells the connected commander. Automatic walk-backs and row-release follows do not supersede a pending minimap ping; explicit commands still do.

Run combat orders release movement in the host order layer, before native attack dispatch. An event policy emitting an attack is not evidence that stay was released: host dispatch and the subsequent out-of-combat leader hook are both covered by `forever/tools/test_run_attack_release.py`. Only registered run leaders suppress restored follow; other members keep it after attack/assist orders. This does not change core movement or navigation.
