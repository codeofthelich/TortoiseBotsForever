// The `.bot` entry: PlayerScript::OnCommand claims the word `bot` before the core's lookup and RBAC check (D-1), Dispatch reads the
// caller and answers. Rounds R1-R3 serve `help`, `who` (+ `roster`, `list`), `add`, `logout` (+ `remove`), `follow`, `stay`, `attack`,
// `flee`, `summon` and `stats`; the pure rule (tiers, ownership, login cap, summon cooldown, the encoded-text decode) is
// TbPlayerAuthPure.h and is tested standalone by forever/tools/test_player_auth.cpp.
#include "runtime/ClaimLifecycle.h"
#include "behavior/PlayerConvenience.h"
#include "host/player/TbPlayerCmd.h"
#include "host/player/TbChoiceCmd.h"
#include "host/player/TbPlayerAuthPure.h"
#include "host/player/TbPlayerCommander.h"
#include "host/player/TbPlayerCommanderPure.h"
#include "host/player/TbPlayerGotoPure.h"
#include "host/player/TbPlayerGotoRefund.h"
#include "host/player/TbPlayerOps.h"
#include "host/player/TbPlayerReviveRulePure.h"
#include "host/player/TbPlayerRolePure.h"
#include "host/hire/TbHireTiersPure.h"
#include "host/TbSummonPartyPure.h"
#include "host/player/TbUpkeep.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "host/TbEngineBrain.h"
#include "host/TbPerfGuard.h"
#include "host/TbHostAltBots.h"
#include "host/TbH3.h"
#include "host/TbH4.h"
#include "host/TbHostQuestOffer.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/cmd/TbPlace.h"
#include "host/run/TbRunHooks.h"

#include "CharacterCache.h"
#include "BattlenetAccountMgr.h"
#include "Chat.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "DB2Stores.h"
#include "Define.h"
#include "GitRevision.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "MapManager.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "RBAC.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "Util.h"
#include "World.h"
#include "WorldSession.h"
#include "host/TbAddonInfo.h"
#include "host/TbArmory.h"
#include "host/TbTalents.h"
#include "host/TbHostAhBot.h"
#include "host/TbText.h"
#include "host/TbHostRaidChat.h"
#include "host/TbTextPure.h"
#include "host/TbOrdersApi.h"
#include "host/TbHostLfgFill.h"
#include "host/TbAutogear.h"
#include "host/chat/TbChatIn.h"
#include "host/hire/TbHire.h"
#include "host/hire/TbHireProvision.h"
#include "host/hire/TbHireProvisionPure.h"
#include "host/player/TbPlayerChatVerbsPure.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/BotActivityLease.h"
#include "runtime/HireLifecycle.h"

