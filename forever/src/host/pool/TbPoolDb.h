// The pool's database access (host/pool/): the module's own two tables and the core's `characters` table, behind the
// characters-database schema guard (host/TbCharStore.h). ForeverCore aborts the world on a statement naming a missing table
// or column (MySQLConnection.cpp: ER_NO_SUCH_TABLE / ER_BAD_FIELD_ERROR), so a database without the migration must answer
// "no rows" instead.
//
// The character cache is not an authority: it is filled from the characters table at start and can miss a row that a queued
// commit has not written yet, or that anything else removed. A creation is confirmed, a claim is finished and an account is
// pruned only from the table itself. Every read is a COUNT first: a COUNT over an indexed column answers exactly one row, so a
// null result is "the characters database did not answer", never "no character"; the detail read must then return every row
// the count promised.
#pragma once

#include "DatabaseEnv.h"
#include "Log.h"
#include "ObjectMgr.h"     // CheckPlayerName, CHAR_NAME_SUCCESS, LOCALE_enUS

#include "host/TbCharStore.h"
#include "host/TbSqlNames.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace TbPoolDb
{
// The name check with the core's create-time rules (ObjectMgr::CheckPlayerName(name, locale, alsoCheckExactName)).
inline bool CheckPlayerName(std::string const& name)
{
    return ObjectMgr::CheckPlayerName(name, LOCALE_enUS, true) == CHAR_NAME_SUCCESS;
}

// The only two tables this guard may ever name: forever/sql/characters/2026_11_20_01_tb_pool.sql.
inline bool IsPoolTable(std::string const& table)
{
    return table == "tb_pool_account" || table == "tb_pool_character";
}

// A pool-table read behind the schema guard. `schemaMissing` is set when the table (or a column the query names) is not
// there, or the query is not the single-table SELECT form the guard understands. A null result then means "no rows", never a
// half-read.
inline QueryResult Query(char const* sql, bool* schemaMissing = nullptr)
{
    if (schemaMissing)
        *schemaMissing = false;
    std::string const text(sql ? sql : "");
    std::string table;
    std::set<std::string> columns;
    if (!TbSqlNames::SelectNames(text, table, columns) || !IsPoolTable(table))
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: pool query refused (not a single-table SELECT of a pool table): {}", text);
        if (schemaMissing)
            *schemaMissing = true;
        return QueryResult();
    }
    if (!TbCharStore::HasColumns(table, columns))
    {
        if (schemaMissing)
            *schemaMissing = true;
        return QueryResult();
    }
    return TbCharStore::Query(text);
}

// The rows a pool table holds, by a COUNT (one row always, so a null result is "no answer"). false = the database did not answer.
inline bool RowCount(char const* table, std::uint64_t& count)
{
    count = 0;
    std::string const name(table ? table : "");
    if (!IsPoolTable(name))
        return false;
    QueryResult result = TbCharStore::Query("SELECT COUNT(*) FROM `" + name + "`");
    if (!result)
        return false;
    count = result->Fetch()[0].GetUInt64();
    return true;
}

// The table a write names: `INSERT INTO `table``, `UPDATE `table``, `DELETE FROM `table``, `CREATE TABLE IF NOT EXISTS
// `table`` or `ALTER TABLE `table``, nothing else. False for any other form (do less).
inline bool WriteTable(std::string const& text, std::string& table)
{
    char const* const writes[] = { "INSERT INTO `", "UPDATE `", "DELETE FROM `", "CREATE TABLE IF NOT EXISTS `", "ALTER TABLE `" };
    for (char const* prefix : writes)
    {
        std::string const head(prefix);
        if (text.compare(0, head.size(), head) != 0)
            continue;
        std::size_t const close = text.find('`', head.size());
        if (close == std::string::npos)
            return false;
        table = text.substr(head.size(), close - head.size());
        return !table.empty();
    }
    return false;
}

struct CoreCharacter
{
    std::uint64_t guid = 0;
    std::uint32_t accountId = 0;
    std::string name;
    bool online = false;
};

// A quoted, escaped string literal for a characters-database statement: names are letters, but a read is never built from
// unchecked text.
inline std::string SqlText(std::string value)
{
    CharacterDatabase.EscapeString(value);
    return "'" + value + "'";
}

inline bool CharacterCount(std::string const& where, std::uint64_t& count)
{
    std::string const sql = "SELECT COUNT(*) FROM `characters` WHERE " + where;
    QueryResult result = TbCharStore::Query(sql);
    if (!result)
        return false;
    count = result->Fetch()[0].GetUInt64();
    return true;
}

