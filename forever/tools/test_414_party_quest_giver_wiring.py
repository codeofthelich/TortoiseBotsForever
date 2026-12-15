"""Wiring pins for TBF #414 and #458: which quest-share offer a bot is answering, and how each one is taken.

The core's own confirm handler (WorldSession::HandleQuestConfirmAccept) matches the popup to the pending share, clears
it, then calls AddQuestAndCheckCompletion(quest, nullptr) on purpose, so a quest start script does not run a second time
with the sharing player as its source. The bot's party offer must take the quest the same way: through the host helper,
with no giver, and AddQuest must be the only place the quest's source spell is cast.

#458: the core writes the same pending record for a hand share (SMSG_QUEST_GIVER_QUEST_DETAILS) and for the game's
automatic party offer (SMSG_QUEST_CONFIRM_ACCEPT), and a bot session drops both packets. The offer kind recorded by the
session is what tells them apart: a quest marked to push itself to the party on accept is still a hand share when a
player shares it by hand, and keeps the sharer as its giver and source.

Run: python3 -m unittest forever/tools/test_414_party_quest_giver_wiring.py
"""
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HELPERS = (ROOT / "forever/src/host/TbQuestHelpers.h").read_text()
ACCEPT = (ROOT / "ai/playerbot/strategy/actions/AcceptQuestAction.cpp").read_text()
SESSION_H = (ROOT / "forever/src/TbBotSession.h").read_text()
SESSION_CPP = (ROOT / "forever/src/TbBotSession.cpp").read_text()
PURE = (ROOT / "forever/src/host/TbQuestShareOfferPure.h").read_text()
POLL = (ROOT / "forever/src/host/TbQuestActionHelpers.h").read_text()

HELPER_SIGNATURE = "inline ShareConfirm ConfirmPartyAccept(Player* bot, uint32 questId, Quest const* quest, bool allowAccept = true)"
ACTION_SIGNATURE = "bool ConfirmQuestAction::Execute(Event& event)"
SHARE_HELPER_SIGNATURE = ("inline ShareConfirm AcceptShareDirect(Player* bot, Player* requester, uint32 questId, "
                          "Quest const* quest, bool allowAccept = true,")
SHARE_HELPER_FULL_SIGNATURE = (SHARE_HELPER_SIGNATURE + "\n                                     ShareOffer offer = ShareOffer::Manual)")
SHARE_ACTION_SIGNATURE = "bool AcceptQuestShareAction::Execute(Event& event)"


