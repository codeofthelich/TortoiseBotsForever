// The core's Group surface the pool repair uses: the member slots of a bot's current party. A test fills `slots` to
// model a bot grouped with a real player.
#pragma once

#include "ObjectGuid.h"

#include <vector>

class Group
{
public:
    struct MemberSlot
    {
        ObjectGuid guid;
    };

    std::vector<MemberSlot> slots;
    std::vector<MemberSlot> const& GetMemberSlots() const { return slots; }
};