#include <map>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace player
{
// Who the caller is as an owner: the Battle.net account of the caller's own session. A game account is one of its own when the
// login DB says so (Battlenet::AccountMgr::GetIdByGameAccount, the core's own read, no module query), memoised only inside this
// one scope (one `.bot` line), never kept across lines: a `.bnetaccount link`/`unlink` takes effect for the next line (fail
// closed: bnet 0 or an unlinked account owns nothing). Answers about a logged-in bot never ask the login DB: its own Battle.net
// account is cached by the bot manager at its login (BotMgr::OwnerBnetOf), so the two session ids are compared (OwnsBnet).
struct OwnerScope
{
    std::uint32_t bnet = 0;
    bool Owns(std::uint32_t gameAccount) const
    {
        if (!bnet || !gameAccount)
            return false;
        auto it = memo.find(gameAccount);
        if (it == memo.end())
            it = memo.emplace(gameAccount, Battlenet::AccountMgr::GetIdByGameAccount(gameAccount)).first;
        return it->second == bnet;
    }
private:
    mutable std::unordered_map<std::uint32_t, std::uint32_t> memo;   // game account -> its Battle.net account now, this line only
};

BotFacts FactsOf(Player* requester, Player* bot, OwnerScope const& scope);   // fills the pure rule's facts; defined below

bool OwnsGameAccount(OwnerScope const& scope, std::uint32_t gameAccount)
{
    return scope.Owns(gameAccount);
}

// D-6: one line per answer, the module's name first, then the verb (and the bot, once a verb names one). Never an account id or name.
namespace
{
std::vector<std::string>* s_replySink = nullptr;   // set while an addon verb runs; world thread only, never kept
}

void Say(Player* player, std::string const& line)
{
    if (s_replySink)
    {
        s_replySink->push_back(line);
        return;
    }
    if (!player || !player->GetSession())
        return;
    ChatHandler handler(player->GetSession());
    handler.SendSysMessage(line);
}

void Refuse(Player* player, std::string const& verb, char const* code, std::string const& text)
{
    Say(player, "TortoiseBots: " + verb + ": refused " + code + ": " + text);
}

void SetReplySink(std::vector<std::string>* sink)
{
    s_replySink = sink;
}

bool CaptureReply(std::string const& line)
{
    if (!s_replySink)
        return false;
    s_replySink->push_back(line);
    return true;
}

namespace
{
bool s_commands = true;
bool s_revive = true;            // TortoiseBots.Player.Revive: whether players may `.bot revive` (a GM always may)
bool s_reviveTestMode = false;   // TortoiseBots.Player.ReviveTestMode: lifts the caller-side rules for a non-GM caller
[[maybe_unused]] std::uint32_t s_maxBots = 4;   // TortoiseBots.Player.MaxBots: the owned-login cap of round 2's `add`
// AiPlayerbot.OwnedBotSummonCooldown (the legacy key, wired by round 3): the per-bot wait between `.bot summon`s, read the way the legacy
// config reads it (default 300 s, capped at 3600; 0 = no wait). The other OwnedBotSummon* keys stay unread (spec D-8, D-13).
std::uint32_t s_summonCooldown = 300;

// The caller's Battle.net account is the one its session logged in with (the core's own identity of the player). `freshLink`
// asks the login DB whether the caller's own game account is still one of that Battle.net account's now; the revive and summon
// verbs pass false so they never block the world thread on it (they only judge logged-in bots, whose own Battle.net account
// their session carries, see FactsOf).
OwnerScope ScopeOf(Player const* player, bool freshLink = true)
{
    OwnerScope scope;
    WorldSession* session = player ? player->GetSession() : nullptr;
    if (!session)
        return scope;
    scope.bnet = session->GetBattlenetAccountId();
    // The session keeps its login Battle.net id after a live unlink or move of its own game account: that id is the caller's
    // only while the caller's game account is still one of its game accounts now, else the caller owns nothing.
    if (freshLink && !scope.Owns(session->GetAccountId()))
        return OwnerScope{};
    return scope;
}

std::string Lower(std::string_view word)
{
    std::string out;
    out.reserve(word.size());
    for (char c : word)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string_view FirstWord(std::string_view text)
{
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    std::size_t const begin = i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    return text.substr(begin, i - begin);
}

std::string_view AfterFirstWord(std::string_view text)
{
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        ++i;
    return text.substr(i);
}

std::string ClassName(uint8 classId)
{
    ChrClassesEntry const* entry = sChrClassesStore.LookupEntry(classId);
    if (entry && entry->Name[LOCALE_enUS])
        return entry->Name[LOCALE_enUS];
    return "class " + std::to_string(classId);
}

// The movement the bot was last told to keep: a free bot stands to its own business, a bot told to stay stays, every other bot follows
// its master. The order log is the engine's (h3::LastOrder); round 1 has no order verb yet, so this is `follow` and `free` only.
std::string MoveWord(ObjectGuid guid)
{
    if (BotMgr::Instance().IsFreeBot(guid))
        return "free";
    if (h3::LastOrder(guid).verb == "stay")
        return "stay";
    return "follow";
}

// The brain the bot runs now (a spike bot has none).
std::string BrainWord(ObjectGuid guid)
{
    bool away = false, blocked = false, hasBrain = false;
    std::uint32_t awaySeconds = 0;
    std::string blockedWhy;
    if (!BotMgr::Instance().FollowStatus(guid, away, awaySeconds, blocked, blockedWhy, hasBrain))
        return "spike";
    return hasBrain ? "engine" : "spike";
}

// Who sees a bot in `who`: the same four faces D-4 lets order it, without the GM widening (that is `who all`) and without the run
// refusal (a run hides nothing, it only refuses orders).
bool Visible(Caller const& caller, BotFacts const& bot)
{
    if (caller.account != 0 && bot.account != 0 && caller.account == bot.account)
        return true;
    if (bot.master != 0 && bot.master == caller.guid)
        return true;
    if (bot.commandedByCaller)
        return true;
    if (bot.groupLeader != 0 && bot.groupLeader == caller.guid && !bot.leaderIsBot)
        return true;
    return false;
}

bool HandleHelp(Player* player, Caller const& caller)
{
    Say(player, "TortoiseBots: help: .bot help - this list");
    Say(player, "TortoiseBots: help: .bot who [all] - the bots you may order, one line each");
    Say(player, "TortoiseBots: help: .bot armory [botName] - spec, hit and defense progress and the equipped slots of your bots");
    if (caller.gm)
    {
        Say(player, "TortoiseBots: help: .bot who all - every bot in the world (GameMasters)");
        Say(player, "TortoiseBots: help: .bot ah status|reload|empty|update - the auction-house seller (GameMasters)");
    }
    Say(player, "TortoiseBots: help: .bot follow <bot> [member] - follow a member or your target");
    Say(player, "TortoiseBots: help: .bot stay <bot> - stand where it is");
    Say(player, "TortoiseBots: help: .bot attack <bot> - attack your selected target");
    Say(player, "TortoiseBots: help: .bot flee <bot> - run from the fight");
    Say(player, "TortoiseBots: help: .bot action <intent> - TB's party orders (attack, pull, stance, engage, sell, repair, rest, use, trade, ...)");
    Say(player, "TortoiseBots: help: .bot raid status|tankface|douse - raid tactics for your bots");
    Say(player, "TortoiseBots: help: .bot guard <bot> - hold the spot it stands on");
    Say(player, "TortoiseBots: help: .bot place <shape> [gap] [here|target|cursor|tank|at:x,y] [who...] - put your bots in a shape and keep them there");
    Say(player, "TortoiseBots: help: .bot rally [here|clear] - set or clear the point a fall back runs to");
    Say(player, "TortoiseBots: help: .bot fallback - every bot drops its target and forms up at the rally point");
    Say(player, "TortoiseBots: help: .bot resume - end a fall back or a placement: back to follow");
    Say(player, "TortoiseBots: help: .bot free <bot> - let it move on its own");
    Say(player, "TortoiseBots: help: .bot interrupt <bot> - it interrupts your selected caster");
    Say(player, "TortoiseBots: help: .bot pullback - the tank opens from range and returns to you");
    Say(player, "TortoiseBots: help: .bot repair | .bot sell | .bot rest (also drink, eat) - the camp chores at a nearby vendor");
    Say(player, "TortoiseBots: help: .bot formation [bot] <default|melee|queue|chaos|circle|line|shield|arrow|near|far> (or <word> [bot]) - party formation");
    Say(player, "TortoiseBots: help: .bot strategy <+/-/~>name[,name...] [@tank|@heal|@dps|@melee|@ranged|bot] | reset - the bot's strategies");
    Say(player, "TortoiseBots: help: .bot use [bot] - the nearest usable object is used for you");
    Say(player, "TortoiseBots: help: .bot trade [bot] - open a trade window with the bot");
    Say(player, "TortoiseBots: help: .bot stats - your bot fleet in one line");
    Say(player, "TortoiseBots: help: .bot stats <bot> - its level, class, health, mana, money, zone and movement");
    Say(player, "TortoiseBots: help: .bot status <bot> - its lifecycle, AI, movement, focus mark and master");
    Say(player, "TortoiseBots: help: .bot lease [status] - the activity lease each online bot holds");
    Say(player, "TortoiseBots: help: .bot command <bot> <words> - hand the words to that bot as if you whispered them");
    Say(player, "TortoiseBots: help: .bot cc <mark> [bot] | .bot cc clear [bot] - the crowd-control mark on your target");
    Say(player, "TortoiseBots: help: .bot ready <bot> - that bot runs its readiness check");
    Say(player, "TortoiseBots: help: .bot loot [on|off] - the corpse-looting toggle (a bare word flips it)");
    Say(player, "TortoiseBots: help: .bot focus <bot|party> <mark|clear|status> - the raid mark a bot attacks first");
    Say(player, "TortoiseBots: help: .bot release [bot] | .bot corpse run [bot] | .bot learn [bot] - release, run back, train");
    Say(player, "TortoiseBots: help: .bot version - module version and credits");
    Say(player, "TortoiseBots: help: .bot features - the server's player-facing switches");
    Say(player, "TortoiseBots: help: .bot offers on|off|status - bots on your quest target may offer you a group (off stops them, until the server restarts)");
    Say(player, "TortoiseBots: help: .bot language auto|en|status - bot whispers in your client's language or in English (until the server restarts)");
    Say(player, "TortoiseBots: help: .bot raidchat off|on|status - stop or restore the bots' party/raid mechanic calls for you (until the server restarts)");
    Say(player, "TortoiseBots: help: .bot summon <bot> - bring your own bot or your hire to your side (a short per-bot wait; not in a battleground)");
    Say(player, "TortoiseBots: help: .bot invite <bot> - your own bot or a guild bot you control joins your party");
    Say(player, "TortoiseBots: help: .bot revive <bot|all> [here] - raise a dead bot of yours with full health and mana (out of combat; a short per-bot wait)");
    Say(player, "TortoiseBots: help: .bot goto <bot> - travel to one of your own bots (the server's switch, wait and fee apply)");
    // Every player may add and log out its own characters (D-7), so the owner rows are shown to all: a new owner owns no bot yet.
    Say(player, "TortoiseBots: help: .bot add <name> - log one of your own characters in as a bot (it joins your party; an alt that plays on its own is taken back)");
    Say(player, "TortoiseBots: help: .bot logout <bot> - log your bot out");
    Say(player, "TortoiseBots: help: .bot alts - your alts playing on their own, and what they did since your last logout");
    Say(player, "TortoiseBots: help: .bot role <self|bot> <tank|healer|dps|clear|spec> - the combat role and spec (the kit and gear follow)");
    Say(player, "TortoiseBots: help: .bot talents <bot> [reset] - spend the bot's free talent points, or reset and re-spend its build");
    Say(player, "TortoiseBots: help: .bot maintenance <bot> - refresh your bot's kit and repair (when enabled)");
    Say(player, "TortoiseBots: help: .bot regear <bot|all> - re-roll a companion's gear (varied companion gear; needs the switch)");
    Say(player, "TortoiseBots: help: .bot totem <bot|party|raid> <earth|fire|water|air> <totem|auto|none> | set <earth>,<fire>,<water>,<air> | mode <auto|prepull|manual> | status - a shaman's totems, until logout");
    Say(player, "TortoiseBots: help: .bot behavior <bot|party|raid> <loot|aoe|autocc|savemana|boost|threat|potions|mimic|spread|hold|noblink|offheal|offdps> <on|off> | status - behaviour toggles, until logout");
    Say(player, "TortoiseBots: help: .bot blessing <bot|party|raid> <warrior|paladin|hunter|rogue|priest|shaman|mage|warlock|druid> <might|wisdom|kings|salvation|sanctuary|light|auto> | player <name> <blessing|auto> | status - a paladin's blessing orders, until logout");
    Say(player, "TortoiseBots: help: .bot choice <bot|party|raid> <aura|aspect|curse|poison_mh|poison_oh|sting|pet> <value|auto> | status - the ordered buff, poison or demon, until logout");
    Say(player, "TortoiseBots: help: .bot service <bot> [portal <spellId> | conjure <food|water|healthstone>] - what a bot can conjure or portal");
    Say(player, "TortoiseBots: help: .bot hire <class> [race] [male/female] [tank/healer/dps|spec] [tier] [level=<n>] - hire a companion (recruiter unless HireAnywhere)");
    Say(player, "TortoiseBots: help: .bot hire raid <preset|composition> [tier] [level=<n>] - hire a whole raid (needs HireAnywhere; presets zg, aq20, onyxia, mc, bwl, aq40, naxx)");
    Say(player, "TortoiseBots: help: .bot lfg join <dungeon id> <tank|healer|dps> | status | leave - the dungeon fill for your own character; bot crews advertise in LookingForGroup (whisper inv)");
    if (cmdr::SurfaceOn())
    {
        Say(player, "TortoiseBots: help: .bot commander bind party [<LeadBot>] - command every bot of your party; the lead is the one that can tank, or the one you name");
        Say(player, "TortoiseBots: help: .bot commander bind <LeadBot> [<Bot> ...] [inparty] - command your own bots from outside their party, or from inside it");
        Say(player, "TortoiseBots: help: .bot commander unbind - release them; they keep you as master and hold where they stand");
        Say(player, "TortoiseBots: help: .bot commander status - the group you command");
        Say(player, "TortoiseBots: help: .bot commander view on|off - the bots' perception feed (who they see and the fight's threat)");
        Say(player, "TortoiseBots: help: .bot cmd <order> [arguments] - order the group you command (tokens and cursor are for .tb)");
        Say(player, "TortoiseBots: help: .bot cmd orders: " + cmdr::PlayerCmdVerbList());
        Say(player, "TortoiseBots: help: .bot run start [<plan>] [from step <N> | from leg <leg>] [lead=player [tank <Bot>]] - lead the group you command through a dungeon plan");
        Say(player, "TortoiseBots: help: .bot run pause|resume|stop [reason]|status|events [since=<seq>] - pause, go on, end or read the run");
    }
    return true;
}

// `.bot hire raid ...`: the command answers a refusal (and the add-on's refused line) at once, or the accepted
// plan's quote; the queued job sends the `Hired N ...` summary and the add-on frame when it ends.
bool HandleHireRaid(Player* player, std::string_view args)
{
    hire::RaidOutcome const out = hire::Raid(player, args);
    if (!out.accepted)
    {
        Refuse(player, "hire", out.code.empty() ? "failed" : out.code.c_str(), out.message);
        hire::SendRaidRefusedAddonLine(player, out);
        return true;
    }
    // Forever names (issue #1071): tier 7 has no Forever name, so TierLabel says which tier it clamps to.
    std::string line = "TortoiseBots: hire raid: hiring " + std::to_string(out.planned) + " companions: " +
        std::to_string(out.planTanks) + " tank / " + std::to_string(out.planHealers) + " healer / " +
        std::to_string(out.planDps) + " dps, " + TortoiseBots::hire::TierLabel(out.tier);
    line += ", total fee " + std::to_string(out.quote) + " copper.";
    if (out.capped)
        line += " Capped by AiPlayerbot.HireMaxBotsPerPlayer or the free raid seats.";
    if (out.convertedToRaid)
        line += " Your party became a raid.";
    line += " They arrive over the next few seconds; a summary follows.";
    Say(player, line);
    return true;
}

// `.bot hire <class> [race] [gender] [role|spec] [tier] [level=<n>]`: the fast path. Without
// AiPlayerbot.HireAnywhere the provisioner refuses it with the recruiter hint.
char const* HireStatusWord(hire::Status status)
{
    switch (status)
    {
        case hire::Status::Ok: return "ok";
        case hire::Status::Disabled: return "disabled";
        case hire::Status::NoPermission: return "no-permission";
        case hire::Status::RecruiterRequired: return "recruiter-required";
        case hire::Status::InvalidChoice: return "bad-choice";
        case hire::Status::GroupFull: return "group-full";
        case hire::Status::CapReached: return "cap";
        case hire::Status::Poor: return "poor";
        case hire::Status::TierLocked: return "tier-locked";
        default: return "failed";
    }
}

bool HandleHire(Player* player, std::string_view tail)
{
    if (Lower(FirstWord(tail)) == "raid")
        return HandleHireRaid(player, AfterFirstWord(tail));
    hire::HireCommandParse const parse = hire::ParseHireCommand(tail, player->GetLevel(), hire::ShamanTankEnabled());
    if (!parse.ok)
    {
        Refuse(player, "hire", parse.errorCode.c_str(), parse.message);
        return true;
    }
    hire::Selection selection;
    selection.classId = parse.classId;
    selection.race = hire::ResolveHireRace(parse.race, player->GetTeam() == ALLIANCE);
    selection.gender = parse.gender;
    selection.role = parse.role;
    selection.roleGiven = parse.roleWordGiven;
    selection.specIndex = parse.specIndex;
    selection.gearTier = parse.gearTier;
    selection.level = parse.requestedLevel > 255 ? 255 : static_cast<uint8>(parse.requestedLevel);
    if (!selection.race)
    {
        // The hirer's faction's races that can be the class, as the core's own player info says.
        std::vector<uint8> pool;
        for (uint8 race : TortoiseBots::world::kForeverRaces)
            if (Player::TeamForRace(race) == player->GetTeam() &&
                sObjectMgr->GetPlayerInfo(race, selection.classId) &&
                TortoiseBots::world::IsForeverPair(race, selection.classId))
                pool.push_back(race);
        if (pool.empty())
        {
            Refuse(player, "hire", "bad-choice", "No race of your faction can be that class.");
            return true;
        }
        selection.race = pool[urand(0, static_cast<uint32>(pool.size() - 1))];
    }
    if (!parse.genderGiven)
        selection.gender = static_cast<uint8>(urand(0, 1));

    hire::Outcome const outcome = hire::Hire(player, selection, nullptr);
    if (outcome.status == hire::Status::Ok)
    {
        Say(player, "TortoiseBots: hire " + outcome.botName + ": ok tier " + std::to_string(outcome.gearTier) +
            ", fee " + std::to_string(outcome.cost) + " copper");
        // The note names what the companion actually got: tier 6 only when the provisioning clamped to it (issue #1071).
        if (selection.gearTier > TortoiseBots::hire::kTierMax)
        {
            if (outcome.gearTier == TortoiseBots::hire::kTierMax)
                Say(player, "TortoiseBots: hire: tier 7 is not on Forever, so this companion has tier 6 (Naxxramas).");
            else
                Say(player, "TortoiseBots: hire: tier 7 is not on Forever, and gear tiers apply only at level 60 with tiers on, so this companion has Standard gear.");
        }
    }
    else
        Refuse(player, "hire", HireStatusWord(outcome.status), outcome.message);
    return true;
}

bool HandleWho(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string const argument = Lower(tail);
    bool all = false;
    if (!argument.empty())
    {
        if (argument != "all")
        {
            Refuse(player, "who", "usage", ".bot who [all]");
            return true;
        }
        all = caller.gm;   // the widening is a GM's; a player's `all` names no more than `who` does
    }

    std::vector<Player*> bots;
    for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
    {
        Player* bot = ObjectAccessor::FindPlayer(guid);
        if (!bot || !bot->IsInWorld())
            continue;
        if (!all && !Visible(caller, FactsOf(player, bot, scope)))
            continue;
        bots.push_back(bot);
    }
    std::sort(bots.begin(), bots.end(), [](Player* left, Player* right) { return left->GetName() < right->GetName(); });

    Say(player, "TortoiseBots: who: " + std::to_string(bots.size()) + " bot(s)");
    for (Player* bot : bots)
    {
        ObjectGuid const guid = bot->GetGUID();
        Say(player, "TortoiseBots: who: " + bot->GetName() + " level " + std::to_string(bot->GetLevel()) + " " +
                        ClassName(bot->GetClass()) + " map " + std::to_string(bot->GetMapId()) + " " + MoveWord(guid) + " " +
                        BrainWord(guid));
    }
    return true;
}
}

bool ResolveCharacter(std::string_view name, CharacterCacheEntry const*& entry, std::string& code)
{
    std::string normalized(name);
    normalizePlayerName(normalized);
    if (normalized.empty())
    {
        code = "not-found";
        return false;
    }
    entry = sCharacterCache->GetCharacterCacheByName(normalized);
    if (!entry)
    {
        code = "not-found";
        return false;
    }
    return true;
}

bool ResolveBot(std::string_view name, Player*& bot, std::string& code)
{
    CharacterCacheEntry const* entry = nullptr;
    if (!ResolveCharacter(name, entry, code))
        return false;
    bot = ObjectAccessor::FindConnectedPlayer(entry->Guid);
    if (!bot || !bot->IsInWorld())
    {
        code = "not-found";
        return false;
    }
    if (!BotMgr::Instance().IsBot(bot->GetGUID()))
    {
        code = "not-a-bot";
        return false;
    }
    return true;
}

bool HandleAdd(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "add", "usage", ".bot add <name>");
        return true;
    }
    CharacterCacheEntry const* entry = nullptr;
    std::string code;
    if (!ResolveCharacter(name, entry, code))
    {
        Refuse(player, "add", code.c_str(), "no such character");
        return true;
    }
    ObjectGuid const guid = entry->Guid;
    Player* online = ObjectAccessor::FindConnectedPlayer(guid);
    bool const takeBack = online && BotMgr::Instance().IsBot(guid) && tbhost::altbots::IsAutonomous(guid);
    if (online && !takeBack)
    {
        Refuse(player, "add", "already-online", "that character is already in the world");
        return true;
    }
    if (Group* group = player->GetGroup(); group && group->GetLeaderGUID() != player->GetGUID())
    {
        Refuse(player, "add", "not-leader", "you are in a group led by someone else");
        return true;
    }
    if (takeBack)
    {
        // An owned alt playing on its own comes back as a companion without a relog (TB TakeBack).
        std::string const error = tbhost::altbots::TakeBack(player, online, caller.gm);
        if (!error.empty())
        {
            Refuse(player, "add", "takeback-refused", error);
            return true;
        }
        Say(player, "TortoiseBots: add " + entry->Name + ": ok taken back into your party");
        return true;
    }
    std::uint32_t const gameAccount = entry->AccountId;
    std::uint32_t const characterBnet = scope.bnet && scope.Owns(gameAccount) ? scope.bnet : 0;
    std::uint32_t const ownedOnline = BotMgr::Instance().OwnedBotsOf(player->GetSession() ? player->GetSession()->GetBattlenetAccountId() : 0);
    if (!MayLoginOwned(caller.account, characterBnet, caller.gm, ownedOnline, s_maxBots, code))
    {
        if (code == "too-many")
            Refuse(player, "add", "too-many", "the owned-bot cap is reached");
        else
            Refuse(player, "add", code.c_str(), "that character is not yours");
        return true;
    }
    // A cap above the party's four may fill a raid (the raid feature still gates it): the fifth owned bot converts the party
    // instead of being refused, and the host caps the raid at 40 members.
    bool const allowRaid = OwnedLoginMayRaid(s_maxBots, BotMgr::Instance().RaidsEnabled());
    std::string const error = BotMgr::Instance().Login(guid, player->GetGUID(), false, false, true, false, allowRaid);
    if (!error.empty())
    {
        Refuse(player, "add", "login-refused", error);
        return true;
    }
    Say(player, "TortoiseBots: add " + entry->Name + ": ok queued for login; it joins your party");
    return true;
}

