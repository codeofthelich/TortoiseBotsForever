// The hire-account proof for the pool repair's fake core: no account is a hire account unless the test says so.
#pragma once

#include <cstdint>
#include <set>

namespace TortoiseBots
{
namespace hire
{
inline std::set<std::uint32_t> fakeHireAccounts;
inline bool IsHireAccount(std::uint32_t accountId) { return fakeHireAccounts.count(accountId) != 0; }
} // namespace hire
} // namespace TortoiseBots
