// Slice 4, host package H4: the commands of "instance and death" (forever/docs/TB-COMMANDS.md, section 8; forever/docs/SLICE4-H-NOTES.md).
//
// `.tb trigger`, `.tb enter` (entering a dungeon as a group through its area trigger), `.tb instance <leader> info|reset|leave`, `.tb tele`, `.tb revive`,
// `.tb kill`, `.tb gm`. All of them answer in reply grammar version 2 through the ONE encoder (TbH3.h: Enc/Rec/Reply). Core headers only; compiled with and
// without TORTOISEBOTS_SLICE1 (the default build answers `error code=engine-not-built`, as the slice-3 stub does).
//
// Threading: every handler runs on the world thread (TbH3.h).
#pragma once

#include "host/TbSummonPartyPure.h"
#include "ChatCommand.h"

#include <string>

class ChatHandler;
class Player;
class WorldLocation;

namespace TortoiseBots
{
namespace h3 { class Rec; class Reply; }
namespace h4
{
// The answer of the shared teleport: `started` and, on a refusal, the player commands' `code` and `text` (the same values the record carries).
struct TeleportResult
{
    bool started = false;
    std::string code;
    std::string text;
    explicit operator bool() const { return started; }
};

// One teleport of `source` next to `dest` (the destination's map; into an instance: the destination's instance). This is the ONE teleport path:
// `.tb tele <character> to <character>` and `.bot summon` both call it, so the map, instance, combat and death rules exist once (player-command
// spec D-8). The record carries status=started|refused, and on a refusal code= and msg= (grammar v2, TbH3.h).
//
// `landing` (not null) is where the character is put instead of `dest`'s own spot; it must sit on `dest`'s map (the summon's beside-spot). A
// summon opens the two gates its condition dials govern: `allowCombat` (a combat summon the operator asked for) and `allowDeadDestination` (a
// dead master). `movePet` hands a live bot pet to the core's temporary unsummon cache before the teleport, so the landing resummons it there,
// and gives it back when Player::TeleportTo refuses (ai/playerbot/SummonPetFollowPolicy.h).
// `joinDestParty` (`.bot summon`, #842): into an instance the party and entry rule is h4::PlanSummonParty (TbSummonPartyPure.h), on the
// state the join would make, instead of the plain not-in-group refusal and the entry check: a bot in no party joins `dest`'s party (bound
// to `dest`, as `.bot invite` does) after every check, just before Player::TeleportTo, and the join is never taken back; only
// Player::TeleportTo can still refuse after it. The claim of an unowned copy follows only a teleport that started. A bot in another
// party, a copy another party owns, a full party and every entry refusal are refused before anything changes.
TeleportResult TeleportBotNextTo(Player* source, Player* dest, bool revive, h3::Rec& rec,
    WorldLocation const* landing = nullptr, bool allowCombat = false, bool allowDeadDestination = false, bool movePet = false,
    bool joinDestParty = false, bool markPractice = true);
// `markPractice` false (the run's far-ghost rescue, #1045): a revive at the teleport is no test-practice revive, so the bot is not marked as one.
// #842: the live facts of PlanSummonParty for `bot` summoned next to `caller` (reads only). HandleSummon asks the rule with them before
// the summon service; TeleportBotNextTo asks it again at the commit point.
SummonPartyFacts SummonPartyFactsOf(Player* bot, Player* caller);
// `.tb grammar selftest`: one fixed example of every record kind and key this package adds (called by h3::HandleGrammar; defined in the slice build only).
void SelfTestRecords(h3::Reply& reply);

bool HandleTrigger(ChatHandler* handler, Trinity::ChatCommands::Tail args);    // .tb trigger <area trigger id> [#token]
// .tb enter <bot|party [leader]> [trigger <id> | map <id>] [direct] [#token]   (the older `.tb enter <character> <map id>` is TbScripts.cpp's)
bool HandleEnter(ChatHandler* handler, Trinity::ChatCommands::Tail args);

// The index `.tb enter map <id>` resolves server-side entrances with: one pass over the areatrigger spawns, built once
// when the world is initialized (TbScripts.cpp). Ids only, so an areatrigger_template reload cannot leave it dangling.
void BuildServerAtIndex();

// The trigger's own gate for a bot entering through that static spawn, before any walk: the spawn is on the bot's map and
// in its phase (the core's own search would never have visited the bot otherwise), then the template's action-set flags,
// the bot's death state and the trigger's `areatrigger` conditions - the core's UpdateTargetList filters, which a bot
// walking in would have to pass. An empty code = the trigger would act on this bot.
struct AtGateAnswer { std::string code; std::string text; };
AtGateAnswer ServerAtGate(Player* bot, uint32 spawnId);

// The spawn's real shape, tested the way the core's AreaTrigger::SearchUnitIn* test it (box/polygon/cylinder/disk with
// the spawn's rotation, the sphere's 3D distance): where the bot walks in (a point inside the shape), where it waits or
// is sent back to (a point checked to be outside it), and whether it stands inside now. The core's own static spawn does
// the teleport once the bot is in the shape, so the host never teleports an entrance itself. An empty code = the shape is
// usable; a shape the host cannot point into is `shape`.
struct AtShapeAnswer
{
    std::string code;
    std::string text;
    bool inside = false;      // the character stands inside the shape now (the core's next tick takes it)
    float walkX = 0.0f;       // a point inside the shape
    float walkY = 0.0f;
    float walkZ = 0.0f;
    float outsideX = 0.0f;    // a point checked to be outside the shape
    float outsideY = 0.0f;
    float outsideZ = 0.0f;
};
AtShapeAnswer ServerAtShape(Player* bot, uint32 spawnId);

// The entrance the destination index resolves for `map` right now: the spawn and the world_safe_locs row its teleport action
// names. False = no spawn leads into that map any more. An entry job reads this again before it walks in, because an
// areatrigger reload can drop or retarget the action a queued entry was started with.
bool ResolveServerAtEntry(uint32 mapId, uint32& spawnId, uint32& safeLocId);
bool HandleInstance(ChatHandler* handler, Trinity::ChatCommands::Tail args);   // .tb instance <leader> info [map <id>] | reset | leave [#token]
// .tb tele <character> to <character> [revive]   |   .tb tele <bot|party [leader]> <map> <x> <y> <z> [o] [revive]   [#token]
bool HandleTele(ChatHandler* handler, Trinity::ChatCommands::Tail args);
// .tb travel <bot|party [leader]> <map> <x> <y> <z> [#token]   |   .tb travel <bot|party [leader]> stop [#token]
bool HandleTravel(ChatHandler* handler, Trinity::ChatCommands::Tail args);
bool HandleRevive(ChatHandler* handler, Trinity::ChatCommands::Tail args);     // .tb revive <bot|party [leader]> [#token]   (PRACTICE)
bool HandleKill(ChatHandler* handler, Trinity::ChatCommands::Tail args);       // .tb kill <bot|party [leader]> [#token]
bool HandleGm(ChatHandler* handler, Trinity::ChatCommands::Tail args);         // .tb gm <character> on|off [#token]
}
}
