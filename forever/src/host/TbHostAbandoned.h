// Instance tidiness (host/TbHostAbandoned.cpp): the two 15-second sweeps that bring pool and autonomous
// bots home from an instance nobody real is in any more, and the master's map change that lets an owned
// bot follow its player out of the instance it was left in.
//
// Rules: host/TbHostAbandonedPure.h, core-free. Slice build only (the grace key is an engine config).
#pragma once

#include "ObjectGuid.h"

#include <cstdint>

class Group;
class Player;

namespace tbhost
{
namespace abandoned
{

// BotMgr's once-per-tick pass: advances the two sweep clocks and runs a sweep that is due.
void Update(std::uint32_t diffMs);

// PlayerScript::OnMapChanged for a real player: grants the catch-up permit for every owned bot still in
// an instance when the player stands on a non-instance map.
void OnPlayerMapChanged(Player* player);

// Explicit `.tb party` bot-only groups stay exempt from the orphaned-party sweep until disbanded or a
// real player joins or leaves.
void NoteExplicitParty(Group* group, bool anyJoined);
void NoteGroupAdd(Group* group, ObjectGuid guid);
void NoteGroupRemove(Group* group, ObjectGuid guid);
void NoteGroupDisband(Group* group);

void AddScripts();

} // namespace abandoned
} // namespace tbhost
