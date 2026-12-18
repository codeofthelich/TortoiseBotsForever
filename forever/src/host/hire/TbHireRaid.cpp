// `.bot hire raid <preset|composition> [tier] [level=<n>]`: the host half. The plan (grammar, roster, seats,
// the one quote and every refusal before creation) is TbHireRaidPure.h; this file gathers the live facts,
// converts a party that would overflow, queues the accepted roster and hires it two slots at a time through
// the ordinary Hire(), so level, gear, fee, ledger and login stay single-sourced.
#include "host/TbCoreGlue.h"
#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "host/hire/TbHire.h"
#include "host/hire/TbHireProvision.h"
#include "host/hire/TbHireProvisionPure.h"
#include "host/hire/TbHireRaidPure.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "runtime/policy/hire/HirePvpPolicy.h"

#include "TbBotMgr.h"

#include "Chat.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Util.h"
#include "World.h"
#include "WorldSession.h"

#include "playerbot/PlayerbotAIConfig.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace hire
{
namespace
{

template <typename... Args>
void LogAt(char const* logger, LogLevel level, fmt::format_string<Args...> message, Args&&... args)
{
    Log::instance()->OutMessage(logger, level, message, std::forward<Args>(args)...);
}

constexpr uint32_t kRaidStepMs = 250;
constexpr uint32_t kRaidHiresPerStep = 2;

struct RaidJob
{
    ObjectGuid master;
    std::vector<HireRaidSlot> roster;
    uint8_t level = 1;
    uint8_t tier = 0;
    size_t cursor = 0;
    ObjectGuid groupGuid;   // the group the job hires into; a leaving hirer stops it
    bool raidSized = false; // the finished roster outgrows a party
    bool capped = false;
    uint32_t requested = 0;
    uint32_t planned = 0;
    uint32_t hired = 0;
    uint32_t tanks = 0;
    uint32_t healers = 0;
    uint32_t dps = 0;
    uint64_t fee = 0;
};

std::vector<RaidJob> g_raidJobs;
uint32_t g_raidElapsedMs = 0;

bool IsGm(Player const* player)
{
    return player && player->GetSession() && player->GetSession()->GetSecurity() >= SEC_GAMEMASTER;
}

Group* EffectiveGroup(Player* player)
{
    Group* group = player ? player->GetGroup() : nullptr;
    if (group && group->isBGGroup())
        group = player->GetOriginalGroup();
    return group;
}

bool InFivePlayerInstance(Player* who)
{
    return who && who->GetMap() && who->GetMap()->IsDungeon() && !who->GetMap()->IsRaid();
}

bool PartyInFivePlayerInstance(Group* group)
{
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (InFivePlayerInstance(ObjectAccessor::FindConnectedPlayer(slot.guid)))
            return true;
    return false;
}

uint32_t AvailableClassMask(Player* hirer)
{
    uint32_t mask = 0;
    Team const team = hirer->GetTeam();
    uint8_t const classes[] = { kHireClassWarrior, kHireClassPaladin, kHireClassHunter, kHireClassRogue,
        kHireClassPriest, kHireClassShaman, kHireClassMage, kHireClassWarlock, kHireClassDruid };
    for (uint8_t classId : classes)
        for (uint32_t race = 1; race <= 11; ++race)
            if (Player::TeamForRace(static_cast<uint8_t>(race)) == team &&
                sObjectMgr->GetPlayerInfo(race, classId) &&
                TortoiseBots::world::IsForeverPair(static_cast<uint8_t>(race), classId))
            {
                mask |= 1u << classId;
                break;
            }
    return mask;
}

bool ShamanTankAllowed(uint8_t classId, uint8_t role)
{
    if (classId == kHireClassShaman && role == kHireRoleTank && !ShamanTankEnabled())
        return false;
    return ClassCanRole(classId, role);
}

std::string ProtocolSafe(std::string value)
{
    for (char& c : value)
        if (c == '|' || c == '\r' || c == '\n')
            c = ' ';
    return value;
}

void ReportRaid(Player* master, RaidJob const& job, std::string const& stopped)
{
    uint32_t const fee = job.fee > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(job.fee);
    std::string line = "TortoiseBots: hire raid: hired " + std::to_string(job.hired) + " of " +
        std::to_string(job.planned) + ": " + std::to_string(job.tanks) + " tank / " +
        std::to_string(job.healers) + " healer / " + std::to_string(job.dps) + " dps, " +
        hire::TierLabel(job.tier);
    line += ", fee " + std::to_string(fee) + " copper.";
    if (job.capped)
        line += " Capped by AiPlayerbot.HireMaxBotsPerPlayer or the free raid seats.";
    if (job.hired)
        line += " Your companions are mustering.";
    ChatHandler(master->GetSession()).SendSysMessage(line);
    if (!stopped.empty())
        ChatHandler(master->GetSession()).SendSysMessage("TortoiseBots: hire raid: stopped after " +
            std::to_string(job.hired) + " of " + std::to_string(job.planned) + ": " + stopped);
    char const* status = job.hired == job.planned ? "ok" : "partial";
    ChatHandler(master->GetSession()).SendSysMessage("TBM:HIRE_RAID|" + std::string(status) + "|" +
        std::to_string(job.hired) + "|" + std::to_string(job.planned) + "|" + std::to_string(job.tanks) + "|" +
        std::to_string(job.healers) + "|" + std::to_string(job.dps) + "|" + std::to_string(job.tier) + "|" +
        std::to_string(fee) + "|" + ProtocolSafe(stopped));
}

void StepRaidJob(RaidJob& job, bool& finished, std::string& stopped, uint32_t& budget)
{
    Player* master = ObjectAccessor::FindConnectedPlayer(job.master);
    bool const online = master && master->GetSession() && !master->GetSession()->IsBot();
    if (!online)
    {
        LogAt("tortoisebots", LOG_LEVEL_INFO, "hire raid: job for {} stopped: the master left the world",
            job.master.ToString());
        finished = true;
        return;
    }
    if (!master->IsInWorld() || master->IsBeingTeleportedFar())
        return;   // a loading screen pauses the sequence; the next tick resumes it

    while (!finished && budget > 0 && job.cursor < job.roster.size())
    {
        Group* group = EffectiveGroup(master);
        if (group)
        {
            if (job.groupGuid.IsEmpty())
                job.groupGuid = group->GetGUID();
            else if (!(job.groupGuid == group->GetGUID()))
            {
                stopped = "you left the group.";
                finished = true;
                break;
            }
        }
        else if (!job.groupGuid.IsEmpty())
        {
            stopped = "you left the group.";
            finished = true;
            break;
        }

        // A solo hirer has no group until the first companions join; once the group exists as a party, make
        // it a raid before the next hire would hit the six-seat wall.
        if (job.raidSized && group && !group->isRaidGroup())
        {
            if (!group->IsLeader(master->GetGUID()))
            {
                stopped = "only the party leader can convert it to a raid.";
                finished = true;
                break;
            }
            group->ConvertToRaid();
            ChatHandler(master->GetSession()).SendSysMessage("TortoiseBots: hire raid: your party became a raid.");
        }

        if (HiredOrMustering(master) >= sPlayerbotAIConfig.hireMaxBotsPerPlayer)
        {
            stopped = "you reached the companion limit.";
            finished = true;
            break;
        }
        uint32_t const members = group ? group->GetMembersCount() : 1;
        uint32_t const mustering = MusteringNotInGroup(master, group);
        if (members + mustering >= kHireRaidMaxCompanions + 1)
        {
            stopped = "the raid is full.";
            finished = true;
            break;
        }

        HireRaidSlot const& slot = job.roster[job.cursor];
        Selection selection;
        selection.classId = slot.classId;
        selection.role = slot.role;
        selection.gearTier = job.tier;
        selection.level = job.level;
        selection.raidSlot = true;
        // The same role-only rule `.bot hire <class> <role>` uses: a druid tank is the bear row, a druid DPS the cat row
        // (DefaultHireSpecIndex); any other slot spends its first talents on one of its role's trees, picked by its guid.
        selection.roleGiven = true;
        selection.specIndex = DefaultHireSpecIndex(slot.classId, slot.role);
        if (!selection.race)
        {
            std::vector<uint8_t> pool;
            for (uint32_t race = 1; race <= 11; ++race)
                if (Player::TeamForRace(static_cast<uint8_t>(race)) == master->GetTeam() &&
                    sObjectMgr->GetPlayerInfo(race, slot.classId) &&
                    TortoiseBots::world::IsForeverPair(static_cast<uint8_t>(race), slot.classId))
                    pool.push_back(static_cast<uint8_t>(race));
            if (pool.empty())
            {
                stopped = "no race of your faction can be a " + std::to_string(slot.classId) + ".";
                finished = true;
                break;
            }
            selection.race = pool[urand(0, static_cast<uint32_t>(pool.size() - 1))];
        }
        selection.gender = static_cast<uint8_t>(urand(0, 1));

        --budget;
        Outcome const one = Hire(master, selection, nullptr);
        if (one.status != Status::Ok)
        {
            stopped = one.message;
            finished = true;
            break;
        }
        ++job.cursor;
        ++job.hired;
        job.fee += one.cost;
        if (slot.role == kHireRoleTank)
            ++job.tanks;
        else if (slot.role == kHireRoleHealer)
            ++job.healers;
        else
            ++job.dps;
    }
    if (job.cursor >= job.roster.size())
        finished = true;
}

} // namespace

RaidOutcome Raid(Player* hirer, std::string_view args)
{
    RaidOutcome out;
    if (!hirer || !hirer->GetSession() || !hirer->IsInWorld())
    {
        out.code = "failed";
        out.message = "You must be in-game to hire companions.";
        return out;
    }
    if (BotMgr::Instance().IsBot(hirer->GetGUID()))
    {
        out.code = "failed";
        out.message = "Only a player can hire companions.";
        return out;
    }

    std::vector<std::string> tokens = HireRaidWords(HireRaidLower(std::string(args)));
    if (tokens.empty())
    {
        out.code = "usage";
        out.message = "Usage: .bot hire raid <preset|composition> [tier] [level=<1-60>], for example .bot hire raid 3t 12h 24d.";
        return out;
    }
    std::vector<HireRaidPreset> presets;
    if (!ParseHireRaidPresets(sPlayerbotAIConfig.hireRaidPresets, presets))
        ParseHireRaidPresets(kHireRaidPresetsDefault, presets);
    if (!ExpandHireRaidPreset(presets, tokens))
    {
        NormalizeRaidPresetAlias(tokens);
        ExpandHireRaidPreset(presets, tokens);
    }

    HireRaidRequest request;
    std::string error;
    if (!ParseHireRaidSpec(tokens, request, error))
    {
        out.code = "usage";
        out.message = error;
        return out;
    }

    HireLevelResult const levelChoice = ResolveHireLevel(hirer->GetLevel(), request.level,
        sPlayerbotAIConfig.hireMaxLevelAboveHirer, IsGm(hirer));
    uint32_t const level = levelChoice.level;

    Group* group = EffectiveGroup(hirer);
    RaidPlanInput in;
    in.request = request;
    if (!ParseHireRaidSpread(sPlayerbotAIConfig.hireRaidSpread, in.spread))
        ParseHireRaidSpread(kHireRaidSpreadDefault, in.spread);
    in.availableClassMask = AvailableClassMask(hirer);
    in.rules.canRole = &ShamanTankAllowed;
    in.rules.defaultRole = &DefaultRoleForClass;
    in.realPlayer = true;
    in.enabled = Enabled();
    in.accountAllowed = hirer->GetSession()->GetSecurity() >=
        static_cast<int>(sPlayerbotAIConfig.hireMinAccountSecurity);
    in.pvpAllowedNow = MayHireForPvpState(sPlayerbotAIConfig.hireAllowPvP, hirer->InBattleground(),
        hirer->InBattlegroundQueue());
    in.hireAnywhere = HireAnywhere();
    for (RaidJob const& job : g_raidJobs)
        if (job.master == hirer->GetGUID())
            in.jobAlreadyRunning = true;
    in.raidsEnabled = BotMgr::Instance().RaidsEnabled();
    in.hirerInFivePlayerInstance = InFivePlayerInstance(hirer) || PartyInFivePlayerInstance(group);
    in.owned = HiredOrMustering(hirer);
    in.maxCompanions = sPlayerbotAIConfig.hireMaxBotsPerPlayer;
    in.groupMembers = group ? group->GetMembersCount() : 1;
    in.mustering = MusteringNotInGroup(hirer, group);
    in.groupIsParty = group && !group->isRaidGroup();
    in.groupIsRaid = group && group->isRaidGroup();
    in.isLeader = group && group->IsLeader(hirer->GetGUID());
    in.tiersEnabled = sPlayerbotAIConfig.hireGearTiersEnabled;
    in.hireLevel = level;
    if (in.tiersEnabled && level == kHireGearHireLevel && request.tier > 0)
        in.highestUnlockedTier = HighestUnlockedTier(hirer);
    in.money = hirer->GetMoney();
    in.fee.cost.baseCopper = sPlayerbotAIConfig.hireBaseCostCopper;
    in.fee.cost.mult2 = sPlayerbotAIConfig.hirePartyMult2;
    in.fee.cost.mult3 = sPlayerbotAIConfig.hirePartyMult3;
    in.fee.cost.mult4 = sPlayerbotAIConfig.hirePartyMult4;
    in.fee.cost.raidFlatCopper = sPlayerbotAIConfig.hireRaidFlatCostCopper;
    for (uint8_t tier = 0; tier <= kHireGearTierMax; ++tier)
        in.fee.tierMult[tier] = sPlayerbotAIConfig.hireGearTierCostMult[tier];
    in.accountSecurity = static_cast<int>(hirer->GetSession()->GetSecurity());
    in.freeMinSecurity = sPlayerbotAIConfig.hireFreeMinSecurity;

    RaidPlan plan = PlanHireRaid(in);
    out.requested = plan.requested;
    out.planned = plan.planned;
    out.planTanks = plan.tanks;
    out.planHealers = plan.healers;
    out.planDps = plan.dps;
    out.tier = plan.tier;
    out.quote = plan.quote;
    out.capped = plan.capped;
    if (plan.verdict != RaidVerdict::Ok)
    {
        out.code = plan.code;
        out.message = plan.message;
        return out;
    }

    if (plan.convertParty)
    {
        group->ConvertToRaid();
        out.convertedToRaid = true;
    }

    RaidJob job;
    job.master = hirer->GetGUID();
    job.roster = plan.roster;
    job.level = static_cast<uint8_t>(level);
    job.tier = plan.tier;
    job.groupGuid = group ? group->GetGUID() : ObjectGuid::Empty;
    job.raidSized = in.groupMembers + in.mustering + plan.planned > 5;
    job.capped = plan.capped;
    job.requested = plan.requested;
    job.planned = plan.planned;
    g_raidJobs.push_back(std::move(job));

    out.accepted = true;
    return out;
}

void UpdateRaid(uint32_t diff)
{
    if (g_raidJobs.empty())
        return;
    g_raidElapsedMs += diff;
    if (g_raidElapsedMs < kRaidStepMs)
        return;
    g_raidElapsedMs = 0;

    uint32_t budget = kRaidHiresPerStep;
    size_t index = 0;
    while (index < g_raidJobs.size() && budget > 0)
    {
        RaidJob& job = g_raidJobs[index];
        bool finished = false;
        std::string stopped;
        StepRaidJob(job, finished, stopped, budget);
        if (finished)
        {
            Player* master = ObjectAccessor::FindConnectedPlayer(job.master);
            if (master && master->GetSession() && master->IsInWorld() && !master->GetSession()->IsBot())
                ReportRaid(master, job, stopped);
            LogAt("tortoisebots", LOG_LEVEL_INFO, "hire raid: {} of {} hired for {} (planned {}, tier {}){}",
                job.hired, job.planned, job.master.ToString(), job.requested, job.tier,
                stopped.empty() ? "" : "; stopped: " + stopped);
            g_raidJobs.erase(g_raidJobs.begin() + static_cast<std::ptrdiff_t>(index));
            continue;   // the next job slid into this index
        }
        ++index;
    }
}

void SendRaidRefusedAddonLine(Player* hirer, RaidOutcome const& out)
{
    if (!hirer || !hirer->GetSession())
        return;
    ChatHandler(hirer->GetSession()).SendSysMessage("TBM:HIRE_RAID|refused|0|" +
        std::to_string(out.planned) + "|0|0|0|" +
        std::to_string(static_cast<uint32>(out.tier)) + "|0|" + ProtocolSafe(out.message));
}

} // namespace hire
} // namespace TortoiseBots

#else

// Without the engine no raid is hired; the contract's declarations exist only for the slice build.

#endif
