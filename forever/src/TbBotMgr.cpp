#include "host/TbCoreGlue.h"
#include "TbBotMgr.h"
#include "host/TbHostTravelPurposes.h"
#include "host/TbHostCatchUpPure.h"
#include "host/TbPerfGuard.h"
#include "host/TbTickBudgetPure.h"
#include "host/TbHostAltBots.h"
#include "host/TbAutoFood.h"
#include "host/TbFieldKit.h"
#include "host/TbHostGroupQuestPure.h"
#include "host/TbRaidGroupsPure.h"
#include "host/TbRaidLayout.h"
#include "host/TbHostCapitalErrands.h"
#include "host/TbHostDowntime.h"
#include "host/TbHostAhMarket.h"
#include "host/TbHostGuildMail.h"
#include "host/TbHostGuildJoin.h"
#include "host/TbHostAltGuild.h"
#include "host/TbHostCharterSign.h"
#include "host/TbHostTransport.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostGuildOrderDeliver.h"
#include "host/TbHostGuildOrderDisenchant.h"
#include "host/TbHostGuildOrderQueues.h"
#include "host/TbHostGuildOrderEnchant.h"
#include "host/TbHostFishing.h"
#include "host/TbHostProfession.h"
#include "host/TbHostThievery.h"
#include "host/TbHostProfessionUpkeep.h"
#include "host/TbHostWorldPvp.h"
#include "host/TbHostRitualFill.h"
#include "host/TbHostSummonFlow.h"
#include "host/TbHostShareMobs.h"
#include "host/TbHostQuestOffer.h"
#include "host/TbHostRelocate.h"
#include "host/TbHostSocial.h"
#include "runtime/GuildOrderStore.h"
#include "TbBotSession.h"
#include "AccountMgr.h"
#include "AreaTriggerDataStore.h"
#include "AreaTriggerPackets.h"
#include "AreaTriggerTemplate.h"
#include "CellImpl.h"
#include "CharacterPackets.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "QuestDef.h"
#include "GridNotifiers.h"
#include "Group.h"
#include "GroupMgr.h"
#include "InstanceScript.h"
#include "InstanceLockMgr.h"
#include "GridNotifiersImpl.h"
#include "ObjectMgr.h"
#include "CharacterCache.h"
#include "Config.h"
#include "Log.h"
#include "StringFormat.h"
#include "DB2Stores.h"
#include "Random.h"
#include "host/TbBotAppearancePure.h"
#include "host/TbEngineMapPure.h"
#include "host/run/TbRunFollowPure.h"
#include "host/TbLuaBotsPure.h"   // TBF-B1 finding 1: KeepInSnapshot, the provider's retention rule, also read here (game-free)
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "host/TbOrdersApi.h"     // TBF-B1 finding 7: ForgetBotRecords (the per-bot order record and ring)
#include "host/run/TbRunHooks.h"  // TBF-B1 finding 7: OnBotLogout (an ended run record goes with its leader)
#endif
#include "host/TbGameObjectUse.h"
#include "host/TbH4.h"            // H4: the server-side trigger gate of an `.tb enter map` entry (ServerAtGate)
#include "host/TbEnterPure.h"     // the entry job's core-free rules: the live route, the follower wait
#include "host/chat/TbChatIn.h"
#include "host/TbThrown.h"
#include "Map.h"
#include "MapManager.h"
#include "MiscPackets.h"
#include "MotionMaster.h"
#include "Corpse.h"
#include "host/TbPoolHelpers.h"
#include "host/TbPetHelpers.h"
#include "host/pool/TbPoolDb.h"
#include "host/pool/TbPoolDayRhythm.h"
#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "ObjectAccessor.h"
#include "Opcodes.h"
#include "Player.h"
#include "RealmList.h"
#include "ScriptMgr.h"
#include "World.h"
#include "WorldSession.h"
#include "WorldPacket.h"
#include "BattlenetAccountMgr.h"
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "playerbot/strategy/actions/ReviveFromCorpseAction.h"   // PickRepopEntrance: the door of a release inside a dungeon
#endif
#include <cmath>
#include <algorithm>
#include <chrono>
#include <future>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace TortoiseBots
{
namespace
{
constexpr uint32 ThinkIntervalMs = 500;
// The core waits 30 s for a bot to leave when its owner logs in to the same character. A normal character load is
// well under this, so a real session that is still loading after this long is waiting for us.
constexpr uint32 OwnerLoadingLimitMs = 2000;
// R11: how long a bot whose master is on a map it could not enter waits before it asks the core again (it also asks at once when the master changes map).
constexpr uint32 FollowRetryMs = 30000;
// N2: the catch-up teleport of one bot happens at most once per this long.
constexpr uint32 CatchUpCooldownMs = 30000;
// H4: an entry (a walk to the area trigger, the leader's wait, the teleport) that has not ended after this long is refused with `block=timeout`.
constexpr uint32 EntryTimeoutMs = 120000;
// H4: a bot inside a server-side trigger's shape waits for the core's own static spawn to teleport it. The trigger runs on
// every map tick, so a teleport the core refused (Player::TeleportTo returned false) leaves the bot standing there: after
// this long the entry says `teleport-refused` instead of running into the 120 s timeout.
constexpr uint32 ServerAtEnteringGraceMs = 5000;
// N2/N3: a commanded bot's body that has lain this long (TortoiseBots.Slice.DeadBackstopSeconds, 180 s) in a dungeon releases itself (at the entrance, the normal rule) whatever holds it: no rezzer able to
// resurrect, a commander on another map or a hold that never ends must not strand it (and keep the instance from resetting).
constexpr uint32 DeadBackstopDefaultMs = 180000;   // TortoiseBots.Slice.DeadBackstopSeconds
// H4: the walk to the trigger makes no progress (the best distance does not shrink by a yard) for this long: `block=stuck`.
constexpr uint32 EntryNoProgressMs = 20000;
// A bot the budget skipped gets the time since its own last turn when it runs
// next, so its AI delays count wall time, not only the ticks it was visited.
// Capped so a login or a long pause cannot replay a huge step into the engine.
constexpr uint32 MaxAiElapsedMs = 10000;

// The core's reason for refusing a far teleport (Map::PlayerCannotEnter, Maps/Map.cpp:1991-2037), in words.
std::string AbortReasonText(TransferAbortParams const& denied)
{
    char const* what = nullptr;
    switch (denied.Reason)
    {
        case TRANSFER_ABORT_ERROR: what = "error"; break;
        case TRANSFER_ABORT_MAX_PLAYERS: what = "the instance is full"; break;
        case TRANSFER_ABORT_NOT_FOUND: what = "instance not found"; break;
        case TRANSFER_ABORT_TOO_MANY_INSTANCES: what = "too many instances entered recently"; break;
        case TRANSFER_ABORT_ZONE_IN_COMBAT: what = "an encounter is in progress"; break;
        case TRANSFER_ABORT_INSUF_EXPAN_LVL: what = "the expansion is not available"; break;
        case TRANSFER_ABORT_DIFFICULTY: what = denied.MapDifficultyXConditionId ? "refused by an entry condition (a MapDifficultyXCondition failed)" :
            "no map difficulty data for the dungeon difficulty asked for (GetDownscaledMapDifficultyData found none)"; break;
        case TRANSFER_ABORT_NEED_GROUP: what = "a raid group is needed"; break;
        case TRANSFER_ABORT_MAP_NOT_ALLOWED: what = "map not allowed"; break;
        case TRANSFER_ABORT_LOCKED_TO_DIFFERENT_INSTANCE: what = "locked to a different instance"; break;
        case TRANSFER_ABORT_DIFFICULTY_NOT_FOUND: what = "difficulty not found"; break;
        default: break;
    }
    return what ? Trinity::StringFormat("{} (TransferAbortReason {})", what, uint32(denied.Reason))
                : Trinity::StringFormat("TransferAbortReason {}", uint32(denied.Reason));
}
}

namespace
{
// L8 (package L): reason TRANSFER_ABORT_DIFFICULTY has two sources (Maps/Map.cpp:2005: no MapDifficulty row, id 0; Player::Satisfy,
// Entities/Player/Player.cpp:21946: a failed MapDifficultyXCondition, id != 0). For the second, read the failed condition's PlayerCondition: a
// minimum level the player is under is "level too low for this instance (needs N)" (measured live: level 9 refused, 10 allowed for Ragefire
// Chasm); any other condition is "refused by an entry condition". The text of the other reasons is AbortReasonText's.
std::string EntryRefusalText(TransferAbortParams const& denied, uint32 mapId, Player* who)
{
    if (denied.Reason == TRANSFER_ABORT_DIFFICULTY && denied.MapDifficultyXConditionId && who)
    {
        if (MapEntry const* entry = sMapStore.LookupEntry(mapId))
        {
            Group* group = who->GetGroup();
            Difficulty const difficulty = group ? group->GetDifficultyID(entry) : who->GetDifficultyID(entry);
            if (MapDifficultyEntry const* mapDiff = sDB2Manager.GetDownscaledMapDifficultyData(mapId, difficulty))
                if (DB2Manager::MapDifficultyConditionsContainer const* conditions = sDB2Manager.GetMapDifficultyConditions(mapDiff->ID))
                    for (auto const& [order, condition] : *conditions)
                        if (int32(order) == denied.MapDifficultyXConditionId && condition)
                        {
                            if (condition->MinLevel && who->GetLevel() < condition->MinLevel)
                                return Trinity::StringFormat("level too low for this instance (needs {}) (TransferAbortReason {}, MapDifficultyXCondition {}, PlayerCondition {})",
                                    uint32(condition->MinLevel), uint32(denied.Reason), order, condition->ID);
                            return Trinity::StringFormat("refused by an entry condition (TransferAbortReason {}, MapDifficultyXCondition {}, PlayerCondition {})",
                                uint32(denied.Reason), order, condition->ID);
                        }
        }
        return Trinity::StringFormat("refused by an entry condition (TransferAbortReason {})", uint32(denied.Reason));
    }
    return AbortReasonText(denied);
}
}

// H4: the refusal in the words of `.tb state`'s `block=` key (spec section 6): level full locked difficulty not-found other (the guard answers below add
// teleporting, in-combat, dead, already-on-map). The text is EntryRefusalText's.
namespace
{
std::string EntryRefusalCode(TransferAbortParams const& denied, std::string const& text)
{
    switch (denied.Reason)
    {
        case TRANSFER_ABORT_DIFFICULTY:
            if (text.rfind("level too low", 0) == 0)
                return "level";
            return denied.MapDifficultyXConditionId ? "other" : "difficulty";
        case TRANSFER_ABORT_MAX_PLAYERS: return "full";
        case TRANSFER_ABORT_NOT_FOUND: return "not-found";
        case TRANSFER_ABORT_LOCKED_TO_DIFFERENT_INSTANCE:
        case TRANSFER_ABORT_ALREADY_COMPLETED_ENCOUNTER: return "locked";
        default: return "other";
    }
}
}

// N1 (package N): the ONE place the module asks the core whether a character may enter a map. Map::PlayerCannotEnter reaches InstanceMap::CannotEnter
// (Maps/Map.cpp:3151-3157), which ABORTS the server when the player already stands in the instance it is asked about (live: package L, twice). So the
// question is never asked for a character that is not in the world, is being teleported, or whose map id IS the one asked about. Returns the code and the
// reason in words; an empty code = the core has no objection (or the map is not a dungeon).
// H4 (C1): CanEnterMap (below) and the entry code both go through here: `grep PlayerCannotEnter forever/src` finds this one call.
BotMgr::EntryCheck BotMgr::CheckEntry(Player* who, uint32 mapId)
{
    if (!who || !who->IsInWorld())
        return { "other", "the character is not in the world" };
    if (who->IsBeingTeleported())
        return { "teleporting", "the character is being teleported" };
    if (who->GetMapId() == mapId)
        return { "already-on-map", "already on that map" };
    MapEntry const* target = sMapStore.LookupEntry(mapId);
    if (!target)
        return { "other", Trinity::StringFormat("map {} is not in the map store", mapId) };
    TransferAbortParams const denied = Map::PlayerCannotEnter(mapId, who);
    if (!denied)
    {
        // F-population: a free bot does not pile into a dungeon or raid past its size (dungeons 5, raids 10/20/40 by the map
        // row's player count). Commanded bots enter as a group of their own, under the core's group rules, not this cap.
        if (Instance().IsFreeBot(who->GetGUID()))
        {
            uint32 const cap = world::FreeMapCapFor(target->IsDungeon(), target->IsRaid(), target->MaxPlayers, Instance().GetFreeMapCaps());
            if (cap)
            {
                uint32 const present = Instance().FreeBotsOnMap(mapId);
                if (present >= cap)
                    return { "map-cap", Trinity::StringFormat("map {} already holds {} free bot(s): the cap is {}", mapId, present, cap) };
            }
        }
        return {};
    }
    std::string text = EntryRefusalText(denied, mapId, who);
    std::string code = EntryRefusalCode(denied, text);
    return { std::move(code), std::move(text) };
}

uint32 BotMgr::FreeBotsOnMap(uint32 mapId) const
{
    uint32 count = 0;
    for (ObjectGuid const guid : BotGuids())
    {
        if (!IsFreeBot(guid))
            continue;
        Player const* bot = FindBot(guid);
        if (bot && bot->GetMapId() == mapId)
            ++count;
    }
    return count;
}

// #842: Map::PlayerCannotEnter's rules for `who` entering the copy `copy`, read piece by piece for that copy and with no party change, so
// `.bot summon` can decide (h4::PlanSummonParty) on the state its join would make before it makes it. The difficulty is the copy's own;
// the owning-party test, the encounter-in-progress test (a bot is let in) and the hourly instance count (bots are not counted) are not
// read here: the rule owns the first, the core waives the other two for a bot. Player::Satisfy reads the bot's own party for the entry
// conditions' difficulty and the achievement leader; the core's own check in Player::TeleportTo, on the real party, stays the backstop.
BotMgr::CopyEntryFacts BotMgr::ReadCopyEntry(Player* who, Map* copy)
{
    CopyEntryFacts facts;
    InstanceMap* const instance = copy ? copy->ToInstanceMap() : nullptr;
    if (!who || !instance || who->IsGameMaster())
        return facts;
    uint32 const mapId = instance->GetId();
    MapEntry const* entry = instance->GetEntry();
    MapDifficultyEntry const* mapDiff = sDB2Manager.GetDownscaledMapDifficultyData(mapId, instance->GetDifficultyID());
    if (!entry || !mapDiff)
    {
        facts.accessCode = "difficulty";
        facts.accessText = "the instance has no difficulty row the bot could enter by";
        return facts;
    }
    TransferAbortParams params(TRANSFER_ABORT_NONE);
    if (!who->Satisfy(sObjectMgr->GetAccessRequirement(mapId, Difficulty(mapDiff->DifficultyID)), mapId, &params, true))
    {
        if (!params)
            params.Reason = TRANSFER_ABORT_ERROR;
        facts.accessText = EntryRefusalText(params, mapId, who);
        facts.accessCode = EntryRefusalCode(params, facts.accessText);
    }
    facts.needsRaidGroup = entry->IsRaid() && entry->Expansion() >= sWorld->getIntConfig(CONFIG_EXPANSION) &&
        !sWorld->getBoolConfig(CONFIG_INSTANCE_IGNORE_RAID);
    facts.full = instance->GetPlayersCountExceptGMs() >= instance->GetPlayerCapacity();
    if (InstanceLock const* lock = instance->GetInstanceLock())
        if (TransferAbortReason const reason = sInstanceLockMgr.CanJoinInstanceLock(who->GetGUID(), { entry, mapDiff }, lock); reason != TRANSFER_ABORT_NONE)
        {
            TransferAbortParams denied(reason);
            facts.lockText = EntryRefusalText(denied, mapId, who);
            facts.lockCode = EntryRefusalCode(denied, facts.lockText);
        }
    if (uint32 const cap = world::FreeMapCapFor(entry->IsDungeon(), entry->IsRaid(), entry->MaxPlayers, Instance().GetFreeMapCaps()))
    {
        uint32 const present = Instance().FreeBotsOnMap(mapId);
        if (present >= cap)
        {
            facts.freeCapReached = true;
            facts.freeCapText = Trinity::StringFormat("map {} already holds {} free bot(s): the cap is {}", mapId, present, cap);
        }
    }
    return facts;
}

// Returns "" when the core has no objection (or the map is not a dungeon), else the reason in words.
std::string BotMgr::CanEnterMap(Player* who, uint32 mapId)
{
    return CheckEntry(who, mapId).text;
}

// The record of a creation in flight. The session is declared before the player so the player goes first (it holds the session).
struct BotMgr::PendingCreation
{
    uint32 accountId = 0;
    std::string name;
    std::string surname;
    uint8 race = 0;
    uint8 playerClass = 0;
    uint8 gender = 0;
    std::shared_ptr<BotSession> session;
    std::shared_ptr<Player> player;
    LoginDatabaseTransaction loginTransaction;
    std::future<bool> commit;
};

namespace
{
void AppendSurnameUpdate(CharacterDatabaseTransaction& trans, uint64 guidLow, std::string const& surname)
{
    CharacterDatabasePreparedStatement* surnameStmt = CharacterDatabase.GetPreparedStatement(CHAR_UPD_CHAR_SURNAME);
    surnameStmt->setString(0, surname);
    surnameStmt->setUInt64(1, guidLow);
    trans->Append(surnameStmt);
}

// A bot running a guild order walks on its own whether it keeps a free kit
// or a master's: a dead body cannot, so the ghost rescue covers it too.
bool OrderDrivesBot(Player* bot)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    return bot && tbhost::guild_orders::OrderLegDrivesBot(bot->GetGUID().GetCounter());
#else
    (void)bot;
    return false; // the host order store is slice-only (TbHost*.cpp): no order drives a bot without it
#endif
}
} // namespace

BotMgr& BotMgr::Instance()
{
    static BotMgr instance;
    return instance;
}

void BotMgr::LoadConfig()
{
    _enabled = sConfigMgr->GetBoolDefault("TortoiseBots.Enable", true);
    _followDistance = sConfigMgr->GetFloatDefault("TortoiseBots.Spike.FollowDistance", 3.0f);
    _engineByDefault = sConfigMgr->GetBoolDefault("TortoiseBots.Slice.EngineByDefault", false);
    _raidsEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.Raid.Enable", false);
    _capitalErrandsEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.CapitalErrands", true);
    _duelPercent = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.DuelPercent", 25), 0, 100));
    _guildMailEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.GuildMail", true);
    _guildMailAllowMixed = sConfigMgr->GetBoolDefault("TortoiseBots.World.GuildMail.AllowMixedGuild", false);
    _guildsEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.Guilds", true);
    _guildFormingEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.GuildForming", false);
    _guildAcceptPlayers = sConfigMgr->GetBoolDefault("TortoiseBots.World.GuildAcceptPlayers", false);
    _guildAcceptMinLevel = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.GuildAcceptPlayers.MinLevel", 10), 1, 255));
    _groupQuestsEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.GroupQuests", true);
    _professionsEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.Professions", true);
    _fishingEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.Fishing", true);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    tbhost::altguild::LoadConfig();
    for (auto& entry : _bots)
        if (entry.second.session)
        {
            entry.second.session->SetGuildOfferSink(entry.second.owned ? tbhost::altguild::Enabled() : _guildsEnabled);
            entry.second.session->SetCharterOfferSink(!entry.second.owned && _guildsEnabled);
        }
    tbhost::thievery::LoadConfig(); // the host thievery services are slice-only, like their tick
    tbhost::downtime::LoadConfig(); // TortoiseBots.World.Downtime.* (off by default)
#endif
    _disenchantUpkeepEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.Disenchant", true);
    _enchantGearEnabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.EnchantGear", true);
    // R10 (S2): how long a bot waits for a master that logged out. Default 300 s, the hire lifecycle's own: AiPlayerbot.HireDisconnectGracePeriod,
    // default 300 (ai/playerbot/PlayerbotAIConfig.h:621, read at PlayerbotAIConfig.cpp:1050, capped at 3600 on the next line, used by
    // HireLifecycle::SweepGracePeriod, runtime/HireLifecycle.cpp:781-896). The same cap here; 0 = no grace, the bots log out with their master.
    int32 const graceSeconds = sConfigMgr->GetIntDefault("TortoiseBots.Slice.MasterGraceSeconds", 300);
    _masterGraceMs = uint32(std::clamp<int32>(graceSeconds, 0, 3600)) * 1000;
    _deadBackstopMs = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Slice.DeadBackstopSeconds", DeadBackstopDefaultMs / 1000), 10, 3600)) * 1000;
    // F-population: how many free bots one map of each kind holds before another free bot is refused its entry (0 = no cap).
    _freeMapCaps.dungeon = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Free.MaxPerMap.Dungeon", 5), 0, 1000));
    _freeMapCaps.raid10 = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Free.MaxPerMap.Raid10", 10), 0, 1000));
    _freeMapCaps.raid20 = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Free.MaxPerMap.Raid20", 20), 0, 1000));
    _freeMapCaps.raid40 = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.Free.MaxPerMap.Raid40", 40), 0, 1000));
    // #24: pool bots leave camps and quest mobs to the real players working them. The switch is OFF until the live rows prove it;
    // the radii, the workers one quest spot feeds and the give-up time are clamped by the policy (5-100, near-150, 1-10, 60-3600).
    world::ShareMobsConfig shareMobs;
    shareMobs.enabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.PoolShareMobs", false);
    shareMobs.nearYd = sConfigMgr->GetFloatDefault("TortoiseBots.World.PoolShareMobs.NearYd", 30.0f);
    shareMobs.farYd = sConfigMgr->GetFloatDefault("TortoiseBots.World.PoolShareMobs.FarYd", 60.0f);
    shareMobs.questSpotCap = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.PoolShareMobs.QuestSpotCap", 3), 0, 1000));
    shareMobs.giveUpSeconds = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.PoolShareMobs.GiveUpSeconds", 600), 0, 100000));
    _shareMobs = world::ClampShareMobsConfig(shareMobs);
    // #42: a pool bot that fights the same quest mob as a real player offers him a group. Off until the live rows prove it; the
    // five numbers are clamped by the pure rule (range 10-60 yd, cooldowns 5-240 and 1-120 min, invite 20-120 s, group 5-120 min).
    tbhost::quest_offer::QuestOfferConfig questOffer;
    questOffer.enabled = sConfigMgr->GetBoolDefault("TortoiseBots.World.QuestGroupOffer", false);
    questOffer.rangeYd = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.QuestGroupOffer.RangeYd", int32(tbhost::quest_offer::kDefaultRangeYd)),
        int32(tbhost::quest_offer::kMinRangeYd), int32(tbhost::quest_offer::kMaxRangeYd)));
    questOffer.playerCooldownMin = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.QuestGroupOffer.PlayerCooldownMin",
        int32(tbhost::quest_offer::kDefaultPlayerCooldownMin)), int32(tbhost::quest_offer::kMinPlayerCooldownMin), int32(tbhost::quest_offer::kMaxPlayerCooldownMin)));
    questOffer.botCooldownMin = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.QuestGroupOffer.BotCooldownMin",
        int32(tbhost::quest_offer::kDefaultBotCooldownMin)), int32(tbhost::quest_offer::kMinBotCooldownMin), int32(tbhost::quest_offer::kMaxBotCooldownMin)));
    questOffer.inviteExpireSec = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.QuestGroupOffer.InviteExpireSec",
        int32(tbhost::quest_offer::kDefaultInviteExpireSec)), int32(tbhost::quest_offer::kMinInviteExpireSec), int32(tbhost::quest_offer::kMaxInviteExpireSec)));
    questOffer.maxMinutes = uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("TortoiseBots.World.QuestGroupOffer.MaxMinutes",
        int32(tbhost::quest_offer::kDefaultMaxMinutes)), int32(tbhost::quest_offer::kMinMaxMinutes), int32(tbhost::quest_offer::kMaxMaxMinutes)));
    _questOfferConfig = tbhost::quest_offer::ClampQuestOfferConfig(questOffer);
    if (_engineByDefault && !engine::Built())
    {
        TC_LOG_WARN("tortoisebots", "BotMgr: TortoiseBots.Slice.EngineByDefault is 1 but the engine is not built in (TORTOISEBOTS_SLICE1 is off); bots use the spike behaviour");
        _engineByDefault = false;
    }
}