// The account that owns `name` now. false = the characters database did not answer; the caller keeps its claim and retries.
inline bool CharacterOwner(std::string const& name, bool& found, std::uint64_t& guid, std::uint32_t& accountId)
{
    found = false;
    guid = 0;
    accountId = 0;
    std::string const where = "`name` = " + SqlText(name);
    std::uint64_t count = 0;
    if (!CharacterCount(where, count))
        return false;
    if (!count)
        return true;
    std::string const sql = "SELECT `guid`, `account` FROM `characters` WHERE " + where + " LIMIT 1";
    QueryResult result = TbCharStore::Query(sql);
    if (!result)                   // the count promised a row: a null answer is a failed read, never an absence
        return false;
    Field* fields = result->Fetch();
    guid = fields[0].GetUInt64();
    accountId = fields[1].GetUInt32();
    found = true;
    return true;
}

// Every character of the account. false = the database did not answer, or answered fewer rows than it counted.
inline bool AccountCharacters(std::uint32_t accountId, std::vector<CoreCharacter>& out)
{
    out.clear();
    std::string const where = "`account` = " + std::to_string(accountId);
    std::uint64_t count = 0;
    if (!CharacterCount(where, count))
        return false;
    if (!count)
        return true;
    std::string const sql = "SELECT `guid`, `account`, `name`, `online` FROM `characters` WHERE " + where;
    QueryResult result = TbCharStore::Query(sql);
    if (!result)
        return false;
    do
    {
        Field* fields = result->Fetch();
        CoreCharacter row;
        row.guid = fields[0].GetUInt64();
        row.accountId = fields[1].GetUInt32();
        row.name = fields[2].GetString();
        row.online = fields[3].GetUInt8() != 0;
        out.push_back(std::move(row));
    } while (result->NextRow());
    return out.size() == count;
}

// How many characters the database holds on any of these accounts (the pool's cap counts what is there, not what a row says).
// false = the database did not answer.
inline bool CharactersOnAccounts(std::set<std::uint32_t> const& accountIds, std::uint64_t& count, bool activeOnly = false)
{
    count = 0;
    if (accountIds.empty())
        return true;
    std::string list;
    for (std::uint32_t const id : accountIds)
        list += (list.empty() ? "" : ",") + std::to_string(id);
    // A deleted character cannot fill a login slot. Reset safety checks still count every row.
    if (activeOnly && !TbCharStore::HasColumns("characters", { "account", "deleteDate" }))
        return false;
    return CharacterCount("`account` IN (" + list + ")" + (activeOnly ? " AND `deleteDate` IS NULL" : ""), count);
}

// The core's own per-account count of a new character (CHAR_SEL_SUM_CHARS: not deleted), for the realm's character count.
// false = the database did not answer.
inline bool RealmCharacterCount(std::uint32_t accountId, std::uint64_t& count)
{
    count = 0;
    return CharacterCount("`account` = " + std::to_string(accountId) + " AND `deleteDate` IS NULL", count);
}

// Pool characters in `guids` whose `characters.surname` is NULL or empty. Batched in chunks so a large pool never sends
// an oversized IN list. false = the `surname` column is absent.
inline bool CharactersMissingSurname(std::vector<std::uint64_t> const& guids, std::vector<std::uint64_t>& missingOut)
{
    missingOut.clear();
    if (guids.empty())
        return true;
    if (!TbCharStore::HasColumns("characters", { "guid", "surname" }))
        return false;
    constexpr std::size_t kChunkSize = 200;
    for (std::size_t offset = 0; offset < guids.size(); offset += kChunkSize)
    {
        std::size_t const end = std::min(guids.size(), offset + kChunkSize);
        std::string list;
        for (std::size_t i = offset; i < end; ++i)
            list += (i == offset ? "" : ",") + std::to_string(guids[i]);
        std::string const sql = "SELECT `guid` FROM `characters` WHERE `guid` IN (" + list +
            ") AND (`surname` IS NULL OR `surname` = '')";
        QueryResult result = TbCharStore::Query(sql);
        if (!result)
            continue;
        do
        {
            missingOut.push_back(result->Fetch()[0].GetUInt64());
        } while (result->NextRow());
    }
    return true;
}

inline bool Transaction(std::vector<std::string> const& statements)
{
    for (auto const& sql : statements)
    {
        std::string table;
        if (!WriteTable(sql, table) || !IsPoolTable(table))
            return false;
    }
    TbCharStore::Transaction(statements);
    return true;
}

// One synchronous write: the caller has checked the table's columns just before it (the registry's Writable), and only a
// statement that names a pool table is let through. Anything else is refused and logged, never sent.
inline void Execute(std::string const& sql)
{
    std::string table;
    if (!WriteTable(sql, table) || !IsPoolTable(table))
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: pool statement refused (not a write to a pool table): {}", sql);
        return;
    }
    TbCharStore::Execute(sql);
}

// The same guard, but the write is queued on the database worker instead of waited for.
inline void ExecuteAsync(std::string const& sql)
{
    std::string table;
    if (!WriteTable(sql, table) || !IsPoolTable(table))
    {
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: pool statement refused (not a write to a pool table): {}", sql);
        return;
    }
    TbCharStore::ExecuteAsync(sql);
}
} // namespace TbPoolDb