bool HandleAlts(Player* player)
{
    if (!player || !player->GetSession())
        return true;
    auto const lines = tbhost::altbots::AwayLines(player->GetSession()->GetBattlenetAccountId());
    if (lines.empty())
    {
        Say(player, "TortoiseBots: alts: no alt of yours is playing on its own.");
        return true;
    }
    for (auto const& line : lines)
        Say(player, line.second);
    return true;
}

bool HandleLogout(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "logout", "usage", ".bot logout <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "logout", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, Tier::Owner);
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "logout", CodeOf(verdict), "you may not log that bot out");
        return true;
    }
    // A hire is not a bot that may be parked: logging it out ends the hire and deletes its character,
    // and no fee is returned (the fee is for the hire that ran).
    if (HireLifecycle::Instance().IsHired(bot->GetGUID()))
    {
        HireLifecycle::Instance().DismissNow(bot->GetGUID(), "dismissed by its owner");
        Say(player, "TortoiseBots: logout " + bot->GetName() + ": ok dismissed the hire (its character is deleted, no fee is returned)");
        return true;
    }
    if (!BotMgr::Instance().Logout(bot->GetGUID(), "logged out by its owner"))
    {
        Refuse(player, "logout", "not-found", "that bot is not logged in");
        return true;
    }
    Say(player, "TortoiseBots: logout " + bot->GetName() + ": ok logged out");
    return true;
}

bool HandleOrderVerb(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view verb, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, std::string(verb), "usage", ".bot " + std::string(verb) + " <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, std::string(verb), code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, Tier::Tactical);
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, std::string(verb), CodeOf(verdict), "you may not order that bot");
        return true;
    }
    h3::OrderSpec spec;
    spec.verb = std::string(verb);
    if (verb == "follow")
    {
        spec.arg = std::string(AfterFirstWord(tail));
    }
    else if (verb == "attack")
    {
        Unit* selected = player->GetSelectedUnit();
        if (!selected)
        {
            Refuse(player, "attack", "no-selection", "select a target first");
            return true;
        }
        spec.unit = selected->GetGUID();
    }
    std::string queueCode;
    std::string detail;
    std::uint32_t seq = 0;
    if (!h3::QueueOrder(bot, spec, queueCode, detail, seq))
    {
        Refuse(player, std::string(verb), queueCode.c_str(), detail);
        return true;
    }
    Say(player, "TortoiseBots: " + std::string(verb) + " " + bot->GetName() + ": ok order " + std::to_string(seq));
    return true;
}

// Piece E upkeep (ticket #137): TB's `.bot maintenance` for owned bots. The
// owner tier is the pure rule (TierOf("maintenance") is Owner: the caller
// owns the bot or is a GameMaster); pool bots, the disabled flag and dead
// bots are the pure upkeep checklist. The work itself is upkeep::Run.
bool HandleMaintenance(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "maintenance", "usage", ".bot maintenance <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "maintenance", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, TierOf("maintenance"));
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "maintenance", CodeOf(verdict), "you may not maintain that bot");
        return true;
    }
    upkeep::Input in;
    in.enabled = upkeep::IsEnabled();
    in.poolBot = BotMgr::Instance().IsPoolBot(bot->GetGUID());
    in.alive = bot->IsAlive();
    upkeep::Refusal const refusal = upkeep::Decide(in);
    if (refusal != upkeep::Refusal::None)
    {
        char const* text = "";
        if (refusal == upkeep::Refusal::Pool)
            text = "pool bots keep progressing organically";
        else if (refusal == upkeep::Refusal::Disabled)
            text = "owned-bot maintenance is disabled (AiPlayerbot.OwnedBotMaintenanceEnabled = 0)";
        else
            text = "that bot must be alive";
        Refuse(player, "maintenance", upkeep::CodeOf(refusal), text);
        return true;
    }
    upkeep::Summary summary;
    if (!upkeep::Run(bot, summary))
    {
        Refuse(player, "maintenance", "failed", "maintenance did not run");
        return true;
    }
    Say(player, "TortoiseBots: maintenance " + bot->GetName() + ": ok " + upkeep::Describe(summary));
    return true;
}

namespace
{
char const* RoleBitName(RoleBit role)
{
    switch (role)
    {
        case RoleBit::Tank:   return "tank";
        case RoleBit::Healer: return "healer";
        case RoleBit::Dps:    return "dps";
        default:              return "none";
    }
}
}

// `.bot role <self|bot> <tank|healer|dps|clear|spec>`: the word rule is host/player/TbPlayerRolePure.h; the stored role, the
// forced spec tab and the kit rebuild are the GameMaster path's own write (h3::ApplyRoleSpec). `self` is the caller's character:
// it has no bot kit, so the role is only stored for the sessions that will play it.
bool HandleRoleVerb(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const targetWord = FirstWord(tail);
    std::string_view const wordText = FirstWord(AfterFirstWord(tail));
    if (targetWord.empty() || wordText.empty())
    {
        Refuse(player, "role", "usage", ".bot role <self|bot> <tank|healer|dps|clear|spec>");
        return true;
    }

    Player* bot = nullptr;
    bool const self = Lower(targetWord) == "self" || (player && Lower(targetWord) == Lower(player->GetName()));
    if (self)
        bot = player;
    else
    {
        std::string code;
        if (!ResolveBot(targetWord, bot, code))
        {
            Refuse(player, "role", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
            return true;
        }
        Verdict const verdict = DecideOwnerOrHirer(caller, FactsOf(player, bot, scope));
        if (verdict != Verdict::Allowed)
        {
            Refuse(player, "role", CodeOf(verdict), "you may not set that bot's role");
            return true;
        }
    }
    if (!bot)
    {
        Refuse(player, "role", "not-found", "there is no such character");
        return true;
    }

    RoleWord const parsed = ParseRoleWord(unsigned(bot->GetClass()), wordText);
    if (!parsed.ok)
    {
        if (parsed.error == RoleWordError::NoSuchSpec)
            Refuse(player, "role", "no-spec", bot->GetName() + " has no " + Lower(wordText) + " spec");
        else
            Refuse(player, "role", "bad-role", "tank, healer, dps, clear or a class spec word such as holy, bear or shadow");
        return true;
    }

    if (RoleSpecWordRefused(self, parsed.isSpec, h3::RoleHeldByFeature(bot)))
    {
        Refuse(player, "role", "temporary-role", bot->GetName() + " is in a dungeon run, or a group fill or the dungeon finder holds its role: try the spec again after that ends");
        return true;
    }

    h3::RoleSpecWrite write;
    write.roleSet = true;
    write.role = static_cast<uint8>(parsed.role);
    write.lasting = true;
    // The last `.bot role` word owns the spec: a bare role (or clear) drops the tab an earlier spec word set, so the
    // role's own tree applies again instead of being shadowed by it.
    write.specTab = parsed.isSpec ? parsed.specTab : std::int8_t(-1);
    bool engineNow = false;
    std::string code, detail;
    if (!h3::ApplyRoleSpec(bot, write, engineNow, code, detail))
    {
        Refuse(player, "role", code.c_str(), detail);
        return true;
    }

    std::string answer;
    if (parsed.clear)
        answer = "cleared";
    else if (parsed.isSpec)
        answer = std::string(slice::spec::SpecTabName(unsigned(bot->GetClass()), parsed.specTab)) + " (" + RoleBitName(parsed.role) + ")";
    else
        answer = RoleBitName(parsed.role);
    if (!engineNow && !self && parsed.isSpec)
        answer += ", stored for its next engine tick";
    Say(player, "TortoiseBots: role " + bot->GetName() + ": ok " + answer);
    return true;
}

// `.bot talents <bot> [reset]`, the player face of the whisper `talents`: spend the bot's free talent points along its build,
// or with `reset` clear the spent points and re-spend the whole build (a respec). The build table and the trait writes are
// host/TbTalents.cpp, shared with `.tb talents` and the whisper word.
bool HandleTalentsVerb(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "talents", "usage", ".bot talents <bot> [reset]");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "talents", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    Verdict const verdict = DecideOwnerOrHirer(caller, FactsOf(player, bot, scope));
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "talents", CodeOf(verdict), "you may not change that bot's talents");
        return true;
    }

    std::string const option = Lower(FirstWord(AfterFirstWord(tail)));
    bool reset = false;
    if (!option.empty())
    {
        if (option == "reset" || option == "respec")
            reset = true;
        else
        {
            Refuse(player, "talents", "usage", ".bot talents <bot> [reset]");
            return true;
        }
    }
    if (bot->GetLevel() < 10)
    {
        Refuse(player, "talents", "no-talents", bot->GetName() + " has no talent points before level 10");
        return true;
    }

    talents::TalentsReport const report = talents::Apply(bot, reset);
    if (reset && !report.respecced)
    {
        Refuse(player, "talents", "respec-failed", "the build could not re-spend a point; the old build was kept");
        return true;
    }
    if (report.tab < 0 && report.spent == 0 && report.free == 0)
    {
        Refuse(player, "talents", "no-build", bot->GetName() + " has no active talent build");
        return true;
    }
    Say(player, "TortoiseBots: talents " + bot->GetName() + ": ok " + talents::Describe(bot, report));
    return true;
}

namespace
{
// D-8: when each caller last summoned each bot (#842: keyed by the caller too, SummonStampCaller, so one player's summon never spends
// another's wait), in this process only (world thread only: a chat opcode is PROCESS_THREADUNSAFE). A restart forgets the waits, which
// is right for a courtesy cooldown.
std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t>& SummonStamps()
{
    static std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> stamps;
    return stamps;
}

// The stamp of one caller and bot, 0 = never summoned (no entry is created by a read).
std::uint64_t SummonStampOf(Caller const& caller, std::uint64_t guid)
{
    auto const it = SummonStamps().find({ SummonStampCaller(caller), guid });
    return it == SummonStamps().end() ? 0 : it->second;
}

void StampSummon(Caller const& caller, std::uint64_t guid, std::uint64_t nowMs)
{
    SummonStamps()[{ SummonStampCaller(caller), guid }] = nowMs;
}

// D-8: the shared teleport's own refusal, read back out of its reply record (status=refused, code=, msg=; grammar v2 encodes every
// value, hence the decode). Its wording is the only copy: the player line repeats it instead of restating the rules.
void TeleportRefusal(h3::Rec const& rec, std::string& code, std::string& text)
{
    for (auto const& pair : rec.Pairs())
    {
        if (pair.first == "code")
            code = EncDecode(pair.second);
        else if (pair.first == "msg")
            text = EncDecode(pair.second);
    }
    if (code.empty())
        code = "teleport-refused";
    if (text.empty())
        text = "the teleport did not start";
}
}