uint32 BotMgr::AccountOf(ObjectGuid characterGuid) const
{
    auto const itr = _bots.find(characterGuid);
    return itr == _bots.end() || !itr->second.session ? 0 : itr->second.session->GetAccountId();
}

bool BotMgr::AccountHasBot(uint32 accountId) const
{
    for (auto const& entry : _bots)
        if (entry.second.session->GetAccountId() == accountId)
            return true;
    return false;
}

uint32 BotMgr::OwnedBotsOf(uint32 ownerBnet) const
{
    // Every state counts (loading, in the world, away, on its way out): the cap is the Battle.net account's, whichever of its
    // characters or game accounts added the bot.
    if (ownerBnet == 0)
        return 0;
    uint32 count = 0;
    for (auto const& [guid, bot] : _bots)
        if (bot.owned && bot.ownerBnet == ownerBnet)
            ++count;
    return count;
}

std::vector<uint32> BotMgr::BotAccounts() const
{
    std::vector<uint32> accounts;
    accounts.reserve(_bots.size());
    for (auto const& entry : _bots)
        accounts.push_back(entry.second.session->GetAccountId());
    std::sort(accounts.begin(), accounts.end());
    accounts.erase(std::unique(accounts.begin(), accounts.end()), accounts.end());
    return accounts;
}

namespace
{
bool InFivePlayerInstance(Player* who)
{
    return who && who->GetMap() && who->GetMap()->IsDungeon() && !who->GetMap()->IsRaid();
}

// A join that would turn the party into a raid must not while one of its members is inside a five-player instance: the core
// credits a raid group with no non-raid quest, so converting would silently stop the dungeon's quests for the party.
bool PartyInFivePlayerInstance(Group* group)
{
    if (!group)
        return false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (InFivePlayerInstance(ObjectAccessor::FindConnectedPlayer(slot.guid)))
            return true;
    return false;
}
}

std::string BotMgr::Login(ObjectGuid characterGuid, ObjectGuid master, bool free, bool pool, bool owned, bool engine, bool allowRaid)
{
    if (!_enabled)
        return "TortoiseBots.Enable is 0";
    if (characterGuid.IsEmpty())
        return "no such character";
    if (_bots.count(characterGuid))
        return "that bot is already logged in or loading";
    if (free && !master.IsEmpty())
        return "a free bot has no master";
    if (pool && !free)
        return "a pool bot is a free bot";
    if (ObjectAccessor::FindConnectedPlayer(characterGuid))
        return "that character is already in the world";

    uint32 const accountId = sCharacterCache->GetCharacterAccountIdByGuid(characterGuid);
    if (!accountId)
        return "that character has no account";
    // D2: one session per account. The check is here, where the session is made, so no caller can put two characters of an
    // account in the world at once (the pool's scheduler sees the same rule through AccountHasBot).
    // D-3 (amended: owner = Battle.net account): an owned login needs its owner (the master) in the world now, and is stamped with the
    // owner's Battle.net account. It may share a game account with other bots only when that game account is the owner's and every bot
    // already on it is an owned bot of the same owner; a pool or a stranger's bot on the account keeps the one-bot rule. Fail closed.
    uint32 ownerBnet = 0;
    if (owned)
    {
        Player* owner = ObjectAccessor::FindPlayer(master);
        if (!owner || !owner->IsInWorld() || !owner->GetSession())
            return "the owner is not in the world";
        ownerBnet = owner->GetSession()->GetBattlenetAccountId();
        if (ownerBnet == 0)
            return "the owner has no Battle.net account";
    }
    if (AccountHasBot(accountId))
    {
        bool share = owned && Battlenet::AccountMgr::GetIdByGameAccount(accountId) == ownerBnet;
        for (auto const& [guid, other] : _bots)
            if (share && other.session->GetAccountId() == accountId && (!other.owned || other.ownerBnet != ownerBnet))
                share = false;
        if (!share)
            return "another bot of that account is already logged in or loading";
    }

    std::string accountName;
    if (!AccountMgr::GetName(accountId, accountName))
        accountName = "account" + std::to_string(accountId);

    Bot bot;
    bot.session = std::make_shared<BotSession>(accountId, std::move(accountName));
    // R10 (S3): the engine hears of every teleport the session acknowledges for this bot (looked up by guid at the time: the brain comes and goes).
    // #1062: so does the grounding watcher, which the manager skips while the bot is teleporting: a teleport during a grounding fall is never
    // taken for the fall's landing.
    bot.session->SetTeleportAckHook([this, characterGuid]()
    {
        kb::NoteTeleport(characterGuid);
        if (auto itr = _bots.find(characterGuid); itr != _bots.end() && itr->second.brain)
            engine::HandleTeleportAck(itr->second.brain.get());
    });
    bot.master = master;
    bot.free = free;
    bot.pool = pool;
    bot.owned = owned;
    bot.ownerBnet = ownerBnet;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // An owned alt's guild offers are captured behind its switch; every other bot answers a charter offer through
    // the host's pool/free service while guilds are on. A pool bot's invites are captured too: the core keeps only
    // the guild id, and a pool bot or a hire in a player's party answers by who sent it (TickPartyBotGuild).
    if (owned)
        bot.session->SetGuildOfferSink(tbhost::altguild::Enabled());
    else
    {
        bot.session->SetCharterOfferSink(_guildsEnabled);
        bot.session->SetGuildOfferSink(_guildsEnabled);
    }
#endif
    // TBF-B1 (review finding 5): the API's `owner` is the Battle.net account that owns the bot's CHARACTER: the session already
    // carries it (BotSession hands WorldSession Battlenet::AccountMgr::GetIdByGameAccount(accountId) once, at login), so every path
    // (`.bot add` by the owner or a GM, `.tb login`, the pool) reports the character's own account, never the adder's and never 0.
    bot.characterBnet = bot.session->GetBattlenetAccountId();
    bot.wantParty = !master.IsEmpty();
    bot.allowRaid = allowRaid;
    // A free bot always runs the engine: there is no spike behaviour that grinds, rests and corpse-runs.
    // An owned bot always runs the engine too: `.bot` orders and chat need it. A hire asks for it explicitly.
    bot.useEngine = _engineByDefault || free || owned || engine;
    // A bot with no master has nothing to follow, so an engine for it is the free kit (engine::Create refuses a
    // masterless brain without the free flag, and PlayerbotAI's default strategies read the free flag). A login that
    // asks for the engine without naming a master therefore starts a free bot; with the engine off it stands.
    if (bot.useEngine && bot.master.IsEmpty())
        bot.free = true;
    if (bot.wantParty)
    {
        // Count the bots that are on their way into the group as well, so a run of logins is not all accepted just because none
        // has joined yet. A party holds five; with TortoiseBots.Raid.Enable a full party becomes a raid at the join and a raid holds 40.
        uint32 members = 1;
        bool isRaid = false;
        bool inInstance = false;
        if (Player* leader = ObjectAccessor::FindPlayer(master))
            if (Group* group = leader->GetGroup())
            {
                isRaid = group->isRaidGroup();
                members = group->GetMembersCount();
                inInstance = PartyInFivePlayerInstance(group);
            }
        for (auto const& [guid, other] : _bots)
            if (other.wantParty && other.master == master)
                ++members;
        raidgroups::JoinPlan const plan = raidgroups::PlanJoin(_raidsEnabled && allowRaid, isRaid, members, inInstance);
        if (plan.code == "raids-off")
            return _raidsEnabled ? "the master leads a raid and this login keeps 5-man parties (.tb login <bot> <master> joins a raid)"
                                 : "the master leads a raid and TortoiseBots.Raid.Enable is 0: the bot is not logged in";
        if (plan.code == "party-full")
            return _raidsEnabled ? Trinity::StringFormat("the party of that master is full ({} members at most; this login keeps 5-man parties: .tb login <bot> <master> makes a raid)", uint32(MAX_GROUP_SIZE))
                                 : Trinity::StringFormat("the party of that master is full ({} members at most; TortoiseBots.Raid.Enable = 1 lets it become a raid)", uint32(MAX_GROUP_SIZE));
        if (plan.code == "raid-full")
            return Trinity::StringFormat("the raid of that master is full ({} members)", uint32(MAX_RAID_SIZE));
        if (plan.code == "party-in-instance")
            return "a member of that master's party is inside a five-player instance: a raid group gets no credit for a five-player instance's quests, so the party was left as it is (leave the instance first)";
    }
    if (!bot.session->BeginLogin(characterGuid))
        return "the login could not be started (see the server log)";

    _bots.emplace(characterGuid, std::move(bot));
    _knownBots.insert(characterGuid);
    TC_LOG_INFO("tortoisebots", "BotMgr: login started for {} (account {})", characterGuid.ToString(), accountId);
    return {};
}

bool BotMgr::Logout(ObjectGuid characterGuid, char const* reason)
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return false;
    itr->second.session->RequestLogout(reason);
    return true;
}

bool BotMgr::LoginPending(ObjectGuid characterGuid) const
{
    auto itr = _bots.find(characterGuid);
    return itr != _bots.end() && itr->second.session && itr->second.session->LoginPending();
}

bool BotMgr::LogoutRequested(ObjectGuid characterGuid) const
{
    auto itr = _bots.find(characterGuid);
    return itr != _bots.end() && itr->second.session && itr->second.session->LogoutRequested();
}

void BotMgr::LogoutAll(char const* reason)
{
    for (auto& [guid, bot] : _bots)
        bot.session->RequestLogout(reason);
}

std::string BotMgr::JoinParty(Player* bot, Player* master, bool allowRaid)
{
    if (bot == master)
        return "a bot cannot be its own master";
    if (!bot->IsInWorld() || !master->IsInWorld())
        return "both characters must be in the world";

    Group* group = master->GetGroup();
    // Without TortoiseBots.Raid.Enable the host keeps 5-man parties: a raid is refused even when the bot is already in it. With it, only the
    // explicit `.tb login`, `.tb group`, `.tb party` and `.bot add` under a cap above 4 (allowRaid) make or fill a raid; the automatic joins
    // (the free-bot quest groups, the hire flow, a stored commander binding's restore) keep the 5-man refusal, so they never turn a bound or
    // running party into a raid.
    bool const raidsEnabled = Instance().RaidsEnabled() && allowRaid;
    if (group && group->isRaidGroup() && !raidsEnabled)
        return Instance().RaidsEnabled() ? "the master leads a raid and this join keeps 5-man parties (.tb group or .tb party add to a raid)"
                                         : "the master leads a raid and TortoiseBots.Raid.Enable is 0: the bot was not added";
    if (group && bot->GetGroup() == group)
        return {};                                   // already in it
    if (bot->GetGroup() || bot->GetGroupInvite())
        return "the bot is already in another party (use .tb ungroup first)";
    if (master->GetGroupInvite())
        return "the master has a pending party invite";
    bool convertFirst = false;
    if (group)
    {
        if (!group->IsLeader(master->GetGUID()))
            return "the master is not the leader of its party";
        // Counted here and not through Group::IsFull, which is the raid's 40 for a raid and the party's five otherwise.
        // The newcomer is not in the group yet, so its own map counts too: a bot logging in inside a five-player instance must
        // not turn an outside party into a raid either.
        bool const inInstance = PartyInFivePlayerInstance(group) || InFivePlayerInstance(bot);
        raidgroups::JoinPlan const plan = raidgroups::PlanJoin(raidsEnabled, group->isRaidGroup(), group->GetMembersCount(), inInstance);
        if (plan.code == "party-full")
            return Instance().RaidsEnabled()
                ? Trinity::StringFormat("the party is full ({} members at most; this join keeps 5-man parties: .tb group or .tb party make it a raid)", uint32(MAX_GROUP_SIZE))
                : Trinity::StringFormat("the party is full ({} members at most; TortoiseBots.Raid.Enable = 1 lets it become a raid)", uint32(MAX_GROUP_SIZE));
        if (plan.code == "raid-full")
            return Trinity::StringFormat("the raid is full ({} members)", uint32(MAX_RAID_SIZE));
        if (plan.code == "party-in-instance")
            return "a member of the party is inside a five-player instance: a raid group gets no credit for a five-player instance's quests, so the party was left as it is (leave the instance first)";
        convertFirst = plan.step == raidgroups::JoinStep::ConvertThenAdd;
        // A party with a commander binding or a run ends it when it becomes a raid (End::GroupRaid; a run needs a party): an explicit join
        // does not do that by the way. `.tb raid <leader>` converts on purpose.
        std::string blocked;
        if (convertFirst && h3::RaidConvertBlocked(group, blocked))
            return blocked;
    }

    // The invite, as HandlePartyInviteOpcode makes it: a new group is not created or saved until the first accept.
    bool createdHere = false;
    if (!group)
    {
        group = new Group();
        if (!group->AddLeaderInvite(master))
        {
            delete group;
            return "the core refused the leader's invite";
        }
        if (!group->AddInvite(bot))
        {
            group->RemoveAllInvites();
            delete group;
            return "the core refused the invite";
        }
    }
    else if (!group->AddInvite(bot))
        return "the core refused the invite";

    // A sixth member: the party becomes a raid first, as the client's own "convert to raid" does it (the leader keeps the lead, the five
    // stay in subgroup 1, the newcomer takes the next free seat).
    if (convertFirst)
        group->ConvertToRaid();

    // The accept, as HandlePartyInviteResponseOpcode (Accept = true) does it.
    group->RemoveInvite(bot);
    if (!group->IsCreated())
    {
        group->RemoveInvite(master);
        group->Create(master);
        sGroupMgr->AddGroup(group);
        createdHere = true;
    }
    if (!group->AddMember(bot))
    {
        // R10 (S1): a group this call made is saved (Group::Create writes it) and holds only the master now: take it down again, so the master is not
        // left in a persisted one-member group nobody asked for (Group::Disband removes the saved rows, the group manager's entry and the group itself;
        // `group` is gone after it). A group the master already had is left as it was.
        if (createdHere)
        {
            group->Disband(true);
            master->RemovePlayerFlag(PLAYER_FLAGS_GROUP_LEADER);   // Group::Create set it; the core clears it again only when the player loads (_LoadGroup)
            TC_LOG_ERROR("tortoisebots", "BotMgr: the party made for {} was disbanded again: the core refused to add {}", master->GetName(), bot->GetName());
        }
        return "the core refused to add the bot to the party";
    }
    group->BroadcastGroupUpdate();
    return {};
}

// W1 (review): a bot has one identity, and a master wins. A free bot that is handed a master stops being free at that moment: the
// autonomous kit and the ghost bookkeeping go, and it plays for the master until `.tb free on` says otherwise. Every path that binds a
// master lands here (`.tb group`, the commander binding, a run, the engine's adoption), so none of them can leave a bot both commanded
// and free. The engine needs the master pointer before its kit is rebuilt (the factory reads the free flag, so the flag goes first).
void BotMgr::BindMaster(Bot& bot, ObjectGuid master)
{
    if (!master.IsEmpty() && bot.free)
    {
        bot.free = false;
        bot.freeBeforeMaster = true;
        bot.ghostRescue.Reset();
        bot.ghostYd = -1.0f;
        bot.rescuedThisDeath = false;
        bot.ghostReviveSent = false;
        bot.rescueDeathTime = 0;
        bot.lastRescueAt = 0;
        if (bot.brain)
            engine::BindMaster(bot.brain.get(), ObjectAccessor::FindPlayer(master));
        Player* me = bot.session->GetPlayer();
        TC_LOG_INFO("tortoisebots", "BotMgr: {} is no longer a free bot (a master is bound)", me ? me->GetName() : bot.session->GetCharacterGuid().ToString());
    }
    bot.master = master;
    bot.masterAway = false;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // An owned alt playing on its own that the owner's account takes back is a companion again (TB OnMasterBound).
    if (!bot.master.IsEmpty())
        if (Player* me = bot.session->GetPlayer())
            tbhost::altbots::OnMasterBound(me, ObjectAccessor::FindPlayer(bot.master));
#endif
}

std::string BotMgr::GroupWith(ObjectGuid botGuid, ObjectGuid masterGuid, bool allowRaid)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return "not a logged-in bot";
    Player* bot = FindBot(botGuid);
    Player* master = ObjectAccessor::FindPlayer(masterGuid);
    if (!bot)
        return "the bot is not in the world yet";
    if (!master)
        return "the master is not in the world";
    std::string const error = JoinParty(bot, master, allowRaid);
    if (!error.empty())
        return error;
    BindMaster(itr->second, masterGuid);
    itr->second.wantParty = false;
    return {};
}

std::string BotMgr::Ungroup(ObjectGuid botGuid)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return "not a logged-in bot";
    Player* bot = FindBot(botGuid);
    if (!bot)
        return "the bot is not in the world";
    if (!bot->GetGroup())
        return "the bot is not in a party";
    bot->RemoveFromGroup();
    itr->second.master = ObjectGuid::Empty;
    itr->second.wantParty = false;
    itr->second.masterAway = false;
    return {};
}

std::string BotMgr::SetEngine(ObjectGuid characterGuid, bool on)
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return "not a logged-in bot";
    Bot& bot = itr->second;
    if (on)
    {
        if (!engine::Built())
            return "the engine is not built in (TORTOISEBOTS_SLICE1 is off)";
        if (bot.master.IsEmpty() && !bot.free)
        {
            // A bot with no master runs the engine only as a free bot (engine::Create refuses a masterless brain
            // without the free flag): marking it without switching the free kit on would report success while the
            // bot stands, as the spike does for a masterless bot.
            Player* me = bot.session->GetPlayer();
            if (me && me->GetGroup())
                return "the bot has no master and is in a party: a free bot plays alone";
            bot.free = true;
            bot.freeBeforeMaster = false;
            TC_LOG_INFO("tortoisebots", "BotMgr: {} runs the engine without a master: it is a free bot", me ? me->GetName() : characterGuid.ToString());
        }
        // Marked again after a failure: try to build the brain once more.
        bot.useEngine = true;
        bot.engineFailed = false;
        bot.engineNote.clear();
        return {};
    }

    bot.useEngine = false;
    bot.engineFailed = false;
    bot.engineNote.clear();
    if (bot.brain)
    {
        DropBrain(bot);
        // The engine's movement and attack state is left behind: start clean, the spike's Think takes over.
        if (Player* me = bot.session->GetPlayer(); me && me->IsInWorld())
        {
            me->AttackStop();
            me->GetMotionMaster()->Clear();
        }
        bot.following = false;
        bot.chasing.Clear();
    }
    return {};
}

