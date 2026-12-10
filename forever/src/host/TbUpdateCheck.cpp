// The live half of the startup update check (host/TbUpdateCheck.h): the two curl lookups and the cache the addon
// handshake reads. The parser is host/TbUpdateCheckPure.h.
#include "host/TbUpdateCheck.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/TbEngineBrain.h"
#include "host/TbUpdateCheckPure.h"
#include "playerbot/PlayerbotAIConfig.h"

#include <cstddef>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#define TB_UPDATE_POPEN _popen
#define TB_UPDATE_PCLOSE _pclose
#define TB_UPDATE_NULL_DEVICE "NUL"
#else
#define TB_UPDATE_POPEN popen
#define TB_UPDATE_PCLOSE pclose
#define TB_UPDATE_NULL_DEVICE "/dev/null"
#endif

namespace TortoiseBots
{
namespace updatecheck
{
namespace
{
// curl ships with Linux distributions and Windows 10+, so the module needs no HTTP library; without curl or network
// the reply is empty.
// GitLab project IDs (tortoisebots/TortoiseBotsForever and tortoisebots/TortoiseBotsForeverManager): an ID survives a
// rename of the group or the project.
constexpr char kModuleRepo[] = "90139399";
constexpr char kManagerRepo[] = "90139639";

struct Cache
{
    std::mutex mutex;
    std::string module;
    std::string addon;
    bool started = false;
};

// Deliberately never destroyed: the lookup thread is detached, and process exit must not race a destructor.
Cache& Store()
{
    static Cache* cache = new Cache;
    return *cache;
}

std::string FetchLatestTag(char const* repo)
{
    std::string const command = std::string("curl -s -m 5 -L -H \"User-Agent: TortoiseBotsForever\" "
        "https://gitlab.com/api/v4/projects/") + repo + "/releases/permalink/latest 2>" TB_UPDATE_NULL_DEVICE;
    FILE* pipe = TB_UPDATE_POPEN(command.c_str(), "r");
    if (!pipe)
        return std::string();
    std::string reply;
    char buffer[4096];
    std::size_t read = 0;
    while (reply.size() < 256 * 1024 && (read = std::fread(buffer, 1, sizeof(buffer), pipe)) > 0)
        reply.append(buffer, read);
    TB_UPDATE_PCLOSE(pipe);
    return ParseReleaseTag(reply);
}

void LookUp()
{
    std::string const module = FetchLatestTag(kModuleRepo);
    std::string const addon = FetchLatestTag(kManagerRepo);
    Cache& cache = Store();
    std::lock_guard<std::mutex> lock(cache.mutex);
    cache.module = module;
    cache.addon = addon;
}
}

void Start()
{
    // The key is aiplayerbot.conf's (default on), read when the engine's config loaded. Without that read there is
    // nothing to gate on, so no lookup at all: off means no thread and no curl.
    if (!engine::ConfigReady() || !sPlayerbotAIConfig.updateCheck)
        return;
    Cache& cache = Store();
    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        if (cache.started)
            return;
        cache.started = true;
    }
    std::thread(LookUp).detach();
}

std::string LatestModule()
{
    Cache& cache = Store();
    std::lock_guard<std::mutex> lock(cache.mutex);
    return cache.module;
}

std::string LatestAddon()
{
    Cache& cache = Store();
    std::lock_guard<std::mutex> lock(cache.mutex);
    return cache.addon;
}
}
}

#else   // not built with the slice: the addon handshake is not served either

namespace TortoiseBots
{
namespace updatecheck
{
void Start() {}
std::string LatestModule() { return std::string(); }
std::string LatestAddon() { return std::string(); }
}
}

#endif