// An owned or guild bot already in the world joins the caller's party, the caller leading; a sixth member makes a raid when
// raids are on. The bot's old party is left first, as an invite and its accept would.
bool HandleInvite(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "invite", "usage", ".bot invite <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "invite", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    Verdict const verdict = DecideOwnerOrHirer(caller, FactsOf(player, bot, scope));
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "invite", CodeOf(verdict), "you may not invite that bot");
        return true;
    }
    if (player->GetGroup() && bot->GetGroup() == player->GetGroup())
    {
        Say(player, "TortoiseBots: invite " + bot->GetName() + ": ok already in your party");
        return true;
    }
    if (bot->GetGroup())
        BotMgr::Instance().Ungroup(bot->GetGUID());
    std::string const error = BotMgr::Instance().GroupWith(bot->GetGUID(), player->GetGUID(), BotMgr::Instance().RaidsEnabled());
    if (!error.empty())
    {
        Refuse(player, "invite", "refused", error);
        return true;
    }
    Say(player, "TortoiseBots: invite " + bot->GetName() + ": ok joined your party");
    return true;
}

// D-8: an owner (or a GM) brings one bot to its own side through the one teleport path `.tb tele` uses; the per-bot cooldown is
// stamped only when that teleport started. All map, instance, combat and death rules are TeleportBotNextTo's (see TbH4.cpp).
bool HandleSummon(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "summon", "usage", ".bot summon <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "summon", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    // D-4: owner or GM, a hired companion's recorded hirer, a guild bot's controller, or (#842) a world pool bot nobody owns in the
    // caller's own party (in a raid: the caller's own subgroup); a running dungeon run refuses everyone. Another player's alt or hire is
    // never reached through the party. An owned bot or a hire needs no place in the caller's party or raid, and no current master
    // binding (BotMgr::Ungroup clears the binding of a bot its owner still owns).
    Group* const callerGroup = player->GetGroup();
    bool const inCallersParty = InCallersOwnParty(callerGroup && bot->GetGroup() == callerGroup,
        callerGroup && callerGroup->isRaidGroup(), callerGroup && callerGroup->SameSubGroup(player, bot));
    SummonRight const right = DecideSummon(caller, facts, inCallersParty);
    if (right.verdict != Verdict::Allowed)
    {
        Refuse(player, "summon", CodeOf(right.verdict), "you may not summon that bot");
        return true;
    }
    if (player->InBattleground() || (player->GetMap() && player->GetMap()->IsBattlegroundOrArena()) || bot->InBattleground() ||
        (bot->GetMap() && bot->GetMap()->IsBattlegroundOrArena()))
    {
        Refuse(player, "summon", "in-battleground", "a battleground is not a place to summon to or from");
        return true;
    }
#if !defined(TORTOISEBOTS_SLICE1) || !TORTOISEBOTS_SLICE1
    if (!bot->IsAlive())
    {
        Refuse(player, "summon", "dead", "that bot is dead; raise it first with `.bot revive <bot>`");
        return true;
    }
#endif
    // The destination must hold still: the shared teleport refuses its own cases (combat, dead, instances), not these two.
    if (player->IsBeingTeleported())
    {
        Refuse(player, "summon", "teleporting", "you are being teleported; summon when you land");
        return true;
    }
    if (player->IsInFlight())
    {
        Refuse(player, "summon", "in-flight", "you ride a taxi; summon when you land");
        return true;
    }
    std::uint32_t left = 0;
    // A 64-bit monotonic clock: the core's getMSTime() is 32 bits and wraps after 49.7 days, and a stamp taken just before the wrap
    // would read as "just stamped" until a restart. steady_clock never wraps and never goes back; a restart forgets the stamps anyway.
    std::uint64_t const nowMs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (SummonCooldownLeft(nowMs, SummonStampOf(caller, bot->GetGUID().GetCounter()), s_summonCooldown, caller.gm, left))
    {
        Refuse(player, "summon", "on-cooldown", "you summoned that bot moments ago; try again in " + std::to_string(left) + " s");
        return true;
    }
    // Into an instance the bot must be in the caller's party and that party must own the copy (Player::CheckInstanceValidity,
    // TeleportBotNextTo's not-in-group). The party change is the shared teleport's (`joinDestParty`): a bot in no party joins the
    // caller's party, bound to the caller, after every check and just before the teleport, and a copy no party owns is claimed for it
    // once the teleport started (h4::PlanSummonParty, TbSummonPartyPure.h). The rule, with the bot's entry into the copy, is asked here
    // first, so every refusal it knows (another party, a foreign copy, a full party, the instance's entry rules) comes before the summon
    // service touches the bot, a raise included.
    if (h4::SummonPartyPlan const plan = h4::PlanSummonParty(h4::SummonPartyFactsOf(bot, player)); plan.Refused())
    {
        Refuse(player, "summon", plan.code.c_str(), plan.text);
        return true;
    }
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // The one summon service (host/TbHostSummon.cpp): the donor condition dials decide combat, death, revive and repair; the
    // ownership, battleground, caller and wait rules above stay this command's. The wait is stamped here, once, so the service's
    // own per-bot stamp stays for the group-accept route.
    TortoiseBots::SummonConditions dials;
    dials.allowInCombat = sPlayerbotAIConfig.ownedBotSummonAllowInCombat;
    dials.allowMasterDead = sPlayerbotAIConfig.ownedBotSummonAllowMasterDead;
    dials.allowBotDead = sPlayerbotAIConfig.ownedBotSummonAllowBotDead;
    dials.revive = sPlayerbotAIConfig.ownedBotSummonRevive;
    dials.repair = sPlayerbotAIConfig.ownedBotSummonRepair;
    // #842: the owner dials follow the caller's own rights (a party member summoning a world bot nobody owns raises nothing, pulls
    // nothing out of a fight and repairs nothing).
    TortoiseBots::SummonConditions const conditions = TortoiseBots::SummonDialsFor(dials, right.ownRights);
    TortoiseBots::PlayerConvenience::SummonOutcome const outcome =
        TortoiseBots::PlayerConvenience::Instance().RequestGroupSummon(player, bot, conditions, /*requireMaster*/ false,
            /*joinDestParty*/ true);
    if (!outcome.started)
    {
        Refuse(player, "summon", outcome.code.c_str(),
            outcome.text.empty() ? std::string("the summon did not start") : outcome.text);
        return true;
    }
#else
    h3::Rec rec("summon");
    // No revive for players (D-8); `joinDestParty`: the instance party change, made only by a teleport that starts (#842).
    bool const started = h4::TeleportBotNextTo(bot, player, false, rec, nullptr, false, false, false, /*joinDestParty*/ true).started;
    if (!started)
    {
        std::string refusal, text;
        TeleportRefusal(rec, refusal, text);
        Refuse(player, "summon", refusal.c_str(), text);
        return true;
    }
#endif
    StampSummon(caller, bot->GetGUID().GetCounter(), nowMs);   // D-8: stamped only by a summon that started
    Say(player, "TortoiseBots: summon " + bot->GetName() + ": ok started; it arrives next to you");
    return true;
}

// The live facts of one raise (TbPlayerReviveRulePure.h): the bot's body and its map, the caller's side, and the realm rule.
ReviveFacts ReviveFactsOf(Player* player, Player* bot)
{
    ReviveFacts facts;
    facts.botAlive = bot->IsAlive();
    Map* const botMap = bot->GetMap();
    facts.botInBattleground = bot->InBattleground() || (botMap && botMap->IsBattlegroundOrArena());
    facts.botTeleporting = bot->IsBeingTeleported();
    facts.callerAlive = player->IsAlive();
    facts.callerInCombat = player->IsInCombat();
    facts.botInCombat = bot->IsInCombat();
    facts.hardcoreRealm = sWorld->getBoolConfig(CONFIG_CLASSIC_HARDCORE);
    return facts;
}

// The destination rules `revive ... here` shares with `.bot summon`, for the caller as the landing side. True = refused, with the
// code and text set; the raise happens only after every one of them passed, so a refused `here` raises nothing. Ownership was
// already answered for the raise itself and is not asked again: a bot needs no master binding to be brought over.
bool HereDestinationRefused(Player* player, Player* bot, Caller const& caller, ReviveFacts const& live, std::uint64_t nowMs,
                            std::string& code, std::string& text)
{
    if (!player->IsAlive())
    {
        code = "requester-dead";
        text = "you are dead; you must be alive to bring a bot here";
        return true;
    }
    if (player->InBattleground() || (player->GetMap() && player->GetMap()->IsBattlegroundOrArena()) || live.botInBattleground)
    {
        code = "in-battleground";
        text = "a battleground is not a place to summon to or from";
        return true;
    }
    if (player->IsBeingTeleported())
    {
        code = "teleporting";
        text = "you are being teleported; bring it over when you land";
        return true;
    }
    if (player->IsInFlight())
    {
        code = "in-flight";
        text = "you ride a taxi; bring it over when you land";
        return true;
    }
    std::uint32_t left = 0;
    if (SummonCooldownLeft(nowMs, SummonStampOf(caller, bot->GetGUID().GetCounter()), s_summonCooldown, caller.gm, left))
    {
        code = "on-cooldown";
        text = "you summoned that bot moments ago; try again in " + std::to_string(left) + " s";
        return true;
    }
    return false;
}

char const* ReviveText(ReviveRefusal refusal)
{
    switch (refusal)
    {
        case ReviveRefusal::Off:            return "revive is off on this server";
        case ReviveRefusal::NotDead:        return "nothing to raise";
        case ReviveRefusal::Hardcore:       return "death is permanent on this realm";
        case ReviveRefusal::InBattleground: return "a battleground is no place to raise a bot";
        case ReviveRefusal::Teleporting:    return "that bot is being teleported; try again when it lands";
        case ReviveRefusal::RequesterDead:  return "you are dead; you must be alive to revive";
        case ReviveRefusal::InCombat:       return "revive is out of combat for both of you";
        case ReviveRefusal::None:           break;
    }
    return "";
}

namespace
{
// The body is converted where it lies. A released ghost can stand on another map than its corpse (a graveyard row on another
// map, Player::RepopAtGraveyard), and Player::SpawnCorpseBones and Player::GetCorpse only ask the map the bot stands on now. One
// map id can hold several copies (a split-by-faction pair, every instance of a dungeon) and the stored corpse location carries no
// instance id, so every loaded copy is asked; the corpse's object and its saved row then go together. A copy that is gone (an
// unloaded instance) keeps neither, and a corpse on the standing map is SpawnCorpseBones's own.
void ClearCorpse(Player* bot)
{
    Map* const standingMap = bot->GetMap();
    ObjectGuid const guid = bot->GetGUID();
    bool convertedElsewhere = false;
    if (standingMap && bot->HasCorpse() && !standingMap->GetCorpseByPlayer(guid))
    {
        std::uint32_t const corpseMapId = bot->GetCorpseLocation().GetMapId();
        sMapMgr->DoForAllMapsWithMapId(corpseMapId, [&](Map* map)
        {
            if (!convertedElsewhere && map != standingMap && map->GetCorpseByPlayer(guid))
            {
                map->ConvertCorpseToBones(guid);
                convertedElsewhere = true;
            }
        });
    }
    bot->SpawnCorpseBones(false);
    // The raise is saved here, once, whatever the body's state: SpawnCorpseBones's own save runs only when it converted the body
    // on the standing map, and a raise with no body at the stored location (killed but not yet released, or the body's map copy
    // gone) would otherwise wait for the next autosave and could come back dead after a restart.
    bot->SaveToDB();
}

// The per-bot revive wait, in the shape and lifetime of the summon stamps: per bot guid, in this process only (world thread only),
// and a restart forgets it. A raise that the core leaves dead stamps nothing.
std::unordered_map<std::uint64_t, std::uint64_t>& ReviveStamps()
{
    static std::unordered_map<std::uint64_t, std::uint64_t> stamps;
    return stamps;
}

std::uint64_t ReviveStampOf(std::uint64_t guid)
{
    auto const it = ReviveStamps().find(guid);
    return it == ReviveStamps().end() ? 0 : it->second;
}
}