std::vector<std::string> BotMgr::DescribeBrain(ObjectGuid characterGuid) const
{
    std::vector<std::string> lines;
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return lines;
    Bot const& bot = itr->second;
    if (bot.masterAway)
    {
        lines.push_back("brain: none (detached)");
        lines.push_back(Trinity::StringFormat("master away, {} s left", (bot.graceLeftMs + 999) / 1000));
    }
    else if (bot.brain)
    {
        lines.push_back("brain: engine");
        for (std::string const& line : engine::Describe(bot.brain.get()))
            lines.push_back(line);
    }
    else if (bot.engineFailed)
        lines.push_back("brain: spike (engine requested, not running: " + bot.engineNote + ")");
    else if (bot.useEngine)
        lines.push_back(bot.free ? "brain: spike (engine requested, the free kit builds it on the next tick)"
                                 : "brain: spike (engine requested, waiting for the bot to be placed next to its master)");
    else
        lines.push_back("brain: spike");
    if (bot.entry.active)
        lines.push_back(Trinity::StringFormat("entry: area trigger {} -> map {}, {}{}", bot.entry.triggerId, bot.entry.targetMap, bot.entry.phase, bot.entry.direct ? " (direct teleport)" : ""));
    if (!bot.block.empty())
        lines.push_back("last refusal: " + bot.block + " (" + bot.blockText + ")");
    if (bot.followBlocked)
        lines.push_back(Trinity::StringFormat("follow: blocked, the master is on map {} (instance {}) and the bot cannot go there: {}; asks again in {} s or when the master changes map",
            bot.followBlockedMap, bot.followBlockedInstance, bot.followBlockedWhy, (bot.followRetryMs + 999) / 1000));
    return lines;
}

void BotMgr::DropBrain(Bot& bot)
{
    // The engine's registry entry and the AI go before the Player does (see PlayerbotAIAdapter::Shutdown).
    bot.brain.reset();
}

void BotMgr::DetachFromMaster(Bot& bot)
{
    DropBrain(bot);
    // A battleground holds the bot until the match is over or the battleground module takes it out: logging out here would pull a
    // participant out of a running match. A queue entry does not hold it: the battleground module takes a bot out of a queue whose
    // human is gone, and a bot left waiting in a queue forever is a worse leak than a re-queue. UpdateMasterAway retries once it is
    // out.
    bool const held = [&]
    {
        Player* me = bot.session->GetPlayer();
        return me && me->IsInWorld() && me->InBattleground();
    }();
    if (_masterGraceMs == 0 && !held)
    {
        bot.master = ObjectGuid::Empty;
        bot.wantParty = false;
        if (!bot.session->LogoutRequested())
            bot.session->RequestLogout("the master left the game");
        return;
    }
    if (bot.masterAway)
        return;
    bot.masterAway = true;
    bot.masterSeenGone = false;
    bot.graceLeftMs = _masterGraceMs;
    bot.following = false;
    bot.chasing.Clear();
    bot.trail.clear();
    // Stop what the engine or the follow was doing: nothing steers the bot now. It stays where it is, in its party.
    if (Player* me = bot.session->GetPlayer(); me && me->IsInWorld())
    {
        me->AttackStop();
        me->GetMotionMaster()->Clear();
    }
    TC_LOG_INFO("tortoisebots", "BotMgr: the master of {} is away: the bot stays and waits {} s for it", bot.session->GetCharacterGuid().ToString(), _masterGraceMs / 1000);
}

bool BotMgr::UpdateMasterAway(Bot& bot, uint32 diff)
{
    Player* master = ObjectAccessor::FindPlayer(bot.master);
    if (!master)
        bot.masterSeenGone = true;
    // The master's own logout runs in an update of its own session: until it has been missing once, a master that is still found is the one on
    // its way out, not one that came back.
    if (master && bot.masterSeenGone)
    {
        bot.masterAway = false;
        bot.masterSeenGone = false;
        bot.graceLeftMs = 0;
        bot.placed = false;      // stand next to the master again (Think teleports it when it is on another map or far away)
        Player* me = bot.session->GetPlayer();
        if (me && me->IsInWorld())
        {
            // The master is in the saved party when it was a real player (the core keeps a logged-out member): nothing to do. A party that does not
            // hold the master any more (it was a bot, which leaves its party when it leaves the world) is left, and Think joins the master's own.
            if (Group* group = me->GetGroup(); group && !group->IsMember(master->GetGUID()))
                me->RemoveFromGroup(GROUP_REMOVEMETHOD_LEAVE);
            if (!me->GetGroup())
                bot.wantParty = true;
        }
        TC_LOG_INFO("tortoisebots", "BotMgr: the master of {} is back: the bot follows again", bot.session->GetCharacterGuid().ToString());
        return true;
    }

    if (bot.graceLeftMs > diff)
    {
        bot.graceLeftMs -= diff;
        return false;
    }
    // A running match holds the bot: the battleground module leaves it (master-gone) and this pass logs it out afterwards. A queue
    // entry does not: the module took the bot out of the queue already, and waiting for it here would keep the bot forever.
    if (Player* me = bot.session->GetPlayer())
        if (me->IsInWorld() && me->InBattleground())
        {
            bot.graceLeftMs = 0;
            return false;
        }
    bot.graceLeftMs = 0;
    bot.masterAway = false;
    bot.master = ObjectGuid::Empty;
    bot.wantParty = false;
    if (!bot.session->LogoutRequested())
        bot.session->RequestLogout("the master did not come back within the grace period");
    return false;
}

void BotMgr::OnPlayerLogout(Player* player)
{
    // PlayerScript::OnLogout runs inside WorldSession::LogoutPlayer, before the Player is deleted: the last point at
    // which the engine can still be taken down in the order the legacy code requires. Covers the logouts the core
    // starts by itself as well as ours.
    ObjectGuid const leaving = player->GetGUID();
    kb::Forget(leaving);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // The owning player is leaving: no window it opened outlives it.
    if (WorldSession* session = player->GetSession())
        tbhost::downtime::OnOwnerLogout(session->GetBattlenetAccountId());
#endif

    // The bots whose MASTER is the player logging out (R9, findings R1'): their engines hold a pointer to it (the engine re-checks it by guid
    // every tick, so it is safe today; this is the defence). R10 (S2): the original keeps hired bots through the master's disconnect and reunites them
    // (HireLifecycle, the disconnect grace), so the bot is DETACHED, not logged out: the brain goes (its master pointer with it), the bot stays in the
    // world and in its party, keeps the master's guid, and DetachFromMaster starts the grace. A bot that is already on its way out (server shutdown,
    // the account owner logging in) is not detached: its brain goes and its master is cleared, as in R9.
    for (auto& [guid, bot] : _bots)
    {
        if (guid == leaving || bot.master != leaving)
            continue;
        // #42: a quest buddy exists only while its player is there. The offer tick leaves the party and hands the bot back
        // to the pool; no grace and no logout, whatever MasterGraceSeconds is.
        if (bot.questBuddy)
        {
            DropBrain(bot);
            bot.wantParty = false;
            continue;
        }
        // D-3: an owned bot is in the world only while its owner is: no grace, it leaves with the owner (a pending login too: the
        // session logs the Player out as soon as its load finishes).
        if (bot.session->LogoutRequested() || bot.owned)
        {
            DropBrain(bot);
            bot.master = ObjectGuid::Empty;
            bot.wantParty = false;
            if (!bot.session->LogoutRequested())
                bot.session->RequestLogout("its owner left the world");
            continue;
        }
        DetachFromMaster(bot);
    }

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // #42: the offer memory and any quest-buddy binding go with the character. A buddy's player is released here, before the
    // early return below: a real player is not in `_bots`, and the bot must still get back to the pool.
    if (IsKnownBot(leaving))
        tbhost::quest_offer::ForgetBot(leaving);
    else
        tbhost::quest_offer::ForgetPlayer(leaving);
#endif

    auto itr = _bots.find(leaving);
    if (itr == _bots.end())
        return;
    chatin::Forget(leaving);     // S1-R2: the bot's chat inbox and its counters go with it (a later bot reusing the guid starts clean)
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // TBF-B1 (review finding 7): the bot's per-bot order records go with it (nothing leaks across a relog), and every sequence they
    // still owed ends `fail:logged-out` here, while the errand state it names still exists.
    h3::ForgetBotRecords(player);
    tbhost::prof::ClearBotErrands(leaving);
    tbhost::travel::ForgetGatherProbes(leaving.GetCounter());   // #302: its gather probe results go with it
    tbhost::errands::ClearBotCapitalErrands(leaving);
    tbhost::downtime::OnBotLogout(leaving);
    tbhost::ah_market::ClearBotAhMarket(leaving);
    tbhost::guild_mail::ClearBotGuildMail(leaving);
    tbhost::guildjoin::ForgetBot(leaving);
    tbhost::social::ForgetBot(leaving);
    tbhost::altguild::Forget(leaving);
    tbhost::thievery::ForgetBot(leaving.GetCounter());
    tbhost::sharemobs::ForgetBot(leaving.GetCounter());
#endif
    DropBrain(itr->second);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // #809: the logout is the member's leave, and the run tick never reads it (the removal below takes the bot out of the party): the event
    // is written here, while the run can still see it as its member.
    run::NoteMemberLeft(player);
    // #815: a bot of a bot-led run's party is remembered with its leader, so its next login puts it back into that party (before the removal below).
    run::NoteRelogLeave(player);
#endif
    // A bot that leaves the world leaves its party too (a dismissed hire): the core keeps a logged-out member in the saved group, which
    // would count against the party's five seats at the next login and re-form a party nobody asked for.
    if (player->GetGroup())
        player->RemoveFromGroup(GROUP_REMOVEMETHOD_LEAVE);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    tbhost::guild_orders::OnBotLogout(leaving.GetCounter());
    // An ENDED run record it left in the run table goes too (a live one is the tick's to stop); it is removed after the provider
    // took its unread events (run::Remove's flush listener).
    run::OnBotLogout(leaving);
#endif
}

namespace
{
// A new character's look, rolled inside the race's own customisation data
// (ChrCustomizationOption/Choice, the same tables the client draws from) and put
// in the set the core's own appearance check accepts. A group is skipped when
// the race/gender does not have it or when every choice is ruled out for the
// race and class; one choice is rolled per remaining group. The core's create
// handler fixes a choice another choice rules out (Feather Color with
// Feathers: None) and then checks the set, so this does the same before the
// character is made. A set the check refuses is dropped: no appearance is the
// core's own default look and what creation used before, never a failed
// character or one the client cannot render.
void RollAppearance(WorldSession& session, uint8 race, uint8 playerClass, uint8 gender,
    WorldPackets::Character::CharacterCreateInfo& info)
{
    std::vector<ChrCustomizationOptionEntry const*> const* optionGroups = sDB2Manager.GetCustomiztionOptions(race, gender);
    if (!optionGroups)
        return;

    Races const raceId = Races(race);
    Classes const classId = Classes(playerClass);
    std::vector<UF::ChrCustomizationChoice> const selectedSoFar;
    auto meetsRequirement = [&](int32 reqId)
    {
        ChrCustomizationReqEntry const* req = sChrCustomizationReqStore.LookupEntry(reqId);
        return !req || session.MeetsChrCustomizationReq(req, raceId, classId, false,
            MakeChrCustomizationChoiceRange(selectedSoFar));
    };

    std::vector<tbhost::appearance::OptionChoices> groups;
    groups.reserve(optionGroups->size());
    for (ChrCustomizationOptionEntry const* option : *optionGroups)
    {
        if (!option || (option->Flags & static_cast<int32>(ChrCustomizationOptionFlag::Disabled)))
            continue;
        // An option's requirement can name a choice of another group (checked with dependencies off, since no set exists yet).
        if (!meetsRequirement(option->ChrCustomizationReqID))
            continue;

        std::vector<ChrCustomizationChoiceEntry const*> const* choices = sDB2Manager.GetCustomiztionChoices(option->ID);
        if (!choices)
            continue;

        tbhost::appearance::OptionChoices group;
        group.optionId = option->ID;
        for (ChrCustomizationChoiceEntry const* choice : *choices)
            if (choice && meetsRequirement(choice->ChrCustomizationReqID))
                group.choiceIds.push_back(choice->ID);
        groups.push_back(std::move(group));
    }

    std::vector<tbhost::appearance::Choice> picked = tbhost::appearance::PickOnePerGroup(std::move(groups),
        [](std::size_t count) { return std::size_t(urand(0, uint32(count - 1))); });
    if (picked.empty() || picked.size() > decltype(info.Customizations)::max_capacity::value)
        return;

    for (tbhost::appearance::Choice const& choice : picked)
    {
        UF::ChrCustomizationChoice& entry = info.Customizations.emplace_back();
        entry.ChrCustomizationOptionID = choice.optionId;
        entry.ChrCustomizationChoiceID = choice.choiceId;
    }

    session.NormalizeDependentChoices(raceId, classId, info.Customizations);
    if (session.ValidateAppearance(raceId, classId, Gender(gender), MakeChrCustomizationChoiceRange(info.Customizations)))
        return;

    info.Customizations.clear();
    TC_LOG_DEBUG("tortoisebots", "BotMgr: race {} gender {}: the appearance roll was refused by the core, using the default look",
        uint32(race), uint32(gender));
}
} // namespace

std::string BotMgr::CreateCharacter(uint32 accountId, std::string const& name, uint8 race, uint8 playerClass, uint8 gender,
    std::string const& surname)
{
    if (!_enabled)
        return "TortoiseBots.Enable is 0";
    if (!accountId)
        return "no such account";
    if (!sObjectMgr->GetPlayerInfo(race, playerClass))
        return "that race and class do not go together";
    if (!world::IsForeverPair(race, playerClass))
        return "Forever does not offer that race and class together";
    if (ObjectMgr::CheckPlayerName(name, LOCALE_enUS, true) != CHAR_NAME_SUCCESS)
        return "that name is not allowed";
    if (!sCharacterCache->GetCharacterGuidByName(name).IsEmpty())
        return "that name is taken";
    for (std::shared_ptr<PendingCreation> const& pending : _creating)
        if (pending->name == name)
            return "that name is taken";

    std::string accountName;
    if (!AccountMgr::GetName(accountId, accountName))
        return "no such account";

    // The realm's character count of the account after this one, as the core's own creation counts it (characters not deleted,
    // plus this one, plus any creation of the account still in flight). A database that does not answer stops the creation:
    // a count that is guessed is a wrong `realmcharacters` row.
    std::uint64_t existing = 0;
    if (!TbPoolDb::RealmCharacterCount(accountId, existing))
        return "the characters database did not answer how many characters the account has";
    for (std::shared_ptr<PendingCreation> const& pending : _creating)
        if (pending->accountId == accountId)
            ++existing;
    uint32 const realmCharacters = uint32(existing + 1);

    // A Player needs a session. This one lives as long as the creation does (the creation hooks may read it); nothing is
    // logged in through it.
    auto pending = std::make_shared<PendingCreation>();
    pending->session = std::make_shared<BotSession>(accountId, std::move(accountName));

    WorldPackets::Character::CharacterCreateInfo info;
    info.Race = race;
    info.Class = playerClass;
    info.Sex = gender;
    info.Name = name;
    // W0: a pool character is made in its race's own start position. The core's default is already false (CharacterPackets.h:67);
    // written out because the pool's gate depends on the normal (not the NPE) create position.
    info.UseNPE = false;
    // A newly made bot looks unlike the last one of its race and gender; nothing reads or writes the look again after creation.
    RollAppearance(*pending->session, race, playerClass, gender, info);

    // Made and destroyed the way the core's own character creation does it.
    pending->player = std::shared_ptr<Player>(new Player(pending->session.get()), [](Player* p)
    {
        p->CleanupsBeforeDelete();
        delete p;
    });
    Player* const player = pending->player.get();
    player->GetMotionMaster()->Initialize();
    if (!player->Create(sObjectMgr->GetGenerator<HighGuid::Player>().Generate(), &info))
        return "the core refused to create it";

    player->setCinematic(1);
    player->SetAtLoginFlag(AT_LOGIN_FIRST);

    LoginDatabaseTransaction loginTransaction = LoginDatabase.BeginTransaction();
    CharacterDatabaseTransaction characterTransaction = CharacterDatabase.BeginTransaction();
    player->SaveToDB(loginTransaction, characterTransaction, true);
    std::string const effectiveSurname = CharacterCache::AreSurnamesEnabled() ? surname : std::string();
    if (!effectiveSurname.empty())
        AppendSurnameUpdate(characterTransaction, player->GetGUID().GetCounter(), effectiveSurname);
    LoginDatabasePreparedStatement* realmStmt = LoginDatabase.GetPreparedStatement(LOGIN_REP_REALM_CHARACTERS);
    realmStmt->setUInt32(0, realmCharacters);
    realmStmt->setUInt32(1, accountId);
    realmStmt->setUInt32(2, sRealmList->GetCurrentRealmId().Realm);
    loginTransaction->Append(realmStmt);

    // The character commit goes first and alone: the login side is committed only when it answers true (ConfirmCreations), so a
    // failed character commit leaves no `realmcharacters` row and no account data behind. The character statements are prepared
    // for the asynchronous connections only, so the commit is queued, as in the core.
    pending->name = name;
    pending->surname = effectiveSurname;
    pending->accountId = accountId;
    pending->race = race;
    pending->playerClass = playerClass;
    pending->gender = gender;
    pending->loginTransaction = loginTransaction;
    TransactionCallback commit = CharacterDatabase.AsyncCommitTransaction(characterTransaction);
    pending->commit = std::move(commit.m_future);
    TC_LOG_INFO("tortoisebots", "BotMgr: creating {} ({}) on account {}: its saves are queued", name, player->GetGUID().ToString(), accountId);
    _creating.push_back(std::move(pending));
    return {};
}

bool BotMgr::CreationInFlight(std::string const& name) const
{
    for (std::shared_ptr<PendingCreation> const& pending : _creating)
        if (pending->name == name)
            return true;
    return false;
}

void BotMgr::ApplyCharacterSurnames(std::vector<std::pair<uint64, std::string>> const& updates)
{
    if (updates.empty() || !CharacterCache::AreSurnamesEnabled())
        return;
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    std::size_t queued = 0;
    for (auto const& [guidLow, surname] : updates)
    {
        if (!guidLow || surname.empty())
            continue;
        AppendSurnameUpdate(trans, guidLow, surname);
        ++queued;
    }
    if (!queued)
        return;
    CharacterDatabase.CommitTransaction(trans);
    for (auto const& [guidLow, surname] : updates)
    {
        if (!guidLow || surname.empty())
            continue;
        sCharacterCache->UpdateCharacterSurname(ObjectGuid::Create<HighGuid::Player>(guidLow), surname);
    }
}

bool BotMgr::WalkBy(ObjectGuid characterGuid, float dx, float dy)
{
    Player* me = FindBot(characterGuid);
    if (!me)
        return false;
    float x = me->GetPositionX() + dx;
    float y = me->GetPositionY() + dy;
    float z = me->GetPositionZ();
    me->UpdateAllowedPositionZ(x, y, z);
    me->GetMotionMaster()->MovePoint(0, x, y, z);
    return true;
}

std::string BotMgr::Hop(ObjectGuid characterGuid, float dx, float dy)
{
    Player* me = FindBot(characterGuid);
    if (!me)
        return "not a logged-in bot";
    if (me->IsBeingTeleported())
        return "the bot is already being teleported";
    float const x = me->GetPositionX() + dx;
    float const y = me->GetPositionY() + dy;
    float z = me->GetPositionZ();
    me->UpdateAllowedPositionZ(x, y, z);
    if (!me->TeleportTo(WorldLocation(me->GetMapId(), x, y, z, me->GetOrientation())))
        return "the core refused the teleport";
    return {};
}

std::vector<std::string> BotMgr::CanEnter(ObjectGuid characterGuid, uint32 mapId)
{
    std::vector<std::string> lines;
    Player* who = ObjectAccessor::FindPlayer(characterGuid);
    if (!who)
    {
        lines.push_back("refused: the character is not in the world");
        return lines;
    }
    MapEntry const* entry = sMapStore.LookupEntry(mapId);
    if (!entry)
    {
        lines.push_back(Trinity::StringFormat("refused: map {} is not in the map store", mapId));
        return lines;
    }
    std::string const answer = CanEnterMap(who, mapId);
    lines.push_back(answer.empty() ? std::string("allowed: Map::PlayerCannotEnter has no objection") : (answer == "already on that map" ? answer : "refused: " + answer));
    Group* group = who->GetGroup();
    lines.push_back(Trinity::StringFormat("map {}: dungeon {}, raid {}; {} difficulty asked for: {}", mapId, entry->IsDungeon() ? "yes" : "no", entry->IsRaid() ? "yes" : "no",
        group ? "the party's" : "the character's own", uint32(group ? group->GetDifficultyID(entry) : who->GetDifficultyID(entry))));
    return lines;
}

