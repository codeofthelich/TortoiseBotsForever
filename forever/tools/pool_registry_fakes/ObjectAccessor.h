// A player by guid: connected (loading or in the world) when the test put its guid into `fakeConnectedPlayers`.
#pragma once

#include "Define.h"
#include "ObjectGuid.h"
#include "Player.h"

#include <map>

class ObjectAccessor
{
public:
    static Player* FindConnectedPlayer(ObjectGuid guid)
    {
        uint64 const counter = guid.GetCounter();
        if (!fakeConnectedPlayers.count(counter))
            return nullptr;
        return &fakePlayerObjects[counter];
    }
};
