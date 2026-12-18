// The offline seller's account and characters (TBF #304, ported from TB runtime/AhBotSellerAccount.cpp, itself
// ported from mod-ah-bot-plus AuctionHouseBot.cpp@f6858329). World thread only.
#include "host/TbCoreGlue.h"
#include "ai/playerbot/policy/world/ForeverRacePairs.h"
#include "host/TbHostAhBotSeller.h"


#include "TbBotMgr.h"
#include "host/TbHostAhBotPure.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/BotNameService.h"
#include "runtime/policy/ah/AhBotSellerAccountPolicy.h"

#include "AccountMgr.h"
#include "CharacterCache.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "SharedDefines.h"
#include "StringFormat.h"
#include "host/TbCharStore.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>

// The prelude's sLog is its printf proxy, which TC_LOG_*'s `Log* logInstance = sLog;` cannot take; put the core's
// logger back for this file's own lines.
#undef sLog
#define sLog Log::instance()

namespace tbhost
{
namespace ahbot
{
namespace
{

constexpr std::uint32_t kRetryMs = 10000;
constexpr std::uint32_t kCreateGraceMs = 1000;
constexpr std::uint32_t kPendingCreateTimeoutMs = 60000;
constexpr std::uint32_t kMailDeleteChunk = 100;

char const* const kCreateTableSql =
    "CREATE TABLE IF NOT EXISTS `tortoise_bots_ahbot_seller` ("
    "`guid` bigint unsigned NOT NULL,"
    "`account_id` int unsigned NOT NULL,"
    "`faction` enum('alliance','horde') NOT NULL,"
    "`created_at` timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP,"
    "PRIMARY KEY (`guid`),"
    "KEY `idx_tortoise_bots_ahbot_seller_account` (`account_id`),"
    "KEY `idx_tortoise_bots_ahbot_seller_faction` (`faction`)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

std::string RandomPassword()
{
    static char const charset[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    constexpr std::size_t kLen = 12;
    std::string password;
    password.reserve(kLen);
    for (std::size_t i = 0; i < kLen; ++i)
        password.push_back(charset[urand(0, std::uint32_t(sizeof(charset) - 2))]);
    return password;
}

// Sixteen uppercase hex digits, written as the account's e-mail so a later run can recognise the account it
// made (the same trick the pool uses; CreateAccount uppercases it).
std::string RandomStamp()
{
    static char const digits[] = "0123456789ABCDEF";
    std::string stamp;
    stamp.reserve(16);
    for (int i = 0; i < 16; i += 4)
    {
        std::uint32_t const value = urand(0, 0xffff);
        for (int shift = 12; shift >= 0; shift -= 4)
            stamp.push_back(digits[(value >> shift) & 0xf]);
    }
    return stamp;
}

std::string JoinIds(std::vector<std::uint32_t> const& ids, std::size_t start, std::size_t end)
{
    std::string out;
    for (std::size_t i = start; i < end; ++i)
    {
        if (i > start)
            out += ',';
        out += std::to_string(ids[i]);
    }
    return out;
}

void DeleteInChunks(char const* statement, std::vector<std::uint32_t> const& ids)
{
    for (std::size_t offset = 0; offset < ids.size(); offset += kMailDeleteChunk)
    {
        std::size_t const end = std::min(offset + kMailDeleteChunk, ids.size());
        TbCharStore::Execute(Trinity::StringFormat(fmt::runtime(statement), JoinIds(ids, offset, end)));
    }
}

std::vector<std::uint8_t> ClassesForRace(std::uint8_t race)
{
    static std::uint8_t const kClasses[] = {
        CLASS_WARRIOR, CLASS_PALADIN, CLASS_HUNTER, CLASS_ROGUE, CLASS_PRIEST,
        CLASS_SHAMAN, CLASS_MAGE, CLASS_WARLOCK, CLASS_DRUID
    };
    std::vector<std::uint8_t> classes;
    for (std::uint8_t cls : kClasses)
        if (sObjectMgr->GetPlayerInfo(race, cls) && TortoiseBots::world::IsForeverPair(race, cls))
            classes.push_back(cls);
    return classes;
}

} // namespace

Seller& Seller::Instance()
{
    static Seller instance;
    return instance;
}

void Seller::LogOnce(std::string const& key, std::string const& line)
{
    if (!m_loggedOnce.insert(key).second)
        return;
    TC_LOG_ERROR("tortoisebots", "TortoiseBots: {}", line);
}

void Seller::EnsureAccount()
{
    std::string const name = ai::NormalizeAccountNameUpper(sPlayerbotAIConfig.ahBotAccountName);
    std::uint32_t id = AccountMgr::GetId(name);
    if (!id)
    {
        std::string password = RandomPassword();
        std::string const stamp = RandomStamp();
        AccountOpResult const result = sAccountMgr->CreateAccount(name, password, stamp);
        std::fill(password.begin(), password.end(), '\0');
        id = AccountMgr::GetId(name);
        if (!id)
        {
            LogOnce("account-create", Trinity::StringFormat(
                "the seller account '{}' could not be created (CreateAccount result {})", name, std::uint32_t(result)));
            m_retryMs = kRetryMs;
            return;
        }
        TC_LOG_INFO("tortoisebots", "TortoiseBots: AhBot created the seller account '{}' (#{})", name, id);
    }
    m_accountId = id;
    m_accountName = name;
}

void Seller::EnsureRegistry()
{
    if (m_registryChecked)
        return;
    m_registryChecked = true;
    TbCharStore::Execute(kCreateTableSql);
    m_registry = TbCharStore::HasColumns("tortoise_bots_ahbot_seller", { "guid", "account_id", "faction" });
    if (!m_registry)
        TC_LOG_WARN("tortoisebots",
            "TortoiseBots: the seller registry table tortoise_bots_ahbot_seller is missing or not readable; "
            "seller characters are tracked by account only (apply forever/sql/characters/2026_11_26_00_tb_ahbot_seller.sql)");
}

void Seller::MarkStale()
{
    m_alliance.clear();
    m_horde.clear();
    m_guids.clear();
    m_creatingAlliance.clear();
    m_creatingHorde.clear();
    m_forceRefresh = true;
    m_refreshMs = 0;
}

bool Seller::CreateCharacter(bool alliance, std::string& name)
{
    ai::SellerFaction const faction = alliance ? ai::SellerFaction::Alliance : ai::SellerFaction::Horde;
    std::uint8_t race = 0;
    std::vector<std::uint8_t> classes;
    for (std::uint32_t attempt = 0; attempt < 5 && race == 0; ++attempt)
    {
        std::uint8_t const candidate = ai::PickSellerRace(faction, urand(0, 3));
        if (!ai::RaceMatchesFaction(candidate, faction) || !sChrRacesStore.LookupEntry(candidate))
            continue;
        classes = ClassesForRace(candidate);
        if (!classes.empty())
            race = candidate;
    }
    if (race == 0 || classes.empty())
    {
        LogOnce("no-race", Trinity::StringFormat(
            "the seller cannot find a playable race and class for its {} characters",
            alliance ? "alliance" : "horde"));
        return false;
    }

    std::uint8_t const cls = classes[urand(0, std::uint32_t(classes.size() - 1))];
    std::uint8_t const gender = urand(0, 1) ? GENDER_FEMALE : GENDER_MALE;
    name = TortoiseBots::PickBotCharacterName(race, cls, gender);
    if (name.empty())
    {
        LogOnce("no-name", "the seller found no free character name; it retries");
        return false;
    }

    std::string const error = TortoiseBots::BotMgr::Instance().CreateCharacter(m_accountId, name, race, cls, gender);
    if (!error.empty())
    {
        LogOnce("create-failed", Trinity::StringFormat(
            "the seller character '{}' could not be created: {}", name, error));
        m_retryMs = kRetryMs;
        return false;
    }

    TC_LOG_INFO("tortoisebots", "TortoiseBots: AhBot is creating {} seller '{}' (race {}, class {}) on account #{}",
        ai::SellerFactionName(faction), name, unsigned(race), unsigned(cls), m_accountId);
    return true;
}

bool Seller::RefreshCharacters()
{
    EnsureRegistry();

    auto countResult = TbCharStore::Query(Trinity::StringFormat(
        "SELECT COUNT(*) FROM `characters` WHERE `account` = {} AND `deleteDate` IS NULL", m_accountId));
    if (!countResult)
    {
        LogOnce("char-read", "the characters database did not answer for the seller account; the seller retries");
        m_retryMs = kRetryMs;
        return false;
    }
    std::uint32_t const liveCount = countResult->Fetch()[0].GetUInt32();

    std::vector<std::uint32_t> liveAlliance;
    std::vector<std::uint32_t> liveHorde;
    std::unordered_map<std::string, std::uint32_t> liveByName;
    if (liveCount > 0)
    {
        auto rows = TbCharStore::Query(Trinity::StringFormat(
            "SELECT `guid`, `race`, `name` FROM `characters` WHERE `account` = {} AND `deleteDate` IS NULL ORDER BY `guid`",
            m_accountId));
        if (!rows)
        {
            LogOnce("char-read", "the characters database did not answer for the seller account; the seller retries");
            m_retryMs = kRetryMs;
            return false;
        }
        do
        {
            Field* fields = rows->Fetch();
            std::uint32_t const guid = fields[0].GetUInt32();
            std::uint8_t const race = fields[1].GetUInt8();
            std::string const name = fields[2].GetString();
            ai::SellerFaction faction{};
            if (!guid || !ai::FactionForSellerRace(race, faction))
                continue;
            if (faction == ai::SellerFaction::Alliance)
                liveAlliance.push_back(guid);
            else
                liveHorde.push_back(guid);
            liveByName[name] = guid;
        } while (rows->NextRow());
    }

    // A creation whose row has landed is no longer pending.
    {
        std::uint64_t const nowMs = m_nowMs;
        auto settle = [&](std::vector<PendingCreate>& pending)
        {
            for (auto it = pending.begin(); it != pending.end();)
            {
                if (liveByName.count(it->name))
                    it = pending.erase(it);
                else if (it->atMs + kPendingCreateTimeoutMs <= nowMs)
                {
                    LogOnce("pending-timeout", Trinity::StringFormat(
                        "the seller character '{}' never appeared in the characters table; it is forgotten", it->name));
                    it = pending.erase(it);
                }
                else
                    ++it;
            }
        };
        settle(m_creatingAlliance);
        settle(m_creatingHorde);
    }

    if (m_registry)
    {
        // Rows of this account that name a live character are kept; a row whose character is gone (or moved) is
        // removed, and its listings go with `retired`.
        std::vector<std::uint32_t> recorded;
        if (auto rows = TbCharStore::Query(Trinity::StringFormat(
                "SELECT `guid` FROM `tortoise_bots_ahbot_seller` WHERE `account_id` = {}", m_accountId)))
        {
            do
                recorded.push_back(rows->Fetch()[0].GetUInt32());
            while (rows->NextRow());
        }

        std::unordered_set<std::uint32_t> liveSet(liveAlliance.begin(), liveAlliance.end());
        liveSet.insert(liveHorde.begin(), liveHorde.end());

        std::vector<std::uint32_t> stale;
        for (std::uint32_t const guid : recorded)
        {
            if (liveSet.count(guid) == 0)
            {
                stale.push_back(guid);
                m_retired.push_back(guid);
            }
        }
        if (!stale.empty())
            DeleteInChunks("DELETE FROM `tortoise_bots_ahbot_seller` WHERE `guid` IN ({})", stale);

        for (std::size_t i = 0; i < liveAlliance.size(); ++i)
            TbCharStore::Execute(Trinity::StringFormat(
                "INSERT INTO `tortoise_bots_ahbot_seller` (`guid`, `account_id`, `faction`) VALUES ({}, {}, 'alliance') "
                "ON DUPLICATE KEY UPDATE `account_id` = VALUES(`account_id`), `faction` = VALUES(`faction`)",
                liveAlliance[i], m_accountId));
        for (std::size_t i = 0; i < liveHorde.size(); ++i)
            TbCharStore::Execute(Trinity::StringFormat(
                "INSERT INTO `tortoise_bots_ahbot_seller` (`guid`, `account_id`, `faction`) VALUES ({}, {}, 'horde') "
                "ON DUPLICATE KEY UPDATE `account_id` = VALUES(`account_id`), `faction` = VALUES(`faction`)",
                liveHorde[i], m_accountId));
    }

    bool const changed = liveAlliance != m_alliance || liveHorde != m_horde;
    m_alliance = std::move(liveAlliance);
    m_horde = std::move(liveHorde);
    m_guids.clear();
    m_guids.insert(m_alliance.begin(), m_alliance.end());
    m_guids.insert(m_horde.begin(), m_horde.end());

    if (changed)
        TC_LOG_INFO("tortoisebots", "TortoiseBots: AhBot seller characters: alliance {}, horde {}",
            m_alliance.size(), m_horde.size());
    return true;
}

void Seller::Update(std::uint32_t diff)
{
    m_nowMs += diff;
    if (m_retryMs > 0)
    {
        if (m_retryMs > diff)
        {
            m_retryMs -= diff;
            return;
        }
        m_retryMs = 0;
    }

    if (!ai::IsValidSellerAccountName(sPlayerbotAIConfig.ahBotAccountName, sPlayerbotAIConfig.randomBotAccountPrefix))
    {
        if (!m_invalidNameLogged)
        {
            m_invalidNameLogged = true;
            TC_LOG_ERROR("tortoisebots",
                "TortoiseBots: AiPlayerbot.AhBot.AccountName '{}' is invalid or starts with RandomBotAccountPrefix '{}'; the auction-house seller is off",
                sPlayerbotAIConfig.ahBotAccountName, sPlayerbotAIConfig.randomBotAccountPrefix);
        }
        return;
    }
    m_invalidNameLogged = false;

    if (m_accountId == 0)
    {
        EnsureAccount();
        if (m_accountId == 0)
            return;
    }

    std::uint32_t const target = std::max<std::uint32_t>(1, sPlayerbotAIConfig.ahBotSellersPerFaction);
    if (m_forceRefresh)
    {
        m_forceRefresh = false;
        if (!RefreshCharacters())
            return;
    }
    auto const needAlliance = [&] { return m_alliance.size() + m_creatingAlliance.size() < target; };
    auto const needHorde = [&] { return m_horde.size() + m_creatingHorde.size() < target; };

    if ((needAlliance() || needHorde()) && m_refreshMs == 0)
    {
        bool const alliance = needAlliance();
        std::string name;
        if (CreateCharacter(alliance, name))
            (alliance ? m_creatingAlliance : m_creatingHorde).push_back(PendingCreate{ name, m_nowMs });
        m_refreshMs = kCreateGraceMs;
        return;
    }

    if (m_refreshMs > diff)
    {
        m_refreshMs -= diff;
        return;
    }
    m_refreshMs = 0;

    if (!RefreshCharacters())
    {
        m_refreshMs = kRetryMs;
        return;
    }

    bool const waiting = !m_creatingAlliance.empty() || !m_creatingHorde.empty();
    if (waiting)
        m_refreshMs = kCreateGraceMs;              // read the characters table back, never issue the same creation twice
    else if (needAlliance() || needHorde())
        m_refreshMs = 0;                           // a row landed and the faction is still short: create on the next tick
    else
        m_refreshMs = std::max<std::uint32_t>(10, sPlayerbotAIConfig.ahBotSellerRepairIntervalSeconds) * 1000;
}

bool Seller::Ready() const
{
    return ai::IsReadyForSellers(m_accountId != 0, m_alliance.size(), m_horde.size());
}

bool Seller::IsSeller(ObjectGuid const& guid) const
{
    return !guid.IsEmpty() && m_guids.count(std::uint32_t(guid.GetCounter())) != 0;
}

std::vector<std::uint32_t> Seller::Guids() const
{
    std::vector<std::uint32_t> out;
    out.reserve(m_alliance.size() + m_horde.size());
    out.insert(out.end(), m_alliance.begin(), m_alliance.end());
    out.insert(out.end(), m_horde.begin(), m_horde.end());
    return out;
}

ObjectGuid Seller::PickGuid(std::uint32_t houseId) const
{
    std::vector<std::uint32_t> const* pool = nullptr;
    switch (FactionOfHouse(houseId))
    {
        case HouseFaction::Alliance: pool = &m_alliance; break;
        case HouseFaction::Horde:    pool = &m_horde; break;
        default:
        {
            std::uint32_t const total = std::uint32_t(m_alliance.size() + m_horde.size());
            if (total == 0)
                return ObjectGuid::Empty;
            std::uint32_t const pick = urand(0, total - 1);
            std::uint32_t const low = pick < m_alliance.size() ? m_alliance[pick] : m_horde[pick - std::uint32_t(m_alliance.size())];
            return ObjectGuid::Create<HighGuid::Player>(low);
        }
    }
    if (!pool || pool->empty())
        return ObjectGuid::Empty;
    return ObjectGuid::Create<HighGuid::Player>((*pool)[urand(0, std::uint32_t(pool->size() - 1))]);
}

std::uint32_t Seller::PurgeMail(std::uint32_t maxMails)
{
    if (maxMails == 0)
        return 0;
    std::vector<std::uint32_t> const sellers = Guids();
    if (sellers.empty())
        return 0;

    std::string const receivers = JoinIds(sellers, 0, sellers.size());
    if (!m_registry)
        EnsureRegistry();

    auto mails = TbCharStore::Query(Trinity::StringFormat(
        "SELECT `id`, `has_items` FROM `mail` WHERE `receiver` IN ({}) LIMIT {}", receivers, maxMails));
    if (!mails)
        return 0;

    std::vector<std::uint32_t> mailIds;
    std::vector<std::uint32_t> withItems;
    do
    {
        Field* fields = mails->Fetch();
        std::uint32_t const mailId = fields[0].GetUInt32();
        if (!mailId)
            continue;
        mailIds.push_back(mailId);
        if (fields[1].GetUInt8() != 0)
            withItems.push_back(mailId);
    } while (mails->NextRow());

    if (mailIds.empty())
        return 0;

    if (!withItems.empty())
    {
        std::vector<std::uint32_t> itemGuids;
        for (std::size_t offset = 0; offset < withItems.size(); offset += kMailDeleteChunk)
        {
            std::size_t const end = std::min(offset + kMailDeleteChunk, withItems.size());
            if (auto items = TbCharStore::Query(Trinity::StringFormat(
                    "SELECT `item_guid` FROM `mail_items` WHERE `mail_id` IN ({})", JoinIds(withItems, offset, end))))
            {
                do
                {
                    std::uint32_t const itemGuid = items->Fetch()[0].GetUInt32();
                    if (itemGuid)
                        itemGuids.push_back(itemGuid);
                } while (items->NextRow());
            }
        }
        if (!itemGuids.empty())
            DeleteInChunks("DELETE FROM `item_instance` WHERE `guid` IN ({})", itemGuids);
        DeleteInChunks("DELETE FROM `mail_items` WHERE `mail_id` IN ({})", withItems);
    }

    DeleteInChunks("DELETE FROM `mail` WHERE `id` IN ({})", mailIds);
    return std::uint32_t(mailIds.size());
}

std::vector<std::uint32_t> Seller::TakeRetired()
{
    std::vector<std::uint32_t> out;
    out.swap(m_retired);
    return out;
}

std::string Seller::Status() const
{
    if (!ai::IsValidSellerAccountName(sPlayerbotAIConfig.ahBotAccountName, sPlayerbotAIConfig.randomBotAccountPrefix))
        return Trinity::StringFormat("account '{}' invalid (empty, over 16 characters, or matches RandomBotAccountPrefix)",
            sPlayerbotAIConfig.ahBotAccountName);

    std::string text = Trinity::StringFormat("account '{}' (#{}) {}",
        m_accountName.empty() ? ai::NormalizeAccountNameUpper(sPlayerbotAIConfig.ahBotAccountName) : m_accountName,
        m_accountId, Ready() ? "ready" : "not ready");
    text += Trinity::StringFormat(", alliance={} horde={}", m_alliance.size(), m_horde.size());
    if (!m_creatingAlliance.empty() || !m_creatingHorde.empty())
        text += Trinity::StringFormat(", creating={}+{}", m_creatingAlliance.size(), m_creatingHorde.size());
    if (!m_registry)
        text += ", registry=missing";
    return text;
}

} // namespace ahbot
} // namespace tbhost
