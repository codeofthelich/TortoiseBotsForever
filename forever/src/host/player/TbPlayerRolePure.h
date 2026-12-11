// The `.bot role` word rule without the core: the role words and the class-spec words a player may name, already mapped to the
// role bit and the talent tab the kit is built from. No core header; tested standalone by tools/test_player_role.cpp.
//
// The spec words are the ones TortoiseBots sends from its role pickers (commands/Party.cpp kSpecRows), read here through
// ForeverCore's own spec table (slice/SliceSpecPolicy.h): the bot's class decides what a shared word means (holy is a healer
// paladin and a healer priest, protection a tank warrior and a tank paladin), and a word the class does not have is refused.
#pragma once

#include "../../slice/SliceSpecPolicy.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace TortoiseBots
{
namespace player
{
// The BOT_ROLE_* bits the stored role and the kit read (ChatHelper.h: 1 tank, 2 healer, 4 damage).
enum class RoleBit : std::uint8_t
{
    None = 0,
    Tank = 1,
    Healer = 2,
    Dps = 4,
};

enum class RoleWordError
{
    None,
    BadWord,    // neither a role word nor a spec word of any class
    NoSuchSpec  // a spec word some other class has; this class does not
};

// `specTab` is -2 for a role word or `clear` (leave the spec alone) and 0..2 for a spec word.
struct RoleWord
{
    RoleWordError error = RoleWordError::None;
    bool ok = false;
    bool isSpec = false;
    bool clear = false;
    RoleBit role = RoleBit::None;
    std::int8_t specTab = -2;
};

inline std::string LowerRoleWord(std::string_view word)
{
    std::string out;
    out.reserve(word.size());
    for (char c : word)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// A spec word at least one class has: it turns the refusal of e.g. `bear` on a paladin from "not a role word" into "this class
// has no such spec". Numeric tabs and `auto` are not player role words and answer BadWord.
inline bool IsClassSpecWord(std::string_view lowerWord)
{
    if (lowerWord.empty() || lowerWord == "auto" || lowerWord == "none" || lowerWord == "clear" || lowerWord == "reset")
        return false;
    if (lowerWord == "hybrid")   // TortoiseBots' mixed healer priest; no tab of its own
        return true;
    if (lowerWord.size() == 1 && std::isdigit(static_cast<unsigned char>(lowerWord.front())))
        return false;
    static constexpr unsigned kClasses[] = { 1, 2, 3, 4, 5, 7, 8, 9, 11 };
    for (unsigned classId : kClasses)
    {
        int tab = -1;
        if (slice::spec::ParseSpecArg(classId, lowerWord, tab) && tab >= 0)
            return true;
    }
    return false;
}

// One word after the target: a role, `clear` (aliases none/reset), or a spec word the class has. A spec word names both the
// role and its tab, exactly as TortoiseBots' spec rows do (`bear` is the tank feral tab, `cat` and `feral` the damage one).
inline RoleWord ParseRoleWord(unsigned classId, std::string_view word)
{
    RoleWord out;
    std::string const lower = LowerRoleWord(word);
    if (lower.empty())
    {
        out.error = RoleWordError::BadWord;
        return out;
    }
    if (lower == "tank")
    {
        out.ok = true;
        out.role = RoleBit::Tank;
        return out;
    }
    if (lower == "healer" || lower == "heal")
    {
        out.ok = true;
        out.role = RoleBit::Healer;
        return out;
    }
    if (lower == "dps")
    {
        out.ok = true;
        out.role = RoleBit::Dps;
        return out;
    }
    if (lower == "clear" || lower == "none" || lower == "reset")
    {
        out.ok = true;
        out.clear = true;
        return out;
    }

    if (!IsClassSpecWord(lower))
    {
        out.error = RoleWordError::BadWord;
        return out;
    }

    // `hybrid` is TortoiseBots' mixed healer priest: the holy tab, healing role, with offdps as its default off-spec.
    if (lower == "hybrid" && classId == slice::spec::ClassPriest)
    {
        out.ok = true;
        out.isSpec = true;
        out.specTab = 1;
        out.role = RoleBit::Healer;
        return out;
    }

    int tab = -1;
    if (!slice::spec::ParseSpecArg(classId, lower, tab) || tab < 0)
    {
        out.error = RoleWordError::NoSuchSpec;
        return out;
    }

    out.ok = true;
    out.isSpec = true;
    out.specTab = std::int8_t(tab);
    // The spec row's role is fixed, not inferred from the bot's level or spent points: a level-9 druid told `restoration`
    // is still a healer, and `bear` is the tank even though the feral tab alone would answer damage.
    out.role = RoleBit(slice::spec::DefaultSpecRole(classId, 60, tab));
    if (classId == slice::spec::ClassDruid && tab == 1 && lower == "bear")
        out.role = RoleBit::Tank;
    if (out.role == RoleBit::None)
        out.role = RoleBit::Dps;
    return out;
}

// #1029 follow-up: a class spec word rebuilds the kit, so it waits while a dungeon run, a group fill, the dungeon finder or a
// server-formed crew holds the bot's role; the holder's own release puts the role back. A bare role word (tank, healer, dps,
// clear) is unchanged, and a caller's own character has no feature holding it.
inline bool RoleSpecWordRefused(bool self, bool isSpec, bool heldByFeature)
{
    return !self && isSpec && heldByFeature;
}

} // namespace player
} // namespace TortoiseBots