std::string BotMgr::ConvertToRaid(ObjectGuid masterGuid)
{
    Player* master = ObjectAccessor::FindPlayer(masterGuid);
    if (!master)
        return "the master is not in the world";
    Group* group = master->GetGroup();
    if (!group)
        return "the master is not in a party";
    if (group->isRaidGroup())
        return "the party is a raid already";
    if (!group->IsLeader(masterGuid))
        return "the character is not the leader of its party";
    group->ConvertToRaid();
    return {};
}

std::string BotMgr::AttackNearest(ObjectGuid characterGuid, float range)
{
    Player* me = FindBot(characterGuid);
    if (!me)
        return "not a logged-in bot";

    // Nearest living creature the bot is allowed to attack. Neutral ones count (a level 1 wolf is neutral), so this
    // is "may attack", not "is hostile".
    std::vector<Unit*> units;
    Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(me, me, range);
    Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(me, units, check);
    Cell::VisitAllObjects(me, searcher, range);

    Unit* target = nullptr;
    for (Unit* unit : units)
        if (unit->IsCreature() && unit->IsAlive() && me->IsValidAttackTarget(unit) && (!target || me->GetDistance(unit) < me->GetDistance(target)))
            target = unit;
    if (!target)
        return "nothing to attack in range";

    me->SetSelection(target->GetGUID());
    me->Attack(target, true);
    me->GetMotionMaster()->MoveChase(target);
    return "attacking " + target->GetName();
}

Player* BotMgr::SnapshotBot(ObjectGuid characterGuid) const
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return nullptr;
    Player* player = itr->second.session->GetPlayer();
    // TBF-B1 (review finding 1): the provider's rule, in the pure half's words: the character object exists, the session has not
    // asked for a logout, and the bot is in the world or on a far teleport (IsInWorld() is false for that tick).
    return luabots::KeepInSnapshot(player != nullptr, player && player->IsInWorld(), player && player->IsBeingTeleportedFar(),
                                   itr->second.session->LogoutRequested())
               ? player
               : nullptr;
}

Player* BotMgr::FindBot(ObjectGuid characterGuid) const
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return nullptr;
    Player* player = itr->second.session->GetPlayer();
    return player && player->IsInWorld() ? player : nullptr;
}

std::vector<Player*> BotMgr::BotsOfMaster(ObjectGuid master) const
{
    std::vector<Player*> result;
    for (auto const& [guid, bot] : _bots)
    {
        if (bot.master != master)
            continue;
        Player* player = bot.session->GetPlayer();
        if (player && player->IsInWorld())
            result.push_back(player);
    }
    return result;
}

bool BotMgr::SetMaster(ObjectGuid characterGuid, ObjectGuid master)
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return false;
    BindMaster(itr->second, master);
    return true;
}

void BotMgr::AllowInstanceExit(ObjectGuid characterGuid, ObjectGuid master)
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end() || itr->second.master != master)
        return;
    itr->second.instanceExit = true;
    itr->second.instanceExitMaster = master;
}

// #42: the player accepted the offer. The host has already made him the leader of the two-member group; the bot takes him
// as its master (the engine's own follow and assist then play it for him) and remembers why.
bool BotMgr::BindQuestBuddy(ObjectGuid botGuid, ObjectGuid playerGuid)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end() || playerGuid.IsEmpty())
        return false;
    BindMaster(itr->second, playerGuid);
    itr->second.questBuddy = true;
    itr->second.wantParty = false;
    return true;
}

// #42: the group is over (the player left, the map changed, the need ended or MaxMinutes ran out). The caller has removed
// the bot from the party; the bot goes back to the pool's free kit, exactly as a group-quest leader is handed back by
// TickQuestGroups: the engine's master pointer goes before the flag says masterless, so its master-strip cannot undo the
// free strategies on the next tick.
void BotMgr::ReturnToFreeKit(ObjectGuid botGuid)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return;
    Bot& bot = itr->second;
    Player* me = bot.session->GetPlayer();
    if (bot.brain)
        engine::BindMaster(bot.brain.get(), nullptr);
    bot.master = ObjectGuid::Empty;
    bot.masterAway = false;
    bot.masterSeenGone = false;
    bot.graceLeftMs = 0;
    bot.wantParty = false;
    bot.questBuddy = false;
    bot.chasing.Clear();
    bot.following = false;
    bot.free = true;
    bot.freeBeforeMaster = false;
    bot.useEngine = true;
    if (bot.brain)
        engine::ReapplyStrategies(bot.brain.get(), true);
    TC_LOG_INFO("tortoisebots", "BotMgr: {} is a free bot again (its group ended)", me ? me->GetName() : botGuid.ToString());
}


// ---- slice 4, host package H4 ----

void BotMgr::FailEntry(Bot& bot, std::string code, std::string text)
{
    TC_LOG_INFO("tortoisebots", "BotMgr: the entry of {} (trigger {}) ended: {} ({})", bot.session->GetCharacterGuid().ToString(), bot.entry.triggerId, code, text);
    // N6: every exit of an entry stops the walk (the MovePoint generator would otherwise keep going, as M4-1 showed after a landing).
    if (Player* walker = bot.session->GetPlayer(); walker && walker->IsInWorld() && !walker->IsBeingTeleported() && !engine::InFlight(bot.brain.get()))
    {
        walker->GetMotionMaster()->Clear();
        walker->StopMoving();
    }
    bot.entry = Entry();
    bot.landing.pending = false;
    bot.block = std::move(code);
    bot.blockText = std::move(text);
}

void BotMgr::UndoEntryLanding(Bot& bot, Player* me, std::string text)
{
    Entry const entry = bot.entry;
    WorldLocation const back(entry.sourceMap, entry.sourceX, entry.sourceY, entry.sourceZ, entry.sourceO);
    // The entry ends either way (the transfer cannot be honoured), but the state says what really happened: a refused return
    // leaves the bot in the copy it landed in, and the block says so instead of claiming it was sent back.
    bool const sent = !me->IsBeingTeleported() && me->TeleportTo(back);
    if (!sent)
        text += " (the way back was refused: the bot stays in that copy)";
    FailEntry(bot, "other-instance", std::move(text));
}

BotMgr::EntryStart BotMgr::StartEntry(ObjectGuid botGuid, uint32 triggerId, ObjectGuid leader, bool direct)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return { "not-a-bot", "not a logged-in host bot" };
    Bot& bot = itr->second;
    Player* me = FindBot(botGuid);
    if (!me)
        return { "other", "the bot is not in the world yet" };
    if (bot.entry.active)
        return { "duplicate", "an entry of this bot is running already" };
    AreaTriggerEntry const* at = sAreaTriggerStore.LookupEntry(triggerId);
    if (!at)
        return { "bad-id", "no such area trigger in AreaTrigger.db2" };
    // The trigger's target: the same row the core's handler reads (areatrigger_teleport, ObjectMgr::GetAreaTrigger, MiscHandler.cpp:706).
    AreaTriggerTeleport const* target = sObjectMgr->GetAreaTrigger(triggerId);
    if (!target)
        return { "bad-id", "the area trigger has no areatrigger_teleport target (it leads nowhere)" };
    if (me->GetMapId() != at->ContinentID)
        return { "other-map", Trinity::StringFormat("the bot is on map {}, the trigger is on map {}", me->GetMapId(), uint32(at->ContinentID)) };
    if (!me->IsAlive())
        return { "dead", "a dead bot does not enter" };
    if (me->IsInCombat())
        return { "in-combat", "the bot is in combat" };
    uint32 const targetMap = target->Loc.GetMapId();
    if (EntryCheck const check = CheckEntry(me, targetMap); !check.code.empty())
        return { check.code, check.text };

    Entry entry;
    entry.active = true;
    entry.triggerId = triggerId;
    entry.targetMap = targetMap;
    entry.safeLocId = target->ID;
    entry.leader = leader == botGuid ? ObjectGuid::Empty : leader;
    entry.group = me->GetGroup() ? me->GetGroup()->GetGUID() : ObjectGuid::Empty;
    WorldLocation const here = me->GetWorldLocation();
    entry.sourceMap = here.GetMapId();
    entry.sourceX = here.GetPositionX();
    entry.sourceY = here.GetPositionY();
    entry.sourceZ = here.GetPositionZ();
    entry.sourceO = here.GetOrientation();
    entry.direct = direct;
    entry.phase = "walking";
    bot.entry = entry;
    bot.block.clear();
    bot.blockText.clear();
    // The engine is down while the host walks the bot (it would fight the walk with its own follow); Think does not build it again until the entry has ended.
    DropBrain(bot);
    bot.following = false;
    bot.chasing.Clear();
    me->AttackStop();
    me->GetMotionMaster()->Clear();
    TC_LOG_INFO("tortoisebots", "BotMgr: {} enters through area trigger {} (map {}){}", me->GetName(), triggerId, targetMap, direct ? ", direct teleport (D1 fallback)" : "");
    return {};
}

BotMgr::EntryStart BotMgr::StartObjectEntries(std::vector<Player*> const& members, ObjectGuid object, uint32 targetMap)
{
    if (members.empty() || !members.back()->HasItemCount(enterpure::kSewerKey))
        return { "no-key", "the last entrant must carry the Sewer Key" };
    EntryStart refusal;
    ObjectGuid previous = ObjectGuid::Empty;
    auto check = [&](Player* me) -> EntryStart
    {
        auto itr = _bots.find(me->GetGUID());
        if (itr == _bots.end() || FindBot(me->GetGUID()) != me || !me->IsInWorld() || me->IsBeingTeleported())
            return { "unavailable", "the bot is not ready to enter" };
        Bot const& bot = itr->second;
        if (bot.entry.active)
            return { "duplicate", "an entry of this bot is running already" };
        if (!me->IsAlive() || me->IsInCombat() || me->IsInFlight() || engine::InFlight(bot.brain.get()))
            return { "unavailable", "the bot must be alive, grounded and out of combat" };
        if (me->GetMapId() == targetMap || !sMapStore.LookupEntry(targetMap))
            return { "bad-id", "expected a different destination map" };
        GameObject* go = me->GetGameObjectIfCanInteractWith(object);
        if (!go || !go->isSpawned() || !me->GetSession())
            return { "not-in-range", "gather at the entrance object first" };
        if (me->GetMapId() != 0 || !enterpure::ValidObjectEntry(go->GetEntry(), targetMap, false, false))
            return { "bad-id", "the entrance object does not lead to that map" };
        Player* holder = members.back();
        if (me != holder && (!me->GetGroup() || me->GetGroup() != holder->GetGroup() ||
            !me->IsInMap(holder) || me->GetExactDist(holder) > 40.0f))
            return { "no-key", "gather the party with the Sewer Key holder" };
        WorldSafeLocsEntry const* landing = sObjectMgr->GetWorldSafeLoc(1104130);
        if (!landing || landing->Loc.GetMapId() != targetMap)
            return { "no-entrance", "the sewer resurrection landing is unavailable" };
        if (EntryCheck const admission = CheckEntry(me, targetMap); !admission.code.empty())
            return { admission.code, admission.text };
        return {};
    };
    enterpure::StartObjectParty(members, [&](Player* me)
    {
        refusal = check(me);
        if (!refusal.code.empty())
            refusal.text = me->GetName() + ": " + refusal.text;
        return refusal.code.empty();
    }, [&](Player* me)
    {
        Bot& bot = _bots.at(me->GetGUID());
        Entry entry;
        entry.active = true;
        entry.entranceObject = object;
        entry.keyHolder = members.back()->GetGUID();
        entry.targetMap = targetMap;
        entry.leader = previous;
        entry.group = me->GetGroup() ? me->GetGroup()->GetGUID() : ObjectGuid::Empty;
        entry.sourceMap = me->GetMapId();
        entry.sourceX = me->GetPositionX();
        entry.sourceY = me->GetPositionY();
        entry.sourceZ = me->GetPositionZ();
        entry.sourceO = me->GetOrientation();
        entry.phase = previous.IsEmpty() ? "using-object" : "waiting-leader";
        bot.entry = entry;
        bot.block.clear();
        bot.blockText.clear();
        previous = me->GetGUID();
        bot.following = false;
        bot.chasing.Clear();
        me->AttackStop();
        if (!engine::InFlight(bot.brain.get()))
        {
            me->GetMotionMaster()->Clear();
            me->StopMoving();
        }
        DropBrain(bot);
    });
    return refusal;
}

BotMgr::EntryStart BotMgr::StartEntryAt(ObjectGuid botGuid, uint32 spawnId, uint32 safeLocId, uint32 targetMap, ObjectGuid leader)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return { "not-a-bot", "not a logged-in host bot" };
    Bot& bot = itr->second;
    Player* me = FindBot(botGuid);
    if (!me)
        return { "other", "the bot is not in the world yet" };
    if (bot.entry.active)
        return { "duplicate", "an entry of this bot is running already" };
    AreaTriggerSpawn const* spawn = sAreaTriggerDataStore->GetAreaTriggerSpawn(spawnId);
    WorldSafeLocsEntry const* safeLoc = sObjectMgr->GetWorldSafeLoc(safeLocId);
    if (!spawn || !safeLoc || safeLoc->Loc.GetMapId() != targetMap)
        return { "no-trigger", "no server-side area trigger leads into that map" };
    if (me->GetMapId() != spawn->mapId)
        return { "other-map", Trinity::StringFormat("the bot is on map {}, the trigger is on map {}", me->GetMapId(), spawn->mapId) };
    if (!me->IsAlive())
        return { "dead", "a dead bot does not enter" };
    if (me->IsInCombat())
        return { "in-combat", "the bot is in combat" };
    if (EntryCheck const check = CheckEntry(me, targetMap); !check.code.empty())
        return { check.code, check.text };
    if (h4::AtGateAnswer const gate = h4::ServerAtGate(me, spawnId); !gate.code.empty())
        return { gate.code, gate.text };
    // The spawn's real shape is read now so a refused shape is a refusal at the door, and the outside point becomes the
    // way back out of a wrong copy: the order spot can sit inside the shape, where the core's next tick would take the
    // bot in again.
    h4::AtShapeAnswer const shape = h4::ServerAtShape(me, spawnId);
    if (!shape.code.empty())
        return { shape.code, shape.text };

    Entry entry;
    entry.active = true;
    entry.serverAt = true;
    entry.spawnId = spawnId;
    entry.targetMap = targetMap;
    entry.safeLocId = safeLocId;
    entry.leader = leader == botGuid ? ObjectGuid::Empty : leader;
    entry.group = me->GetGroup() ? me->GetGroup()->GetGUID() : ObjectGuid::Empty;
    entry.sourceMap = spawn->mapId;
    entry.sourceX = shape.outsideX;
    entry.sourceY = shape.outsideY;
    entry.sourceZ = shape.outsideZ;
    entry.sourceO = me->GetOrientation();
    entry.phase = entry.leader.IsEmpty() ? "walking" : "waiting-leader";
    bot.entry = entry;
    bot.block.clear();
    bot.blockText.clear();
    DropBrain(bot);
    bot.following = false;
    bot.chasing.Clear();
    me->AttackStop();
    me->GetMotionMaster()->Clear();
    TC_LOG_INFO("tortoisebots", "BotMgr: {} enters through server-side area trigger {} (map {}): walking to {:.1f}, {:.1f}, {:.1f} inside its shape, holding outside at {:.1f}, {:.1f}, {:.1f}",
        me->GetName(), spawnId, targetMap, shape.walkX, shape.walkY, shape.walkZ, shape.outsideX, shape.outsideY, shape.outsideZ);
    return {};
}

