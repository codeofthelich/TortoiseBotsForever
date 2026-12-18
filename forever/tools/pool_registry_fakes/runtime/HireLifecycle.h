// The hire lifecycle surface the pool repair asks: a guid in `fakeHiredBots` is a hired companion.
#pragma once

#include "ObjectGuid.h"

#include <set>

namespace TortoiseBots
{
inline std::set<uint64> fakeHiredBots;

class HireLifecycle
{
public:
    static HireLifecycle& Instance()
    {
        static HireLifecycle instance;
        return instance;
    }

    bool IsHired(ObjectGuid botGuid) const { return fakeHiredBots.count(botGuid.GetCounter()) != 0; }
};
} // namespace TortoiseBots
