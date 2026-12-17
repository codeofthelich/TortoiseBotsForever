// The `action` addon verb (TBF #130 piece f-actions): `action <intent>`
// with TB's intents (TortoiseBots/commands/Action.cpp), scope (the player's
// target when it is an owned bot, else the owned party) and ACK/ERR lines,
// routed to the TBF implementations: h3::QueueOrder for the movement, combat
// and upkeep orders, tactics::PickInterruptBot + queue for interrupt,
// h8::ClearCcOrder for cc clear, h8::ApplyCcOrder + tactics::PickCcPlayer for
// a cc mark, and tactics::ApplyToggle/ReadToggle for the behaviour toggles.
// Permission is the player tier Tactical per target bot
// (host/player/TbPlayerAuthPure.h); the queue, not this verb, decides what
// each bot does on its tick.
#include "runtime/ClaimLifecycle.h"
#include "host/TbCoreGlue.h"
#include "host/TbAddonActions.h"
#include "host/TbAddonActionsPure.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/TbAddonChannel.h"
#include "host/TbAddonPure.h"
#include "host/TbAddonTrade.h"
#include "host/TbCc.h"
#include "host/TbHostRaidTactics.h"
#include "host/TbOrdersApi.h"
#include "host/TbRaidTacticsPure.h"
#include "host/TbReadyCheck.h"
#include "host/TbTactics.h"
#include "host/TbTacticsPure.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/player/TbPlayerAuthPure.h"
#include "host/player/TbPlayerUse.h"
#include "host/run/TbRunHooks.h"
#include "TbBotMgr.h"
#include "playerbot/PlayerbotAIConfig.h"