void BotMgr::UpdateEntry(Bot& bot, Player* me, uint32 diff)
{
    Entry& e = bot.entry;
    // Landed: the bot stands on the trigger's target map. (The caller made sure the bot is in the world and not being teleported.)
    if (me->GetMapId() == e.targetMap)
    {
        // The copy the follower was released into: a landing in another instance of the map is not the entry it was ordered as.
        // The core chose that copy at the transfer (a human member's live instance can win after the admission check), so the
        // landing is undone instead of leaving the bot in a copy its leader is not in.
        if (e.instanceId && me->GetInstanceId() != e.instanceId)
        {
            UndoEntryLanding(bot, me, Trinity::StringFormat("the bot landed in instance {} of map {}, not the leader's {}", me->GetInstanceId(), e.targetMap, e.instanceId));
            return;
        }
        // A follower standing on the target map before its entry was released was taken there by something else - the core's
        // own entrance trigger acts on any player inside it - so there is no released copy to compare. The leader's live copy
        // is the one the order names: an arrival anywhere else is the same mismatched landing, and is undone the same way.
        if (!e.leader.IsEmpty() && !e.released)
        {
            Player* leader = ObjectAccessor::FindPlayer(e.leader);
            if (leader && leader->IsInWorld() && !leader->IsBeingTeleported() && leader->GetMapId() == e.targetMap
                && me->GetMap() && me->GetMap()->Instanceable() && me->GetInstanceId() != leader->GetInstanceId())
            {
                UndoEntryLanding(bot, me, Trinity::StringFormat("the bot arrived in instance {} of map {} before its entry was released, and its leader stands in {}", me->GetInstanceId(), e.targetMap, leader->GetInstanceId()));
                return;
            }
        }
        if (!engine::InFlight(bot.brain.get()))
        {
            me->GetMotionMaster()->Clear();   // nothing of the walk may carry over into the dungeon
            me->StopMoving();
        }
        // N6: only a landing the entry job itself started (its handler, its direct teleport, or the core's own static
        // spawn the bot walked into) is `entered=trigger|order|object`; any other way onto the map is `other`.
        bot.entered = e.teleporting && !e.entranceObject.IsEmpty() ? "object" : (e.teleporting || e.serverAt) ? (e.direct ? "order" : "trigger") : "other";
        bot.block.clear();
        bot.blockText.clear();
        uint32 const instanceId = me->GetInstanceId();
        // N1: keyed by (map, instance); the entry that opened a fresh instance (entrance still 0) names the trigger, an older entry's name is kept otherwise.
        InstanceScript const* const landedScript = me->GetMap() && me->GetMap()->ToInstanceMap() ? me->GetMap()->ToInstanceMap()->GetInstanceScript() : nullptr;
        std::pair<uint32, uint32> const landedKey{ me->GetMapId(), instanceId };
        if (e.triggerId && instanceId && (!_entryTriggerByInstance.count(landedKey) || (landedScript && landedScript->GetEntranceLocation() == 0)))
            _entryTriggerByInstance[landedKey] = e.triggerId;
        TC_LOG_INFO("tortoisebots", "BotMgr: {} entered map {} (instance {}) via {} (trigger {})", me->GetName(), e.targetMap, instanceId, bot.entered, e.triggerId);
        bot.entry = Entry();
        return;
    }
    e.ageMs += diff;
    if (e.teleporting)
    {
        // The handler's teleport has ended and the bot is not on the target map: the core ported it somewhere else (the arrival check can fail after
        // the entry check, Handlers/MovementHandler.cpp:241-248).
        FailEntry(bot, "teleport-refused", "the teleport ended and the bot is not in the dungeon (the core ported it to its homebind; see the server log, category network)");
        return;
    }
    if (e.phase == "entering")
    {
        e.enteringMs += diff;
        if (e.enteringMs > ServerAtEnteringGraceMs)
        {
            FailEntry(bot, "teleport-refused", Trinity::StringFormat("the core's entrance trigger {} did not move the bot into the dungeon after {:.1f} s inside its shape (Player::TeleportTo refused it, or the core ported it elsewhere: see the server log, category maps)", e.spawnId, float(ServerAtEnteringGraceMs) / 1000.0f));
            return;
        }
    }
    if (e.ageMs > EntryTimeoutMs)
    {
        FailEntry(bot, "timeout", "the entry did not finish in 120 s");
        return;
    }
    e.stepMs += diff;
    if (e.stepMs < 500)
        return;
    e.stepMs = 0;

    if (!me->IsAlive())
    {
        FailEntry(bot, "dead", "the bot died before it entered");
        return;
    }
    if (me->IsInCombat())
    {
        FailEntry(bot, "in-combat", "the bot is in combat: no entry (it walks again after the fight when it is ordered again)");
        return;
    }

    // Followers enter after their leader, into the leader's own instance. The core picks that instance for the follower itself
    // - a human group member's live copy first, then an active instance lock, then the party's recent instance
    // (MapManager.cpp:267-302) - so the follower is released only when that selection is the leader's copy, read here right
    // before the transfer (and again on every step of a queued entry).
    bool leaderIn = true;
    if (!e.leader.IsEmpty())
    {
        Player* leader = ObjectAccessor::FindPlayer(e.leader);
        Group* group = me->GetGroup();
        auto const litr = _bots.find(e.leader);
        enterpure::AtLeader const state{
            leader && leader->IsInWorld(),
            leader && leader->IsBeingTeleported(),
            leader && leader->GetMapId() == e.targetMap,
            leader && leader->GetMap() && leader->GetMap()->Instanceable(),
            leader ? leader->GetInstanceId() : 0u,
            sMapMgr->FindInstanceIdForPlayer(e.targetMap, me),
            litr != _bots.end() && litr->second.entry.active,
        };
        switch (enterpure::FollowState((group ? group->GetGUID() : ObjectGuid::Empty) == e.group, state))
        {
            case enterpure::Follow::GroupChanged:
                FailEntry(bot, "group-changed", "the bot is no longer in the party it was ordered with: the core would send it to another instance");
                return;
            case enterpure::Follow::InstanceMismatch:
                FailEntry(bot, "other-instance", Trinity::StringFormat("the core would send the bot to instance {} of map {}, not its leader's {} (a human member's live copy or an instance lock decides the landing)", state.coreInstance, e.targetMap, state.leaderInstance));
                return;
            case enterpure::Follow::LeaderRefused:
                FailEntry(bot, "leader-refused", "the party leader is not in the copy of the dungeon the core would send the bot to, and is not entering it");
                return;
            case enterpure::Follow::Wait:
                leaderIn = false;
                break;
            case enterpure::Follow::Ready:
                e.instanceId = state.leaderInstance;   // the copy the landing is checked against (0: not an instance)
                e.released = true;
                break;
        }
    }

    if (!e.entranceObject.IsEmpty())
    {
        if (!leaderIn)
            return;
        if (me->IsInFlight() || engine::InFlight(bot.brain.get()))
        {
            FailEntry(bot, "unavailable", "the bot left the ground before clicking");
            return;
        }
        if (me->GetMapId() != e.sourceMap || (me->GetGroup() ? me->GetGroup()->GetGUID() : ObjectGuid::Empty) != e.group)
        {
            FailEntry(bot, "group-changed", "the entrance map or party changed");
            return;
        }
        if (EntryCheck const check = CheckEntry(me, e.targetMap); !check.code.empty())
        {
            FailEntry(bot, check.code, check.text);
            return;
        }
        Player* holder = ObjectAccessor::FindPlayer(e.keyHolder);
        if (!holder || holder->IsBeingTeleported() || !holder->HasItemCount(enterpure::kSewerKey) ||
            (me != holder && (!me->GetGroup() || me->GetGroup() != holder->GetGroup() ||
                !me->IsInMap(holder) || me->GetExactDist(holder) > 40.0f)))
        {
            FailEntry(bot, "no-key", "the reserved Sewer Key holder left the grate or lost the key");
            return;
        }
        GameObject* object = me->GetGameObjectIfCanInteractWith(e.entranceObject);
        if (!object || !object->isSpawned() || me->GetMapId() != 0 ||
            !enterpure::ValidObjectEntry(object->GetEntry(), e.targetMap, false, false) ||
            !tbhost::UseGameObject(me, object) || !me->IsBeingTeleported())
        {
            FailEntry(bot, "object-refused", "the entrance object did not start a transfer; check range, key and conditions");
            return;
        }
        e.teleporting = true;
        e.phase = "teleporting";
        return;
    }

    if (e.serverAt)
    {
        // The spawn can be retargeted or dropped by an areatrigger reload while the bot waits: the route comes from the live
        // index again, and an entrance that no longer reaches the map cancels the entry.
        uint32 spawnId = 0, safeLocId = 0;
        if (!h4::ResolveServerAtEntry(e.targetMap, spawnId, safeLocId))
        {
            FailEntry(bot, "no-trigger", "no server-side area trigger leads into that map any more (an areatrigger reload took the entrance away)");
            return;
        }
        if (spawnId != e.spawnId || safeLocId != e.safeLocId)
            TC_LOG_INFO("tortoisebots", "BotMgr: the entrance to map {} moved while {} waited (spawn {} safeloc {} -> spawn {} safeloc {}): the entry follows the server as it stands", e.targetMap, me->GetName(), e.spawnId, e.safeLocId, spawnId, safeLocId);
        e.spawnId = spawnId;
        e.safeLocId = safeLocId;

        h4::AtShapeAnswer const shape = h4::ServerAtShape(me, e.spawnId);
        if (!shape.code.empty())
        {
            FailEntry(bot, shape.code, shape.text);
            return;
        }
        if (!leaderIn)
        {
            // A waiting follower is held outside the shape: inside it, the core's own spawn would take it in before the
            // leader's copy is known. The hold point is checked outside with the same containment test. A bot that was
            // already walking in (its leader left the map again) is sent back to that point even when it is not inside
            // yet: its current point move targets the inside point and would otherwise finish the walk.
            bool const wasWalking = e.phase == "walking";
            if (e.phase != "waiting-leader")
                e.enteringMs = 0;
            e.phase = "waiting-leader";
            if (!engine::InFlight(bot.brain.get())
                && (wasWalking || (shape.inside && me->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)))
            {
                me->GetMotionMaster()->Clear();
                me->GetMotionMaster()->MovePoint(1, shape.outsideX, shape.outsideY, shape.outsideZ);
            }
            return;
        }
        // The trigger's own gate and the entry rule again, right before the walk: a member may have waited for its leader,
        // and the trigger must be one the core's filters would act on with this bot inside its shape.
        if (h4::AtGateAnswer const gate = h4::ServerAtGate(me, e.spawnId); !gate.code.empty())
        {
            FailEntry(bot, gate.code, gate.text);
            return;
        }
        if (EntryCheck const check = CheckEntry(me, e.targetMap); !check.code.empty())
        {
            FailEntry(bot, check.code, check.text);
            return;
        }
        // Inside the shape the core's own static spawn does the transfer (AreaTrigger::Update, then DoActions); the host only
        // waits for the landing. Outside, the bot walks to the checked inside point, tracked like a client trigger's walk.
        if (shape.inside)
        {
            if (!engine::InFlight(bot.brain.get()))
            {
                me->GetMotionMaster()->Clear();
                me->StopMoving();
            }
            if (e.phase != "entering")
                e.enteringMs = 0;
            e.phase = "entering";
            return;
        }
        // A follower released now may still be walking to its hold point: the inside walk starts even though the current
        // generator is a point move.
        bool const wasWaiting = e.phase == "waiting-leader";
        e.phase = "walking";
        float const distance = me->GetExactDist(shape.walkX, shape.walkY, shape.walkZ);
        if (distance + 1.0f < e.bestDist)
        {
            e.bestDist = distance;
            e.noProgressMs = 0;
        }
        else
            e.noProgressMs += 500;
        if (e.noProgressMs >= EntryNoProgressMs)
        {
            FailEntry(bot, "stuck", Trinity::StringFormat("the walk into the entrance trigger's shape stalled {:.1f} yd from its inside point", e.bestDist));
            return;
        }
        if (wasWaiting || me->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)
            me->GetMotionMaster()->MovePoint(1, shape.walkX, shape.walkY, shape.walkZ);
        return;
    }

    AreaTriggerEntry const* at = sAreaTriggerStore.LookupEntry(e.triggerId);
    if (!at)
    {
        FailEntry(bot, "bad-id", "the area trigger is gone");
        return;
    }

    bool const inBox = !e.direct && me->IsInAreaTrigger(at);
    if (!e.direct && !inBox)
    {
        e.phase = "walking";
        float const distance = me->GetExactDist(at->Pos.X, at->Pos.Y, at->Pos.Z);
        if (distance + 1.0f < e.bestDist)
        {
            e.bestDist = distance;
            e.noProgressMs = 0;
        }
        else
            e.noProgressMs += 500;
        if (e.noProgressMs >= EntryNoProgressMs)
        {
            FailEntry(bot, "stuck", Trinity::StringFormat("the walk to the trigger stalled {:.1f} yd from its centre", e.bestDist));
            return;
        }
        if (me->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)
            me->GetMotionMaster()->MovePoint(1, at->Pos.X, at->Pos.Y, at->Pos.Z);
        return;
    }
    if (!leaderIn)
    {
        e.phase = "waiting-leader";
        return;
    }

    // M4 live finding: the walk's MovePoint generator survived the teleport and the bot kept walking toward the BOX'S map-1 coordinates inside the dungeon
    // (a straight line, 200+ yd in 30 s). Stop it before the handler runs. A flight in the air is not cut (S3).
    if (!engine::InFlight(bot.brain.get()))
    {
        me->GetMotionMaster()->Clear();
        me->StopMoving();
    }

    // The entry check, behind the one guarded function (C1), then the core's own path.
    if (EntryCheck const check = CheckEntry(me, e.targetMap); !check.code.empty())
    {
        FailEntry(bot, check.code, check.text);
        return;
    }
    if (e.direct)
    {
        // D1's fallback: the handler's last step without the walk (MiscHandler.cpp:798-804): the instance's entrance when it names one, else the trigger's target.
        AreaTriggerTeleport const* target = sObjectMgr->GetAreaTrigger(e.triggerId);
        WorldSafeLocsEntry const* entrance = me->GetInstanceEntrance(e.targetMap);
        bool const started = target && (entrance ? me->TeleportTo(entrance->Loc, TELE_TO_NOT_LEAVE_TRANSPORT) : me->TeleportTo(target->Loc, TELE_TO_NOT_LEAVE_TRANSPORT));
        if (!started)
        {
            FailEntry(bot, "teleport-refused", "Player::TeleportTo refused the teleport");
            return;
        }
    }
    else
    {
        // The core's own area-trigger handler for a bot inside the box: the typed packet {trigger, Entered}; the handler checks the box, the corpse rule,
        // the entry rule and teleports to the instance's entrance (MiscHandler.cpp:588-806). A bot session is a WorldSession: the handler is a public member.
        WorldPackets::AreaTrigger::AreaTrigger packet{ WorldPacket(CMSG_AREA_TRIGGER) };
        packet.AreaTriggerID = int32(e.triggerId);
        packet.Entered = true;
        packet.FromClient = false;
        me->GetSession()->HandleAreaTriggerOpcode(packet);
        if (!me->IsBeingTeleported())
        {
            FailEntry(bot, "other", "the core's area-trigger handler did not teleport the bot (a condition, a script or the corpse rule refused it: see the server log, category maps)");
            return;
        }
    }
    e.teleporting = true;
    e.phase = "teleporting";
}

BotMgr::EntryInfo BotMgr::GetEntryInfo(ObjectGuid botGuid) const
{
    EntryInfo info;
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return info;
    Bot const& bot = itr->second;
    info.entered = bot.entered;
    info.block = bot.block;
    info.blockText = bot.blockText;
    info.catchups = bot.catchups;
    info.entering = bot.entry.active;
    info.phase = bot.entry.active ? bot.entry.phase : std::string();
    return info;
}

void BotMgr::NoteTeleportStarted(ObjectGuid botGuid, char const* how, uint32 destMapId)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return;
    itr->second.landing.pending = true;
    itr->second.landing.how = how;
    ++itr->second.teleports;               // W1 `tele=`: every teleport the bot took, any cause

    itr->second.landing.mapId = destMapId;
    itr->second.block.clear();
    itr->second.blockText.clear();
}

void BotMgr::MarkPractice(ObjectGuid botGuid)
{
    auto itr = _bots.find(botGuid);
    if (itr == _bots.end())
        return;
    itr->second.practice = true;
    Player* me = FindBot(botGuid);
    itr->second.practiceSawCombat = me && me->IsInCombat();
}

// D2 (the lead's decision of 2026-11-19): the entrance of a dungeon is given to the instance's script by the host, so a release inside revives the
// bot at the entrance INSIDE the instance (Player::RepopAtGraveyard asks the script first, Player.cpp:5363-5364, and revives in place for every
// non-raid dungeon, :5354; without an entrance it falls to the closest graveyard, which for Ragefire Chasm and an Alliance bot is Razor Hill).
// InstanceScript::SetEntranceLocation is a public member (InstanceScript.h:293). Once per instance; the trigger the first entry used is the source, else
// ObjectMgr::GetMapEntranceTrigger(map) (the first areatrigger_teleport row that leads into the map; a dungeon with several entrances needs the entry's own).
// N5: the host's own "commanded" test, engine-free (this file is in both builds): the bot's host master is a character OUTSIDE the bot's party (the commander,
// `.tb master`). A bot led by its own party's leader is not commanded.
bool BotMgr::IsCommandedHere(Bot const& bot, Player* me) const
{
    if (bot.master.IsEmpty() || !me)
        return false;
    Group* const group = me->GetGroup();
    return group && !group->IsMember(bot.master);
}

// N1 (package N): `EnsureEntrance` keeps no decision by instance id alone. Every think of a commanded bot that stands in a dungeon of ITS OWN group (N5: never a
// real player's instance), the instance script's entrance is read; when it is 0 the entrance for THIS (map, instance) is worked out and set, and a failure is
// retried at the next think (the log line is once per (map, instance)). The trigger of the last entry into the instance is used only when its target is this
// map (a stale RFC trigger must not name an entrance for Deadmines); otherwise the first trigger that leads into the map (ObjectMgr::GetMapEntranceTrigger).
// InstanceScript::SetEntranceLocation is public (InstanceScript.h:293). D2: the bot then revives at the entrance inside the instance after a release
// (Player::RepopAtGraveyard, Player.cpp:5363-5364) instead of at the zone's graveyard (Razor Hill for Ragefire Chasm).
void BotMgr::EnsureEntrance(Bot const& bot, Player* me)
{
    Map* map = me->GetMap();
    InstanceMap* instanceMap = map ? map->ToInstanceMap() : nullptr;
    if (!instanceMap || !instanceMap->IsDungeon())
        return;
    if (!IsCommandedHere(bot, me) || !instanceMap->GetOwningGroup() || instanceMap->GetOwningGroup() != me->GetGroup())
        return;
    uint32 const mapId = instanceMap->GetId();
    uint32 const instanceId = instanceMap->GetInstanceId();
    std::pair<uint32, uint32> const key{ mapId, instanceId };
    InstanceScript* script = instanceMap->GetInstanceScript();
    if (!script)
    {
        if (_entranceFailLogged.insert(key).second)
            TC_LOG_WARN("tortoisebots", "BotMgr: map {} (instance {}) has no instance script: the host cannot give it an entrance, a release there is held (relhold=no-entrance)", mapId, instanceId);
        return;
    }
    if (script->GetEntranceLocation())
    {
        _entranceFailLogged.erase(key);
        return;
    }
    uint32 safeLocId = 0;
    if (auto const itr = _entryTriggerByInstance.find(key); itr != _entryTriggerByInstance.end())
        if (AreaTriggerTeleport const* used = sObjectMgr->GetAreaTrigger(itr->second); used && used->Loc.GetMapId() == mapId)
            safeLocId = used->ID;
    // The scripted Sewer Grate has no area trigger. The inside location
    // is the pinned core's 2026_11_22_71 sewer landing (1104131 is outside).
    if (!safeLocId && mapId == 2959)
        safeLocId = 1104130;
    // Blackmaw Hold's entrance is a server-side area trigger (areatrigger_template_actions 326 -> safe loc 1104126, map 2974, in the
    // pinned core's 2026_11_19_70 SQL). It has no client trigger row, so the fallback below cannot find it: a wipe would revive at the zone.
    if (!safeLocId && mapId == 2974)
        safeLocId = 1104126;
    if (!safeLocId)
        if (AreaTriggerTeleport const* first = sObjectMgr->GetMapEntranceTrigger(mapId); first && first->Loc.GetMapId() == mapId)
            safeLocId = first->ID;
    WorldSafeLocsEntry const* loc = safeLocId ? sObjectMgr->GetWorldSafeLoc(safeLocId) : nullptr;
    if (!loc || loc->Loc.GetMapId() != mapId)
    {
        if (_entranceFailLogged.insert(key).second)
            TC_LOG_WARN("tortoisebots", "BotMgr: map {} (instance {}): no area trigger leads into it, so no entrance is set (a release there is held, relhold=no-entrance; retried at every think)", mapId, instanceId);
        return;
    }
    script->SetEntranceLocation(safeLocId);
    _entranceFailLogged.erase(key);
    TC_LOG_INFO("tortoisebots", "BotMgr: map {} (instance {}) got entrance world_safe_locs {} ({:.1f}, {:.1f}, {:.1f}): a release inside revives there",
        mapId, instanceId, safeLocId, loc->Loc.GetPositionX(), loc->Loc.GetPositionY(), loc->Loc.GetPositionZ());
}

uint32 BotMgr::InstanceEntrance(Player* player) const
{
    if (!player || !player->IsInWorld())
        return 0;
    Map* map = player->GetMap();
    InstanceMap* instanceMap = map ? map->ToInstanceMap() : nullptr;
    InstanceScript* script = instanceMap ? instanceMap->GetInstanceScript() : nullptr;
    return script ? script->GetEntranceLocation() : 0;
}

bool BotMgr::ReleaseHasEntrance(Player* bot) const
{
    if (!bot || !bot->IsInWorld())
        return true;
    Map* map = bot->GetMap();
    if (!map || !map->ToInstanceMap() || !map->IsDungeon())
        return true;                      // not inside a dungeon: the stock rules (a graveyard is where the core sends a ghost)
    // The stricter of the two entrance checks (P4's InstanceEntranceKnownCompat names a real world_safe_locs row, H4's was only non-zero): the core's own
    // lookup (RepopAtGraveyard, Player.cpp:5363-5364) uses the row, so an id with no row would fall back to the zone's graveyard outside.
    uint32 const entrance = InstanceEntrance(bot);
    if (entrance != 0 && sObjectMgr->GetWorldSafeLoc(entrance) != nullptr)
        return true;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // A fresh instance of a player-led party has no entrance yet (EnsureEntrance sets one only for a commanded crew): the release
    // then revives at the map's own entrance trigger, set for that one release (ReleaseSpiritAction::FallbackEntrance, #1272).
    return ai::MapEntranceFallbackDoor(bot) != 0;
#else
    return false;
#endif
}

// N2/N3 (package N): the bounded wait. A dead commanded bot in a dungeon of its group that has lain for DeadBackstopMs releases itself through the core's own
// repop handler (the typed RepopRequest, MiscHandler.cpp:63-93, what the engine's release action sends), but only when the instance has its entrance (the
// release then revives it at the entrance INSIDE the instance; with none it would revive at a graveyard outside: held, retried). Not when a resurrection is
// pending (the priest is casting) or the bot is already a ghost. It does not depend on the engine's brain or on where the commander is.
void BotMgr::DeadBackstop(Bot& bot, Player* me)
{
    if (me->IsAlive())
    {
        bot.deadMs = 0;
        bot.deadEngineFailed = false;
        return;
    }
    bot.deadMs += ThinkIntervalMs;
    if (bot.deadMs < _deadBackstopMs)
        return;
    Map* map = me->GetMap();
    if (!map || !map->ToInstanceMap() || !map->IsDungeon() || !IsCommandedHere(bot, me))
        return;
    if (me->HasPlayerFlag(PLAYER_FLAGS_GHOST) || me->IsResurrectRequested() || me->IsBeingTeleported() || !me->GetSession() || !ReleaseHasEntrance(me) ||
        tbhost::pet::PetLoadPending(me))
        return;
    TC_LOG_INFO("tortoisebots", "BotMgr: {} has lain dead for {} s in map {} (instance {}) with nothing raising it: it releases (the bounded wait); it comes back at the entrance",
        me->GetName(), bot.deadMs / 1000, map->GetId(), me->GetInstanceId());
    WorldPackets::Misc::RepopRequest packet{ WorldPacket(CMSG_REPOP_REQUEST) };
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // Scarlet Monastery and Uldaman have a door per wing: revive at the one nearest the body for this release, then put the
    // instance's own entrance back (the script's entrance is shared with every player in the instance).
    InstanceScript* const script = me->GetInstanceScript();
    Corpse* const corpse = me->GetCorpse();
    float const bodyX = corpse ? corpse->GetPositionX() : me->GetPositionX();
    float const bodyY = corpse ? corpse->GetPositionY() : me->GetPositionY();
    float const bodyZ = corpse ? corpse->GetPositionZ() : me->GetPositionZ();
    uint32 door = script
        ? ai::PickRepopEntrance(me, map->GetId(), bodyX, bodyY, bodyZ) : 0;
    if (!door && script)
        door = ai::MapEntranceFallbackDoor(me);   // a fresh instance with no entrance of its own (#1272)
    if (door)
        script->SetTemporaryEntranceLocation(door);
#endif
    me->GetSession()->HandleRepopRequest(packet);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    if (door)
        script->SetTemporaryEntranceLocation(0);
#endif
    bot.deadMs = 0;     // one try per bound
}