// `.bot revive <bot|all> [here]`: raise a dead bot of yours (or a hire's hirer, or any bot for a GM), or every dead bot of yours,
// where its body or ghost stands, with full health and mana at once and no resurrection sickness. `here` then brings it over
// through the one teleport path; a raise that stays is still a success and the line says what was not done.
bool HandleRevive(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    ReviveArgs const args = ParseReviveArgs(tail);
    if (!args.error.empty())
    {
        Refuse(player, "revive", "usage", ".bot revive <bot|all> [here]");
        return true;
    }
    if (!caller.gm && !s_revive)
    {
        Refuse(player, "revive", "revive-off", "revive is off on this server");
        return true;
    }

    struct ReviveTarget
    {
        Player* bot;
        BotFacts facts;   // read once, in the sweep; the loop judges the same bot with the same facts
    };
    std::vector<ReviveTarget> bots;
    if (args.all)
    {
        // Every online dead bot this caller may raise (`ReviveAllCandidate`): its own bots, its hires, and for a GM the bots bound
        // to it. The master binding alone would miss an owned bot whose binding was cleared (BotMgr::Ungroup). The living are
        // dropped before their facts are read: `FactsOf` asks the login database once per game account (the session's own copy)
        // and the alive majority never needs an answer. A GM reads no account at all: an empty scope answers the facts the
        // sweep and the raise actually use (the bot, its run, its binding).
        for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
        {
            Player* bot = BotMgr::Instance().FindBot(guid);   // null for a bot still loading or off the world
            if (!bot || bot->IsAlive())
                continue;
            bool const boundToCaller = BotMgr::Instance().MasterOf(guid) == player->GetGUID();
            BotFacts const facts = caller.gm ? FactsOf(player, bot, OwnerScope{}) : FactsOf(player, bot, scope);
            if (ReviveAllCandidate(caller, facts, boundToCaller))
                bots.push_back({bot, facts});
        }
        std::sort(bots.begin(), bots.end(), [](ReviveTarget const& left, ReviveTarget const& right) { return left.bot->GetName() < right.bot->GetName(); });
        if (bots.size() > 40)
            bots.resize(40);
        if (bots.empty())
        {
            Refuse(player, "revive", "no-dead-bots", "none of your bots is dead");
            return true;
        }
    }
    else
    {
        Player* bot = nullptr;
        std::string code;
        if (!ResolveBot(args.target, bot, code))
        {
            Refuse(player, "revive", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
            return true;
        }
        bots.push_back({bot, FactsOf(player, bot, scope)});
    }

    ReviveSettings const settings{s_revive, s_reviveTestMode};
    std::uint64_t const nowMs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    std::uint32_t raised = 0, refused = 0;
    std::vector<std::string> rows;
    std::string singleCode, singleText, singleNote;
    for (ReviveTarget const& target : bots)
    {
        Player* bot = target.bot;
        BotFacts const& facts = target.facts;
        std::string code, text, note;
        ReviveFacts const live = ReviveFactsOf(player, bot);
        Verdict const verdict = DecideOwnerOrHirer(caller, facts);
        ReviveRefusal const refusal = DecideRevive(caller.gm, live, settings);
        std::uint32_t waitLeft = 0;
        if (verdict != Verdict::Allowed)
        {
            code = CodeOf(verdict);
            text = "you may not revive that bot";
        }
        else if (refusal != ReviveRefusal::None)
        {
            code = ReviveCodeOf(refusal);
            text = ReviveText(refusal);
        }
        else if (!caller.gm && !s_reviveTestMode &&
                 SummonCooldownLeft(nowMs, ReviveStampOf(bot->GetGUID().GetCounter()), s_summonCooldown, caller.gm, waitLeft))
        {
            code = "on-cooldown";
            text = "that bot was raised moments ago; try again in " + std::to_string(waitLeft) + " s";
        }
        else if (args.here && HereDestinationRefused(player, bot, caller, live, nowMs, code, text))
        {
            // A refused destination raises nothing: every `here` rule ran before any state changed.
        }
        else
        {
            bot->ResurrectPlayer(1.0f, false);
            if (!bot->IsAlive())
            {
                code = "other";
                text = "the core left the bot dead";
            }
            else
            {
                // Only a raise that happened clears the body: a core refusal (a realm rule) leaves the corpse for its map's
                // own cleanup.
                ClearCorpse(bot);
                ReviveStamps()[bot->GetGUID().GetCounter()] = nowMs;
                BotMgr::Instance().MarkPractice(bot->GetGUID());
                TC_LOG_INFO("tortoisebots", "PRACTICE: `.bot revive` raised {} for {}", bot->GetName(), player->GetName());
                if (args.here)
                {
                    h3::Rec rec("teleport");
                    if (h4::TeleportBotNextTo(bot, player, false, rec, nullptr, false, false, /*movePet*/ true))
                    {
                        StampSummon(caller, bot->GetGUID().GetCounter(), nowMs);   // a `here` is a summon: no chaining
                        note = "; it arrives next to you";
                    }
                    else
                    {
                        std::string why, reason;
                        TeleportRefusal(rec, why, reason);
                        note = "; not brought: " + why + ": " + reason;
                    }
                }
            }
        }

        if (code.empty())
        {
            ++raised;
            if (args.all)
                rows.push_back("TortoiseBots: revive-row " + bot->GetName() + ": ok raised" + note);
            else
                singleNote = note;
        }
        else
        {
            ++refused;
            if (args.all)
                rows.push_back("TortoiseBots: revive-row " + bot->GetName() + ": refused " + code);
            else
            {
                singleCode = code;
                singleText = text;
            }
        }
    }

    if (args.all)
    {
        if (raised >= 1)
            Say(player, "TortoiseBots: revive: ok " + std::to_string(raised) + " raised, " + std::to_string(refused) + " refused");
        else
            Refuse(player, "revive", "none-raised", std::to_string(refused) + " refused; see the lines below");
        for (std::string const& row : rows)
            Say(player, row);
    }
    else if (singleCode.empty())
        Say(player, "TortoiseBots: revive " + bots.front().bot->GetName() + ": ok raised with full health and mana" + singleNote);
    else
        Refuse(player, "revive", singleCode.c_str(), singleText);
    return true;
}

namespace
{
// The started trips and the waits are settled from a save as well, and the core saves from its map threads: with more than one map
// thread two saves can be inside these two maps at the same time. One mutex makes every access whole; the player calls that follow a
// settlement (money, chat, mail) stay outside it.
std::mutex& GotoLock()
{
    static std::mutex lock;
    return lock;
}

// AiPlayerbot.PlayerGotoOwnBotCooldown: when each caller last travelled, per character guid, in this process only (guarded by
// GotoLock). A restart forgets the waits, which is right for a courtesy cooldown.
std::unordered_map<std::uint64_t, std::uint64_t>& GotoStamps()
{
    static std::unordered_map<std::uint64_t, std::uint64_t> stamps;
    return stamps;
}

// The monotonic millisecond clock the waits are stamped with (64-bit, no getMSTime wrap).
std::uint64_t NowMs()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// One started trip: the pure record, the fee already taken when it started, whether the destination's map admitted the caller, and
// the words its settlement replies use.
struct PendingGoto
{
    GotoTrip trip;
    ObjectGuid caller;
    std::uint32_t paidCopper = 0;
    bool admitted = false;
    std::string botName;
};

// The started trips, per caller guid counter, in this process only (guarded by GotoLock).
std::unordered_map<std::uint64_t, PendingGoto>& GotoTrips()
{
    static std::unordered_map<std::uint64_t, PendingGoto> trips;
    return trips;
}

// The wait left for one caller, 0 = ready: the stamps are written by a settlement on a map thread too.
std::uint32_t GotoCooldownLeft(std::uint64_t guid, std::uint64_t nowMs, std::uint32_t cooldownS, bool gm)
{
    std::lock_guard lock(GotoLock());
    auto const it = GotoStamps().find(guid);
    std::uint32_t left = 0;
    SummonCooldownLeft(nowMs, it == GotoStamps().end() ? 0 : it->second, cooldownS, gm, left);
    return left;
}

bool GotoTripPending(std::uint64_t guid)
{
    std::lock_guard lock(GotoLock());
    return GotoTrips().count(guid) != 0;
}

// The map-entry record: the core adds the caller to the destination map and instance through the worldport answer, then may move
// them again before the character is written (a raid's pending bind repops a logging-out caller at the graveyard). The arrival is
// therefore recorded here, once, and a later save reads the record instead of the caller's map.
void RecordGotoAdmission(Player* player)
{
    TortoiseBots::perfguard::ScopedWork perfWork("entry", "map-changed", "goto");
    std::uint32_t const mapId = player->GetMapId();
    std::uint32_t const instanceId = player->GetInstanceId();
    std::lock_guard lock(GotoLock());
    auto const it = GotoTrips().find(player->GetGUID().GetCounter());
    if (it == GotoTrips().end() || it->second.admitted)
        return;
    if (it->second.trip.pending && it->second.trip.mapId == mapId && it->second.trip.instanceId == instanceId)
        it->second.admitted = true;
}

// One trip claimed under the lock, ready for its player calls.
struct ClaimedGoto
{
    bool settled = false;
    TripOutcome outcome = TripOutcome::None;
    std::uint32_t paidCopper = 0;
    std::string botName;
};

// Claims the caller's trip: decides its outcome from the recorded admission and the caller's live state, erases the record and
// stamps the wait on an arrival. Holding the lock here rather than around the settlement is what keeps the maps whole while a
// player call (money, chat, mail) runs.
ClaimedGoto ClaimGotoTrip(Player* player, bool landed)
{
    std::uint64_t const guid = player->GetGUID().GetCounter();
    bool const travelling = landed ? false : (player->IsBeingTeleported() || !player->IsInWorld());
    std::uint32_t const mapId = player->GetMapId();
    std::uint32_t const instanceId = player->GetInstanceId();
    ClaimedGoto claimed;
    std::lock_guard lock(GotoLock());
    auto const it = GotoTrips().find(guid);
    if (it == GotoTrips().end())
        return claimed;
    TripOutcome const outcome = SettleGotoTrip(it->second.trip, it->second.admitted, travelling, mapId, instanceId);
    if (outcome == TripOutcome::Waiting)
        return claimed;
    claimed.settled = true;
    claimed.outcome = outcome;
    claimed.paidCopper = it->second.paidCopper;
    claimed.botName = it->second.botName;
    GotoTrips().erase(it);
    if (outcome == TripOutcome::Arrived)
        GotoStamps()[guid] = NowMs();
    return claimed;
}

// Returns the exact fee taken at the start, once. Player::ModifyMoney refuses a credit that would pass the money cap and changes
// nothing then, so a purse that cannot take the fee today gets it by mail instead of losing it; which of the three things happened is
// the pure rule's answer (RefundRoute), so the reply and the test describe the code that runs.
TripRefund ReturnGotoFee(Player* player, TripOutcome outcome, std::uint32_t paidCopper)
{
    std::uint32_t const copper = TripRefundCopper(outcome, paidCopper);
    if (!copper)
        return TripRefund::Nothing;
    // No client error on a refused credit: the mail and the reply already say what happened to the fee.
    bool const credited = player->ModifyMoney(static_cast<int64>(copper), false);
    TripRefund const refund = RefundRoute(outcome, paidCopper, credited);
    if (refund == TripRefund::Mailed)
        MailGotoRefund(player, copper);
    return refund;
}

// Ends one started trip: a landing on the destination map and instance keeps the fee taken at the start and stamps the wait, a
// landing anywhere else (the core sent the caller to its bind) returns exactly that fee. `landed` is the save reading: SaveToDB
// writes the teleport destination for a same-map trip still waiting for its client answer, so the caller is saved on the destination
// the trip gave them. Returns true when the record was settled and erased.
bool SettleGotoTripFor(Player* player, bool landed, bool announce)
{
    ClaimedGoto const claimed = ClaimGotoTrip(player, landed);
    if (!claimed.settled)
        return false;
    if (claimed.outcome == TripOutcome::Arrived)
    {
        if (announce)
            Say(player, "TortoiseBots: goto " + claimed.botName + ": ok arrived");
        return true;
    }
    TripRefund const refund = ReturnGotoFee(player, claimed.outcome, claimed.paidCopper);
    if (announce)
        Refuse(player, "goto", "arrival-refused", TripRefundText(refund));
    return true;
}

// Settles every started trip, once per world tick: the landing and the refusal are both read here, and nothing runs while no trip is
// in the air. The record is never written off on a guess: the fee it holds is kept only by a landing on the destination and returned
// by a landing elsewhere; a save that ends the session settles it before the character is written.
void SettleGotoTrips()
{
    std::vector<ObjectGuid> callers;
    {
        std::lock_guard lock(GotoLock());
        callers.reserve(GotoTrips().size());
        for (auto const& entry : GotoTrips())
            callers.push_back(entry.second.caller);
    }
    for (ObjectGuid const& caller : callers)
    {
        // FindConnectedPlayer still returns a player whose far teleport is in the air (out of the world); a player that is gone
        // altogether means the trip died with the session, and only a save could have written its fee.
        Player* player = ObjectAccessor::FindConnectedPlayer(caller);
        if (!player)
        {
            std::lock_guard lock(GotoLock());
            GotoTrips().erase(caller.GetCounter());
            continue;
        }
        SettleGotoTripFor(player, false, true);
    }
}

// A trip cannot outlive the session it belongs to. The logout save settles it first; this drops only the record a save-less logout
// would leave behind, whose fee was never written either.
void ForgetGotoTrip(ObjectGuid caller)
{
    std::lock_guard lock(GotoLock());
    GotoTrips().erase(caller.GetCounter());
}
}

// `.bot goto <bot>`: the caller travels to one of its own bots. Source and destination are the reverse of `.bot summon`,
// so every map, instance, party and core entry rule stays TeleportBotNextTo's. Who may go to which bot, the switch, the caller's
// own state, the battleground rule, the wait and the fee are the pure rule's (TbPlayerGotoPure.h).
bool HandleGoto(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        Refuse(player, "goto", "usage", ".bot goto <bot>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "goto", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    std::uint64_t const nowMs = NowMs();
    GotoFacts in;
    in.ownership = Decide(caller, facts, Tier::Owner);   // the same owner rule `.bot summon` uses (and its run refusal)
    // A hire stands on a module hire account, so the account test alone never sees it as the hirer's. The hire's durable record
    // is the authority, never the runtime master binding: a stranger's group invite adopts a bot as its master (AcceptInvitationAction),
    // while the recorded hirer never changes.
    ObjectGuid const hireMaster = HireLifecycle::Instance().GetMaster(bot->GetGUID());
    in.hiredByCaller = !hireMaster.IsEmpty() && hireMaster.GetCounter() == caller.guid;
    in.enabled = sPlayerbotAIConfig.playerGotoOwnBot;
    in.inCombat = player->IsInCombat();
    in.dead = !player->IsAlive();
    in.inFlight = player->IsInFlight();
    in.teleporting = player->IsBeingTeleported();
    in.tripPending = GotoTripPending(player->GetGUID().GetCounter());
    // A battleground instance id is not the whole rule: a character placed on a battleground map without one (a GM's teleport) is
    // there too, which is what `.bot summon` and `.bot revive ... here` test.
    in.playerInBattleground = player->InBattleground() || (player->GetMap() && player->GetMap()->IsBattlegroundOrArena());
    in.botInBattleground = bot->InBattleground() || (bot->GetMap() && bot->GetMap()->IsBattlegroundOrArena());
    in.cooldownLeftS = GotoCooldownLeft(player->GetGUID().GetCounter(), nowMs, sPlayerbotAIConfig.playerGotoOwnBotCooldown, caller.gm);
    in.costCopper = caller.gm ? 0 : sPlayerbotAIConfig.playerGotoOwnBotCostCopper;
    in.money = player->GetMoney();
    GotoRefusal const refusal = DecideGoto(in);
    if (refusal != GotoRefusal::None)
    {
        Refuse(player, "goto", CodeOf(refusal), TextOf(refusal, in));
        return true;
    }
    // The fee is taken before the teleport starts, from the balance the rule above already saw: a later balance change can never
    // make the landing collect less than the fee the player was told. A refused start gives it straight back.
    std::uint32_t const fee = in.costCopper;
    if (fee)
        player->ModifyMoney(-static_cast<int64>(fee));
    h3::Rec rec("goto");
    bool const started = h4::TeleportBotNextTo(player, bot, false, rec).started;
    if (!started)
    {
        if (fee)
            player->ModifyMoney(static_cast<int64>(fee));
        std::string refusal, text;
        TeleportRefusal(rec, refusal, text);
        Refuse(player, "goto", refusal.c_str(), text);
        return true;
    }
    // A far teleport answers started before the client has loaded the map, and the worldport answer can still refuse the instance and
    // land the caller at its bind. The record holds the destination and the fee already taken; the tick that sees the caller land
    // keeps it on the destination map and instance and returns it anywhere else, and a save settles the record before the character
    // is written.
    TeleportLocation const& dest = player->GetTeleportDest();
    PendingGoto pending;
    pending.trip.pending = true;
    pending.trip.mapId = dest.Location.GetMapId();
    pending.trip.instanceId = dest.InstanceId ? *dest.InstanceId : 0;
    pending.caller = player->GetGUID();
    pending.paidCopper = fee;
    pending.botName = bot->GetName();
    {
        std::lock_guard lock(GotoLock());
        GotoTrips()[player->GetGUID().GetCounter()] = pending;
    }
    std::string cost = fee ? "; it cost " + CopperText(fee) + ", returned if the destination refuses you" : std::string();
    Say(player, "TortoiseBots: goto " + bot->GetName() + ": ok started" + cost);
    return true;
}

// TB's `.bot version` / `.bot about` / `.bot credits` (commands/Info.cpp HandleVersion): the build id, the
// addon version line and the author notice NOTICE.md requires.
bool HandleVersion(Player* player)
{
    Say(player, "TortoiseBots: version: forever-port (core " + std::string(GitRevision::GetFullVersion()) + ")");
    Say(player, "TBM:VERSION|forever-port");
    Say(player, "TortoiseBots: version: by Sagiroth - https://gitlab.com/tortoisebots/TortoiseBots (AGPL-3.0 or GPL-2.0+, source available)");
    return true;
}

// TB's `.bot features` (commands/Info.cpp HandleFeatures): the same switches the addon's Info window reads.
bool HandleFeatures(Player* player)
{
    for (std::string const& line : addoninfo::FeaturesChatLines())
        Say(player, line);
    return true;
}

// #42: `.bot offers on|off|status`, the Battle.net account's opt-out from the pool's quest-group offers. The set lives in
// the host service's RAM (kept across logouts and Stop) until the server restarts.
bool HandleOffers(Player* player, std::string_view tail)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    WorldSession* session = player->GetSession();
    std::uint32_t const bnet = session ? session->GetBattlenetAccountId() : 0;
    if (!bnet)
    {
        Refuse(player, "offers", "no-account", "no Battle.net account on this session");
        return true;
    }
    std::string const word = Lower(FirstWord(tail));
    if (word == "off")
    {
        tbhost::quest_offer::SetOptOut(bnet, true);
        Say(player, "TortoiseBots: offers: off (no bot will offer you a group until you type .bot offers on)");
    }
    else if (word == "on")
    {
        tbhost::quest_offer::SetOptOut(bnet, false);
        Say(player, "TortoiseBots: offers: on");
    }
    else if (word.empty() || word == "status")
    {
        Say(player, "TortoiseBots: offers: " + std::string(tbhost::quest_offer::OptedOut(bnet) ? "off" : "on") +
                        " feature=" + (BotMgr::Instance().GetQuestOfferConfig().enabled ? "on" : "off"));
    }
    else
        Refuse(player, "offers", "usage", ".bot offers on|off|status");
    return true;
#else
    (void)tail;
    Refuse(player, "offers", "engine-not-built", "the engine is not built in (TORTOISEBOTS_SLICE1 is off)");
    return true;
#endif
}

// `.bot raidchat off|on|status`, the account's opt-out from the bots' party/raid mechanic calls. The set lives
// in the host service's RAM until the server restarts, like `.bot language`; a group keeps hearing the calls while a
// real player in it has not opted out.
bool HandleRaidChat(Player* player, std::string_view tail)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    WorldSession* const session = player ? player->GetSession() : nullptr;
    std::uint32_t const bnet = session ? session->GetBattlenetAccountId() : 0;
    if (!bnet)
    {
        static constexpr char const* kNoBnetCode = "no-account";
        static constexpr char const* kNoBnetText = "no Battle.net session";
        Refuse(player, "raidchat", kNoBnetCode, kNoBnetText);
        return true;
    }
    if (!FirstWord(AfterFirstWord(tail)).empty())
    {
        Refuse(player, "raidchat", "usage", ".bot raidchat off|on|status");
        return true;
    }
    std::string const mode = Lower(FirstWord(tail));
    if (mode == "off")
    {
        raidchat::SetOptOut(bnet, true);
        Say(player, "TortoiseBots: raidchat: off (no bot call lines in your groups until you type .bot raidchat on)");
        return true;
    }
    if (mode == "on")
    {
        raidchat::SetOptOut(bnet, false);
        Say(player, "TortoiseBots: raidchat: on");
        return true;
    }
    if (mode.empty() || mode == "status")
    {
        Say(player, "TortoiseBots: raidchat: " + std::string(raidchat::OptedOut(bnet) ? "off" : "on") +
            " feature=" + (raidchat::Enabled() ? "on" : "off"));
        return true;
    }
    Refuse(player, "raidchat", "usage", ".bot raidchat off|on|status");
    return true;
#else
    (void)tail;
    Refuse(player, "raidchat", "engine-not-built", "the engine is not built in (TORTOISEBOTS_SLICE1 is off)");
    return true;
#endif
}