#include "BattlenetAccountMgr.h"
#include "CharacterCache.h"
#include "Group.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "RBAC.h"
#include "Timer.h"
#include "WorldSession.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace action
{
namespace
{
// RtiTargetValue::GetRtiIndex("skull") (ai/playerbot/strategy/values/
// RtiTargetValue.h) and SkullIndex (host/TbCc.cpp:54): the party's kill mark.
uint8 const kSkullIcon = 7;

// The caller's Battle.net id, 0 when the session's own game account is no
// longer one of its game accounts (ScopeOf, host/player/TbPlayerCmd.cpp:79).
std::uint32_t ActionBnet(Player* requester)
{
    WorldSession* session = requester ? requester->GetSession() : nullptr;
    if (!session)
        return 0;
    std::uint32_t const bnet = session->GetBattlenetAccountId();
    if (!bnet || Battlenet::AccountMgr::GetIdByGameAccount(session->GetAccountId()) != bnet)
        return 0;
    return bnet;
}

// FactsOf (host/player/TbPlayerCmd.cpp:460) has no header declaration and its
// OwnerScope lives in that file (pjerra's R3/R5 files, not edited here), so
// this builds the same facts from the same exported calls. If TbPlayerCmd.h
// ever exports FactsOf/ScopeOf, this collapses to that call.
player::BotFacts FactsFor(Player* requester, Player* bot, std::uint32_t bnet)
{
    player::BotFacts facts;
    if (!bot)
        return facts;
    ObjectGuid const guid = bot->GetGUID();
    facts.isBot = BotMgr::Instance().IsBot(guid);
    std::uint32_t const gameAccount = sCharacterCache->GetCharacterAccountIdByGuid(guid);
    if (bnet && gameAccount && Battlenet::AccountMgr::GetIdByGameAccount(gameAccount) == bnet)
        facts.account = bnet;
    facts.master = BotMgr::Instance().MasterOf(guid).GetCounter();
    facts.commandedByCaller = requester && cmd::IsCommandedBy(requester, bot);
    if (Group* group = bot->GetGroup())
    {
        ObjectGuid const leader = group->GetLeaderGUID();
        facts.groupLeader = leader.GetCounter();
        facts.leaderIsBot = BotMgr::Instance().IsBot(leader);
    }
    facts.inRun = run::BotInRunningRun(bot);
    facts.runOrders = sPlayerbotAIConfig.dungeonRunBotKeysForPlayers;
    facts.guildControl = ClaimLifecycle::Instance().MayControl(std::uint32_t(bot->GetGUID().GetCounter()), requester);
    return facts;
}

player::Verdict VerdictFor(player::Caller const& caller, std::uint32_t bnet, Player* requester, Player* bot)
{
    if (!bot || bot == requester || !bot->IsInWorld())
        return player::Verdict::NotYours;
    return player::Decide(caller, FactsFor(requester, bot, bnet), player::Tier::Tactical);
}

bool TacticalAllowed(player::Caller const& caller, std::uint32_t bnet, Player* requester, Player* bot)
{
    return VerdictFor(caller, bnet, requester, bot) == player::Verdict::Allowed;
}

std::string LowerName(std::string_view name)
{
    std::string out;
    for (char c : name)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// The player-chat form of the same answers (`.bot action <intent>`, and the single-verb `.bot guard <bot>`
// forms that share this executor): while a sink is set the line the addon would have been whispered goes
// there instead, so one executor answers both surfaces with the same intent, scope and refusal. World
// thread only (the addon drain and chat opcodes both run there).
std::vector<std::string>* g_replyLines = nullptr;

void ReplyAck(Player* requester, std::string_view intent, std::string_view scope, uint32 count, std::string_view detail)
{
    if (g_replyLines)
    {
        g_replyLines->push_back(addon::pure::AckLine(intent, scope, count, detail));
        return;
    }
    addon::Ack(requester, intent, scope, count, detail);
}

void ReplyErr(Player* requester, std::string_view intent, std::string_view code, std::string_view message)
{
    if (g_replyLines)
    {
        g_replyLines->push_back(addon::pure::ErrLine(intent, code.empty() ? "rejected" : code,
            message.empty() ? "request rejected" : message));
        return;
    }
    addon::Err(requester, intent, code, message);
}

// TB's enemy target (BotCommandContext.cpp BuildContext): the selection when
// it is not the requester and not a module bot.
Unit* EnemyTarget(Player* requester)
{
    Unit* selected = requester ? requester->GetSelectedUnit() : nullptr;
    if (!selected || selected == requester)
        return nullptr;
    if (BotMgr::Instance().IsBot(selected->GetGUID()))
        return nullptr;
    return selected;
}

// Resolves one live owned bot by name at the Tactical tier, returning an explicit error code and message on refusal.
Player* ResolveTacticalBot(Player* requester, player::Caller const& caller, std::uint32_t bnet, std::string_view name,
    std::string& errCode, std::string& errMsg)
{
    std::string const wanted = LowerName(name);
    for (ObjectGuid const& guid : BotMgr::Instance().BotGuids())
    {
        Player* bot = ObjectAccessor::FindPlayer(guid);
        if (!bot || LowerName(bot->GetName()) != wanted)
            continue;
        if (bot == requester || !bot->IsInWorld())
        {
            errCode = "no-bot";
            errMsg = "That bot is not online.";
            return nullptr;
        }
        player::Verdict const verdict = player::Decide(caller, FactsFor(requester, bot, bnet), player::Tier::Tactical);
        if (verdict == player::Verdict::Allowed)
            return bot;
        errCode = player::CodeOf(verdict);
        errMsg = verdict == player::Verdict::InRun ? "The bot is in a running dungeon run." : "You may not order that bot.";
        return nullptr;
    }
    errCode = "no-bot";
    errMsg = "Unknown or uncontrollable bot name.";
    return nullptr;
}

void ReplyEmptyScope(Player* requester, std::string_view intent, bool sawInRun, bool sawNotAllowed)
{
    ScopeRefusal const refusal = ClassifyEmptyScope(sawInRun, sawNotAllowed);
    ReplyErr(requester, intent, refusal.code, refusal.message);
}

void ProbeEmptyScope(Player* requester, std::string_view intent, bool hadCandidates)
{
    if (!hadCandidates || !requester)
    {
        ReplyEmptyScope(requester, intent, false, false);
        return;
    }
    std::uint32_t const bnet = ActionBnet(requester);
    player::Caller caller;
    caller.gm = requester->GetSession() && requester->GetSession()->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.account = bnet;
    caller.guid = requester->GetGUID().GetCounter();
    bool sawInRun = false;
    bool sawNotAllowed = false;
    auto inspect = [&](Player* bot)
    {
        if (!bot || bot == requester || !bot->IsInWorld() || !BotMgr::Instance().IsBot(bot->GetGUID()))
            return;
        player::Verdict const v = VerdictFor(caller, bnet, requester, bot);
        if (v == player::Verdict::InRun)
            sawInRun = true;
        else if (v != player::Verdict::Allowed)
            sawNotAllowed = true;
    };
    if (Group* group = requester->GetGroup())
    {
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            inspect(ObjectAccessor::FindPlayer(slot.guid));
    }
    else
    {
        for (Player* bot : BotMgr::Instance().BotsOfMaster(requester->GetGUID()))
            inspect(bot);
    }
    ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
}

// A dismissal ("cc clear"/"cc clear <Bot>"): one owned bot, or the whole
// owned scope, loses its mark through the same call as `.tb cc <bot> clear`.
// TB's dismissal semantics (commands/Action.cpp:1165-1213).
void HandleCcClear(Player* requester, player::Caller const& caller, std::uint32_t bnet,
    std::string const& intent, std::vector<Player*> const& scope, bool single)
{
    std::vector<Player*> clearScope;
    if (intent.size() > 9)
    {
        std::string errCode, errMsg;
        Player* named = ResolveTacticalBot(requester, caller, bnet, intent.substr(9), errCode, errMsg);
        if (!named)
        {
            ReplyErr(requester, intent, errCode, errMsg);
            return;
        }
        clearScope.push_back(named);
        single = true;
    }
    else
        clearScope = scope;
    uint32 cleared = 0;
    std::string clearedName = "-";
    std::string firstCode, firstDetail;
    for (Player* bot : clearScope)
    {
        if (!bot || !bot->IsAlive())
            continue;
        std::string code, detail;
        if (!h8::ClearCcOrder(requester, bot, std::string(), ObjectGuid::Empty, code, &detail))
        {
            if (firstDetail.empty() && !detail.empty())
            {
                firstCode = NormalizeRefusalCode(code);
                firstDetail = detail;
            }
            continue;
        }
        clearedName = bot->GetName();
        ++cleared;
    }
    if (!cleared)
    {
        if (!firstDetail.empty())
            ReplyErr(requester, intent, firstCode.empty() ? "failed" : firstCode, firstDetail);
        else
            ReplyErr(requester, intent, "not-alive", "No live owned bot to clear CC marks.");
        return;
    }
    ReplyAck(requester, intent,
        single && cleared == 1 ? ScopeName(true, clearedName) : "party", cleared, clearedName);
}

// TB's action toggles (`aoe|loot|auto cc [on|off|status]`, `sap [on|off] [bot]`): the state every scoped bot reads back goes out in the
// ACK's detail, as TB's aoeState did. The change goes through the host table tactics::ApplyToggle writes, the same one `.tb order` and
// `.tb cmd` write and BeforeTick re-enforces, so it survives the bot's next tick.
void HandleToggle(Player* requester, player::Caller const& caller, std::uint32_t bnet,
    std::string const& intent, std::string const& option, std::vector<Player*> const& scope,
    bool single, bool sawInRun, bool sawNotAllowed)
{
    std::string const verb = intent == "auto cc" ? "autocc" : intent;
    std::string mode = option;
    std::string named;
    if (intent == "sap")
    {
        std::size_t const space = option.find(' ');
        mode = space == std::string::npos ? option : option.substr(0, space);
        named = space == std::string::npos ? std::string() : Trim(option.substr(space + 1));
        if (mode == "toggle")
            mode.clear();
    }
    bool ok = false;
    tactics::ToggleOp const op = tactics::ParseToggle(mode, ok);
    if (!ok)
    {
        ReplyErr(requester, intent, "invalid", "aoe|loot|auto cc [on|off|status], sap [on|off] [bot]");
        return;
    }

    std::vector<Player*> targets;
    if (!named.empty())
    {
        std::string errCode, errMsg;
        Player* bot = ResolveTacticalBot(requester, caller, bnet, named, errCode, errMsg);
        if (!bot)
        {
            ReplyErr(requester, intent, errCode, errMsg);
            return;
        }
        targets.push_back(bot);
        single = true;
    }
    else
        targets = scope;
    if (targets.empty())
    {
        ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
        return;
    }

    std::vector<bool> states;
    uint32 eligible = 0;
    std::string firstCode;
    std::string firstDetail;
    for (Player* bot : targets)
    {
        if (intent == "sap" && bot->GetClass() != CLASS_ROGUE)
            continue;
        ++eligible;
        bool state = false;
        std::string code, detail;
        bool const done = op == tactics::ToggleOp::Status
            ? tactics::ReadToggle(bot, verb, state)
            : tactics::ApplyToggle(bot, verb, op, state, code, detail);
        if (!done)
        {
            if (firstDetail.empty())
            {
                firstCode = code.empty() ? "no-engine" : code;
                firstDetail = detail.empty() ? "No scoped bot accepted the toggle." : detail;
            }
            continue;
        }
        states.push_back(state);
    }
    if (intent == "sap" && !eligible)
    {
        ReplyErr(requester, intent, "no-rogue", "No rogue bot in scope: name, select or group a rogue bot.");
        return;
    }
    if (states.empty())
    {
        ReplyErr(requester, intent, firstCode.empty() ? "failed" : firstCode,
            firstDetail.empty() ? "No scoped bot accepted the toggle." : firstDetail);
        return;
    }
    ReplyAck(requester, intent, ScopeName(single && targets.size() == 1, targets.front()->GetName()),
        static_cast<uint32>(states.size()), tactics::AggregateState(states));
}

// TB's `cc <mark> [bot]` (RunCcOrder): the mark goes on the requester's enemy target, or on the unit the party's same raid icon already
// holds. A named or selected bot takes it; otherwise tactics::PickCcPlayer picks the party bot whose crowd control fits the unit.
// h8::ApplyCcOrder moves the icon, writes `rti cc`/`run cc family`, reads them back and starts the cast (`.tb cc`'s own call).
void HandleCcMark(Player* requester, player::Caller const& caller, std::uint32_t bnet,
    std::string const& intent, std::vector<Player*> const& scope, Player* selectedBot, bool sawInRun, bool sawNotAllowed)
{
    std::size_t const space = intent.find(' ', 3);
    std::string const mark = Lower(intent.substr(3, space == std::string::npos ? std::string::npos : space - 3));
    std::string const botToken = space == std::string::npos ? std::string() : Trim(intent.substr(space + 1));

    Unit* unit = EnemyTarget(requester);
    if (!unit)
    {
        int const index = RaidMarkIndex(mark);
        if (Group* group = requester->GetGroup(); group && index >= 0)
        {
            ObjectGuid const marked = group->GetTargetIcon(static_cast<uint8>(index));
            if (!marked.IsEmpty())
                unit = ObjectAccessor::GetUnit(*requester, marked);
        }
    }
    if (!unit)
    {
        ReplyErr(requester, intent, "no-target",
            "Select a live enemy target, or put that raid icon on one first: the crowd-control mark needs a unit.");
        return;
    }
    if (!unit->IsAlive())
    {
        ReplyErr(requester, intent, "dead-target", "Your target is dead. Select a live enemy first.");
        return;
    }

    Player* bot = nullptr;
    std::string family;
    if (!botToken.empty())
    {
        std::string errCode, errMsg;
        bot = ResolveTacticalBot(requester, caller, bnet, botToken, errCode, errMsg);
        if (!bot)
        {
            ReplyErr(requester, intent, errCode, errMsg);
            return;
        }
    }
    else if (selectedBot)
        bot = selectedBot;
    else if (scope.empty())
    {
        ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
        return;
    }
    else
    {
        std::string reasons;
        bot = tactics::PickCcPlayer(scope, unit, std::string(), requester, family, reasons);
        if (!bot)
        {
            ReplyErr(requester, intent, "no-cc",
                reasons.empty() ? "No owned bot can crowd-control that target." : reasons);
            return;
        }
    }

    std::string code, detail;
    if (!h8::ApplyCcOrder(requester, bot, mark, unit->GetGUID(), family, code, &detail))
    {
        std::string const normCode = NormalizeRefusalCode(code);
        ReplyErr(requester, intent, normCode.empty() ? "failed" : normCode,
            detail.empty() ? "The crowd-control mark did not take." : detail);
        return;
    }
    ReplyAck(requester, intent, ScopeName(!botToken.empty() || selectedBot == bot, bot->GetName()), 1, bot->GetName());
}

// The raid tactics verbs (TBF #357): a read-only status per bot, and the two tactical orders under one wait per requester
// (a tank that steps twice in a second walks nowhere, and two douse casts spend two runes).
std::map<std::uint32_t, std::uint32_t> g_raidVerbLastMs;

bool RaidCooldownOk(std::uint32_t requester, std::uint32_t now)
{
    auto const found = g_raidVerbLastMs.find(requester);
    // getMSTime() wraps after about 49.7 days; the core's getMSTimeDiff is the wrap-safe wait, so a stamp from before
    // the wrap reads as a short wait rather than a lockout for another cycle.
    if (found != g_raidVerbLastMs.end() && !raidtactics::pure::CooldownOk(getMSTimeDiff(found->second, now)))
        return false;
    if (found == g_raidVerbLastMs.end() && g_raidVerbLastMs.size() >= 256)
    {
        for (auto it = g_raidVerbLastMs.begin(); it != g_raidVerbLastMs.end();)
        {
            if (raidtactics::pure::CooldownOk(getMSTimeDiff(it->second, now)))
                it = g_raidVerbLastMs.erase(it);
            else
                ++it;
        }
        if (g_raidVerbLastMs.size() >= 256)
            g_raidVerbLastMs.erase(g_raidVerbLastMs.begin());
    }
    g_raidVerbLastMs[requester] = now;
    return true;
}

void HandleRaid(Player* requester, std::string const& intent, std::vector<Player*> const& scope, bool single,
    bool hadCandidates)
{
    std::string const sub = intent.substr(5);   // status | tankface | douse
    // Status is a read and answers under any settings; the two orders are tactical and refuse as the other ones do, before
    // the scope answer (a player with no bots is still told the orders are off).
    if (sub != "status" && !tactics::Enabled())
    {
        ReplyErr(requester, intent, "disabled", "TortoiseBots.Orders.Tactical is 0");
        return;
    }
    if (scope.empty())
    {
        ProbeEmptyScope(requester, intent, hadCandidates);
        return;
    }

    if (sub == "status")
    {
        std::vector<std::pair<Player*, std::string>> answered;
        for (Player* bot : scope)
        {
            std::string detail = raidtactics::StatusDetail(bot);
            if (!detail.empty())
                answered.push_back({ bot, detail });
        }
        if (answered.empty())
        {
            ReplyErr(requester, intent, "failed", "No scoped bot has the raid engine.");
            return;
        }
        std::size_t shown = 0;
        bool const cut = raidtactics::pure::CapStatusLines(answered.size(), g_replyLines != nullptr, shown);
        for (std::size_t i = 0; i < shown; ++i)
            ReplyAck(requester, intent, ScopeName(true, answered[i].first->GetName()), 1, answered[i].second);
        if (cut)
            ReplyAck(requester, intent, "party", static_cast<uint32>(answered.size() - shown),
                "more bots: select one to see it");
        return;
    }

    std::uint32_t const now = getMSTime();
    if (!RaidCooldownOk(requester->GetGUID().GetCounter(), now))
    {
        ReplyErr(requester, intent, "cooldown", "Wait 2 seconds before repeating " + intent + ".");
        return;
    }

    Unit* const enemy = sub == "tankface" ? EnemyTarget(requester) : nullptr;
    std::vector<std::string> acted;
    std::vector<raidtactics::pure::Refusal> refused;
    std::vector<std::string> reasons;
    for (Player* bot : scope)
    {
        raidtactics::Outcome const outcome =
            sub == "tankface" ? raidtactics::TankFace(bot, enemy) : raidtactics::Douse(bot);
        if (outcome.ok)
            acted.push_back(bot->GetName());
        else
        {
            reasons.push_back(outcome.code);
            if (refused.size() < raidtactics::pure::kRefusalMax)
                refused.push_back({ bot->GetName(), outcome.code.empty() ? "failed" : outcome.code, outcome.detail });
        }
    }
    if (acted.empty())
    {
        std::string const text = raidtactics::pure::RefusalText(refused);
        ReplyErr(requester, intent, raidtactics::pure::FurthestReason(reasons),
            text.empty() ? "No scoped bot could act." : text);
        return;
    }
    ReplyAck(requester, intent, ScopeName(single && scope.size() == 1, scope.front()->GetName()),
        static_cast<uint32>(acted.size()), raidtactics::pure::NameList(acted));
}

// One queued order per scope bot (`.tb order`'s verbs through h3::QueueOrder);
// interrupt picks its single bot first (tactics::PickInterruptBot, as `.tb
// order interrupt` does). `botName` is the single-verb `.bot` form's bot
// (`.bot guard Shadow`): that one bot replaces TB's target/party scope.
void RunActionVerb(Player* requester, std::string_view args, std::string const& botName)
{
    ParsedAction const parsed = ParseAction(args);
    if (!parsed.ok)
    {
        ReplyErr(requester, InvalidIntentName(args), "invalid", Usage());
        return;
    }
    std::string const& intent = parsed.intent;
    if (!IsSupported(intent))
    {
        ReplyErr(requester, intent, "unsupported", WhyUnsupported(intent));
        return;
    }
    if (!requester || !requester->IsInWorld() || !requester->IsAlive() || requester->IsBeingTeleported())
    {
        ReplyErr(requester, intent, "requester", "Requester must be alive, in world, and not teleporting.");
        return;
    }
    std::uint32_t const bnet = ActionBnet(requester);
    player::Caller caller;
    caller.gm = requester->GetSession() && requester->GetSession()->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    caller.account = bnet;
    caller.guid = requester->GetGUID().GetCounter();

    // The object and trade intents act at once (TB's ExecuteUseOrder and the trade driver), so they answer
    // before any scope is built; the use intent's own option is the bot name.
    if (Classify(intent) == ExecKind::UseObject)
    {
        std::string code, detail, usedBy, objectName;
        if (!useorder::Start(requester, parsed.option, code, detail, usedBy, objectName))
        {
            ReplyErr(requester, intent, code, detail);
            return;
        }
        ReplyAck(requester, intent, ScopeName(true, usedBy), 1, objectName);
        return;
    }
    if (Classify(intent) == ExecKind::TradeWindow)
    {
        std::string code, detail, tradedWith;
        if (!trade::Request(requester, nullptr, code, detail, tradedWith))
        {
            ReplyErr(requester, intent, code, detail);
            return;
        }
        ReplyAck(requester, intent, ScopeName(true, tradedWith), 1, "open");
        return;
    }

    Player* selectedBot = nullptr;
    bool selectedInRun = false;
    if (!botName.empty())
    {
        selectedBot = ObjectAccessor::FindPlayerByName(botName);
        if (!selectedBot || !BotMgr::Instance().IsBot(selectedBot->GetGUID()))
        {
            ReplyErr(requester, intent, "no-bot", "Unknown or uncontrollable bot name.");
            return;
        }
        player::Verdict const verdict = player::Decide(caller, FactsFor(requester, selectedBot, bnet), player::Tier::Tactical);
        if (verdict != player::Verdict::Allowed)
        {
            ReplyErr(requester, intent, player::CodeOf(verdict),
                verdict == player::Verdict::InRun ? "The bot is in a running dungeon run." : "You may not order that bot.");
            return;
        }
    }
    else if (Unit* selected = requester->GetSelectedUnit())
        if (Player* bot = selected->ToPlayer())
            if (bot != requester && bot->IsInWorld() && BotMgr::Instance().IsBot(bot->GetGUID()))
            {
                player::BotFacts facts = FactsFor(requester, bot, bnet);
                player::Verdict const verdict = player::Decide(caller, facts, player::Tier::Tactical);
                if (verdict == player::Verdict::Allowed && bot->IsAlive())
                    selectedBot = bot;
                else if (verdict == player::Verdict::InRun)
                {
                    facts.inRun = false;
                    if (player::Decide(caller, facts, player::Tier::Tactical) == player::Verdict::Allowed)
                        selectedInRun = true;
                }
            }

    bool const explicitNamedBot =
        (Classify(intent) == ExecKind::CcClear && intent.size() > 9) ||
        (Classify(intent) == ExecKind::CcMark && intent.find(' ', 3) != std::string::npos) ||
        (Classify(intent) == ExecKind::Toggle && intent == "sap" && parsed.option.find(' ') != std::string::npos);
    if (selectedInRun && !explicitNamedBot)
    {
        ReplyErr(requester, intent, "in-run", "The bot is in a running dungeon run.");
        return;
    }

    std::vector<Player*> scope;
    bool single = selectedBot != nullptr;
    bool hadCandidates = false;
    bool sawInRun = false;
    bool sawNotAllowed = false;
    auto consider = [&](Player* candidate)
    {
        if (!candidate || candidate == requester || !candidate->IsInWorld() ||
            !BotMgr::Instance().IsBot(candidate->GetGUID()))
            return;
        hadCandidates = true;
        player::Verdict const verdict = VerdictFor(caller, bnet, requester, candidate);
        if (verdict == player::Verdict::Allowed)
            scope.push_back(candidate);
        else if (verdict == player::Verdict::InRun)
            sawInRun = true;
        else
            sawNotAllowed = true;
    };
    if (selectedBot)
        scope.push_back(selectedBot);
    else if (Group* group = requester->GetGroup())
    {
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            consider(ObjectAccessor::FindPlayer(slot.guid));
    }
    else
    {
        for (Player* bot : BotMgr::Instance().BotsOfMaster(requester->GetGUID()))
            consider(bot);
    }
    std::sort(scope.begin(), scope.end(),
        [](Player* left, Player* right) { return left->GetName() < right->GetName(); });

    if (Classify(intent) == ExecKind::CcClear)
    {
        if (intent.size() <= 9 && !single && scope.empty())
        {
            ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
            return;
        }
        HandleCcClear(requester, caller, bnet, intent, scope, single);
        return;
    }
    if (Classify(intent) == ExecKind::CcMark)
    {
        HandleCcMark(requester, caller, bnet, intent, scope, selectedBot, sawInRun, sawNotAllowed);
        return;
    }
    if (Classify(intent) == ExecKind::Toggle)
    {
        if (!tactics::Enabled())
        {
            ReplyErr(requester, intent, "disabled", "TortoiseBots.Orders.Tactical is 0");
            return;
        }
        HandleToggle(requester, caller, bnet, intent, parsed.option, scope, single, sawInRun, sawNotAllowed);
        return;
    }
    if (Classify(intent) == ExecKind::Raid)
    {
        HandleRaid(requester, intent, scope, single, hadCandidates);
        return;
    }
    if (Classify(intent) == ExecKind::ReadyCheck)
    {
        // TB's HandleReady: each scoped bot runs its own readiness check now (the engine action the incoming party
        // check fires), so a manual word and a real check report and answer through one code path.
        if (scope.empty())
        {
            ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
            return;
        }
        uint32 asked = 0;
        std::string firstCode = "failed";
        std::string firstDetail;
        for (Player* bot : scope)
        {
            std::string code, detail;
            if (readycheck::Run(bot, requester, code, detail))
                ++asked;
            else if (firstDetail.empty())
            {
                firstCode = code.empty() ? "failed" : code;
                firstDetail = detail;
            }
        }
        if (!asked)
        {
            ReplyErr(requester, intent, firstCode,
                firstDetail.empty() ? "No scoped bot could run the readiness check." : firstDetail);
            return;
        }
        ReplyAck(requester, intent, ScopeName(single && scope.size() == 1, scope.front()->GetName()), asked, "");
        return;
    }

    OrderMap const order = MapToOrder(intent, parsed.option);
    if (tactics::IsTacticalVerb(order.verb) && !tactics::Enabled())
    {
        ReplyErr(requester, intent, "disabled", "TortoiseBots.Orders.Tactical is 0");
        return;
    }

    bool const needsEnemy =
        intent == "attack" || intent == "interrupt" || intent == "pull" || intent == "pullback" || intent == "focus skull";
    Unit* enemy = needsEnemy ? EnemyTarget(requester) : nullptr;
    if (needsEnemy && intent == "focus skull" && !enemy)
    {
        // TB marks the existing Skull when nothing is selected: the group's
        // mark becomes the order's target.
        if (Group* group = requester->GetGroup())
        {
            ObjectGuid const marked = group->GetTargetIcon(kSkullIcon);
            if (!marked.IsEmpty())
                enemy = ObjectAccessor::GetUnit(*requester, marked);
        }
    }
    if (needsEnemy && !enemy)
    {
        ReplyErr(requester, intent, "no-target", "Select a live non-bot target first.");
        return;
    }
    if (needsEnemy && !enemy->IsAlive())
    {
        ReplyErr(requester, intent, "dead-target", "Your target is dead. Select a live enemy first.");
        return;
    }
    if (intent == "interrupt" && !enemy->IsNonMeleeSpellCast(true))
    {
        ReplyErr(requester, intent, "not-casting", "The target finished casting before the interrupt could start.");
        return;
    }

    if (scope.empty())
    {
        ReplyEmptyScope(requester, intent, sawInRun, sawNotAllowed);
        return;
    }

    if (intent == "interrupt")
    {
        std::string action, reasons;
        Player* picked = tactics::PickInterruptBot(scope, enemy, action, reasons);
        if (!picked)
        {
            ReplyErr(requester, intent, "no-interrupt", "No owned bot has a ready interrupt for this target.");
            return;
        }
        h3::OrderSpec spec;
        spec.verb = "interrupt";
        spec.arg = action;
        spec.unit = enemy->GetGUID();
        std::string code, detail;
        uint32 seq = 0;
        if (!h3::QueueOrder(picked, spec, code, detail, seq))
        {
            std::string const normCode = NormalizeRefusalCode(code);
            ReplyErr(requester, intent, normCode.empty() ? "failed" : normCode, detail);
            return;
        }
        ReplyAck(requester, intent, ScopeName(selectedBot == picked, picked->GetName()), 1, picked->GetName());
        return;
    }

    uint32 queued = 0;
    std::string firstDetail;
    std::string firstCode = "failed";
    bool skippedAlive = false;
    for (Player* bot : scope)
    {
        if (order.verb == "release" && bot->IsAlive())
        {
            skippedAlive = true;
            continue;
        }
        if (Classify(intent) == ExecKind::ComeAt &&
            (bot->GetMapId() != requester->GetMapId() || bot->GetInstanceId() != requester->GetInstanceId()))
        {
            if (firstDetail.empty())
            {
                firstCode = "other-map";
                firstDetail = "The bot is not on your map.";
            }
            continue;
        }
        h3::OrderSpec spec;
        spec.verb = order.verb;
        spec.arg = order.arg;
        if (needsEnemy)
            spec.unit = enemy->GetGUID();
        if (Classify(intent) == ExecKind::ComeAt)
        {
            spec.x = requester->GetPositionX();
            spec.y = requester->GetPositionY();
            spec.z = requester->GetPositionZ();
            spec.map = requester->GetMapId();
        }
        std::string code, detail;
        uint32 seq = 0;
        if (h3::QueueOrder(bot, spec, code, detail, seq))
            ++queued;
        else if (firstDetail.empty())
        {
            std::string const normCode = NormalizeRefusalCode(code);
            firstCode = normCode.empty() ? "failed" : normCode;
            firstDetail = detail;
        }
    }
    if (!queued)
    {
        if (firstDetail.empty() && skippedAlive)
        {
            firstCode = "not-dead";
            firstDetail = "No dead bot in scope to release.";
        }
        ReplyErr(requester, intent, firstCode,
            firstDetail.empty() ? "No scoped bot accepted the order." : firstDetail);
        return;
    }
    ReplyAck(requester, intent, ScopeName(single && scope.size() == 1, scope.front()->GetName()), queued,
        intent == "stance" ? parsed.option : "");
}

// The addon's own entry: TB's scope rule.
void HandleActionVerb(Player* requester, std::string_view args)
{
    RunActionVerb(requester, args, std::string());
}

// A bare `free` from an addon build that predates the party panel: the free-move order over the scope.
void HandleFreeVerb(Player* requester, std::string_view /*args*/)
{
    RunActionVerb(requester, "free", std::string());
}
} // namespace
} // namespace action
} // namespace TortoiseBots