// What `.tb state` keeps between two reads: a bot that was dead and is alive again is `running-back` until it is within 20 yd of its commander (its
// leader without one); `.tb revive` marks `practice` until the next combat ends.
void BotMgr::TrackLife(Bot& bot, Player* me)
{
    bool const ghost = !me->IsAlive() && me->HasPlayerFlag(PLAYER_FLAGS_GHOST);
    if (!me->IsAlive())
    {
        if (!bot.wasDead)
        {
            bot.wasDead = true;
            ++bot.deaths;
            bot.rescuedThisDeath = false;
            bot.ghostReviveSent = false;
            bot.rescueDeathTime = 0;
            bot.lastRescueAt = 0;
            bot.reviveHow = -1;
            bot.ghostRescue.Reset();
            bot.ghostYd = -1.0f;
            bot.wasGhost = false;
            bot.diedAt = time(nullptr);
            if (bot.free || OrderDrivesBot(me))
            {
                // Every logged death feeds the order's death rule: the AI's
                // OnDeath hook is the same death, and the store counts it once.
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
                TortoiseBots::GuildOrders::NoteDeath(me->GetGUID().GetCounter());
#endif
                TC_LOG_INFO("tortoisebots", "[W1] death bot={} level={}", me->GetName(), me->GetLevel());
            }
        }
        // The core's release teleports the ghost to the graveyard: count it as the bot's first teleport of this death.
        if (ghost && !bot.wasGhost)
        {
            bot.wasGhost = true;
            ++bot.teleports;
        }
        // BG1 (D6): inside a battleground the W1 ghost rescue is off: the battleground module releases the ghost and queues it at
        // the area spirit healer (host/bg/TbBgQueue.cpp), so the stall clock is reset rather than left to fire on the way out. (The
        // slice's dead engine has no corpse-run action; a class slice that compiles ReviveFromCorpseAction is not touched here.)
        bool const inBattleground = me->GetMap() && me->GetMap()->IsBattleground();
        // A bound bot whose guild order is mid-leg is walking on its own too;
        // a dead one is a stopped order, so the same rescue applies.
        bool const rescueCovered = bot.free || OrderDrivesBot(me);
        if (rescueCovered && !inBattleground)
            GhostRescue(bot, me);
        else if (rescueCovered)
        {
            bot.ghostRescue.Reset();
            bot.ghostYd = -1.0f;
        }
        bot.runBack = false;
        return;
    }
    Player* follow = bot.master.IsEmpty() ? nullptr : ObjectAccessor::FindPlayer(bot.master);
    if (!follow)
        if (Group* group = me->GetGroup())
            follow = ObjectAccessor::FindPlayer(group->GetLeaderGUID());
    if (follow == me)
        follow = nullptr;
    if (bot.wasDead)
    {
        bot.wasDead = false;
        bot.wasGhost = false;
        bot.runBack = follow && (follow->GetMap() != me->GetMap() || !me->IsWithinDist(follow, 30.0f));
        if (bot.free || OrderDrivesBot(me))
        {
            char const* how = bot.rescuedThisDeath ? "rescue" : bot.reviveHow == 1 ? "healer" : "reclaim";
            long secs = bot.diedAt ? long(time(nullptr) - bot.diedAt) : 0;
            TC_LOG_INFO("tortoisebots", "[W1] revive bot={} how={} secs={} yd={:.1f}", me->GetName(), how, secs,
                bot.ghostYd < 0.0f ? 0.0f : bot.ghostYd);
            bot.ghostRescue.Reset();
            bot.ghostYd = -1.0f;
        }
        // The one place every revive ends (corpse reclaim, spirit healer, ghost rescue): a masterless bot that keeps
        // dying where its level cannot survive is moved once, and a stranded lowbie goes home.
        relocate::PostRevive(me);
    }
    if (bot.runBack && (!follow || (follow->GetMap() == me->GetMap() && me->IsWithinDist(follow, 20.0f))))
        bot.runBack = false;
    if (bot.practice)
    {
        if (me->IsInCombat())
            bot.practiceSawCombat = true;
        else if (bot.practiceSawCombat)
        {
            bot.practice = false;
            bot.practiceSawCombat = false;
        }
    }
}

// W1 (spec D2): the ONE teleport of a free bot besides the core's release, and the bound on its death. A ghost that makes no
// headway toward its corpse or toward the spirit healer for five minutes, or that is still dead after GHOST_REVIVE_DEADLINE_MS
// however it walks, goes back to the graveyard and is revived there through the spirit healer's own path. The deadline matters:
// a crawl (a yard per few seconds) resets the stall clock forever, and many classic graveyards have no spirit healer NPC, so
// nothing else would ever raise the bot. Every read is in-memory (corpse position, the graveyard store); no pointer is kept.
void BotMgr::GhostRescue(Bot& bot, Player* me)
{
    if (!me->HasPlayerFlag(PLAYER_FLAGS_GHOST) || me->IsBeingTeleported() || !me->FindMap())
    {
        bot.ghostRescue.Reset();
        bot.ghostYd = -1.0f;
        return;
    }

    Corpse* corpse = me->GetCorpse();
    bool const corpseHere = corpse && corpse->GetMapId() == me->GetMapId();
    float corpseYd = corpseHere ? me->GetDistance(corpse) : -1.0f;
    bot.ghostYd = corpseYd;

    // The corpse's ghost time is the core's own once-per-death id. It also dates the death: a death the host did not see
    // start (the bot raised and killed again between two turns) happened then. A corpse loaded with the character at
    // login can be hours old, though: it says when the character last died, not when this death began, so it never moves
    // the host's death clock back (the live log read "revived ... secs=36415" for a bot that had just logged in dead).
    time_t const corpseTime = corpse ? corpse->GetGhostTime() : 0;
    if (corpseTime > bot.diedAt)
        bot.diedAt = corpseTime;

    // The hard bound is measured from the death, as the host saw it start or as a newer corpse dates it.
    long deadSecs = bot.diedAt ? long(time(nullptr) - bot.diedAt) : 0;
    if (deadSecs < 0)
        deadSecs = 0;
    bool const overdue = TortoiseBots::GhostReviveDeadlinePassed(std::uint64_t(deadSecs));

    // A death the host did not see start is still a new death: the bot raised at five minutes can die again before the next
    // turn (or on the spot it was raised at), so the per-death latches would otherwise still belong to the previous death and
    // the one rescue would cover every later one too.
    if (corpseTime && corpseTime != bot.rescueDeathTime)
    {
        if (bot.rescueDeathTime && (bot.free || OrderDrivesBot(me)))
        {
            // The death between two turns: count it, so `.tb state` and the revive line name this death too.
            ++bot.deaths;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
            TortoiseBots::GuildOrders::NoteDeath(me->GetGUID().GetCounter());
#endif
            TC_LOG_INFO("tortoisebots", "[W1] death bot={} level={}", me->GetName(), me->GetLevel());
        }
        bot.rescueDeathTime = corpseTime;
        bot.rescuedThisDeath = false;
        bot.ghostReviveSent = false;
        bot.lastRescueAt = 0;
        bot.ghostRescue.Reset();
        bot.ghostYd = corpseYd;
    }

    // The spirit healer stands at the graveyard the core would send this ghost to: the corpse's (the only reference a dead bot
    // always has), or the bot's own when the corpse is gone or on another map. Plain coordinates only: no legacy type enters the
    // host file, so the option-OFF build stays clean.
    uint32 const refMap = corpseHere ? corpse->GetMapId() : me->GetMapId();
    float const refX = corpseHere ? corpse->GetPositionX() : me->GetPositionX();
    float const refY = corpseHere ? corpse->GetPositionY() : me->GetPositionY();
    float const refZ = corpseHere ? corpse->GetPositionZ() : me->GetPositionZ();
    WorldSafeLocsEntry const* grave = ClosestGraveyardCompat(me, refMap, refX, refY, refZ, me->GetTeam());
    float healerYd = -1.0f;
    if (grave && SafeLocMapIdCompat(grave) == me->GetMapId())
        healerYd = me->GetDistance(SafeLocXCompat(grave), SafeLocYCompat(grave), SafeLocZCompat(grave));

    if (corpseYd >= 0.0f || healerYd >= 0.0f)
    {
        if (corpseYd < 0.0f)
            corpseYd = healerYd;
        if (healerYd < 0.0f)
            healerYd = corpseYd;
        bot.ghostRescue.Observe(corpseYd, healerYd, ThinkIntervalMs);
    }
    // One attempt per deadline, not one per death: an attempt that did not end the death (the bot was raised where it died,
    // the graveyard teleport was refused) would otherwise be the last one, and the bot stayed down for the session.
    if ((!bot.ghostRescue.Due() && !overdue) ||
        (bot.rescuedThisDeath && !TortoiseBots::GhostRescueRepeatDue(time(nullptr), bot.lastRescueAt)))
        return;

    // First the graveyard, exactly where the core's release puts a ghost: the revive below lands the bot there, not on the
    // death spot. The teleport is acknowledged by the bot session on its next tick; the revive waits for that.
    if (!bot.ghostReviveSent)
    {
        if (!RepopAtGraveyardCompat(me))
            return;
        bot.ghostReviveSent = true;
        if (!me->IsAlive())
            return;
    }
    if (!me->IsAlive())
    {
        if (me->IsBeingTeleported())
            return;
        // No healer NPC needed: the core's spirit healer does ResurrectPlayer + bones, and a masterless pool bot pays no
        // resurrection sickness (the engine's own healer action gives it none).
        me->ResurrectPlayer(0.5f, false);
        me->SpawnCorpseBones();
        if (!me->IsAlive())
            return;
    }
    bot.rescuedThisDeath = true;
    bot.lastRescueAt = time(nullptr);
    ++bot.rescues;
    ++bot.teleports;
    TC_LOG_INFO("tortoisebots", "[W1] rescue bot={} reason={} secs={} yd={:.1f}", me->GetName(),
        overdue ? "dead-too-long" : "ghost-stuck",
        overdue ? deadSecs : long(TortoiseBots::GHOST_RESCUE_STALL_MS / 1000), corpseYd);
}

void BotMgr::ConfirmCreations()
{
    for (auto itr = _creating.begin(); itr != _creating.end();)
    {
        PendingCreation& creation = **itr;
        if (!creation.commit.valid())
        {
            itr = _creating.erase(itr);
            continue;
        }
        if (creation.commit.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            ++itr;
            continue;
        }

        Player* const player = creation.player.get();
        if (!creation.commit.get())
        {
            // The character side did not commit: the login side is never committed, the creation hooks never fire and the cache
            // never hears of it. Nothing of it is left behind.
            TC_LOG_ERROR("tortoisebots", "BotMgr: the character commit of {} on account {} failed; nothing was created and its login side was not committed",
                creation.name, creation.accountId);
            itr = _creating.erase(itr);
            continue;
        }

        LoginDatabase.CommitTransaction(creation.loginTransaction);
        TC_LOG_INFO("tortoisebots", "BotMgr: {} ({}) is in the characters database on account {}: its creation is complete",
            creation.name, player->GetGUID().ToString(), creation.accountId);
        sScriptMgr->OnPlayerCreate(player);
        sCharacterCache->AddCharacterCacheEntry(player->GetGUID(), creation.accountId, player->GetName(), player->GetNativeGender(), player->GetRace(),
            player->GetClass(), player->GetLevel(), false);
        if (!creation.surname.empty() && CharacterCache::AreSurnamesEnabled())
            sCharacterCache->UpdateCharacterSurname(player->GetGUID(), creation.surname);
        itr = _creating.erase(itr);
    }
}

bool BotMgr::Budgetable(Bot const& bot) const
{
    // Only a pool bot with AI work to give is cuttable. A bot under a real
    // player (a live master, or an owner's alt) runs first and whole: a player
    // waits on its reactions. A bot with no in-world player yet (loading), a
    // teleport to acknowledge, or a logout pending only does session
    // bookkeeping, so delaying it buys nothing and can hold a login or a
    // shutdown.
    if (!bot.master.IsEmpty() || bot.owned)
        return false;
    Player* player = bot.session ? bot.session->GetPlayer() : nullptr;
    return player && player->IsInWorld() && !player->IsBeingTeleported() && !bot.session->LogoutRequested();
}

void BotMgr::UpdateTickBudget(uint32 diff)
{
    engine::TickBudgetConfig const config = engine::ReadTickBudgetConfig();
    if (!_budgetSynced ||
        config.poolUs != _budgetPoolCeilingUs ||
        config.combatUs != _budgetCombatCeilingUs ||
        config.targetMs != _budgetTargetMs)
    {
        _budgetTargetMs = config.targetMs;
        _budgetPoolCeilingUs = config.poolUs;
        _budgetCombatCeilingUs = config.combatUs;
        _adaptiveBudget = AdaptiveBudget(config.targetMs, config.poolUs, config.combatUs);
        _budgetSynced = true;
    }
    _budgetGateMs = config.gateMs;
    // The controller decides on the previous world tick and the share of it the
    // budgeted turns took; both are read from the pass before this one.
    _adaptiveBudget.Update(diff, _lastPoolTurnsMs);

    uint64 const poolUs = _adaptiveBudget.PoolUs();
    uint64 const combatUs = _adaptiveBudget.CombatUs();
    // 0 in either ceiling keeps its "no budget" meaning: one zero switches the
    // budget off rather than leaving half of it behind.
    _budgetUs = (poolUs == 0 || combatUs == 0) ? 0 : poolUs + combatUs;
}

BotMgr::FleetCounts BotMgr::GetFleetCounts() const
{
    FleetCounts counts;
    for (auto const& [guid, bot] : _bots)
    {
        ++counts.bots;
        counts.engines += bot.brain ? 1 : 0;
        counts.owned += bot.owned ? 1 : 0;
        counts.mastered += bot.master.IsEmpty() ? 0 : 1;
        counts.free += bot.free ? 1 : 0;
        counts.pool += bot.pool ? 1 : 0;
    }
    return counts;
}