bool HandleLanguage(Player* player, std::string_view tail)
{
    WorldSession* const session = player ? player->GetSession() : nullptr;
    std::uint32_t const bnet = session ? session->GetBattlenetAccountId() : 0;
    if (!bnet)
    {
        static constexpr char const* kNoBnetCode = "no-account";
        static constexpr char const* kNoBnetText = "no Battle.net session";
        Refuse(player, "language", kNoBnetCode, kNoBnetText);
        return true;
    }
    if (!FirstWord(AfterFirstWord(tail)).empty())
    {
        Refuse(player, "language", "usage", ".bot language auto|en|status");
        return true;
    }
    std::string const mode = Lower(FirstWord(tail));
    if (mode == "en")
    {
        tbtext::SetEnglish(bnet, true);
        Say(player, "TortoiseBots: language: en (bot whispers in English until you type .bot language auto)");
        return true;
    }
    if (mode == "auto")
    {
        tbtext::SetEnglish(bnet, false);
        std::string const tag = tbtext::LocaleTag(static_cast<uint8_t>(session->GetSessionDbLocaleIndex()));
        Say(player, "TortoiseBots: language: auto " + tag);
        return true;
    }
    if (mode.empty() || mode == "status")
    {
        std::string const current = tbtext::English(bnet) ? "en" : "auto";
        std::string const tag = tbtext::LocaleTag(static_cast<uint8_t>(session->GetSessionDbLocaleIndex()));
        std::string const feat = tbtext::Enabled() ? "on" : "off";
        Say(player, "TortoiseBots: language: " + current + " client=" + tag + " feature=" + feat);
        return true;
    }
    Refuse(player, "language", "usage", ".bot language auto|en|status");
    return true;
}