void TortoiseBots::action::RunForPlayer(Player* requester, std::string_view args, std::string const& botName,
    std::vector<std::string>& lines)
{
    std::vector<std::string>* const before = g_replyLines;
    g_replyLines = &lines;
    RunActionVerb(requester, args, botName);
    g_replyLines = before;
}

void TortoiseBots::action::RegisterAddonVerbsActions()
{
    addon::RegisterVerb("action", HandleActionVerb);
    // The Free button of addon builds before the party panel sent it as a bare verb (the current one sends
    // `action free`); both are the free-move order now.
    addon::RegisterVerb("free", &HandleFreeVerb);
    for (std::string const& intent : SupportedIntents())
        addon::Advertise(AdvertiseToken(intent));
    // `cc <mark>` carries a mark word, so its token is spelled per mark: skull stays out (it is the kill mark, never a crowd-control
    // mark, and ApplyCcOrder refuses it).
    for (char const* mark : { "star", "circle", "diamond", "triangle", "moon", "square", "cross" })
        addon::Advertise(AdvertiseToken(std::string("cc ") + mark));
    // The buttons these intents light in the addon (Core.lua PullIntent, the
    // Flee and engage buttons in UI.lua): each token names a gated send the
    // verbs above answer.
    addon::AdvertiseCap("pull-seconds");
    addon::AdvertiseCap("flee");
    addon::AdvertiseCap("engage");
    // `.bot use` / `action use`: the object task engine walks a bot to the
    // nearest usable object (host/player/TbPlayerUse.cpp).
    addon::AdvertiseCap("use-object");
}

#else // no engine: the verb is unknown and the channel answers it so

void TortoiseBots::action::RegisterAddonVerbsActions()
{
}

void TortoiseBots::action::RunForPlayer(Player*, std::string_view, std::string const&, std::vector<std::string>&)
{
}

#endif
