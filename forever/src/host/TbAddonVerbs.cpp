// The passthrough `.bot` verbs over the addon channel (TBF #130 piece f-verbs): the verbs the player layer answers
// (add/logout/remove/summon/stats/who/maintenance/autogear/armory/role/talents and the restored
// status/lease/command/cc/ready/loot/focus/release/corpse/corpserun/learn words) run through player::Dispatch with the
// reply sink set, so no command text changes; the captured lines are mirrored verbatim and folded into one Ack/Err.
// `remove` keeps its sent word as the intent while the layer prints `logout` lines; `who` and `armory` ack the roster
// scope with their row count; `add` joins the party, so its Ack is party-scoped. A declined Dispatch sends nothing (the
// engine is off: the core answers over chat); a Dispatch with no terminal line is an `unknown` Err so the addon status
// line always resolves.
#include "host/TbAddonVerbs.h"
#include "host/TbAddonVerbsPure.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/TbAddonChannel.h"
#include "host/TbAutogear.h"
#include "host/TbHostDowntime.h"
#include "host/player/TbPlayerCmd.h"
#include "host/player/TbUpkeep.h"

#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace addonverbs
{
namespace
{

void RunVerb(std::string_view verb, Player* requester, std::string_view args)
{
    std::vector<std::string> lines;
    player::SetReplySink(&lines);
    std::string const rest = args.empty() ? std::string(verb) : std::string(verb) + " " + std::string(args);
    bool const claimed = player::Dispatch(requester, rest);
    player::SetReplySink(nullptr);
    if (!claimed)
        return;
    for (std::string const& line : lines)
        if (!line.empty())
            addon::Send(requester, line);
    Outcome const outcome = Summarize(verb, lines);
    if (!outcome.answered)
    {
        addon::Err(requester, verb, "unknown", "no reply");
        return;
    }
    if (outcome.ok)
        addon::Ack(requester, verb, outcome.scope, outcome.count, outcome.detail);
    else
        addon::Err(requester, verb, outcome.code, outcome.message);
}

void HandleAdd(Player* requester, std::string_view args) { RunVerb("add", requester, args); }
void HandleLogout(Player* requester, std::string_view args) { RunVerb("logout", requester, args); }
void HandleRemove(Player* requester, std::string_view args) { RunVerb("remove", requester, args); }
void HandleSummon(Player* requester, std::string_view args) { RunVerb("summon", requester, args); }
void HandleInvite(Player* requester, std::string_view args) { RunVerb("invite", requester, args); }
void HandleRevive(Player* requester, std::string_view args) { RunVerb("revive", requester, args); }
void HandleStats(Player* requester, std::string_view args) { RunVerb("stats", requester, args); }
void HandleWho(Player* requester, std::string_view args) { RunVerb("who", requester, args); }
void HandleMaintenance(Player* requester, std::string_view args) { RunVerb("maintenance", requester, args); }
void HandleAutogear(Player* requester, std::string_view args) { RunVerb("autogear", requester, args); }
void HandleHire(Player* requester, std::string_view args) { RunVerb("hire", requester, args); }
void HandleFormation(Player* requester, std::string_view args) { RunVerb("formation", requester, args); }
void HandleStrategy(Player* requester, std::string_view args) { RunVerb("strategy", requester, args); }
void HandleDowntime(Player* requester, std::string_view args) { RunVerb("downtime", requester, args); }
void HandleArmory(Player* requester, std::string_view args) { RunVerb("armory", requester, args); }
void HandleRole(Player* requester, std::string_view args) { RunVerb("role", requester, args); }
void HandleTalents(Player* requester, std::string_view args) { RunVerb("talents", requester, args); }
void HandleStatus(Player* requester, std::string_view args) { RunVerb("status", requester, args); }
void HandleLease(Player* requester, std::string_view args) { RunVerb("lease", requester, args); }
void HandleCommand(Player* requester, std::string_view args) { RunVerb("command", requester, args); }
void HandleCc(Player* requester, std::string_view args) { RunVerb("cc", requester, args); }
void HandleReady(Player* requester, std::string_view args) { RunVerb("ready", requester, args); }
void HandleLoot(Player* requester, std::string_view args) { RunVerb("loot", requester, args); }
void HandleFocus(Player* requester, std::string_view args) { RunVerb("focus", requester, args); }
void HandleRelease(Player* requester, std::string_view args) { RunVerb("release", requester, args); }
void HandleCorpse(Player* requester, std::string_view args) { RunVerb("corpse", requester, args); }
void HandleCorpseRun(Player* requester, std::string_view args) { RunVerb("corpserun", requester, args); }
void HandleLearn(Player* requester, std::string_view args) { RunVerb("learn", requester, args); }

} // namespace

void RegisterAddonVerbsPassthrough()
{
    addon::RegisterVerb("add", &HandleAdd);
    addon::RegisterVerb("logout", &HandleLogout);
    addon::RegisterVerb("remove", &HandleRemove);
    addon::RegisterVerb("summon", &HandleSummon);
    addon::RegisterVerb("invite", &HandleInvite);
    addon::RegisterVerb("revive", &HandleRevive);
    addon::RegisterVerb("stats", &HandleStats);
    addon::RegisterVerb("who", &HandleWho);
    addon::RegisterVerb("maintenance", &HandleMaintenance);
    addon::RegisterVerb("autogear", &HandleAutogear);
    addon::RegisterVerb("hire", &HandleHire);
    addon::RegisterVerb("formation", &HandleFormation);
    addon::RegisterVerb("strategy", &HandleStrategy);
    addon::RegisterVerb("downtime", &HandleDowntime);
    addon::RegisterVerb("armory", &HandleArmory);
    addon::RegisterVerb("role", &HandleRole);
    addon::RegisterVerb("talents", &HandleTalents);
    addon::RegisterVerb("status", &HandleStatus);
    addon::RegisterVerb("lease", &HandleLease);
    addon::RegisterVerb("command", &HandleCommand);
    addon::RegisterVerb("cc", &HandleCc);
    addon::RegisterVerb("ready", &HandleReady);
    addon::RegisterVerb("loot", &HandleLoot);
    addon::RegisterVerb("focus", &HandleFocus);
    addon::RegisterVerb("release", &HandleRelease);
    addon::RegisterVerb("corpse", &HandleCorpse);
    addon::RegisterVerb("corpserun", &HandleCorpseRun);
    addon::RegisterVerb("learn", &HandleLearn);
    // The Armory tab lights once this server answers its verb (host/TbArmory.cpp).
    addon::AdvertiseCap("armory");
    // Direct per-bot focus mark (`focus` verb + TBM:BOTSTATE focus= field).
    addon::AdvertiseCap("focus-mark");
}

void AppendDynamicVerbCaps(std::vector<std::string>& caps)
{
    AppendFeatureCaps(caps, tbhost::downtime::Enabled(), autogear::IsEnabled(), upkeep::IsEnabled());
}

} // namespace addonverbs
} // namespace TortoiseBots

#else   // no engine: the player entry declines everything, so there is nothing to pass through

namespace TortoiseBots
{
namespace addonverbs
{
void RegisterAddonVerbsPassthrough() { }
void AppendDynamicVerbCaps(std::vector<std::string>& /*caps*/) { }
} // namespace addonverbs
} // namespace TortoiseBots

#endif
