// The core's closest-graveyard lookup asserts the AreaTable row of the zone it resolves
// (sAreaTableStore.AssertEntry(zoneId), ObjectMgr.cpp:7346). Below the map with no zone (z <= -500) it skips
// its default-graveyard answer and asserts row 0 instead, which takes the whole worldserver down; a non-zero
// zone with no row asserts the same way (a custom zone id without a DB2 row). Every module lookup, and every
// module release that ends in Player::RepopAtGraveyard, asks here first and keeps its homebind path instead.
#pragma once

#include "BattlefieldMgr.h"
#include "BattlegroundMgr.h"
#include "DB2Stores.h"
#include "Globals/ObjectMgr.h"
#include "InstanceScript.h"
#include "Object.h"
#include "PhasingHandler.h"
#include "Player.h"
#include "TerrainMgr.h"

#include "TbPetHelpers.h"

// Would ObjectMgr::GetClosestGraveyard assert on this zone? ObjectMgr.cpp:7340-7346: a zero zone at or below
// -500 is not replaced by the default graveyard, and any zone id without an AreaTableEntry is asserted.
inline bool GraveyardLookupWouldAssert(uint32 zoneId, float z)
{
    if (!zoneId)
        return z <= -500.0f;
    return sAreaTableStore.LookupEntry(zoneId) == nullptr;
}

// The zone the core would resolve for this point, read with the same phase shift it uses.
inline bool GraveyardZoneSafe(WorldObject* who, uint32 mapId, float x, float y, float z)
{
    uint32 const zoneId = sTerrainMgr.GetZoneId(who ? who->GetPhaseShift() : PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z);
    return !GraveyardLookupWouldAssert(zoneId, z);
}

// The core lookup, skipped where it would abort. Null means "no graveyard": callers already treat that as
// "keep the ghost / use the homebind path".
inline WorldSafeLocsEntry const* ClosestGraveyardSafe(WorldObject* who, uint32 mapId, float x, float y, float z, uint32 team)
{
    if (!GraveyardZoneSafe(who, mapId, x, y, z))
        return nullptr;
    return sObjectMgr->GetClosestGraveyard(WorldLocation(mapId, x, y, z), team, who);
}

// Does Player::RepopAtGraveyard reach the zone lookup for this player? A battlefield or a real instance
// entrance row is answered before it (Player.cpp:5360-5367).
inline bool RepopNeedsZoneLookup(Player* bot)
{
    if (!bot)
        return false;
    Map* const map = bot->FindMap();
    if (!map)
        return false;
    if (sBattlefieldMgr->GetBattlefieldToZoneId(map, bot->GetZoneId()))
        return false;
    if (InstanceScript* script = bot->GetInstanceScript())
        if (sObjectMgr->GetWorldSafeLoc(script->GetEntranceLocation()))
            return false;
    return true;
}

// Safe to hand this player to the core's release/repop or not.
inline bool RepopZoneSafe(Player* bot)
{
    return !RepopNeedsZoneLookup(bot) ||
        GraveyardZoneSafe(bot, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
}

// A release the core's handler cannot serve: wake the body as a ghost and go home (the core's own fallback for
// a ghost under the map teleports to the homebind, Player.cpp:5397-5398). True when the bot is a ghost or alive.
inline bool RepopAtHomebind(Player* bot)
{
    if (!bot || !bot->FindMap())
        return false;
    if (bot->IsAlive())
        return true;
    // The pet guid is set when its load starts, the Pet object only when it finishes. RemovePet and the homebind
    // teleport would act on the empty slot and the map change would cancel the load: wait for it.
    if (tbhost::pet::PetLoadPending(bot))
        return false;
    if (!bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
    {
        bot->RemovePet(nullptr, PET_SAVE_NOT_IN_SLOT, true);
        bot->BuildPlayerRepop();
    }
    bot->TeleportTo(bot->m_homebind, TELE_REVIVE_AT_TELEPORT);
    return bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
}