def body(text, signature):
    start = text.index(signature)
    depth = 0
    for k in range(text.index("{", start), len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[start:k + 1]
    raise AssertionError(signature)


def before(haystack, first, second, why):
    if first not in haystack or second not in haystack or haystack.index(first) > haystack.index(second):
        raise AssertionError(why)


def check_helper_takes_without_giver(text):
    helper = body(text, HELPER_SIGNATURE)
    if not re.search(r"bot->AddQuestAndCheckCompletion\(\s*quest,\s*nullptr\s*\)", helper):
        raise AssertionError("the party-confirm helper must take the quest with no quest giver")
    if "requester" in helper:
        raise AssertionError("the party-confirm helper must not receive or pass the sharing player as giver")


def check_helper_matches_and_clears_the_pending_share(text):
    helper = body(text, HELPER_SIGNATURE)
    if not re.search(r"bot->GetPlayerSharingQuest\(\)\.IsEmpty\(\)", helper):
        raise AssertionError("a confirmation needs a pending sharer")
    if not re.search(r"bot->GetSharedQuestID\(\)\s*!=\s*questId", helper):
        raise AssertionError("a confirmation must match the pending share's quest id")
    if not re.search(r"bot->ClearQuestSharingInfo\(\)", helper):
        raise AssertionError("a confirmed share must clear the bot's pending share record")
    if not re.search(r"IsInSameRaidWith", helper) or not re.search(r"IsActiveQuest", helper):
        raise AssertionError("the sharer must still be in the raid and on the quest, as the core requires")
    before(helper, "bot->GetPlayerSharingQuest()", "ClearQuestSharingInfo",
           "capture the sharer before clearing the share record")
    before(helper, "ClearQuestSharingInfo", "!allowAccept",
           "clear a matching pending share before policy refusals")
    before(helper, "ClearQuestSharingInfo", "bot->AddQuestAndCheckCompletion",
           "clear the pending share before taking the quest, as the core does")


def check_helper_casts_the_source_spell_once(text):
    helper = body(text, HELPER_SIGNATURE)
    if "GetSrcSpell" in helper or "CastSpell" in helper:
        raise AssertionError("AddQuest already applies the quest source spell; the helper must not cast it again")


def check_action_uses_the_helper(text):
    action = body(text, ACTION_SIGNATURE)
    if re.search(r"AddQuest\s*\(\s*qInfo\s*,\s*requester\s*\)", action):
        raise AssertionError("the party-confirm action must not pass the sharing player as quest giver")
    if not re.search(r"tbhost::quest::ConfirmPartyAccept\(\s*bot,\s*quest,\s*qInfo,\s*policyAllows\s*\)", action):
        raise AssertionError("the party-confirm action must take the quest through the host helper with policyAllows")
    if re.search(r"bot->CanTakeQuest\s*\(\s*qInfo", action):
        raise AssertionError("take checks in the action run before the helper, so a failure leaves the share pending")
    if "HireMayDoQuests" not in action or "IsBannedQuest" not in action:
        raise AssertionError("bot policy checks must stay wired into ConfirmQuestAction::Execute")
    pre_helper = action[:action.index("tbhost::quest::ConfirmPartyAccept(")]
    post_read = pre_helper[pre_helper.index("p >> quest;"):] if "p >> quest;" in pre_helper else pre_helper
    if "return" in post_read:
        raise AssertionError("policy/template checks must not return early before ConfirmPartyAccept consumes a matching pending share")
    if "GetSrcSpell" in action or "CastSpell" in action:
        raise AssertionError("the party-confirm action must not cast the quest source spell; AddQuest applies it once")


def check_share_entry_delegates_party_accept(text):
    """The poll entry bots really run must answer each offer by the kind the bot session recorded."""
    entry = body(text, SHARE_HELPER_SIGNATURE)
    if not re.search(r"bot->GetSharedQuestID\(\)\s*!=\s*questId", entry):
        raise AssertionError("the share entry must match the pending share's quest id before taking anything")
    if not re.search(r"offer\s*==\s*ShareOffer::PartyConfirm", entry):
        raise AssertionError("the share entry must dispatch on the recorded offer")
    if "IsPushedToPartyOnAccept" in entry:
        raise AssertionError("a quest's push-to-party flag says nothing about how this share arrived (#458)")
    if not re.search(r"return ConfirmPartyAccept\(\s*bot,\s*questId,\s*quest,\s*allowAccept\s*\)", entry):
        raise AssertionError("a party offer must be taken through the confirm helper")
    before(entry, "offer == ShareOffer::PartyConfirm", "ClearQuestSharingInfo",
           "a party offer must be handed to the confirm helper before the manual branch clears the share")
    before(entry, "offer == ShareOffer::PartyConfirm", "bot->AddQuestAndCheckCompletion",
           "a party offer must never reach the manual branch that takes it with the sharer as giver")
    pre_branch = entry[:entry.index("offer == ShareOffer::PartyConfirm")]
    if "ClearQuestSharingInfo" in pre_branch:
        raise AssertionError("the pending share must stay matched until the confirm helper reads it")
    if "GetSrcSpell" in entry or "CastSpell" in entry:
        raise AssertionError("AddQuest already applies the quest source spell; the share entry must not cast it again")


def check_share_action_uses_the_recorded_offer(text):
    """#458: the action must ask the bot session which offer arrived, not read the quest's push-to-party flag."""
    if "IsPushedToPartyOnAccept" in text:
        raise AssertionError("the offer kind comes from the packet the session saw, not from a quest flag")
    if not re.search(r"dynamic_cast<TortoiseBots::BotSession\*>\(bot \? bot->GetSession\(\) : nullptr\)", text):
        raise AssertionError("the action must read the offer from the bot's own session")
    if not re.search(r"session->TakeQuestShareOffer\(questId, bot->GetPlayerSharingQuest\(\)\)\s*==\s*SMSG_QUEST_CONFIRM_ACCEPT", text):
        raise AssertionError("only the core's automatic party offer, from the pending sharer, is a party confirmation")
    if not re.search(r"return tbhost::quest::ShareOffer::Manual;", text):
        raise AssertionError("every other pending share is a hand share")


def check_bot_session_records_the_offer(session_h, session_cpp):
    """#458: the only signal a bot has is the packet, so the session must keep the offer that arrived."""
    if "uint32 TakeQuestShareOffer(uint32 questId, ObjectGuid const& sharer);" not in session_h:
        raise AssertionError("the session must hand out (and consume) the offer for a quest and its sharer")
    if "sp::Match(_questShareOffer, questId, sharer.GetRawValue(0), sharer.GetRawValue(1))" not in session_cpp:
        raise AssertionError("the recorded offer must be matched to the pending quest and sharer")
    if "SMSG_QUEST_CONFIRM_ACCEPT || packet->GetOpcode() == SMSG_QUEST_GIVER_QUEST_DETAILS" not in session_cpp:
        raise AssertionError("SendPacket must record both share offers")
    capture = body(session_cpp, "void BotSession::CaptureQuestShareOffer(WorldPacket const& packet)")
    if "sp::Parse(" not in capture:
        raise AssertionError("the session must use the shared wire parser")
    if "if (out.sharer.empty)" not in PURE:
        raise AssertionError("a quest giver's own details page (no sharing player) must not count as a share")
    if "_questShareOffer = sp::AfterPacket(_questShareOffer, parsed);" not in capture:
        raise AssertionError("the parsed offer must be recorded")


def check_share_action_uses_the_entry(text):
    action = body(text, SHARE_ACTION_SIGNATURE)
    if not re.search(r"tbhost::quest::AcceptShareDirect\(\s*bot,\s*requester,\s*quest,\s*qInfo,\s*policyAllows,\s*"
                     r"QuestShareOfferOf\(bot,\s*quest\)\s*\)", action):
        raise AssertionError("the share action must take the quest through the host entry with the policy flag and the recorded offer")
    for check in ("HireMayDoQuests", "IsBannedQuest", "IsVanillaEligible"):
        if check not in action:
            raise AssertionError("%s must stay wired into AcceptQuestShareAction::Execute" % check)
    pre_call = action[:action.index("tbhost::quest::AcceptShareDirect(")]
    post_read = pre_call[pre_call.index("p >> quest;"):] if "p >> quest;" in pre_call else pre_call
    if "return" in post_read:
        raise AssertionError("policy/template checks must not return early before the share entry consumes a matching share")
    if re.search(r"\bAddQuest\w*\s*\(", action):
        raise AssertionError("the share action must not add the quest itself; the host entry owns the take")
    if "GetSrcSpell" in action or "CastSpell" in action:
        raise AssertionError("the share action must not cast the quest source spell")


def check_poll_drops_a_share_after_the_party_relation_gone(text):
    """A pending share must die with the group relation even when the quest strategy is off."""
    if "ObjectAccessor::FindPlayer(sharerGuid)" not in text:
        raise AssertionError("the share poll must resolve the pending sharer")
    if "!bot->IsInSameRaidWith(sharer)" not in text:
        raise AssertionError("the share poll must check the sharer's live group relation")
    if "bot->ClearQuestSharingInfo()" not in text:
        raise AssertionError("the share poll must clear a stale pending share")
    begin = text.index("inline void PollQuestShareCompat")
    body = text[begin:text.index("\n}\n", begin)]
    if body.index("IsInSameRaidWith") > body.index("ClearQuestSharingInfo"):
        raise AssertionError("the group check must run before clearing / replying")


FAKE_HEADERS = {
    "ObjectMgr.h": """#pragma once
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

using uint8 = std::uint8_t;
using uint16 = std::uint16_t;
using uint32 = std::uint32_t;
using int32 = std::int32_t;

struct Quest;
struct ObjectGuid
{
    uint64_t raw = 0;
    static ObjectGuid const Empty;
    bool IsEmpty() const { return raw == 0; }
    bool operator==(ObjectGuid const& o) const { return raw == o.raw; }
    bool operator!=(ObjectGuid const& o) const { return raw != o.raw; }
};
inline ObjectGuid const ObjectGuid::Empty{0};

using QuestRelations = std::multimap<uint32, uint32>;
struct QuestRelationResult
{
    using Iterator = std::vector<uint32>::const_iterator;
    std::vector<uint32> vals;
    Iterator begin() const { return vals.begin(); }
    Iterator end() const { return vals.end(); }
};
struct CreatureData { uint32 id = 0; };
struct GameObjectData { uint32 id = 0; };

struct ObjectMgr
{
    static ObjectMgr* instance()
    {
        static ObjectMgr mgr;
        return &mgr;
    }
    QuestRelationResult GetCreatureQuestRelations(uint32) const { return {}; }
    QuestRelationResult GetCreatureQuestInvolvedRelations(uint32) const { return {}; }
    QuestRelationResult GetGOQuestRelations(uint32) const { return {}; }
    QuestRelationResult GetGOQuestInvolvedRelations(uint32) const { return {}; }
    std::map<uint32, CreatureData> const& GetAllCreatureData() const
    {
        static std::map<uint32, CreatureData> m;
        return m;
    }
    std::map<uint32, GameObjectData> const& GetAllGameObjectData() const
    {
        static std::map<uint32, GameObjectData> m;
        return m;
    }
    QuestRelations const* GetCreatureQuestRelationMapHACK() const { return nullptr; }
    QuestRelations const* GetGOQuestRelationMapHACK() const { return nullptr; }
    struct Range { std::vector<std::pair<uint32, uint32>>::const_iterator begin() const { return v.begin(); } std::vector<std::pair<uint32, uint32>>::const_iterator end() const { return v.end(); } std::vector<std::pair<uint32, uint32>> v; };
    Range GetCreatureQuestInvolvedRelationReverseBounds(uint32) const { return {}; }
    Range GetGOQuestInvolvedRelationReverseBounds(uint32) const { return {}; }
};
#define sObjectMgr ObjectMgr::instance()
""",
    "QuestDef.h": """#pragma once
#include "ObjectMgr.h"
#include <string>
#include <vector>

enum QuestObjectiveType { QUEST_OBJECTIVE_MONSTER = 0, QUEST_OBJECTIVE_ITEM = 1, QUEST_OBJECTIVE_GAMEOBJECT = 2 };
struct QuestObjective { int32 ID = 0; uint8 Type = 0; int32 ObjectID = 0; int32 Amount = 0; };
enum QuestStatus { QUEST_STATUS_NONE = 0, QUEST_STATUS_COMPLETE = 1, QUEST_STATUS_INCOMPLETE = 3 };
enum class LootItemType : uint8 { Item = 0, Currency = 1 };
enum class QuestPushReason : uint8 { Accepted = 0, Busy = 1 };

struct Quest
{
    uint32 id = 0;
    uint32 srcSpell = 0;
    int32 expansion = 0;
    bool pushedToPartyOnAccept = false;
    std::vector<QuestObjective> objectives;
    uint32 rewChoiceItemsCount = 0;
    uint32 RewardChoiceItemId[4]{};
    LootItemType RewardChoiceItemType[4]{};
    uint32 GetQuestId() const { return id; }
    uint32 GetSrcSpell() const { return srcSpell; }
    uint32 GetSrcItemId() const { return 0; }
    uint32 GetSrcItemCount() const { return 0; }
    uint32 GetClassicRequiredMoney() const { return 0; }
    uint32 GetRewChoiceItemsCount() const { return rewChoiceItemsCount; }
    int32 GetExpansion() const { return expansion; }
    std::string GetLogTitle() const { return {}; }
    bool IsPushedToPartyOnAccept() const { return pushedToPartyOnAccept; }
    std::vector<QuestObjective> const& GetObjectives() const { return objectives; }
};
""",
    "QuestPackets.h": """#pragma once
#include "ObjectMgr.h"

constexpr uint16 CMSG_QUEST_LOG_REMOVE_QUEST = 1;
constexpr uint16 CMSG_PUSH_QUEST_TO_PARTY = 2;

struct WorldPacket
{
    uint16 opcode = 0;
    explicit WorldPacket(uint16 op = 0) : opcode(op) {}
};

namespace WorldPackets::Quest
{
struct QuestLogRemoveQuest { uint8 Entry = 0; explicit QuestLogRemoveQuest(WorldPacket&&) {} };
struct PushQuestToParty { uint32 QuestID = 0; explicit PushQuestToParty(WorldPacket&&) {} };
}
""",
    "World.h": """#pragma once
#include "ObjectMgr.h"
constexpr uint32 MAX_QUEST_LOG_SIZE = 25;
enum WorldIntConfigs { CONFIG_QUEST_LOG_SIZE = 0 };
struct World { uint32 getIntConfig(int) const { return 25; } };
inline World g_world;
#define sWorld (&g_world)
""",
    "Player.h": """#pragma once
#include "QuestDef.h"
#include "QuestPackets.h"
#include "World.h"
#include <unordered_map>
#include <unordered_set>

struct Object {};
struct WorldObject : Object {};
struct WorldSession
{
    void HandleQuestLogRemoveQuest(WorldPackets::Quest::QuestLogRemoveQuest&) {}
    void HandlePushQuestToParty(WorldPackets::Quest::PushQuestToParty&) {}
};

struct Player : WorldObject
{
    ObjectGuid guid{};
    ObjectGuid sharingGuid{};
    uint32 sharedQuestId = 0;
    bool canTake = true;
    bool canAdd = true;
    bool canReward = false;
    bool inRaid = true;
    std::unordered_set<uint32> activeQuests;
    std::vector<std::pair<uint32, Object*>> addedQuests;
    bool clearedBeforeAdd = false;
    int castCount = 0;
    int acceptedReplies = 0;
    int rewardCalls = 0;

    ObjectGuid GetGUID() const { return guid; }
    WorldSession* GetSession() const { return nullptr; }
    uint32 GetItemCount(uint32) const { return 0; }
    int32 GetQuestObjectiveData(QuestObjective const&) const { return 0; }
    int32 GetQuestObjectiveData(uint32, int32) const { return 0; }
    int32 GetQuestLevel(Quest const*) const { return 10; }
    uint32 GetQuestSlotQuestId(uint16) const { return 0; }
    void RemoveActiveQuest(uint32) {}
    void AbandonQuest(uint32) {}
    bool SatisfyQuestLog(bool) const { return true; }
    bool CanTakeQuest(Quest const*, bool) const { return canTake; }
    bool CanAddQuest(Quest const*, bool) const { return canAdd; }
    void AddQuestAndCheckCompletion(Quest const* q, Object* giver)
    {
        clearedBeforeAdd = sharingGuid.IsEmpty() && sharedQuestId == 0;
        activeQuests.insert(q->GetQuestId());
        addedQuests.push_back({q->GetQuestId(), giver});
    }
    void CastSpell(Player*, uint32, bool) { ++castCount; }
    QuestStatus GetQuestStatus(uint32 qid) const { return activeQuests.count(qid) ? QUEST_STATUS_COMPLETE : QUEST_STATUS_NONE; }
    bool CanRewardQuest(Quest const*, bool) const { return canReward; }
    bool CanRewardQuest(Quest const*, LootItemType, uint32, bool) const { return canReward; }
    void RewardQuest(Quest const*, LootItemType, uint32, WorldObject*, bool) { ++rewardCalls; }
    ObjectGuid GetPlayerSharingQuest() const { return sharingGuid; }
    uint32 GetSharedQuestID() const { return sharedQuestId; }
    void SetQuestSharingInfo(ObjectGuid g, uint32 id) { sharingGuid = g; sharedQuestId = id; }
    void ClearQuestSharingInfo() { sharingGuid = ObjectGuid::Empty; sharedQuestId = 0; }
    void SendPushToPartyResponse(Player*, QuestPushReason, Quest const* = nullptr) { ++acceptedReplies; }
    bool IsInSameRaidWith(Player const*) const { return inRaid; }
    bool IsActiveQuest(uint32 qid) const { return activeQuests.count(qid) > 0; }
};

struct ObjectAccessor
{
    static inline std::unordered_map<uint64_t, Player*> players;
    static WorldObject* GetWorldObject(WorldObject const&, ObjectGuid) { return nullptr; }
    static Player* FindPlayer(ObjectGuid g)
    {
        auto it = players.find(g.raw);
        return it == players.end() ? nullptr : it->second;
    }
};
""",
}

CPP_TEST = r"""
#include "forever/src/host/TbQuestHelpers.h"
#include <cassert>

int main()
{
    Player sharer;
    sharer.guid = ObjectGuid{10};
    sharer.activeQuests.insert(42);
    sharer.activeQuests.insert(55);
    sharer.activeQuests.insert(77);
    sharer.activeQuests.insert(99);
    ObjectAccessor::players[sharer.guid.raw] = &sharer;

    Quest q42;
    q42.id = 42;
    q42.srcSpell = 1234;
    Quest q55;
    q55.id = 55;
    q55.srcSpell = 777;
    q55.pushedToPartyOnAccept = true;
    Quest q77;
    q77.id = 77;
    Quest q99;
    q99.id = 99;

    // 1. Policy refusal on matching popup clears pending share and leaves bot available for the next share.
    {
        Player bot;
        bot.guid = ObjectGuid{20};
        bot.SetQuestSharingInfo(sharer.guid, 42);
        auto res = tbhost::quest::ConfirmPartyAccept(&bot, 42, &q42, false);
        assert(res == tbhost::quest::ShareConfirm::PolicyRefused);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.GetSharedQuestID() == 0);
        assert(bot.addedQuests.empty());

        // Subsequent manual share for another quest is not blocked as busy and succeeds when allowed.
        bot.SetQuestSharingInfo(sharer.guid, 77);
        auto next = tbhost::quest::ConfirmPartyAccept(&bot, 77, &q77, true);
        assert(next == tbhost::quest::ShareConfirm::Taken);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].first == 77 && bot.addedQuests[0].second == nullptr);
    }

    // 2. Policy refusal on non-matching popup preserves an unrelated pending share.
    {
        Player bot;
        bot.guid = ObjectGuid{21};
        bot.SetQuestSharingInfo(sharer.guid, 99);
        auto res = tbhost::quest::ConfirmPartyAccept(&bot, 42, &q42, false);
        assert(res == tbhost::quest::ShareConfirm::NotPending);
        assert(bot.GetPlayerSharingQuest() == sharer.guid);
        assert(bot.GetSharedQuestID() == 99);
        assert(bot.addedQuests.empty());
    }

    // 3. Missing quest template clears matching pending share without touching unrelated ones.
    {
        Player bot;
        bot.guid = ObjectGuid{22};
        bot.SetQuestSharingInfo(sharer.guid, 99);
        assert(tbhost::quest::ConfirmPartyAccept(&bot, 42, nullptr, false) == tbhost::quest::ShareConfirm::NotPending);
        assert(bot.GetSharedQuestID() == 99);

        assert(tbhost::quest::ConfirmPartyAccept(&bot, 99, nullptr, false) == tbhost::quest::ShareConfirm::PolicyRefused);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.GetSharedQuestID() == 0);
    }

    // 4. Accepted confirmation clears pending share first, passes nullptr giver, and never casts source spell twice.
    {
        Player bot;
        bot.guid = ObjectGuid{23};
        bot.SetQuestSharingInfo(sharer.guid, 42);
        auto res = tbhost::quest::ConfirmPartyAccept(&bot, 42, &q42, true);
        assert(res == tbhost::quest::ShareConfirm::Taken);
        assert(bot.clearedBeforeAdd);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == nullptr);
        assert(bot.castCount == 0);
    }

    // 5. The share poll's own entry answers the game's automatic party offer as the confirm popup does: no giver, no second cast.
    {
        Player bot;
        bot.guid = ObjectGuid{24};
        bot.SetQuestSharingInfo(sharer.guid, 55);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::PartyConfirm);
        assert(res == tbhost::quest::ShareConfirm::Taken);
        assert(bot.clearedBeforeAdd);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == nullptr);
        assert(sharer.acceptedReplies == 0);
        assert(bot.castCount == 0);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.GetSharedQuestID() == 0);
    }

    // 6. Policy refusal of a party offer through the poll entry clears the pending share and takes nothing.
    {
        Player bot;
        bot.guid = ObjectGuid{25};
        bot.SetQuestSharingInfo(sharer.guid, 55);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, false, tbhost::quest::ShareOffer::PartyConfirm);
        assert(res == tbhost::quest::ShareConfirm::PolicyRefused);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.GetSharedQuestID() == 0);
        assert(bot.addedQuests.empty());
        assert(bot.castCount == 0);

        // The bot is free for the next share straight away.
        bot.SetQuestSharingInfo(sharer.guid, 55);
        assert(tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::PartyConfirm) ==
               tbhost::quest::ShareConfirm::Taken);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == nullptr);
    }

    // 7. An ineligible party offer is refused, its record cleared, and nothing is added.
    {
        Player bot;
        bot.guid = ObjectGuid{26};
        bot.canTake = false;
        bot.SetQuestSharingInfo(sharer.guid, 55);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::PartyConfirm);
        assert(res == tbhost::quest::ShareConfirm::Refused);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.addedQuests.empty());
    }

    // 8. A manual share takes the quest with the sharer as giver and answers him; AddQuest applies the source spell once.
    {
        Player bot;
        bot.guid = ObjectGuid{27};
        bot.SetQuestSharingInfo(sharer.guid, 42);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 42, &q42, true, tbhost::quest::ShareOffer::Manual);
        assert(res == tbhost::quest::ShareConfirm::Taken);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == &sharer);
        assert(sharer.acceptedReplies == 1);   // the sharer is answered, not the bot
        assert(bot.castCount == 0);
        assert(bot.GetSharedQuestID() == 0);
    }

    // 9. A refused manual share clears the pending record so the bot is not busy for the next one.
    {
        Player bot;
        bot.guid = ObjectGuid{28};
        bot.SetQuestSharingInfo(sharer.guid, 42);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 42, &q42, false, tbhost::quest::ShareOffer::Manual);
        assert(res == tbhost::quest::ShareConfirm::PolicyRefused);
        assert(bot.GetPlayerSharingQuest().IsEmpty());
        assert(bot.GetSharedQuestID() == 0);
        assert(bot.addedQuests.empty());
    }

    // 10. A share for another quest never consumes the pending one.
    {
        Player bot;
        bot.guid = ObjectGuid{29};
        bot.SetQuestSharingInfo(sharer.guid, 99);
        assert(tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::Manual) ==
               tbhost::quest::ShareConfirm::NotPending);
        assert(bot.GetPlayerSharingQuest() == sharer.guid);
        assert(bot.GetSharedQuestID() == 99);
        assert(bot.addedQuests.empty());
    }

    // 11. #458: a hand share of a quest marked to push itself to the party on accept is still a hand share. The sharer stays the
    // quest's giver and gets the accepted reply; the quest flag alone must not turn it into an automatic party confirmation.
    {
        Player bot;
        bot.guid = ObjectGuid{30};
        bot.SetQuestSharingInfo(sharer.guid, 55);
        sharer.acceptedReplies = 0;
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::Manual);
        assert(res == tbhost::quest::ShareConfirm::Taken);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == &sharer);
        assert(sharer.acceptedReplies == 1);
        assert(bot.castCount == 0);
        assert(bot.GetSharedQuestID() == 0);
    }

    // 12. The same quest offered by the game to the whole party keeps the no-giver path (#414).
    {
        Player bot;
        bot.guid = ObjectGuid{31};
        bot.SetQuestSharingInfo(sharer.guid, 55);
        sharer.acceptedReplies = 0;
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 55, &q55, true, tbhost::quest::ShareOffer::PartyConfirm);
        assert(res == tbhost::quest::ShareConfirm::Taken);
        assert(bot.addedQuests.size() == 1 && bot.addedQuests[0].second == nullptr);
        assert(sharer.acceptedReplies == 0);
    }

    // 13. A hand share whose sharer has left the party (or the bot has) is
    // refused, cleared, and answers nobody: the pending offer is stale.
    {
        Player bot;
        bot.guid = ObjectGuid{32};
        bot.inRaid = false;
        bot.SetQuestSharingInfo(sharer.guid, 42);
        sharer.acceptedReplies = 0;
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 42, &q42, true, tbhost::quest::ShareOffer::Manual);
        assert(res == tbhost::quest::ShareConfirm::Refused);
        assert(bot.GetPlayerSharingQuest().IsEmpty() && bot.GetSharedQuestID() == 0);
        assert(bot.addedQuests.empty());
        assert(sharer.acceptedReplies == 0);
    }

    // 14. A sharer who logged out is not silently replaced by the requester.
    {
        Player bot;
        bot.guid = ObjectGuid{33};
        bot.SetQuestSharingInfo(sharer.guid, 42);
        sharer.acceptedReplies = 0;
        ObjectAccessor::players.erase(sharer.guid.raw);
        auto res = tbhost::quest::AcceptShareDirect(&bot, nullptr, 42, &q42, true, tbhost::quest::ShareOffer::Manual);
        ObjectAccessor::players[sharer.guid.raw] = &sharer;
        assert(res == tbhost::quest::ShareConfirm::Refused);
        assert(bot.GetPlayerSharingQuest().IsEmpty() && bot.GetSharedQuestID() == 0);
        assert(bot.addedQuests.empty());
        assert(sharer.acceptedReplies == 0);
    }

    // 15. A currency-type choice reward is skipped rather than checked or handed out as an item.
    {
        Player bot;
        bot.canReward = true;
        Quest q;
        q.id = 101;
        q.rewChoiceItemsCount = 2;
        q.RewardChoiceItemId[0] = 395;
        q.RewardChoiceItemType[0] = LootItemType::Currency;
        q.RewardChoiceItemId[1] = 2589;
        q.RewardChoiceItemType[1] = LootItemType::Item;
        assert(!tbhost::quest::CanRewardWithChoice(&bot, &q, 0, false));
        assert(!tbhost::quest::CanStoreReward(&bot, &q, 0, false));
        assert(!tbhost::quest::RewardDirect(&bot, &q, 0, nullptr, true));
        assert(bot.rewardCalls == 0);

        assert(tbhost::quest::CanRewardWithChoice(&bot, &q, 1, false));
        assert(tbhost::quest::CanStoreReward(&bot, &q, 1, false));
        assert(tbhost::quest::RewardDirect(&bot, &q, 1, nullptr, true));
        assert(bot.rewardCalls == 1);
    }

    return 0;
}
"""


class PartyQuestGiverWiring(unittest.TestCase):
    def test_host_helper_confirms_without_a_giver(self):
        self.assertIn(HELPER_SIGNATURE, HELPERS)
        check_helper_takes_without_giver(HELPERS)

    def test_host_helper_clears_the_pending_share(self):
        check_helper_matches_and_clears_the_pending_share(HELPERS)

    def test_host_helper_casts_the_source_spell_once(self):
        check_helper_casts_the_source_spell_once(HELPERS)

    def test_confirm_action_goes_through_the_helper(self):
        check_action_uses_the_helper(ACCEPT)

    def test_share_poll_entry_delegates_party_accept(self):
        self.assertIn(SHARE_HELPER_FULL_SIGNATURE, HELPERS)
        check_share_entry_delegates_party_accept(HELPERS)

    def test_share_action_goes_through_the_entry(self):
        check_share_action_uses_the_entry(ACCEPT)

    def test_share_action_reads_the_recorded_offer(self):
        check_share_action_uses_the_recorded_offer(ACCEPT)

    def test_poll_drops_a_share_after_the_party_relation_gone(self):
        check_poll_drops_a_share_after_the_party_relation_gone(POLL)

    def test_bot_session_records_the_offer(self):
        check_bot_session_records_the_offer(SESSION_H, SESSION_CPP)

    def test_policy_refusal_behavior_in_cpp(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = pathlib.Path(tmp)
            fakes = tmp_path / "fakes"
            fakes.mkdir()
            for name, content in FAKE_HEADERS.items():
                (fakes / name).write_text(content, encoding="utf-8")
            src = tmp_path / "test_confirm.cpp"
            exe = tmp_path / "test_confirm"
            src.write_text(CPP_TEST, encoding="utf-8")
            subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", f"-I{fakes}", f"-I{ROOT}", str(src), "-o", str(exe)],
                check=True,
                capture_output=True,
                text=True,
            )
            subprocess.run([str(exe)], check=True, capture_output=True, text=True)

    def test_mutation_passes_the_giver_again(self):
        with self.assertRaises(AssertionError):
            check_helper_takes_without_giver(
                HELPERS.replace(
                    "bot->AddQuestAndCheckCompletion(quest, nullptr)",
                    "bot->AddQuestAndCheckCompletion(quest, bot->GetPlayerSharingQuest())",
                )
            )
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                    "bot->AddQuest( qInfo, requester );\n"
                    "    tbhost::quest::ShareConfirm const confirm = tbhost::quest::ShareConfirm::Taken;",
                )
            )
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                    "if (!bot->CanTakeQuest(qInfo, false))\n        return false;\n"
                    "    tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                )
            )
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                    "tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);\n"
                    "    if (qInfo->GetSrcSpell() > 0)\n"
                    "        bot->CastSpell(bot, qInfo->GetSrcSpell(), true);",
                )
            )

    def test_mutation_early_policy_return_leaves_share_pending(self):
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "p >> quest;",
                    "p >> quest;\n    if (!TortoiseBots::HireMayDoQuests(false))\n        return false;",
                )
            )
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "Quest const* qInfo = sObjectMgr->GetQuestTemplate(quest);",
                    "Quest const* qInfo = sObjectMgr->GetQuestTemplate(quest);\n    if (!qInfo)\n        return false;",
                )
            )
        with self.assertRaises(AssertionError):
            check_action_uses_the_helper(
                ACCEPT.replace(
                    "tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                    "if (ai::IsBannedQuest(qInfo->GetQuestId(), false))\n        return false;\n"
                    "    tbhost::quest::ShareConfirm const confirm = tbhost::quest::ConfirmPartyAccept(bot, quest, qInfo, policyAllows);",
                )
            )

    def test_mutation_leaves_the_share_pending(self):
        with self.assertRaises(AssertionError):
            check_helper_matches_and_clears_the_pending_share(
                HELPERS.replace("bot->ClearQuestSharingInfo();", "")
            )
        with self.assertRaises(AssertionError):
            check_helper_matches_and_clears_the_pending_share(
                HELPERS.replace("bot->GetSharedQuestID() != questId", "false")
            )
        with self.assertRaises(AssertionError):
            check_helper_matches_and_clears_the_pending_share(
                HELPERS.replace(
                    "    bot->ClearQuestSharingInfo();\n"
                    "    if (!allowAccept || !quest || quest->GetQuestId() != questId)\n"
                    "        return ShareConfirm::PolicyRefused;",
                    "    if (!allowAccept || !quest || quest->GetQuestId() != questId)\n"
                    "        return ShareConfirm::PolicyRefused;\n"
                    "    bot->ClearQuestSharingInfo();",
                )
            )

    def test_mutation_casts_the_source_spell_twice(self):
        with self.assertRaises(AssertionError):
            check_helper_casts_the_source_spell_once(
                HELPERS.replace(
                    "bot->AddQuestAndCheckCompletion(quest, nullptr);",
                    "bot->AddQuestAndCheckCompletion(quest, nullptr);\n"
                    "    if (quest->GetSrcSpell() > 0)\n"
                    "        bot->CastSpell(bot, quest->GetSrcSpell(), true);",
                )
            )

    def test_mutation_share_entry_bypasses_the_confirm_helper(self):
        branch = "    if (offer == ShareOffer::PartyConfirm)\n        return ConfirmPartyAccept(bot, questId, quest, allowAccept);\n"
        with self.assertRaises(AssertionError):
            check_share_entry_delegates_party_accept(
                HELPERS.replace("if (offer == ShareOffer::PartyConfirm)", "if (false)")
            )
        with self.assertRaises(AssertionError):
            # #458: the quest's own flag is not the offer kind.
            check_share_entry_delegates_party_accept(
                HELPERS.replace("offer == ShareOffer::PartyConfirm", "quest && quest->IsPushedToPartyOnAccept()")
            )
        with self.assertRaises(AssertionError):
            check_share_entry_delegates_party_accept(
                HELPERS.replace(
                    "return ConfirmPartyAccept(bot, questId, quest, allowAccept);",
                    "bot->AddQuestAndCheckCompletion(quest, requester);\n"
                    "        return ShareConfirm::Taken;",
                )
            )
        with self.assertRaises(AssertionError):
            check_share_entry_delegates_party_accept(
                HELPERS.replace(branch, "    if (offer == ShareOffer::PartyConfirm)\n        return ShareConfirm::Taken;\n")
            )
        with self.assertRaises(AssertionError):
            check_share_entry_delegates_party_accept(
                HELPERS.replace(
                    "    if (bot->GetPlayerSharingQuest().IsEmpty() || bot->GetSharedQuestID() != questId)\n"
                    "        return ShareConfirm::NotPending;\n"
                    "    if (offer == ShareOffer::PartyConfirm)",
                    "    bot->ClearQuestSharingInfo();\n"
                    "    if (offer == ShareOffer::PartyConfirm)",
                )
            )
        with self.assertRaises(AssertionError):
            check_share_entry_delegates_party_accept(
                HELPERS.replace(
                    "    bot->AddQuestAndCheckCompletion(quest, sharer ? static_cast<Object*>(sharer) : static_cast<Object*>(bot));\n"
                    "    return bot->GetQuestStatus(questId) != QUEST_STATUS_NONE ? ShareConfirm::Taken : ShareConfirm::Refused;",
                    "    bot->AddQuestAndCheckCompletion(quest, sharer ? static_cast<Object*>(sharer) : static_cast<Object*>(bot));\n"
                    "    if (quest->GetSrcSpell() > 0)\n"
                    "        bot->CastSpell(bot, quest->GetSrcSpell(), true);\n"
                    "    return bot->GetQuestStatus(questId) != QUEST_STATUS_NONE ? ShareConfirm::Taken : ShareConfirm::Refused;",
                )
            )

    def test_mutation_share_action_returns_before_the_entry(self):
        with self.assertRaises(AssertionError):
            check_share_action_uses_the_entry(
                ACCEPT.replace(
                    "p >> quest;",
                    "p >> quest;\n    if (!TortoiseBots::HireMayDoQuests(false))\n        return false;",
                )
            )
        with self.assertRaises(AssertionError):
            check_share_action_uses_the_entry(
                ACCEPT.replace(
                    "    bool const policyAllows =",
                    "    if (ai::IsBannedQuest(qInfo->GetQuestId(), false))\n        return false;\n"
                    "    bool const policyAllows =",
                )
            )
        with self.assertRaises(AssertionError):
            check_share_action_uses_the_entry(
                ACCEPT.replace(
                    "        tbhost::quest::AcceptShareDirect(bot, requester, quest, qInfo, policyAllows, QuestShareOfferOf(bot, quest));",
                    "        tbhost::quest::AcceptShareDirect(bot, requester, qInfo->GetQuestId(), qInfo);",
                )
            )
        with self.assertRaises(AssertionError):
            check_share_action_uses_the_entry(
                ACCEPT.replace(
                    "        tbhost::quest::AcceptShareDirect(bot, requester, quest, qInfo, policyAllows, QuestShareOfferOf(bot, quest));",
                    "        bot->AddQuestAndCheckCompletion(qInfo, requester);\n"
                    "        tbhost::quest::AcceptShareDirect(bot, requester, quest, qInfo, policyAllows, QuestShareOfferOf(bot, quest));",
                )
            )


if __name__ == "__main__":
    unittest.main()
