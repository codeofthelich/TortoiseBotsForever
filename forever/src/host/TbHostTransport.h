#pragma once

#include "ObjectGuid.h"

#include <cstdint>
#include <string>

class Player;
struct Position;
class Unit;
class WorldObject;

namespace tbhost
{
namespace ride
{

// Starts a dock-to-dock transport ride for the given transport GameObject entry.
// Refuses non-classic custom routes unless explicitly allowed.
bool StartRide(Player* bot, uint32_t transportEntry, std::string* stateOut = nullptr, uint32_t orderSeq = 0);

// Polls and cancels the multi-tick ride errand outcome for `.tb order`.
bool PollOrderErrand(Player const* bot, uint32_t orderSeq, std::string& outResult);
void CancelOrderErrand(Player const* bot);
// The same at logout, by guid (the Player may be leaving): the order ticket the ride errand still owes, and its finished word when
// it reached one before the record goes (empty while the ride runs, so the caller ends it `fail:logged-out`).
bool OrderErrandAtLogout(ObjectGuid const& botGuid, uint32_t& orderSeq, std::string& result);

// Per-tick ride state machine: waits at dock, boards when stopped in range,
// idles while FindMap() is null (far teleport), and leaves at destination dock.
void TickRide(Player* bot, uint32_t diffMs);

// #215: true while a ride errand waits at the dock, walks onto the deck or rides: the ride alone moves the bot then (the
// engine's tick and the host's catch-up teleport stay off it).
bool HoldsMovement(Player const* bot);

// Returns true if the bot is currently aboard a transport.
bool IsOnBoard(Player const* bot);

// Returns the GUID of the transport the bot is currently aboard (or Empty).
ObjectGuid CurrentTransportGuid(Player const* bot);

// #577: the follow step onto a master's platform uses the ride's own stop state, so a follower and a ride board alike.
// The platform a unit stands on as a world object (a ship or zeppelin, or the type-11 game object of the Deeprun Tram or
// a city lift), or null (none, or a vehicle seat).
WorldObject* PlatformObjectOf(Unit const* unit);
// Whether that platform stands at its stop, read as the ride reads it (ships through their template's dock pause, type-11
// game objects through their animation). False for an unknown platform: a deck that cannot be read is never boarded or
// left.
bool PlatformStopped(WorldObject const* platform);

// Boards a bot on a lift platform from the landing: the deck is a small moving surface and the platform's model is not
// sampled (a lift's collision is not reliable enough to raycast). The local offset is clamped to the deck's height, so
// the core carries it from the first tick; clampToCabin also pulls it inside the deck rim (a recovery after the
// passenger was lost), while a boarding bot keeps its own spot so it does not snap onto the platform.
bool AttachPassengerOnLift(Player* bot, WorldObject const* platform, bool clampToCabin = true);

// #577: a passenger attached off its deck (a catch-up teleport that landed while the platform moved:
// local z +4.4 / -3.39 on the Deeprun Tram lift) can neither board nor step off. Re-seat it on the deck surface under it,
// or, when no deck surface is found there, detach it so the follow can recover it. False while the bot is not that
// platform's passenger, or already stands within the ride's band of the deck.
bool ResetPassengerOnDeck(Player* bot, WorldObject const* platform);

// #577 item 4: a bot that already stands on that platform's deck (as a hire landing was teleported there) becomes its
// passenger where it stands, the way the ride boards; a bot ported onto a platform that moved during the port is put on
// the deck surface (<= 10 yd away) explicitly and boards there. False farther off the deck, on a platform without a
// collision model, or without a transport base (a vehicle seat).
bool AttachPassengerOnDeck(Player* bot, WorldObject const* platform);

} // namespace ride
} // namespace tbhost