// D-9: one line built from the bot's own objects on the world thread (no engine tick, no `stats` whisper onto another channel):
// level, class, health %, mana %, money in g/s/c, the zone id and name, alive/dead, and the movement it was last told to keep.
bool HandleStats(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    std::string_view const name = FirstWord(tail);
    if (name.empty())
    {
        // TB's `.bot stats`: one line about the fleet the caller may see. TBF has no random bots, so
        // the owned and engine counts replace TB's random and AI counts.
        std::uint32_t online = 0, owned = 0, engines = 0;
        for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
        {
            Player* fleetBot = ObjectAccessor::FindPlayer(guid);
            if (!fleetBot || !fleetBot->IsInWorld())
                continue;
            BotFacts const facts = FactsOf(player, fleetBot, scope);
            if (!caller.gm && !Visible(caller, facts))
                continue;
            ++online;
            owned += facts.account != 0 ? 1 : 0;
            engines += BrainWord(guid) == "engine" ? 1 : 0;
        }
        Say(player, "TortoiseBots: stats: " + std::to_string(online) + " bot(s) online, " + std::to_string(owned) +
                        " owned by you, " + std::to_string(engines) + " with an engine");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(name, bot, code))
    {
        Refuse(player, "stats", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, Tier::Tactical);   // D-4: the tactical faces read a bot's line
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "stats", CodeOf(verdict), "you may not read that bot");
        return true;
    }
    std::uint64_t const money = bot->GetMoney();
    std::uint32_t const zoneId = bot->GetZoneId();
    std::string zone = "zone " + std::to_string(zoneId);
    if (AreaTableEntry const* area = sAreaTableStore.LookupEntry(zoneId))
    {
        char const* areaName = area->AreaName[LOCALE_enUS];
        if (areaName && *areaName)
            zone += " " + std::string(areaName);
        else if (area->ZoneName && *area->ZoneName)
            zone += " " + std::string(area->ZoneName);
    }
    std::string const hp = std::to_string(std::lround(bot->GetHealthPct()));
    std::string const mana = std::to_string(std::lround(bot->GetPowerPct(POWER_MANA)));
    std::string const coins = std::to_string(money / 10000) + "g " + std::to_string((money % 10000) / 100) + "s " +
                              std::to_string(money % 100) + "c";
    Say(player, "TortoiseBots: stats " + bot->GetName() + ": ok level " + std::to_string(bot->GetLevel()) + " " +
                    ClassName(bot->GetClass()) + ", " + hp + "% hp" + ", " + mana + "% mana" + ", " + coins + ", " + zone +
                    ", " + (bot->IsAlive() ? "alive" : "dead") + ", " + MoveWord(bot->GetGUID()));
    return true;
}

// TB's lifecycle word for a host bot, read from BotMgr's own session table: the world, a far teleport between maps, or a
// session that is loading or leaving.
std::string LifecycleWord(ObjectGuid guid)
{
    if (!BotMgr::Instance().IsBot(guid))
        return "not a bot";
    Player* snapshot = BotMgr::Instance().SnapshotBot(guid);
    if (!snapshot)
        return "not in world";
    return snapshot->IsInWorld() ? "in world" : "teleporting";
}

// `.bot command <bot> <words>`: TB's whisper proxy. The named bot is resolved with the order tier, then the words enter the
// bot's chat inbox through the same admission rule a real whisper passes, so the bot answers as if whispered. A line that
// rule drops is refused here with its own code instead of disappearing.
bool HandleCommandProxy(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    playercmd::ForwardRequest const request = playercmd::ParseForward(tail);
    if (!request.ok)
    {
        Refuse(player, "command", "usage", "Usage: .bot command <bot> <words>");
        return true;
    }
    Player* bot = nullptr;
    std::string code;
    if (!ResolveBot(request.bot, bot, code))
    {
        Refuse(player, "command", code.c_str(), code == "not-found" ? "no such online bot" : "that character is not a bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, Tier::Tactical);
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "command", CodeOf(verdict), "you may not order that bot");
        return true;
    }
    chatin::Verdict const delivered = chatin::Hear(bot, player, chatin::KindWhisper, request.words);
    // `claimed` means a host answer took the line before the engine (a guild join request, an object word): it was
    // answered, so the proxy reports it forwarded rather than refused.
    if (!delivered.accepted() && delivered.code != chatin::Code::Claimed)
    {
        Refuse(player, "command", chatin::CodeName(delivered.code), "the whisper path refused the line");
        return true;
    }
    // The reply line is also an addon line (`|` separates its fields): a separator typed in the words is shown as a space.
    std::string printable = request.words;
    for (char& c : printable)
        if (c == '|' || c == '\r' || c == '\n')
            c = ' ';
    Say(player, "TortoiseBots: command " + bot->GetName() + ": ok forwarded: " + printable);
    return true;
}

// `.bot status <bot>`: the lifecycle stage, the AI attachment, the movement word, the focus mark and the master, from the
// host's ownership/session state.
bool HandleStatus(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail)
{
    playercmd::BotRequest const request = playercmd::ParseBotName(tail);
    if (!request.ok)
    {
        Refuse(player, "status", "usage", "Usage: .bot status <bot>");
        return true;
    }
    CharacterCacheEntry const* entry = nullptr;
    std::string code;
    if (!ResolveCharacter(request.bot, entry, code))
    {
        Refuse(player, "status", "not-found", "no such character");
        return true;
    }
    Player* bot = ObjectAccessor::FindConnectedPlayer(entry->Guid);
    if (!bot || !BotMgr::Instance().IsBot(bot->GetGUID()))
    {
        Refuse(player, "status", "not-a-bot", "that character is not a logged-in bot");
        return true;
    }
    BotFacts const facts = FactsOf(player, bot, scope);
    Verdict const verdict = Decide(caller, facts, Tier::Tactical);
    if (verdict != Verdict::Allowed)
    {
        Refuse(player, "status", CodeOf(verdict), "you may not read that bot");
        return true;
    }
    ObjectGuid const guid = bot->GetGUID();
    ObjectGuid const master = BotMgr::Instance().MasterOf(guid);
    std::string const masterWord = master.IsEmpty() ? "none" : (master == player->GetGUID() ? "you" : "another player");
    std::string focus = "none";
    std::string mark;
    if (playerops::FocusMarkOf(bot, mark) && !mark.empty())
        focus = mark;
    Say(player, "TortoiseBots: status " + bot->GetName() + ": ok " + LifecycleWord(guid) + ", ai " +
                    (BrainWord(guid) == "engine" ? "1" : "0") + ", movement " + MoveWord(guid) + ", focus " + focus +
                    ", master " + masterWord);
    return true;
}

// `.bot lease [status]`: the activity lease each online bot holds (host/TbHostOwnership.cpp answers GetActivity: Idle,
// Dungeon or PlayerMaster for a host bot). The counts cover the world as TB's do; the per-bot rows name only the bots the
// caller may see.
bool HandleLease(Player* player, std::string_view tail)
{
    if (!playercmd::ParseLease(tail))
    {
        Refuse(player, "lease", "usage", "Usage: .bot lease [status]");
        return true;
    }
    std::uint32_t idle = 0, dungeon = 0, masters = 0, online = 0;
    std::vector<std::pair<std::string, char const*>> rows;
    for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
    {
        Player* bot = ObjectAccessor::FindPlayer(guid);
        if (!bot || !bot->IsInWorld())
            continue;
        ++online;
        BotActivity const activity = BotActivityLeaseManager::Instance().GetActivity(std::uint32_t(guid.GetCounter()));
        if (activity == BotActivity::Dungeon)
            ++dungeon;
        else if (activity == BotActivity::PlayerMaster)
            ++masters;
        else
            ++idle;
        if (activity != BotActivity::Idle && VisibleToCaller(player, bot))
            rows.emplace_back(bot->GetName(), BotActivityName(activity));
    }
    Say(player, "TortoiseBots: lease: ok Idle " + std::to_string(idle) + ", Dungeon " + std::to_string(dungeon) +
                    ", PlayerMaster " + std::to_string(masters) + " (online " + std::to_string(online) + ")");
    std::sort(rows.begin(), rows.end(),
        [](std::pair<std::string, char const*> const& left, std::pair<std::string, char const*> const& right)
        { return left.first < right.first; });
    for (auto const& row : rows)
        Say(player, "TortoiseBots: lease " + row.first + ": " + row.second);
    return true;
}

// `.bot ah <status|reload|empty|update>` (alias `ahbot`): TB's player-facing form of the auction-house
// seller. TB gates it on a GameMaster session (IsBotAdministrator); on ForeverCore the gate is the command
// permission the `.tb` table asks for, the same one every other GM row uses.
bool HandleAhBot(Player* player, Caller const& caller, std::string_view tail)
{
    if (!caller.gm)
    {
        Refuse(player, "ah", "not-admin", "only GameMasters may manage the AH bot");
        return true;
    }
    std::string const action = Lower(FirstWord(tail));
    if (action.empty() || action == "help")
    {
        Say(player, "TortoiseBots: ah: .bot ah status - the seller's characters, houses and counters");
        Say(player, "TortoiseBots: ah: .bot ah reload - re-read AiPlayerbot.AhBot.*, the item pool and prices");
        Say(player, "TortoiseBots: ah: .bot ah empty - remove every seller listing (a bidder is refunded)");
        Say(player, "TortoiseBots: ah: .bot ah update - run the expiry sweep and one sell cycle now");
        return true;
    }
    if (action == "status")
    {
        Say(player, "TortoiseBots: " + tbhost::ahbot::Status());
        return true;
    }
    if (action == "reload")
    {
        std::string const error = tbhost::ahbot::Reload();
        if (!error.empty())
        {
            Refuse(player, "ah", "reload-failed", error);
            return true;
        }
        Say(player, "TortoiseBots: ah: reloaded the seller configuration, item pool and prices");
        return true;
    }
    if (action == "empty")
    {
        std::uint32_t const removed = tbhost::ahbot::Empty();
        Say(player, "TortoiseBots: ah: removed " + std::to_string(removed) + " seller listing(s)");
        return true;
    }
    if (action == "update")
    {
        if (!tbhost::ahbot::Enabled())
        {
            Say(player, "TortoiseBots: ah: the seller is off (AiPlayerbot.AhBot.Enabled = 0 or the engine is not configured)");
            return true;
        }
        tbhost::ahbot::ForceUpdate();
        Say(player, "TortoiseBots: ah: cycle triggered");
        return true;
    }
    Refuse(player, "ah", "unknown-verb", "try .bot ah help");
    return true;
}

// Fills the pure rule's facts from the live objects: the bot table for the guid and the master, the character cache's game
// account checked against the caller's Battle.net account, the commander binding, the bot's party and the run gate.
// `account` is the bot's Battle.net account when it is the caller's, else 0 ("not the caller's": never an owner match).
BotFacts FactsOf(Player* requester, Player* bot, OwnerScope const& scope)
{
    BotFacts facts;
    if (!bot)
        return facts;
    ObjectGuid const guid = bot->GetGUID();
    facts.isBot = BotMgr::Instance().IsBot(guid);
    // The bot's own Battle.net account is cached at its login from its session (BotSession asked the login DB once, there), so a
    // judgement about it never queries the world thread; 0 when it has no Battle.net account or the guid is no bot.
    if (OwnsBnet(scope.bnet, BotMgr::Instance().OwnerBnetOf(guid)))
        facts.account = scope.bnet;
    facts.master = BotMgr::Instance().MasterOf(guid).GetCounter();
    facts.commandedByCaller = requester && cmd::IsCommandedBy(requester, bot);
    if (Group* group = bot->GetGroup())
    {
        ObjectGuid const leader = group->GetLeaderGUID();
        facts.groupLeader = leader.GetCounter();
        facts.leaderIsBot = BotMgr::Instance().IsBot(leader);
    }
    facts.inRun = run::BotInRunningRun(bot);
    // The run's own bot-key switch (AiPlayerbot.DungeonRunBotKeysForPlayers): with it on a player's tactical order reaches a bot in a
    // running run and the run pauses itself on the outside order; off keeps the refusal. Read per command, so a config reload counts.
    facts.runOrders = sPlayerbotAIConfig.dungeonRunBotKeysForPlayers;
    facts.guildControl = ClaimLifecycle::Instance().MayControl(std::uint32_t(bot->GetGUID().GetCounter()), requester);
    if (HireLifecycle::Instance().IsHired(guid))
        facts.hirer = HireLifecycle::Instance().GetMaster(guid).GetCounter();
    // #842: a world pool bot nobody owns: not an alt, not a hire, not a claimed guild bot (`.bot summon`'s party reach, DecideSummon).
    facts.poolUnowned = BotMgr::Instance().IsPoolBot(guid) && !BotMgr::Instance().IsOwnedBot(guid) &&
        !HireLifecycle::Instance().IsHired(guid) && !ClaimLifecycle::Instance().IsClaimed(std::uint32_t(guid.GetCounter()));
    return facts;
}

Verdict CallerVerdict(Player* requester, Player* bot, Tier tier)
{
    WorldSession* session = requester ? requester->GetSession() : nullptr;
    if (!session)
        return Verdict::NotYours;
    OwnerScope const scope = ScopeOf(requester);
    Caller caller;
    caller.gm = session->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.account = scope.bnet;
    caller.guid = requester->GetGUID().GetCounter();
    return Decide(caller, FactsOf(requester, bot, scope), tier);
}