void BotMgr::Update(uint32 diff)
{
    // S1-R2: the chat lines the hook queued since the last update, resolved and judged here, on the world thread, before any bot's
    // engine step reads its inbox.
    TortoiseBots::chatin::DrainArrivals();
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // #14: the ritual fill's own once-a-second pass (the objects real players use, the summons that are channeled, the held bots).
    tbhost::ritualfill::Tick(diff);
    // The summon service's arrivals and the meeting-stone/innkeeper clicks a real player made since the last pass.
    tbhost::summon::Tick(diff);
#endif

    ConfirmCreations();
    std::vector<ObjectGuid> finished;

    UpdateTickBudget(diff);

    auto updateOne = [this, diff, &finished](ObjectGuid const& guid, Bot& bot)
    {
        // One bot's update is the unit a stall is attributed to: the step publishes what it is doing (the watchdog
        // reads it while the pass runs), and a step over AiPlayerbot.PerfSlowStepMs writes one BOTSLOW line.
        Player* const beforeTick = bot.session->GetPlayer();
        perfguard::StepScope perfStep(guid.GetCounter(), beforeTick ? beforeTick->GetName().c_str() : "",
            beforeTick ? beforeTick->GetMapId() : 0, bot.lastSlowLogMs);

        // The owner logs in to this very character: the core asks the bot to leave and waits. A bot session cannot
        // see that request (it is a private flag), so it watches the account's real session instead.
        if (WorldSession* real = sWorld->FindSession(bot.session->GetAccountId()); real && real->PlayerLoading() && !real->GetPlayer())
        {
            bot.ownerLoadingMs += diff;
            if (bot.ownerLoadingMs >= OwnerLoadingLimitMs)
            {
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
                // The player is logging in on the alt itself: its session ends as PlayerLogin, not as a removal (TB OnReclaimed).
                tbhost::altbots::OnOwnerTakingOver(guid);
#endif
                bot.session->RequestLogout("the account owner is logging in");
            }
        }
        else
            bot.ownerLoadingMs = 0;

        // A logout is pending (ours: the console, the owner logging in, a missing master): the next Tick logs the Player
        // out, so the engine goes first.
        if (bot.session->LogoutRequested())
            DropBrain(bot);

        if (!bot.session->Tick(diff))
        {
            finished.push_back(guid);
            return;
        }

        // S3: the flight watcher runs before the master-away gate: a bot knocked while its commander is away still flies and
        // lands with the core's fall damage (without a brain it still lands; only the engine's hold is skipped).
        Player* me = bot.session->GetPlayer();
        if (me)
            perfStep.NoteBot(me->GetName().c_str(), me->GetMapId());
        if (me && me->IsInWorld() && !me->IsBeingTeleported())
            kb::Update(me, bot.brain.get());

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        // The ride errand is host state, not the engine's: it must end at the dock even in a visit where Think drops the
        // brain (a cross-map ride is exactly that state) or where the master-away gate would skip the engine turn.
        if (me && me->IsInWorld() && !me->IsBeingTeleported() && tbhost::ride::HoldsMovement(me))
        {
            perfguard::Work("errands", "ride", "");
            tbhost::ride::TickRide(me, diff);
        }
#endif

        // R10 (S2): a bot whose master is away does nothing (no Think, no engine) until it is back; the grace counts down meanwhile.
        if (bot.masterAway)
        {
            perfguard::Work("master-away", "grace", "");
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
            // #796: a party bot or hire answers a guild invite during its master's grace too, so none stands on it
            // for minutes (the party leg declines everything but its owner's own, and the owner is away).
            if (_guildsEnabled && !bot.owned && !bot.free && me && me->IsInWorld() && !me->IsBeingTeleported())
                tbhost::guildjoin::TickPartyBotGuild(me);
#endif
            if (!UpdateMasterAway(bot, diff))
                return;
        }

        if (!me || !me->IsInWorld() || me->IsBeingTeleported())
            return;

        // A budgeted bot is visited every few ticks, so its own clocks count the
        // time since ITS last turn, not one world tick: a skipped visit must not
        // stretch its think cadence, its retries or the engine's delays.
        uint32 const turnNowMs = getMSTime();
        uint32 const sinceLastMs = bot.lastTurnMs ? getMSTimeDiff(bot.lastTurnMs, turnNowMs) : diff;
        bot.lastTurnMs = turnNowMs ? turnNowMs : 1;
        // The engine's own clock runs from its last update, a turn or a poll (the poll below gives it the time in between).
        uint32 const aiElapsed = std::min(bot.lastPollMs ? getMSTimeDiff(bot.lastPollMs, turnNowMs) : sinceLastMs, MaxAiElapsedMs);
        bot.lastPollMs = bot.lastTurnMs;

        bot.followRetryMs = bot.followRetryMs > sinceLastMs ? bot.followRetryMs - sinceLastMs : 0;
        bot.catchUpCooldownMs = bot.catchUpCooldownMs > sinceLastMs ? bot.catchUpCooldownMs - sinceLastMs : 0;

        // H4: a teleport the host started (`.tb tele`) has finished: where it ended is the answer (`entered=` / `block=teleport-refused`).
        if (bot.landing.pending)
        {
            if (me->GetMapId() == bot.landing.mapId)
            {
                bot.entered = bot.landing.how;
                bot.block.clear();
                bot.blockText.clear();
            }
            else
            {
                bot.block = "teleport-refused";
                bot.blockText = Trinity::StringFormat("the teleport to map {} ended on map {} (the core refused or ported the bot back: see the server log)", bot.landing.mapId, me->GetMapId());
            }
            bot.landing.pending = false;
        }
        if (bot.entry.active)
        {
            perfguard::Work("entry", "walk", bot.entry.phase.c_str());
            UpdateEntry(bot, me, diff);
        }

        bot.thinkMs += sinceLastMs;
        if (bot.thinkMs >= ThinkIntervalMs)
        {
            bot.thinkMs = 0;
            perfguard::Work("think", "think", "");
            TrackLife(bot, me);
            EnsureEntrance(bot, me);
            DeadBackstop(bot, me);
            Think(bot, me);
        }

        // The engine brain: every visit, with the time since this bot's own last
        // turn (PlayerbotAIBase::UpdateAI keeps its own delay): a bot the budget
        // skipped must not have its delays stretched by the ticks it missed.
        // World thread, from WorldScript::OnBeforeMapsUpdate, i.e. before the
        // maps update; the legacy engine takes no map lock and expects none
        // (SLICE1-R5-NOTES.md). Think may have dropped the brain or sent the bot
        // on a teleport. Not in the update in which its logout was requested or
        // its master was lost (R9): Think may have asked for the logout above,
        // and the brain is gone by then.
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        perfguard::Work("errands", "tick", "");
        // A party invite or a summon request the core sent this bot: answered before the engine's own tick, so the engine follows
        // the new master in the same tick (host/TbHostSummonFlow.h).
        tbhost::summon::TickBot(me);
        // Every bot answers a duel, not only a free one: TB gives the duel strategy to any bot outside a battleground
        // (AiFactory.cpp:1489-1495), and the core's Player::duel is the only signal a socketless session gets.
        tbhost::errands::TickDuelResponse(me);
        // A player's alt playing on its own is free mode without being a pool bot: the pool's market, guild, capital, upkeep
        // and PvP behaviour stays off it (TB's B9-B16 + footprint rules), while the leisure kit keeps running.
        bool const freePool = bot.free && !bot.owned;
        // An open order owns the bot's movement and its engine turn: a free-will errand that started before the order
        // (fishing idle, an auction trip, a capital run) would pause the engine, drop the order's travel target and
        // leave the bot standing without defending itself. The order's own work (prof gather/craft, enchant) keeps
        // running below; the service errands above it stand down.
        bool const orderOwnsBot = tbhost::guild_orders::OrderLegDrivesBot(guid.GetCounter());
        if (orderOwnsBot)
        {
            if (tbhost::errands::HasActiveErrand(me))
                tbhost::errands::CancelBotCapitalErrands(guid);
            if (tbhost::ah_market::HasActiveErrand(me))
                tbhost::ah_market::ClearBotAhMarket(guid);
            if (tbhost::guild_mail::HasActiveErrand(me))
                tbhost::guild_mail::ClearBotGuildMail(guid);
            if (tbhost::thievery::HasActiveErrand(me))
                tbhost::thievery::ForgetBot(guid.GetCounter());
            if (tbhost::upkeep::HasActiveUpkeepCast(me))
                tbhost::upkeep::ForgetProfessionUpkeep(guid.GetCounter());
            if (tbhost::guild_orders::HasActiveDisenchantErrand(me))
                tbhost::guild_orders::DisenchantForgetBot(guid.GetCounter());
            if (TortoiseBots::pool::dayrhythm::HasActiveDeparture(me))
                TortoiseBots::pool::dayrhythm::EndDeparture(guid);
            if (bot.owned)
                tbhost::downtime::CancelHandoff(guid);
        }
        // A player's own alt answers the owner's guild invite / charter here, before the engine turn: a brainless
        // owned bot (or one on a spike) still gets its offer. Pool bots keep the guildjoin path below, and every
        // other bot (a pool/free bot or a hired companion) answers a charter offer through the security-check path.
        if (bot.owned)
            tbhost::altguild::Tick(me);
        else if (_guildsEnabled)
            tbhost::charter::Tick(me);
        tbhost::prof::TickErrands(me, diff);
        // Disabled while an order leg owns the bot: this cancels an idle session in progress and starts none.
        tbhost::fishing::TickIdle(me, diff, bot.free && _fishingEnabled && !orderOwnsBot);
        if (bot.free && !orderOwnsBot)
            tbhost::thievery::TickThievery(me, diff);
        bool const pauseEngineForErrand =
            (bot.free && !me->IsInCombat() &&
             (tbhost::errands::HasActiveErrand(me) || tbhost::prof::HasActiveErrand(me) ||
              tbhost::ah_market::HasActiveErrand(me) ||
              tbhost::guild_mail::HasActiveErrand(me) ||
              tbhost::guild_orders::HasActiveDisenchantErrand(me) ||
              tbhost::guild_orders::HasActiveEnchantErrand(me) ||
              tbhost::fishing::HasActiveIdleErrand(me) ||
              tbhost::thievery::HasActiveErrand(me) ||
              tbhost::upkeep::HasActiveUpkeepCast(me) ||
              TortoiseBots::pool::dayrhythm::HasActiveDeparture(me))) ||
            (bot.owned && !me->IsInCombat() && !orderOwnsBot && tbhost::downtime::IsActive(guid));
#else
        bool const pauseEngineForErrand = false;
#endif
        if (bot.brain && !bot.session->LogoutRequested() && !me->IsBeingTeleported() && !pauseEngineForErrand)
            engine::Tick(bot.brain.get(), aiElapsed);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        // The work after the engine is the host's, not the engine's: a stall there must not name the last action.
        perfguard::Work("errands", "post", "");
        // The open-world PvP seek role: rolled at login (the first tick with a brain), re-rolled on the configured
        // interval, stripped as soon as the bot is no longer a free bot of the flagged share.
        tbhost::worldpvp::Tick(me);
        // A free pool bot answers an outstanding guild invite, keeps clear of the member limit and (when the
        // founding key is on) founds its own guild. Cheap while no invite stands and forming is off.
        if (_guildsEnabled && freePool)
            tbhost::guildjoin::TickFreeBotGuild(me, _guildFormingEnabled);
        else if (_guildsEnabled && !bot.owned)
            tbhost::guildjoin::TickPartyBotGuild(me);
        // A bot whose own master left its party leaves with him (the engine's `party command` row has no packet on
        // this host; the rule is FreeSocialPolicy.h, the cleanup is LeaveGroupAction's).
        if (!bot.master.IsEmpty())
            tbhost::social::Tick(me, bot.owned);
        if (me->IsAlive())
            tbhost::guild_orders::TickOrderWorkClock(me, sinceLastMs);
        // Outside the moving/combat gate below: a delivery walk is movement, so
        // the order tick that owns its cap never runs while the bot walks. The
        // watch ends a walk that outlived the cap and hands the stock over.
        if (me->IsAlive() && !me->IsInCombat())
            tbhost::guild_order_deliver::TickDeliveryWatch(me);
        if (me->IsAlive() && !me->IsInCombat() && !me->GetCurrentSpell(CURRENT_GENERIC_SPELL) &&
            (!me->isMoving() || tbhost::guild_orders::IsOrderWorking(guid.GetCounter())))
            tbhost::guild_orders::TickBotOrder(me);
        // Sub-order placement is store-wide, not per bot: an idle bot's pass
        // runs the due requests, and the store gates the roster scan itself.
        if (me->IsAlive() && !me->IsInCombat() && !me->isMoving() && !me->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            tbhost::guild_orders::TickSubOrderPlacement(uint32_t(GameTime::GetGameTimeMS()));
        if (me->IsAlive() && !me->IsInCombat() && !me->isMoving() && !me->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            tbhost::guild_orders::TickGuildOrderQueues(me);
        if (me->IsAlive() && !me->IsInCombat() && !me->isMoving() && !me->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            tbhost::guild_orders::TickRelistLedger(me);
        tbhost::guild_orders::TickEnchantOrder(me);
        if (freePool && !orderOwnsBot)
            tbhost::errands::TickBotDuel(me);
        if (freePool && _capitalErrandsEnabled && !orderOwnsBot)
            tbhost::errands::TickCapitalErrands(me, diff);
        if (bot.owned && !orderOwnsBot)
            tbhost::downtime::Tick(me, diff);
        if (freePool && !orderOwnsBot)
            tbhost::ah_market::Tick(me, diff);
        if (freePool && _guildMailEnabled && !orderOwnsBot)
        {
            tbhost::guild_orders::TickDisenchantService(me, diff);
            tbhost::guild_mail::TickGuildMail(me, diff);
        }
        if (freePool && (_disenchantUpkeepEnabled || _enchantGearEnabled) && !orderOwnsBot)
            tbhost::upkeep::TickProfessionUpkeep(me, diff, _disenchantUpkeepEnabled, _enchantGearEnabled);
#endif
    };

    // One scan splits the pass in two: bots that must not wait (under a real
    // player, loading, teleporting, logging out) are served first and whole,
    // the rest is the pool the budget may cut. A bot that changes side mid-pass
    // gets its one turn and is reclassified next time.
    _alwaysOrder.clear();
    _turnOrder.clear();
    _alwaysOrder.reserve(_bots.size());
    _turnOrder.reserve(_bots.size());
    for (auto const& [guid, bot] : _bots)
    {
        // The core's login pet resummon is the one pet load the module does not choose and the core does not gate
        // on combat; keep it out of a tick the bot can die in (host/TbPetHelpers.h, DeferPetResummonInDanger).
        if (Player* me = bot.session ? bot.session->GetPlayer() : nullptr)
            tbhost::pet::DeferPetResummonInDanger(me);
        (Budgetable(bot) ? _turnOrder : _alwaysOrder).push_back(guid);
    }

    for (ObjectGuid const& guid : _alwaysOrder)
        if (auto it = _bots.find(guid); it != _bots.end())
            updateOne(guid, it->second);

    // Pass 2: the pool, by due time (runtime/BotTurnScheduler.h, TB's turn queue). A bot is due again when its AI asked to
    // think, but never later than its situation allows (combat 400 ms, dead 1 s, otherwise 3 s); a change of situation makes
    // it due at once. Due bots run most overdue first relative to that tolerance, so under load a fight never waits behind a
    // questing walk, and a bot the budget did not reach only gets later and climbs the order. A bot whose own AI delay has not
    // run out is due only because that cap is shorter than the delay: it is a poll, ordered after the ready bots. It must not
    // spend a turn slot (the budgeted pass stops at the first poll) nor advance its turn clock.
    auto const situationOf = [](Bot const& bot)
    {
        Player* player = bot.session ? bot.session->GetPlayer() : nullptr;
        if (!player)
            return TurnSituation::Normal;
        TurnFacts facts;
        facts.teleporting = player->IsBeingTeleported();
        facts.alive = player->IsAlive();
        facts.coreCombat = player->IsInCombat();
        facts.aiCombat = engine::InCombatEngine(bot.brain.get());
        facts.battleground = player->InBattleground();
        return TurnSituationFrom(facts);
    };
    uint32 const turnNowMs = getMSTime();
    struct HumanPosition
    {
        Map const* map;
        float x;
        float y;
    };

    float const nearYd = engine::PoolNearPlayerYd();
    float const nearYdSquared = nearYd * nearYd;
    std::vector<HumanPosition> humans;
    if (nearYd > 0.0f)
    {
        std::shared_lock<std::shared_mutex> lock(*HashMapHolder<Player>::GetLock());
        for (auto const& entry : ObjectAccessor::GetPlayers())
            if (Player* player = entry.second; player && player->IsInWorld() && player->GetSession()
                && !player->GetSession()->IsBot())
                humans.push_back({ player->GetMap(), player->GetPositionX(), player->GetPositionY() });
    }

    _dueTurns.clear();
    for (ObjectGuid const& guid : _turnOrder)
    {
        Bot& bot = _bots.at(guid);
        TurnSituation const situation = situationOf(bot);
        bool const dueAtOnce = situation != bot.turnSituation || bot.turnDueMs == 0;
        if (dueAtOnce)
        {
            bot.turnSituation = situation;
            bot.turnDueMs = turnNowMs;
        }
        if (!TurnIsDue(turnNowMs, bot.turnDueMs))
            continue;
        // The real time since the engine's last update (turn or poll), the same elapsed its AI gets on a turn.
        uint32 const sinceEngineMs = bot.lastPollMs ? getMSTimeDiff(bot.lastPollMs, turnNowMs) : diff;
        DueTurn turn{ static_cast<uint32>(guid.GetCounter()), bot.turnDueMs, situation };
        turn.ready = TurnIsReady(engine::NextThinkMs(bot.brain.get()), sinceEngineMs);
        if (Player* player = bot.session ? bot.session->GetPlayer() : nullptr; player && player->IsInWorld())
        {
            turn.nearPlayer = std::any_of(humans.begin(), humans.end(), [player, nearYdSquared](HumanPosition const& human)
            {
                return player->GetMap() == human.map && player->GetExactDist2dSq(human.x, human.y) <= nearYdSquared;
            });
        }
        turn.dueAtOnce = dueAtOnce;
        _dueTurns.push_back(turn);
    }
    OrderDueTurns(_dueTurns, turnNowMs);

    bool const budgetActive = tickbudget::PassIsBudgeted(_budgetUs, _budgetGateMs, diff);
    auto const nowUs = []()
    {
        return static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    uint64 const turnsStartUs = nowUs();
    uint32 processed = 0;
    _poolCut = false;

    // Ready turns first, and only they may spend the budget: the order is ready-first, so the first poll ends this loop.
    std::size_t readyEnd = 0;
    while (readyEnd < _dueTurns.size() && _dueTurns[readyEnd].ready)
        ++readyEnd;
    for (std::size_t i = 0; i < readyEnd; ++i)
    {
        DueTurn const& turn = _dueTurns[i];
        if (budgetActive && nowUs() - turnsStartUs >= _budgetUs)
        {
            _poolCut = true;
            break;
        }
        ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(turn.guidLow);
        auto it = _bots.find(guid);
        if (it == _bots.end())
            continue;
        updateOne(guid, it->second);
        ++processed;
        if (it = _bots.find(guid); it != _bots.end())
        {
            Bot& bot = it->second;
            bot.turnSituation = situationOf(bot);
            bot.turnDueMs = TurnNextDueMs(getMSTime(), engine::NextThinkMs(bot.brain.get()), bot.turnSituation);
        }
    }

    // The rest are polls. They keep lastTurnMs and turnDueMs: their elapsed stays real, they are served on the first pass after
    // the delay expires, and they spend no slot. The engine update a poll has always done still runs at the situation's own cadence
    // (or at once when the bot just became due), without the host's per-visit work.
    for (std::size_t i = readyEnd; i < _dueTurns.size(); ++i)
    {
        DueTurn const& turn = _dueTurns[i];
        ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(turn.guidLow);
        auto it = _bots.find(guid);
        if (it == _bots.end())
            continue;
        Bot& bot = it->second;
        uint32 const sincePollMs = bot.lastPollMs ? getMSTimeDiff(bot.lastPollMs, turnNowMs) : diff;
        if (!turn.dueAtOnce && sincePollMs < TurnMaxWaitMs(turn.situation))
            continue;
        // The engine update itself (UpdateAI: combat and meal wake-ups, facing, reactions, cast results, chat); it decides only if a
        // wake-up cleared the delay. The host's per-visit work waits for the bot's next real turn.
        if (bot.brain)
            engine::Tick(bot.brain.get(), std::min(sincePollMs, MaxAiElapsedMs));
        bot.lastPollMs = turnNowMs ? turnNowMs : 1;
    }
    // The cuttable share of this tick, fed to the controller next pass: the ready turns and the cheap polls are both the pool's work.
    _lastPoolTurnsMs = static_cast<uint32>((nowUs() - turnsStartUs) / 1000);

    BudgetStats stats;
    stats.poolUs = static_cast<uint32>(_adaptiveBudget.PoolUs());
    stats.combatUs = static_cast<uint32>(_adaptiveBudget.CombatUs());
    stats.budgetUs = static_cast<uint32>(_budgetUs);
    stats.targetMs = _budgetTargetMs;
    stats.smoothedTickMs = _adaptiveBudget.SmoothedTickMs();
    stats.held = _adaptiveBudget.Held();
    stats.poolBots = static_cast<uint32>(_turnOrder.size());
    stats.processed = processed;
    stats.cut = _poolCut;
    _lastBudget = stats;

    for (ObjectGuid const& guid : finished)
    {
        TC_LOG_INFO("tortoisebots", "BotMgr: session of {} ended", guid.ToString());
        // Normally gone already (OnPlayerLogout, or the pending-logout check above); never leave one behind.
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        tbhost::prof::ClearBotErrands(guid);
        tbhost::travel::ForgetGatherProbes(guid.GetCounter());
        tbhost::errands::ClearBotCapitalErrands(guid);
        tbhost::downtime::OnBotLogout(guid);
        tbhost::ah_market::ClearBotAhMarket(guid);
        tbhost::guild_mail::ClearBotGuildMail(guid);
        tbhost::guildjoin::ForgetBot(guid);
        tbhost::social::ForgetBot(guid);
        tbhost::altguild::Forget(guid);
        tbhost::thievery::ForgetBot(guid.GetCounter());
        tbhost::sharemobs::ForgetBot(guid.GetCounter());
        tbhost::altbots::ForgetBot(guid);
#endif
        if (auto itr = _bots.find(guid); itr != _bots.end())
            DropBrain(itr->second);
        _bots.erase(guid);
    }

    TickQuestGroups(diff);
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // #24: the real-player table the pool-share rule reads, rebuilt once a second on this thread (the engine's own pick runs in the
    // same world-thread pass, so no lock is taken). One branch a tick while the switch is off.
    tbhost::sharemobs::Tick(diff);
    // #42: the offers, the standing invites and the quest buddies, every 5 s on this thread; one branch a tick while the switch is off.
    tbhost::quest_offer::Tick(diff);
#endif

    // The engine's cumulative action_counts.csv snapshot every five minutes of tick time. The dump itself
    // checks AiPlayerbot.ActionCountsLog, so the off path is one branch and an add per tick.
    _actionCountsElapsedMs += diff;
    if (_actionCountsElapsedMs >= 5u * 60u * 1000u)
    {
        _actionCountsElapsedMs = 0;
        engine::DumpActionCounts();
    }

    // Per-role GCD gap metrics every minute when AiPlayerbot.ReactionMetrics is enabled.
    _reactionMetricsElapsedMs += diff;
    if (_reactionMetricsElapsedMs >= 60u * 1000u)
    {
        _reactionMetricsElapsedMs = 0;
        for (std::string const& line : engine::TakeReactionMetricLines())
            TC_LOG_INFO("tortoisebots", "{}", line);
    }
}

void BotMgr::TickQuestGroups(uint32 diff)
{
    if (!_groupQuestsEnabled)
        return;

    _questGroupTimerMs += diff;
    if (_questGroupTimerMs < 10000)
        return;
    _questGroupTimerMs = 0;

    uint64 const nowMs = GameTime::GetGameTimeMS();

    // 1. Disband finished/broken quest groups.
    for (auto it = _questGroups.begin(); it != _questGroups.end();)
    {
        Group* group = nullptr;
        for (ObjectGuid const& mGuid : it->members)
        {
            if (Player* p = FindBot(mGuid))
            {
                if (Group* g = p->GetGroup(); g && g->GetGUID() == it->groupGuid)
                {
                    group = g;
                    break;
                }
            }
        }

        tbhost::group_quest::QuestGroupState st;
        st.questId = it->questId;
        st.formedAtMs = it->formedAtMs;
        ObjectGuid const leaderGuid = it->members.empty() ? ObjectGuid::Empty : it->members.front();
        if (group)
        {
            for (Group::MemberSlot const& slot : group->GetMemberSlots())
            {
                auto bIt = _bots.find(slot.guid);
                if (bIt == _bots.end())
                {
                    st.hasRealPlayer = true;
                    break;
                }
                if (!bIt->second.free || !bIt->second.master.IsEmpty())
                {
                    // The engine adopts the party leader as master for grouped bots: the party working, not lost.
                    if (!bIt->second.master.IsEmpty() && bIt->second.master == leaderGuid)
                    {
                        ++st.membersBoundToLeader;
                        if (Player* p = bIt->second.session ? bIt->second.session->GetPlayer() : nullptr)
                        {
                            if (p->GetQuestStatus(it->questId) == QUEST_STATUS_INCOMPLETE)
                                ++st.membersStillIncomplete;
                        }
                        continue;
                    }
                    st.anyMemberLostFree = true;
                    continue;
                }
                ++st.activeMemberCount;
                if (Player* p = bIt->second.session ? bIt->second.session->GetPlayer() : nullptr)
                {
                    if (p->GetQuestStatus(it->questId) == QUEST_STATUS_INCOMPLETE)
                        ++st.membersStillIncomplete;
                }
            }
        }

        char const* reason = nullptr;
        if (!group || tbhost::group_quest::ShouldDisbandQuestGroup(st, nowMs, &reason))
        {
            if (group && !st.hasRealPlayer)
                group->Disband(true);
            for (ObjectGuid const& mGuid : it->members)
            {
                auto bIt = _bots.find(mGuid);
                if (bIt == _bots.end())
                    continue;
                if (!bIt->second.master.IsEmpty() && bIt->second.master == leaderGuid && !st.hasRealPlayer)
                {
                    // The engine adopted the party leader while questing: hand the bot back to the free kit
                    // instead of stranding it master-bound. The AI pointer goes first so its master-strip
                    // does not fire on the next tick and undo the free strategies.
                    if (bIt->second.brain)
                        engine::BindMaster(bIt->second.brain.get(), nullptr);
                    bIt->second.master = ObjectGuid::Empty;
                    bIt->second.free = true;
                    bIt->second.freeBeforeMaster = false;
                    bIt->second.useEngine = true;
                    if (bIt->second.brain)
                        engine::ReapplyStrategies(bIt->second.brain.get(), true);
                    continue;
                }
                if (bIt->second.free && bIt->second.brain)
                    engine::SetQuestGroupMember(bIt->second.brain.get(), false);
            }
            TC_LOG_INFO("tortoisebots", "[W3] group-quest disband quest={} reason={}",
                it->questId, reason ? reason : "gone");
            it = _questGroups.erase(it);
        }
        else
            ++it;
    }

    // 2. Collect free bots holding incomplete group/elite quests (in-memory only, no world scan).
    std::vector<tbhost::group_quest::BotQuestCandidate> candidates;
    for (auto const& [guid, bot] : _bots)
    {
        // Pool/console free bots only: a player's alt playing on its own keeps playing for its owner, not in a bot quest party.
        if (!bot.free || !bot.master.IsEmpty() || bot.owned)
            continue;
        Player* me = bot.session ? bot.session->GetPlayer() : nullptr;
        if (!me || !me->IsInWorld() || !me->FindMap() || !me->IsAlive() || me->IsInCombat())
            continue;
        if (me->GetGroup() || me->GetGroupInvite())
            continue;

        tbhost::group_quest::BotQuestCandidate cand;
        cand.guidLow = guid.GetCounter();
        cand.mapId = me->GetMapId();
        cand.x = me->GetPositionX();
        cand.y = me->GetPositionY();
        cand.level = me->GetLevel();
        cand.alive = true;
        cand.inCombat = false;
        cand.inGroup = false;
        cand.team = uint32_t(me->GetTeam());

        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            uint32 const qid = me->GetQuestSlotQuestId(slot);
            if (!qid)
                continue;
            Quest const* q = sObjectMgr->GetQuestTemplate(qid);
            if (!q || !tbhost::group_quest::IsGroupOrEliteQuest(q->GetQuestInfoID(), q->GetSuggestedPlayers()))
                continue;
            if (me->GetQuestStatus(qid) == QUEST_STATUS_INCOMPLETE)
                cand.incompleteGroupQuests.push_back(qid);
        }
        if (!cand.incompleteGroupQuests.empty())
            candidates.push_back(std::move(cand));
    }

    auto const plans = tbhost::group_quest::PlanQuestGroups(candidates);
    for (auto const& plan : plans)
    {
        ObjectGuid const leaderGuid = ObjectGuid::Create<HighGuid::Player>(plan.leaderGuidLow);
        Player* leader = FindBot(leaderGuid);
        if (!leader)
            continue;
        std::vector<ObjectGuid> members{ leaderGuid };
        for (uint32 mLow : plan.memberGuidLows)
        {
            ObjectGuid const mGuid = ObjectGuid::Create<HighGuid::Player>(mLow);
            Player* member = FindBot(mGuid);
            if (!member)
                continue;
            if (JoinParty(member, leader).empty())
            {
                members.push_back(mGuid);
                if (auto bIt = _bots.find(mGuid); bIt != _bots.end() && bIt->second.brain)
                    engine::SetQuestGroupMember(bIt->second.brain.get(), true);
            }
        }
        if (Group* g = leader->GetGroup(); g && members.size() >= 2)
        {
            _questGroups.push_back({ g->GetGUID(), plan.questId, nowMs, std::move(members) });
            TC_LOG_INFO("tortoisebots", "[W3] group-quest form leader={} members={} quest={}",
                leader->GetName(), uint32(members.size()), plan.questId);
        }
    }
}

void BotMgr::Think(Bot& bot, Player* me)
{
    // Every bot that eats on its own: pool bots, free bots and hired companions (TbAutoFood's gate). A hire has a
    // master and no pool record, so the free-bot path below never reached it.
    autofood::TickTopUp(me);
    // A pool or free bot never sees `.bot maintenance` or a hire's sweep: keep the named combat item its class kit fires
    // in its bags on the same hourly cadence (TbFieldKit gates and throttles).
    fieldkit::TickTopUp(me);
    // W1: a free bot has no master and no host steering: its engine plays the world (grind, food, loot, roll, buff) and the
    // dead kit (release, corpse run, spirit healer). Think only builds the brain once and otherwise stays out of the way.
    if (bot.free)
    {
        FreeThink(bot, me);
        return;
    }
    // No master: the bot only does what the console tells it (WalkBy, AttackNearest).
    if (bot.master.IsEmpty())
        return;
    // H4: while the host walks the bot into an area trigger, nothing else steers it (the engine is down and is not built again until the entry ends).
    if (bot.entry.active)
        return;

    Player* master = ObjectAccessor::FindPlayer(bot.master);
    if (!master)
    {
        // Master gone (logged out or on a loading screen for a long time is handled by the caller's next ticks). The engine goes with it
        // (R9): a brain is never kept, and never ticked, while its master is not in the world.
        // R10 (S2): a master that is gone from the server starts the grace (the bot stays); one that is only between maps is waited for.
        DropBrain(bot);
        if (!ObjectAccessor::FindConnectedPlayer(bot.master))
            DetachFromMaster(bot);
        return;
    }

    // The hire flow's party (findings item 21): the master leads a party of its bots, so the engine's "remove bot masters not in
    // our group" rule keeps the master of a console-driven (bot session) master. One try; a refusal logs the bot out again.
    if (bot.wantParty)
    {
        bot.wantParty = false;
        std::string const error = JoinParty(me, master, bot.allowRaid);
        if (!error.empty())
        {
            TC_LOG_ERROR("tortoisebots", "BotMgr: {} could not join the party of {}: {}", me->GetName(), master->GetName(), error);
            bot.session->RequestLogout("it could not join its master's party");
            return;
        }
        TC_LOG_INFO("tortoisebots", "BotMgr: {} joined the party of {} ({} member(s))", me->GetName(), master->GetName(),
            me->GetGroup() ? me->GetGroup()->GetMembersCount() : 0u);
    }

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // The downtime window walks the bot itself; the catch-up teleport below would yank it off the errand.
    if (tbhost::downtime::IsActive(me->GetGUID()))
        return;
#endif

    // N2 (package N): the catch-up teleport has brakes. A bound bot is put next to its master only in the open world: never while the bot or the
    // master is in combat, dead, being teleported or changing maps; never into or inside an instance map and never between instances (a bot gets into
    // a dungeon by its own entry in slice 4, or by an explicit console command); on the same continent map only when it is over 100 yd away and has
    // been out of line of sight for 10 s; on another (non-instance) map at once; at most once per 30 s per bot. A refused catch-up sets the blocked
    // reason `.tb state` shows (`stuck=blocked:<reason>`); a bot whose master is in sight or close just follows.
    bool const sameMap = me->GetMap() == master->GetMap();
    bool const sameMapId = me->GetMapId() == master->GetMapId();
    bool const far = sameMap && !me->IsWithinDist(master, 100.0f);
    if (sameMap && !far)
        bot.outOfSightMs = 0;
    else if (far)
    {
        // #577 (live round 6): a bot at the Great Lift's bottom station "sees" its master at the top through the open
        // shaft, so line of sight alone never let the pull fire; a floor more than 30 yd apart counts as out of sight.
        bool const otherFloor = std::fabs(me->GetPositionZ() - master->GetPositionZ()) > 30.0f;
        bot.outOfSightMs = (me->IsWithinLOSInMap(master) && !otherFloor) ? 0 : bot.outOfSightMs + ThinkIntervalMs;
    }
    if (sameMap && !far)
    {
        bot.placed = true;
        bot.followBlocked = false;
    }
    else
    {
        bool const inInstance = me->GetMap()->Instanceable();
        bool const masterInInstance = master->GetMap()->Instanceable();
        // The master's map change out of an instance lifts the instance brake for this bot only, until it lands.
        bool const instanceExitHere = bot.instanceExit && bot.instanceExitMaster == master->GetGUID() && inInstance && !masterInInstance;
        if (bot.instanceExit && !instanceExitHere)
        {
            bot.instanceExit = false;
            bot.instanceExitMaster.Clear();
        }
        std::string reason;
        bool wanted = true;
        if (bot.questBuddy)
        {
            // #42: a quest buddy follows its player on foot. A catch-up teleport would break the party it accepted, so this
            // branch diverts before any other cause, and the block is recorded for `.tb state` (a map change releases it).
            reason = "quest buddy";
            wanted = false;
            if (sameMap)
            {
                bot.followBlocked = true;
                bot.followBlockedMap = master->GetMapId();
                bot.followBlockedInstance = master->GetInstanceId();
                bot.followBlockedWhy = reason;
            }
        }
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        else if (ObjectGuid const runLead = TortoiseBots::run::BotLedRunLead(me); !TortoiseBots::run::MasterMoveAllowed(!runLead.IsEmpty()))
        {
            // A live bot-led run's party is never put next to its master, and the brake comes before the instanceExit
            // lift above: the `.tb master` commander may stand outside the instance, and the run regroups its own
            // party (the lead on the plan map, a member beside the lead) instead.
            wanted = false;
            bot.followBlocked = false;
        }
#endif
        else if (me->IsInCombat() || master->IsInCombat())
            reason = "in combat";
        else if (!me->IsAlive() || !master->IsAlive())
            reason = "dead";
        else if (me->IsBeingTeleported() || master->IsBeingTeleported() || !master->IsInWorld())
            reason = "teleporting";
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        else if (tbhost::ride::HoldsMovement(me))
            reason = "riding";             // #215: a catch-up would pull it off the dock or the deck
#endif
        else if (master->GetTransport())
            reason = "master aboard";      // #577: a plain teleport would land on the deck (or in the shaft)
        else if (master->IsInFlight())
            reason = "master in flight";
        else if (sameMap && inInstance)
        {
            // D4 (slice 4): inside an instance the 100-yd distance catch-up is off. A bot that fell behind WALKS (the engine's own follow); nothing is put in `stuck`.
            wanted = false;
            bot.followBlocked = false;
        }
        else if (sameMapId && (inInstance || masterInInstance))
            reason = "commander in another instance";
        else if (masterInInstance)
            reason = "commander in an instance (a bot enters one by its own entry or a console command)";
        else if (inInstance && !instanceExitHere)
            reason = "bot in an instance";
        else if (sameMap && !bot.placed && !far)
            wanted = false;
        else if (far && bot.outOfSightMs < 10000)
        {
            wanted = false;                     // in sight (or not yet 10 s out of it): the engine's own follow walks
            bot.followBlocked = false;
        }
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
        else if (!tbhost::catchup::CatchUpMayPullBot(sameMap, tbhost::guild_orders::HasOpenOrder(me->GetGUID().GetCounter())))
#else
        else if (!tbhost::catchup::CatchUpMayPullBot(sameMap, false)) // no order store in this build: no open order
#endif
        {
            wanted = false;                     // an open order owns the walk: the catch-up would undo the trip
            bot.followBlocked = false;
        }
        else if (engine::HasPinnedTravelTarget(me))
        {
            wanted = false;
            bot.followBlocked = false;
        }
        else if (bot.catchUpCooldownMs > 0)
            reason = "catch-up cooldown";

        if (wanted && reason.empty())
        {
            // The core's own entry check, behind the one guarded host function (N1).
            uint32 const masterMap = master->GetMapId();
            // The same continent needs no entry check (and the guard would answer "already on that map"); another non-instance map is asked.
            std::string const denied = sameMapId ? std::string() : CanEnterMap(me, masterMap);
            if (!denied.empty())
                reason = denied;
            else
            {
                // Land on a known piece of the master's floor: the master's own
                // spot first, then a ring beside it clear of walls, never inside
                // geometry or on another level.
                Map* masterMapPtr = master->GetMap();
                float const masterX = master->GetPositionX();
                float const masterY = master->GetPositionY();
                float const masterZ = master->GetPositionZ();
                WorldLocation landing = master->GetWorldLocation();
                bool foundLanding = false;
                for (int i = 0; masterMapPtr && i < tbhost::catchup::CatchUpLandingCandidateCount(); ++i)
                {
                    float dx = 0.0f, dy = 0.0f;
                    if (!tbhost::catchup::CatchUpLandingOffsetAt(i, dx, dy))
                        break;
                    float const x = masterX + dx;
                    float const y = masterY + dy;
                    if (!Trinity::IsValidMapCoord(x, y))
                        continue;
                    float const searchStart = masterZ + 2.0f + tbhost::catchup::kCatchUpLandingMaxStepYd;
                    float const groundZ = masterMapPtr->GetHeight(PhasingHandler::GetEmptyPhaseShift(), x, y, searchStart, true,
                        2.0f * tbhost::catchup::kCatchUpLandingMaxStepYd + 2.0f);
                    bool const floorKnown = groundZ > INVALID_HEIGHT;
                    bool const isMasterSpot = dx == 0.0f && dy == 0.0f;
                    bool const seesMaster = isMasterSpot || !floorKnown ||
                        IsInLineOfSightCompat(masterMapPtr, masterX, masterY, masterZ + 1.0f, x, y, groundZ + 1.0f);
                    if (!tbhost::catchup::CatchUpLandingOk(floorKnown, groundZ, masterZ, seesMaster, isMasterSpot))
                        continue;
                    landing = WorldLocation(master->GetMapId(), x, y, groundZ, master->GetOrientation());
                    foundLanding = true;
                    break;
                }
                // No floor beside the master (swimming, on a boat, mid-jump): land on the master's own spot as
                // before; the master stands there, so it is never inside geometry.
                if (!foundLanding)
                    landing = master->GetWorldLocation();
                {
                    bot.placed = true;
                    bot.following = false;
                    bot.chasing.Clear();
                    bot.trail.clear();
                    bot.outOfSightMs = 0;
                    bot.catchUpCooldownMs = CatchUpCooldownMs;
                    me->AttackStop();
                    me->GetMotionMaster()->Clear();
                    if (me->TeleportTo(landing))
                    {
                        bot.followBlocked = false;
                        bot.instanceExit = false;
                        bot.instanceExitMaster.Clear();
                        ++bot.catchups;
                        return;
                    }
                    reason = "Player::TeleportTo refused the teleport";
                }
            }
        }

        if (wanted)
        {
            uint32 const masterMap = master->GetMapId();
            uint32 const masterInstance = master->GetInstanceId();
            bool const changed = !bot.followBlocked || bot.followBlockedMap != masterMap || bot.followBlockedInstance != masterInstance || bot.followBlockedWhy != reason;
            bot.followBlocked = true;
            bot.followBlockedMap = masterMap;
            bot.followBlockedInstance = masterInstance;
            bot.followBlockedWhy = reason;
            // A bot that is on another map than its master cannot follow by path: its engine goes (live: 395 "[BOT PATH BUG]" lines a minute), and comes
            // back below once it stands on the master's map. A bot on the master's map keeps its engine (it is fighting or walking).
            // N2 (package N): a DEAD commanded bot keeps (or gets) its engine while its commander is on another map: the dead kit holds only the release and
            // the acceptance of a resurrection (no follow, no path), which are the lifecycle that must run so the body can come back. The bounded wait
            // (DeadBackstop) covers a brain that cannot be built. An alive bot inside an instance its party stands in keeps its engine too
            // (EngineKeptOnOtherMap): it follows the group's leader there, and the bots that entered while their commander stayed outside must go on.
            // A bot aboard a transport keeps it as well: the ride's dock end is host state, and dropping the brain mid-crossing was how a ship ride
            // never saw its destination.
            bool kept = false;
            if (!sameMap)
            {
                if (me->IsAlive())
                {
                    // A party stands beside the bot when one OTHER member is in the world, not between maps, on the bot's exact map (same instance): the
                    // group's leader is no proxy for that. A bot that leads its own group (a run's leader) still has its party in the instance and keeps
                    // its engine; a lone leader has nobody to follow and none (PartyMemberOnMap).
                    bool partyHere = false;
                    if (Group* group = me->GetGroup())
                        for (Group::MemberSlot const& slot : group->GetMemberSlots())
                        {
                            Player* member = ObjectAccessor::FindPlayer(slot.guid);
                            if (member && PartyMemberOnMap(slot.guid == me->GetGUID(), member->IsInWorld(), member->IsBeingTeleported(), me->GetMap() == member->GetMap()))
                            {
                                partyHere = true;
                                break;
                            }
                        }
                    bool rideHoldsMove = false;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
                    rideHoldsMove = tbhost::ride::HoldsMovement(me);
#endif
                    kept = EngineKeptOnOtherMap(me->IsAlive(), inInstance, partyHere, rideHoldsMove);
                }
                if (!me->IsAlive() && IsCommandedHere(bot, me))
                {
                    if (bot.useEngine && !bot.engineFailed && !bot.brain && !bot.deadEngineFailed)
                    {
                        std::string error;
                        bot.brain.reset(engine::Create(me, master, error));
                        if (!bot.brain)
                        {
                            bot.deadEngineFailed = true;       // once per death
                            TC_LOG_WARN("tortoisebots", "BotMgr: a dead engine for {} could not be built while its commander is away: {} (the bounded wait releases it)", me->GetName(), error);
                        }
                    }
                }
                else if (!kept)
                {
                    // An alive bot (or a bot that is not commanded) loses its engine here. Live (N4 boot): a bot raised by its engine while the commander was away
                    // kept the follow generator the engine had set and walked 60 yd through the first room: stop what the dropped engine started.
                    if (bot.brain && me->IsAlive())
                    {
                        if (!engine::InFlight(bot.brain.get()))
                        {
                            me->GetMotionMaster()->Clear();
                            me->StopMoving();
                        }
                    }
                    DropBrain(bot);
                }
            }
            if (changed)
                TC_LOG_INFO("tortoisebots", "BotMgr: {} is not put next to its master {} (map {}, instance {}): {}", me->GetName(), master->GetName(), masterMap, masterInstance, reason);
            // The engine kept for an instance party falls through to the build/keep below (a bot whose brain went with the worldport gets it back at once).
            if (!sameMap && !kept)
                return;
        }
    }

    // The engine: once the bot is in the world and next to its master (above), build its PlayerbotAI. From then on the
    // engine does the following and fighting, and Think only keeps the placement and teleport above.
    if (bot.useEngine && !bot.engineFailed && !bot.brain)
    {
        std::string error;
        bot.brain.reset(engine::Create(me, master, error));
        if (!bot.brain)
        {
            bot.engineFailed = true;
            bot.engineNote = error;
            TC_LOG_ERROR("tortoisebots", "BotMgr: engine for {} not started: {} (the spike behaviour stays)", me->GetName(), error);
        }
    }
    if (bot.brain)
        return;
    // The bot kept its engine for its instance party but has none now (not marked, or a failed build): the spike does not act across maps either.
    if (!sameMap)
        return;

    if (!me->IsAlive())
        return;

    Unit* target = master->GetVictim();
    if (target && target->IsAlive() && me->IsValidAttackTarget(target))
    {
        if (bot.chasing != target->GetGUID() || me->GetVictim() != target)
        {
            bot.chasing = target->GetGUID();
            bot.following = false;
            me->SetSelection(target->GetGUID());
            me->Attack(target, true);
            me->GetMotionMaster()->MoveChase(target);
        }
        return;
    }

    if (!bot.chasing.IsEmpty())
    {
        bot.chasing.Clear();
        me->AttackStop();
        me->SetSelection(ObjectGuid::Empty);
    }

    // Far behind and out of combat: walk the master's own path instead of a straight line (the same rule and numbers
    // as the Turtle build, from the shared FollowTrailPolicy.h).
    ai::FollowTrailRecord(bot.trail, master->GetPositionX(), master->GetPositionY(), master->GetPositionZ());
    if (me->GetExactDist2d(master) > ai::kRaidFollowCatchUpDistanceYd)
    {
        int const index = ai::FollowTrailWaypoint(bot.trail, me->GetPositionX(), me->GetPositionY());
        if (index >= 0)
        {
            ai::FollowTrailPoint const& point = bot.trail[std::size_t(index)];
            bot.following = false;
            me->GetMotionMaster()->MovePoint(0, point.x, point.y, point.z);
            return;
        }
    }

    if (!bot.following)
    {
        bot.following = true;
        me->GetMotionMaster()->Clear();
        me->GetMotionMaster()->MoveFollow(master, _followDistance, ChaseAngle(float(M_PI)));
    }
}

void BotMgr::FreeThink(Bot& bot, Player* me)
{
    if (bot.entry.active)
        return;
    if (bot.useEngine && !bot.engineFailed && !bot.brain)
    {
        std::string error;
        bot.brain.reset(engine::Create(me, nullptr, error, true));
        if (!bot.brain)
        {
            bot.engineFailed = true;
            bot.engineNote = error;
            TC_LOG_ERROR("tortoisebots", "BotMgr: engine for free bot {} not started: {} (it stands where it is)", me->GetName(), error);
        }
    }
}

std::string BotMgr::SetFree(ObjectGuid characterGuid, bool on)
{
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return "that character is not a logged-in host bot";
    Bot& bot = itr->second;
    if (on)
    {
        if (!bot.master.IsEmpty())
            return "the bot has a master: `.tb ungroup` it first";
        Player* me = bot.session->GetPlayer();
        if (me && me->GetGroup())
            return "the bot is in a party: a free bot plays alone";
        if (bot.free)
            return std::string();
        bot.free = true;
        bot.freeBeforeMaster = false;
        bot.useEngine = true;
        if (bot.brain)
            engine::ReapplyStrategies(bot.brain.get(), true);
        TC_LOG_INFO("tortoisebots", "BotMgr: {} is a free bot (grind, food, loot, roll, buff; no master)", me ? me->GetName() : characterGuid.ToString());
        return std::string();
    }
    if (!bot.free)
        return std::string();
    bot.free = false;
    bot.freeBeforeMaster = false;
    bot.ghostRescue.Reset();
    bot.ghostYd = -1.0f;
    bot.rescuedThisDeath = false;
    bot.ghostReviveSent = false;
    bot.rescueDeathTime = 0;
    bot.lastRescueAt = 0;
    if (bot.brain)
    {
        if (bot.master.IsEmpty())
            DropBrain(bot);                    // no master and no free kit: it stands, as any console bot without a master
        else
            engine::ReapplyStrategies(bot.brain.get(), false);
    }
    Player* me = bot.session->GetPlayer();
    TC_LOG_INFO("tortoisebots", "BotMgr: {} is no longer a free bot", me ? me->GetName() : characterGuid.ToString());
    return std::string();
}

void BotMgr::NoteKill(ObjectGuid characterGuid)
{
    auto itr = _bots.find(characterGuid);
    if (itr != _bots.end() && itr->second.free)
        ++itr->second.kills;
}

void BotMgr::NoteReviveKind(ObjectGuid characterGuid, int kind)
{
    auto itr = _bots.find(characterGuid);
    if (itr != _bots.end())
        itr->second.reviveHow = kind;
}

BotMgr::LifeInfo BotMgr::GetLifeInfo(ObjectGuid characterGuid) const
{
    LifeInfo info;
    auto itr = _bots.find(characterGuid);
    if (itr == _bots.end())
        return info;
    Bot const& bot = itr->second;
    info.free = bot.free;
    info.kills = bot.kills;
    info.deaths = bot.deaths;
    info.rescues = bot.rescues;
    info.teleports = bot.teleports;
    info.rescuedThisDeath = bot.rescuedThisDeath;
    info.reviveHow = bot.reviveHow;
    info.ghostYd = bot.ghostYd;
    return info;
}
}

// TbCompat_W1.h: the engine's revive paths (ReviveFromCorpseAction.cpp, ReviveFromCorpseAction's spirit healer leg) name how the
// bot came back, for the host's `[W1] revive` line and `.tb state corpserun=`.
void NoteReviveKindCompat(Player* bot, int kind)
{
    if (bot)
        TortoiseBots::BotMgr::Instance().NoteReviveKind(bot->GetGUID(), kind);
}
