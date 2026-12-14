// The engine brain of one bot: a real PlayerbotAI (the legacy strategy engine), created, ticked and destroyed by
// TortoiseBots::BotMgr. This header includes NO legacy header, so the rest of the module never sees a legacy type.
//
// Everything here is implemented in TbEngineBrain.cpp. When the module is built without TORTOISEBOTS_SLICE1 the same
// functions exist as "not built with the slice" versions: Built() is false and Create() refuses.
//
// Threading: every function runs on the world thread (WorldScript::OnBeforeMapsUpdate, chat/console commands and the
// PlayerScript logout hook), the same thread the Turtle build ticks the engine on.
#pragma once

#include "Define.h"
#include "ObjectGuid.h"
#include <string>
#include <vector>

class Player;
class SpellInfo;
class WorldPacket;

namespace TortoiseBots
{
namespace engine
{
// Opaque: holds the PlayerbotAI of one bot.
struct Brain;

// True when this build contains the engine (TORTOISEBOTS_SLICE1).
bool Built();

// The per-tick bot-update budget the host applies to the pool, in the engine's
// own keys so the operator keeps TB's names and file: AiPlayerbot.PoolTickBudgetUs,
// CombatTickBudgetUs, TargetWorldTickMs and PoolBudgetWhenTickOverMs. The values
// are the engine config's after its first load; a build without the engine (or
// before that load) answers the TB defaults.
struct TickBudgetConfig
{
    uint32 poolUs = 22000;
    uint32 combatUs = 15000;
    uint32 targetMs = 100;
    uint32 gateMs = 0;
};
TickBudgetConfig ReadTickBudgetConfig();

// Loads the engine's own configuration (PlayerbotAIConfig) once, before the first brain (WorldScript::OnWorldInitialized
// calls it when the engine is built in and the module is enabled, so the first bot does not pay for it). Safe to call again:
// a success is remembered and later calls return at once; a failure is NOT remembered, the next call tries again (the next
// brain, `.tb engine on`, a config reload). Empty string = ready, else why the engine cannot run.
std::string EnsureConfig();

// Builds the brain for a bot that is in the world and placed next to `master`: PlayerbotAI, master, default strategies,
// registration where the legacy code looks a bot's AI up. Null (with `error` set) when it could not be built; the
// caller then keeps the spike behaviour for that bot.
Brain* Create(Player* bot, Player* master, std::string& error, bool free = false);

// W1: `.tb free <bot> on|off` on a live brain: rebuild the strategy kit for the new mode and set the movement mode ("free" for a
// free bot, "follow" otherwise). No-op without a brain.
void ReapplyStrategies(Brain* brain, bool free);

// Enable or restore free-bot non-combat group follow/assist when grouped for a group/elite quest.
void SetQuestGroupMember(Brain* brain, bool inGroup);

// W1 (review): a master was bound to a live brain (the host ends free mode first). The engine takes the master pointer, then the full
// reset the adoption path does (travel and grind targets purged, the current path stopped) and the commanded kit. No-op without a brain.
void BindMaster(Brain* brain, Player* master);

// The summon's follow restore on arrival: the bot follows `master` again, the way the `follow chat shortcut` order does (with `master`
// as the order's owner, so the engine reads it as its master's order). No-op without a brain or a master. World thread.
void FollowMaster(Player* bot, Player* master);

// A bot told to stay/guard/hold while its summon was pending must hold where it lands: its stay, guard and return anchors move to the
// landing and any move toward the old spot is dropped. The stop runs with or without a brain. World thread.
void AnchorBotAt(Player* bot, uint32 mapId, float x, float y, float z);

// One tick of the engine. `diff` is the world tick's elapsed milliseconds. Before the engine's UpdateAI the bot's queued cast
// results (BotSession, TbBotSession.h) are handed to the engine: SPELL_FAILURE and an asynchronous CAST_FAILED -> PlayerbotAI::SpellInterrupted
// (the wait for the bar is cut), SPELL_DELAYED -> the wait grows by the pushback (PlayerbotAI::NoteSpellDelayed), CAST_FAILED -> the action
// log's CAST_FAILED_ASYNC line. The queue is filled only while the bot has a brain (SLICE2-R0-NOTES.md, S2-NOTES.md).
void Tick(Brain* brain, uint32 diff);

// R10 (S3): the bot's teleport is being acknowledged by the host session: PlayerbotAI::HandleTeleportAck (transition generation, teleport grace, stale
// queues, the post-teleport landing logic), which on the host replaces the engine-driven ack of the Turtle build (BotManager.cpp:2404). A same-map
// teleport: called before the session acknowledges it (the engine does it itself); a far one: after, with the Player in the new world.
void HandleTeleportAck(Brain* brain);

// Unregisters and deletes the brain. Must run before the bot's Player is deleted (see the logout paths in BotMgr).
void Destroy(Brain* brain);

// S3: a core-started flight (a knockback or another EFFECT_MOTION) began (`start`) or is still going. On a start the engine drops
// its cast and its old jump target; both calls raise (never lower) the bot's jump time to `jumpUntilMs` (WorldTimer ms), so
// PlayerbotAI::IsJumping holds its own StopMoving and its casts off the flight. No-op without a brain.
void NoteThrown(Brain* brain, uint32 jumpUntilMs, bool start);
// A bot that jumped while running runs on to where it was heading once it stands on its landing.
void RunOnAfterJump(Brain* brain, Player* bot);

// #1027: a walkable navmesh polygon at or under the bot's feet (z = its height), the floor a knocked-back bot is grounded to.
// False when there is none, no mmap tile is loaded, or this build has no engine.
bool NavFloorUnder(Player* bot, float& z);

// #1027: a walkable, not steep navmesh polygon within `rangeYd` horizontally of the bot's x/y and `heightYd` vertically of `z`
// (`polyZ` is the nearest point's height, `polyDxyYd` its horizontal distance from the bot). False when there is none, no mmap tile is loaded, or this build has no engine.
bool NavPolyAround(Player* bot, float z, float rangeYd, float heightYd, float& polyZ, float& polyDxyYd);

// #1027: AiPlayerbot.JumpHeightLimit, the deepest drop a map-only floor may be taken for (a deck over deeper terrain is no landing).
float JumpHeightLimit();

// AiPlayerbot.PoolNearPlayerYd: pool bots this close to a real player get their turn first (0 = off).
float PoolNearPlayerYd();

// S3: a core-started flight is still in the air, so the engine holds its own moves and casts off it. The host's stops
// are held the same way (Unit::StopMoving and MotionMaster::Clear cut the spline and leave the bot hovering). False
// without a brain.
bool InFlight(Brain* brain);

// A stance or form the core cast for a bot itself (a Cast-When-Learned spell) never passes the engine's own cast path; this
// counts it in the bot's Cast rows. A player without an engine is ignored.
void NoteCoreShapeShiftCast(Player* bot, SpellInfo const* info);

// `.tb castfail <bot> <spell> <reason> [interrupt]`: sends the bot's session a real SMSG_CAST_FAILED (or, with `interrupt`, an
// SMSG_SPELL_FAILURE of its own cast) through Player::SendDirectMessage, so it travels the path of a core failure: the session's
// packet reader, the bounded queue, and the drain at the start of the next engine tick. Empty string = sent, else why not.
std::string InjectCastResult(Player* bot, uint32 spellId, uint32 reason, bool interrupted);

// `.tb pushback <bot> <ms>`: sends the bot's session a real SMSG_SPELL_DELAYED of its own cast through Player::SendDirectMessage, the packet
// Spell::Delayed sends to the set. The session reads it, the bounded queue holds it, and the next engine tick lengthens the wait. Empty
// string = sent, else why not.
std::string InjectSpellDelay(Player* bot, uint32 delayMs);

// What the pool's turn queue reads after a turn: the delay the AI asked for before it thinks again, and whether its combat
// engine is on (a bot closing on or pulling a target fights before the core flags it). An unusable brain answers 0 / false.
uint32 NextThinkMs(Brain const* brain);
bool InCombatEngine(Brain const* brain);

// What `.tb where` prints for an engine bot: one line each for state, strategies and current target, and the cast-result counts.
std::vector<std::string> Describe(Brain const* brain);

// The engine's live view of one bot for the dashboard feed (world thread, member reads only): its state, the
// last executed action and its trigger, the travel destination it is working, and the combat engine's current target.
// False when the bot has no usable brain; the struct is left default in that case.
struct Telemetry
{
    bool engine = false;
    bool combatState = false;       // the engine is in BOT_STATE_COMBAT
    bool deadState = false;         // the engine is in BOT_STATE_DEAD
    std::string lastAction;
    std::string lastTrigger;
    std::string combatStrategies;
    std::string travelPurpose;      // destination short name ("grind", "vendor", ...)
    std::string travelTo;           // destination title
    std::string travelStatus;       // none, prepare, ready, travel, work, cooldown, expired
    int32 travelDist = -1;          // yards to the destination point (-1 = no active destination)
    ObjectGuid currentTarget;       // the engine's "current target" value (empty = none)
    std::string currentTargetName;
    bool targetHostile = false;
    float targetDistance = 0.0f;
    bool targetInLos = true;
};

bool ReadTelemetry(Player* bot, Telemetry& out, bool withStrategies = false);

// True once the engine's own config file has been read (EnsureConfig succeeded). The Server panel only reports live
// getters, so a build or a failed config load reports no engine settings.
bool ConfigReady();

// The engine settings for the Server panel, as JSON object members without braces. Empty when the engine config is
// not loaded. `ServerBotsJson` feeds SERVER_INFO's `bots` object, `ServerDiagnosticsJson` its `diagnostics` object.
std::string ServerBotsJson();
std::string ServerDiagnosticsJson();

// The engine's XP multiplier for bots (rates.bot_xp_mult). 1.0 before the engine config is loaded.
float BotXpRate();

// AiPlayerbot.BotLootRateUncommon / BotLootRateRare as the engine config holds them: the host loot path's extra
// green/blue roll for a masterless pool bot's own kill. 1.0 (off) before that file is read.
struct LootBoostRates
{
    float uncommon = 1.0f;
    float rare = 1.0f;
};
LootBoostRates BotLootBoostRates();

// A kill the living bot's own blow made: clear the engine's "death count" (the relocation work reads it), so exploration
// and quest experience cannot make a bot look like a repeated-dying one. No-op without a brain.
void NoteBotSelfKill(Player* bot);

// A free masterless pool bot's kill earns `AiPlayerbot.XPRate` times `amount`; a hire, an owned alt (also playing on its
// own), a console login and a bot with a player master keep the server rate, and 1.0 changes nothing. No-op without the
// engine config.
void ApplyBotXpRate(Player* bot, uint32& amount);

// The bot gained a level: expire its travel target, because the new spells make trainer travel relevant. The level-tiered
// kit top-ups run from the player script's syncs and the engine's own level-up packet handler. No-op without a brain.
void NoteBotLevelChanged(Player* bot);

// True while the engine holds a travel target the bot is walking or working (the travel chooser owns the capital
// services then). False without a brain, or when the target is null, expired or cooling down.
bool HasActiveTravelTarget(Player* bot);

// True while `.tb travel` holds a pinned travel destination on `bot`.
bool HasPinnedTravelTarget(Player* bot);

struct TbTravelOutcome
{
    bool ok = false;
    char const* code = "";
    char const* detail = "";
    int32 distanceYd = -1;
};

// Validates preconditions and starts a pinned `.tb travel` journey to `(mapId, x, y, z)`.
TbTravelOutcome StartPinnedTravel(Player* bot, uint32 mapId, float x, float y, float z);

// Cancels an active `.tb travel` journey on `bot` (`given-up` / `stop`).
TbTravelOutcome StopPinnedTravel(Player* bot);

// The bot's active auction-house trip and the house it is heading for. `active` is false without a brain, an
// inactive travel target, a non-auction-house purpose, or a destination without a valid map position.
struct AuctionHouseTrip
{
    bool active = false;
    uint32 mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float orientation = 0.0f;
};
AuctionHouseTrip ReadAuctionHouseTrip(Player* bot);

// AiPlayerbot.BotAcceptDuelMinimumLevel as the engine config holds it, and 10 (the key's default) before that file is read.
uint32 DuelMinimumLevel();

// The engine's validated zone level (TravelMgr::TryGetValidatedAreaLevel) for an area or zone id: the world's zone
// average where it has one, else the client's exploration level of the area or its parent. False when the id is unknown.
bool TryGetValidatedAreaLevel(uint32 areaId, int32& level);

// AiPlayerbot.AvoidHostileTowns as the engine config holds it, and true (the key's default) before that file is read.
bool AvoidHostileTowns();

// The engine's guarded-hostile-town test for a point (WorldPosition::IsGuardedHostileTownFor): a guard of the team
// that is hostile to `bot` within `radius` yards. A neutral town does not count (the engine's own alt-start call).
bool IsGuardedHostileTownFor(Player const* bot, uint32 mapId, float x, float y, float z, float radius);

// Executes a legacy action by key for `bot` (used by host world-life errands).
bool RunAction(Player* bot, char const* action, char const* param);

// Raises one engine trigger with a packet the host built (the text-emote hook). The packet is copied into the trigger,
// the same way a received packet would be; the event's owner is null, so the action whispers the bot's master. False
// when the bot has no engine or the trigger is not registered in it. World thread.
bool RaiseTrigger(Player* bot, char const* trigger, WorldPacket const& packet);

// The periodic action-count snapshot (AiPlayerbot.ActionCountsLog): the engine counts every executed action and
// this writes the cumulative action_counts.csv rows. No-op without the engine or with the key off.
void DumpActionCounts();

// Per-role GCD gap lines (AiPlayerbot.ReactionMetrics) once a minute. Empty without the engine or with the key off.
std::vector<std::string> TakeReactionMetricLines();

struct BrainDeleter
{
    void operator()(Brain* brain) const { Destroy(brain); }
};
}
}
