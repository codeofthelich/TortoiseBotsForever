#pragma once

#include "DatabaseEnv.h"
#include "host/pool/TbPoolRegistry.h"

#include <utility>

namespace TortoiseBots::pool
{
// AccountMgr reads the current e-mail but cannot enumerate accounts or prove
// that the stamp was there at registration. Never infer it from the name.
inline bool ReadPoolRegistrations(std::vector<Account>& accounts, std::uint32_t& failedId)
{
    QueryResult schema = LoginDatabase.Query(
        "SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'account' "
        "AND COLUMN_NAME IN ('id', 'username', 'reg_mail', 'battlenet_account', 'last_login', 'online')");
    if (!schema || schema->Fetch()[0].GetUInt64() != 6)
        return false;

    QueryResult count = LoginDatabase.Query("SELECT COUNT(*) FROM `account` WHERE `username` LIKE 'TBPOOL____'");
    if (!count)
        return false;
    auto const expected = count->Fetch()[0].GetUInt64();
    if (!expected)
        return true;

    QueryResult rows = LoginDatabase.Query(
        "SELECT `id`, `username`, `reg_mail`, `battlenet_account`, `last_login`, `online` FROM `account` WHERE `username` LIKE 'TBPOOL____'");
    if (!rows || rows->GetRowCount() != expected)
        return false;
    do
    {
        Field* f = rows->Fetch();
        Account account;
        account.id = f[0].GetUInt32();
        account.username = f[1].GetString();
        if (!world::IsPoolAccountName(account.username) || account.username.compare(0, 6, "TBPOOL") != 0)
            continue;
        account.stamp = f[2].GetString();
        if (account.username == "TBPOOL0000" ||
            !f[3].IsNull() || !f[4].IsNull() || f[5].GetUInt8() || !world::IsPoolStamp(account.stamp) ||
            CheckAccount(account) != world::PoolAccountCheck::Trusted)
        {
            failedId = account.id;
            return false;
        }
        accounts.push_back(std::move(account));
    } while (rows->NextRow());
    return true;
}
}
