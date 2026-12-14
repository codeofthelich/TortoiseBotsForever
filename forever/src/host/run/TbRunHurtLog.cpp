// The hurt log's only production entry: see TbRunHurtLog.h. Built with TORTOISEBOTS_SLICE1 only (the run facts are part of that build).
#include "host/run/TbRunHurtLog.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/run/TbRunFactsPure.h"
#include "runtime/DungeonRunPolicy.h"

#include <mutex>

namespace TortoiseBots
{
namespace run
{
namespace hurtlog
{
namespace
{
std::mutex& LogMutex()
{
    static std::mutex mutex;
    return mutex;
}
facts::HurtLog& Log()
{
    static facts::HurtLog log;
    return log;
}
facts::HurtGate& Gate()
{
    static facts::HurtGate gate;
    return gate;
}
} // namespace

void Watch(std::uint32_t instance, std::uint32_t nowMs)
{
    Gate().Arm(nowMs);
    std::lock_guard<std::mutex> lock(LogMutex());
    Log().Watch(instance, nowMs);
}

bool Active(std::uint32_t nowMs)
{
    return Gate().Active(nowMs);
}

void Note(std::uint32_t instance, std::uint64_t attacker, std::uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(LogMutex());
    Log().Note(instance, attacker, nowMs);
}

bool Within(std::uint32_t instance, std::uint64_t attacker, std::uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(LogMutex());
    return Log().Within(instance, attacker, nowMs);
}

} // namespace hurtlog
} // namespace run
} // namespace TortoiseBots

#endif
