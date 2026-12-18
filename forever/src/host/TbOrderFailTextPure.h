#pragma once

// #1300: the player is told why an order did not work.
//
// An order the bot's queue could not carry out ends as `fail:<code>[:<detail>]` (TbOrders.cpp). Before, only the log and
// `.tb state` showed it; the addon had the order's ACK (accepted) and nothing after, so the bot looked as if it ignored the
// order (BFD 2026-12-18: three `rest` clicks for Valace, all `fail:rest-in-combat:self`, the addon saw nothing).
// This header turns the result into one English sentence and the addon line `TBM:ORDER_FAIL|<bot>|<verb>|<code>|<text>`.
// Pure: tools/test_order_fail_text.cpp tests it without the server.

#include <cstdint>
#include <string>
#include <string_view>

namespace TortoiseBots
{
namespace orderfail
{

// The code of a `fail:<code>[:<detail>]` result ("" for anything else). `fail:rest-in-combat:self` -> rest-in-combat.
inline std::string CodeOf(std::string_view result)
{
    if (result.substr(0, 5) != "fail:")
        return std::string();
    std::string_view rest = result.substr(5);
    std::size_t const end = rest.find_first_of(": ");
    return std::string(end == std::string_view::npos ? rest : rest.substr(0, end));
}

// The `<detail>` part after the code ("" when none).
inline std::string DetailOf(std::string_view result)
{
    if (result.substr(0, 5) != "fail:")
        return std::string();
    std::string_view rest = result.substr(5);
    std::size_t const end = rest.find_first_of(": ");
    if (end == std::string_view::npos)
        return std::string();
    return std::string(rest.substr(end + 1));
}

// Why, as the end of "<Bot> can't <verb>: <why>.". `blocker`: the unit that holds the bot in combat (rest-in-combat), the
// target, ... ("" when unknown).
inline std::string Reason(std::string const& code, std::string const& detail, std::string const& blocker)
{
    if (code == "rest-in-combat")
    {
        if (!blocker.empty())
            return "in combat with " + blocker;
        if (detail == "member")
            return "a party member is still fighting";
        if (detail == "attackers")
            return "something is still attacking the party";
        return "still in combat";
    }
    if (code == "rest-dead") return "dead";
    if (code == "expired") return "it could not start within 15 seconds (teleporting, loading or busy)";
    if (code == "cancelled") return "a newer order replaced it";
    if (code == "logged-out") return "not in the world";
    if (code == "too-far") return "too far away";
    if (code == "wrong-map") return "not on the same map";
    if (code == "no-party") return "not in a party";
    if (code == "liquid") return "the spot is in water";
    if (code == "invalid-target") return "no valid target";
    if (code == "follow-target") return "nobody to follow";
    if (code == "nothing-to-assist") return "nobody to assist is fighting";
    if (code == "no-flightmaster") return "no flight master nearby";
    if (code == "no-mailbox") return "no mailbox nearby";
    if (code == "mail-none-taken") return "nothing could be taken from the mail";
    if (code == "no-node") return "no gathering node nearby";
    if (code == "auction-disabled") return "the auction house is turned off";
    if (code == "bad-entry") return "unknown creature or item";
    if (code == "unknown-verb") return "the server does not know this order";
    if (code == "strategy-not-registered") return "this bot cannot do that";
    if (code == "focus-rti") return "no unit carries that raid mark";
    if (code == "pull-stand-needs-pullback") return "a stand pull needs a pull back";
    if (code == "taxi-learn") return "it does not know that flight path";
    if (code == "tame") return "it cannot tame that";
    std::string text = code.empty() ? std::string("it failed") : code;
    for (char& c : text)
        if (c == '-' || c == '_')
            c = ' ';
    if (!detail.empty())
        text += " (" + detail + ")";
    return text;
}

// "Valace can't rest: in combat with Deep Pool Threshfin."
inline std::string Sentence(std::string const& bot, std::string const& verb, std::string const& code, std::string const& detail,
    std::string const& blocker)
{
    return bot + " can't " + (verb.empty() ? std::string("do that") : verb) + ": " + Reason(code, detail, blocker) + ".";
}

// '|' CR LF become blanks, empty becomes "-" (the addon channel's Safe).
inline std::string Field(std::string const& s)
{
    if (s.empty())
        return "-";
    std::string out = s;
    for (char& c : out)
        if (c == '|' || c == '\r' || c == '\n')
            c = ' ';
    return out;
}

inline std::string AddonLine(std::string const& bot, std::string const& verb, std::string const& code, std::string const& text)
{
    return "TBM:ORDER_FAIL|" + Field(bot) + "|" + Field(verb) + "|" + Field(code) + "|" + Field(text);
}

// One line per bot+verb+code every kRepeatMs: a click repeated every second must not flood the screen.
inline constexpr std::uint32_t kRepeatMs = 8000;
inline bool ShouldTell(bool seenBefore, std::uint32_t lastMs, std::uint32_t nowMs)
{
    return !seenBefore || std::uint32_t(nowMs - lastMs) >= kRepeatMs;
}

} // namespace orderfail
} // namespace TortoiseBots