void LoadConfig()
{
    s_commands = sConfigMgr->GetBoolDefault("TortoiseBots.Player.Commands", true);
    s_revive = sConfigMgr->GetBoolDefault("TortoiseBots.Player.Revive", true);
    s_reviveTestMode = sConfigMgr->GetBoolDefault("TortoiseBots.Player.ReviveTestMode", false);
    std::int32_t const configuredMaxBots = sConfigMgr->GetIntDefault("TortoiseBots.Player.MaxBots", 4);
    s_maxBots = MaxBotsCap(configuredMaxBots);
    if (configuredMaxBots > 39)
        TC_LOG_WARN("server.loading", "TortoiseBots: TortoiseBots.Player.MaxBots is {}; clamped to 39 (0..39)", configuredMaxBots);
    // The legacy key, with the legacy read's own default and cap (PlayerbotAIConfig.cpp:1156-1158): one key, one meaning.
    s_summonCooldown = static_cast<std::uint32_t>(std::clamp<int32>(sConfigMgr->GetIntDefault("AiPlayerbot.OwnedBotSummonCooldown", 300), 0, 3600));
}

bool VisibleToCaller(Player* requester, Player* bot)
{
    if (!requester || !bot)
        return false;
    WorldSession* session = requester->GetSession();
    if (!session)
        return false;
    OwnerScope const scope = ScopeOf(requester);
    Caller caller;
    caller.gm = session->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.account = scope.bnet;
    caller.guid = requester->GetGUID().GetCounter();
    return Visible(caller, FactsOf(requester, bot, scope));
}

namespace cmdr
{
Outcome BindOwnParty(Player* player, std::string const& lead)
{
    Caller caller;
    caller.gm = player->GetSession() && player->GetSession()->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.guid = player->GetGUID().GetCounter();
    OwnerScope const scope = ScopeOf(player);
    caller.account = scope.bnet;
    return BindParty(player, caller, scope, lead);
}
}

bool Dispatch(Player* player, std::string_view rest)
{
    if (!player)
        return false;
    // The module off, or built without the engine: the core answers the command as it does for any other.
    if (!BotMgr::Instance().Enabled() || !engine::Built())
        return false;

    Caller caller;
    caller.gm = player->GetSession() && player->GetSession()->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.account = player->GetSession() ? player->GetSession()->GetBattlenetAccountId() : 0;
    caller.guid = player->GetGUID().GetCounter();

    std::string const verb = Lower(FirstWord(rest));
    // Public build metadata, TB's AlwaysVisible rows: not part of the order surface, so the player-commands
    // switch does not hide them.
    if (verb == "version" || verb == "v" || verb == "about" || verb == "credits")
        return HandleVersion(player);
    if (verb == "features")
        return HandleFeatures(player);
    // #42: the opt-out answers with player commands off (TortoiseBots.Player.Commands = 0): a player must be able to stop the offers.
    if (verb == "offers")
        return HandleOffers(player, AfterFirstWord(rest));
    if (verb == "language")
        return HandleLanguage(player, AfterFirstWord(rest));
    // The raid chat opt-out answers with player commands off too, like the quest-offer one.
    if (verb == "raidchat")
        return HandleRaidChat(player, AfterFirstWord(rest));
    if (!s_commands && !caller.gm)
    {
        Refuse(player, verb.empty() ? "bot" : verb, "players-off", "player commands are off (TortoiseBots.Player.Commands = 0)");
        return true;
    }

    // Revive and summon judge only logged-in bots, whose Battle.net account their own sessions carry: they take the caller's
    // session id as is, so no blocking login-DB read runs on the world thread for them (a sweep can meet a crowd of strangers).
    bool const cachedOwnership = verb == "revive" || verb == "summon" || verb == "invite";
    OwnerScope const scope = ScopeOf(player, !cachedOwnership);
    caller.account = scope.bnet;   // 0 when the caller has no Battle.net account (or, for other verbs, when its link is gone)

    if (verb.empty() || verb == "help")
        return HandleHelp(player, caller);
    if (verb == "who" || verb == "roster" || verb == "list")
        return HandleWho(player, caller, scope, AfterFirstWord(rest));
    if (verb == "add")
        return HandleAdd(player, caller, scope, AfterFirstWord(rest));
    if (verb == "logout" || verb == "remove")
        return HandleLogout(player, caller, scope, AfterFirstWord(rest));
    if (verb == "alts")
        return HandleAlts(player);
    if (verb == "follow" || verb == "stay" || verb == "attack" || verb == "flee")
        return HandleOrderVerb(player, caller, scope, verb, AfterFirstWord(rest));
    if (place::IsBotFormVerb(verb))
        return place::HandleBotCommand(player, std::string(rest));
    if (verb == "action")
        return playerops::HandleAction(player, AfterFirstWord(rest));
    if (verb == "raid")
        return playerops::HandleAction(player, std::string("raid ") + std::string(AfterFirstWord(rest)));
    if (verb == "guard" || verb == "free" || verb == "interrupt" || verb == "pullback" || verb == "repair" ||
        verb == "sell" || verb == "rest" || verb == "drink" || verb == "eat")
        return playerops::HandleOrder(player, verb, AfterFirstWord(rest));
    if (verb == "formation")
        return playerops::HandleFormation(player, AfterFirstWord(rest));
    if (verb == "strategy")
        return playerops::HandleStrategy(player, AfterFirstWord(rest));
    if (verb == "use")
        return playerops::HandleUse(player, AfterFirstWord(rest));
    if (verb == "trade")
        return playerops::HandleTrade(player, AfterFirstWord(rest));
    if (verb == "downtime")
        return playerops::HandleDowntime(player, AfterFirstWord(rest));
    if (verb == "maintenance")
        return HandleMaintenance(player, caller, scope, AfterFirstWord(rest));
    if (verb == "role")
        return HandleRoleVerb(player, caller, scope, AfterFirstWord(rest));
    if (verb == "talents")
        return HandleTalentsVerb(player, caller, scope, AfterFirstWord(rest));
    if (verb == "totem")
        return choice::HandleTotem(player, caller, scope, AfterFirstWord(rest));
    if (verb == "behavior" || verb == "behaviour")
        return choice::HandleBehavior(player, caller, scope, AfterFirstWord(rest));
    if (verb == "blessing")
        return choice::HandleBlessing(player, caller, scope, AfterFirstWord(rest));
    if (verb == "choice")
        return choice::HandleChoice(player, caller, scope, AfterFirstWord(rest));
    if (verb == "service")
        return choice::HandleService(player, caller, scope, AfterFirstWord(rest));
    if (verb == "autogear")
        return autogear::HandleBotAutogear(player, caller.gm, scope, AfterFirstWord(rest));
    if (verb == "regear")
        return autogear::HandleBotRegear(player, caller.gm, scope, AfterFirstWord(rest));
    if (verb == "summon")
        return HandleSummon(player, caller, scope, AfterFirstWord(rest));
    if (verb == "invite")
        return HandleInvite(player, caller, scope, AfterFirstWord(rest));
    if (verb == "revive")
        return HandleRevive(player, caller, scope, AfterFirstWord(rest));
    if (verb == "goto")
        return HandleGoto(player, caller, scope, AfterFirstWord(rest));
    if (verb == "stats")
        return HandleStats(player, caller, scope, AfterFirstWord(rest));
    if (verb == "command")
        return HandleCommandProxy(player, caller, scope, AfterFirstWord(rest));
    if (verb == "status")
        return HandleStatus(player, caller, scope, AfterFirstWord(rest));
    if (verb == "lease")
        return HandleLease(player, AfterFirstWord(rest));
    if (verb == "cc")
        return playerops::HandleCc(player, AfterFirstWord(rest));
    if (verb == "ready")
        return playerops::HandleReady(player, AfterFirstWord(rest));
    if (verb == "loot")
        return playerops::HandleLoot(player, AfterFirstWord(rest));
    if (verb == "focus")
        return playerops::HandleFocus(player, AfterFirstWord(rest));
    if (verb == "release" || verb == "learn")
        return playerops::HandleUpkeepOrder(player, verb, AfterFirstWord(rest));
    if (verb == "corpse")
        return playerops::HandleCorpseRun(player, verb, AfterFirstWord(rest));
    if (verb == "corpserun")
    {
        // TortoiseBots' one-word spelling of `corpse run`; the same optional bot name follows it.
        std::string_view const name = AfterFirstWord(rest);
        std::string words = "run";
        if (!name.empty())
        {
            words += ' ';
            words += name;
        }
        return playerops::HandleCorpseRun(player, verb, words);
    }
    if (verb == "armory")
        return armory::HandleArmory(player, AfterFirstWord(rest));
    if (verb == "ah" || verb == "ahbot")
        return HandleAhBot(player, caller, AfterFirstWord(rest));
    if (verb == "hire")
        return HandleHire(player, AfterFirstWord(rest));
    if (verb == "lfg")
        return lfg::HandlePlayerLfg(player, AfterFirstWord(rest));
    if (verb == "commander")
        return cmdr::HandleCommander(player, caller, scope, AfterFirstWord(rest));
    if (verb == "cmd")
        return cmdr::HandleCmdOrder(player, caller, scope, AfterFirstWord(rest));
    if (verb == "run")
        return cmdr::HandleRunCommand(player, AfterFirstWord(rest));

    Refuse(player, verb, "unknown-verb", "no such command; try .bot help");
    return true;
}

namespace
{
// D-1: the hook the core calls with the text after the leading '.' or '!', before its lookup and before any RBAC check.
class tortoisebots_player_cmd : public PlayerScript
{
public:
    tortoisebots_player_cmd() : PlayerScript("tortoisebots_player_cmd") { }

    bool OnCommand(Player* player, std::string_view command) override
    {
        std::string_view rest;
        if (!ClaimsCommand(command, rest))
            return false;   // not ours: the core answers the command
        return Dispatch(player, rest);
    }

    // The core finishes a pending far transfer and writes the character before it calls OnPlayerLogout, and a same-map trip
    // still waiting for its client answer is written at its destination. The trip is therefore settled before the save: the exact
    // fee taken at the start is kept or returned by the same save, never charged after it.
    void OnSave(Player* player) override
    {
        if (player)
            SettleGotoTripFor(player, true, false);
    }

    // The arrival itself: the map that admits the caller is the destination the trip was started for. Recorded here because a save
    // may read a map the caller left afterwards (a raid's pending bind repops a logging-out caller at the graveyard).
    void OnMapChanged(Player* player) override
    {
        if (player)
            RecordGotoAdmission(player);
    }

    // A trip cannot outlive the session it belongs to. The save above settled it; this drops only a record a save-less logout
    // would leave behind.
    void OnLogout(Player* player) override
    {
        if (player)
        {
            ForgetGotoTrip(player->GetGUID());
            cmdr::ForgetOrderBudget(player->GetGUID().GetCounter());
        }
    }
};

// The world tick that settles a started `.bot goto` trip: the landing and the refusal are both read here, once per tick, and nothing
// runs while no trip is in the air.
class tortoisebots_player_goto_tick final : public WorldScript
{
public:
    tortoisebots_player_goto_tick() : WorldScript("tortoisebots_player_goto_tick") { }

    void OnUpdate(uint32 /*diff*/) override { SettleGotoTrips(); }
};
}

// R5 fix: the same ownership read as `.bot` (ScopeOf: the sender's Battle.net account, checked against the login DB now, nothing kept
// between messages) applied to the bot's game account; the verdict is the pure rule.
bool CallerOwnsBotForChat(Player const& sender, Player const& bot)
{
    OwnerScope const scope = ScopeOf(&sender);
    std::uint32_t const gameAccount = sCharacterCache->GetCharacterAccountIdByGuid(bot.GetGUID());
    std::uint32_t const botOwnerBnet = scope.Owns(gameAccount) ? scope.bnet : 0;
    return ChatOwnerAllowed(false, scope.bnet, botOwnerBnet);
}

void AddScripts()
{
    new tortoisebots_player_cmd();
    new tortoisebots_player_goto_tick();
}
}
}

#else   // no engine: the module answers `.tb` only and the core keeps `.bot` to itself

namespace TortoiseBots
{
namespace player
{
void LoadConfig() { }
void AddScripts() { }
bool Dispatch(Player*, std::string_view) { return false; }
Verdict CallerVerdict(Player*, Player*, Tier) { return Verdict::NotYours; }
bool CallerOwnsBotForChat(Player const&, Player const&) { return false; }
void SetReplySink(std::vector<std::string>*) { }
bool CaptureReply(std::string const&) { return false; }
}
}

#endif
