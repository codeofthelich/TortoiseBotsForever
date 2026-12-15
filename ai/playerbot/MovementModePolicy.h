#pragma once

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace ai
{
    // Companion movement-mode rules. Pure decisions, no core includes, so
    // tools/test_movement_mode_policy.cpp can test them standalone.

    // The movement modes the owner chooses between. A bot that has none of
    // them in its non-combat and reaction engines does not move out of
    // combat at all: it stands where it is until someone whispers "follow".
    constexpr char const* kMovementModeStrategies[] = {
        "follow", "stay", "wander", "guard", "free", "passive"
    };

    inline bool IsMovementModeStrategy(std::string const& name)
    {
        for (char const* mode : kMovementModeStrategies)
        {
            if (name == mode)
                return true;
        }
        return false;
    }

    // Whether a strategy list ("+stay,-follow", "stay", " +stay , -passive") names a movement mode. A change of one of the owner's
    // modes is a movement decision wherever it comes from, so `.bot co +stay` ends a run's claim on the bot's stay the same way a
    // movement order does (#846).
    inline bool StrategyListNamesMovementMode(std::string const& list)
    {
        std::size_t from = 0;
        while (from <= list.size())
        {
            std::size_t const comma = list.find(',', from);
            std::string token = list.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
            std::size_t const begin = token.find_first_not_of(" \t+-~");
            std::size_t const end = token.find_last_not_of(" \t");
            if (begin != std::string::npos && IsMovementModeStrategy(token.substr(begin, end - begin + 1)))
                return true;
            if (comma == std::string::npos)
                break;
            from = comma + 1;
        }
        return false;
    }

    // #1248: what a stored strategy snapshot may keep of an engine's strategy list while a run's temporary sight-pull hold is on the bot (the hold is
    // an overlay on the live engines, never part of the bot's saved AI settings). `stayInstalled`: the hold's stay is in the engines now, so it is left
    // out; `holdOn`: the hold or its owed movement is on the bot, so the modes it took out of THIS engine are written in its place when the list has no
    // movement mode. The pure rule for the non-combat and reaction lists (the only engines the hold writes); the combat list is never touched.
    inline void SightHoldPersistable(std::vector<std::string>& names, bool stayInstalled, bool holdOn, std::vector<std::string> const& taken)
    {
        if (!holdOn)
            return;
        if (stayInstalled)
        {
            for (std::size_t i = names.size(); i-- > 0;)
                if (names[i] == "stay")
                    names.erase(names.begin() + std::ptrdiff_t(i));
        }
        for (std::string const& name : names)
            if (IsMovementModeStrategy(name))
                return;
        for (std::string const& mode : taken)
            names.push_back(mode);
    }

    // Which engines a stored strategy snapshot may clear and replay. Before
    // Save wrote its rows in one transaction, they went out as loose async
    // statements over several database workers, so a stored snapshot can
    // lack a row (the delete ran after that insert), and a rebuild right
    // after a Save (a tank hire saves and then joins the party at once) could
    // read the combat row before the non-combat row existed. Only an engine
    // whose own row was read is replaced; any other engine keeps the
    // defaults it was just rebuilt with (mod-playerbots does the same).
    struct StoredStrategyRows
    {
        bool combat = false;
        bool nonCombat = false;
        bool dead = false;
        bool reaction = false;

        void Note(char const* key)
        {
            if (!key)
                return;
            if (std::strcmp(key, "co") == 0)
                combat = true;
            else if (std::strcmp(key, "nc") == 0)
                nonCombat = true;
            else if (std::strcmp(key, "dead") == 0)
                dead = true;
            else if (std::strcmp(key, "react") == 0)
                reaction = true;
        }

        bool Any() const { return combat || nonCombat || dead || reaction; }
    };

    // A rebuild must leave a real player's bot with a movement mode. A stored
    // snapshot that was saved while the bot had none (a stay that a tactical
    // order broke) would otherwise reload that state after every rebuild,
    // and a master's far teleport (.tele, zoning into or out of an instance)
    // can trigger one. Battlegrounds run their own movement kit.
    inline bool NeedsDefaultMovementMode(bool inBattleGround, bool hasActivePlayerMaster, bool hasMovementMode)
    {
        return !inBattleGround && hasActivePlayerMaster && !hasMovementMode;
    }

    // The follow mode a kit gives a bot. A real player's companion and a hire
    // stay tight; a battleground installs neither mode; every other bot drifts
    // around its master while AiPlayerbot.UseWanderAsDefaultFollowStrategy is on.
    inline bool DefaultFollowIsWander(bool hasRealPlayerMaster, bool isHired, bool inBattleGround,
                                      bool useWanderAsDefaultFollowStrategy)
    {
        if (hasRealPlayerMaster || isHired || inBattleGround)
            return false;
        return useWanderAsDefaultFollowStrategy;
    }
}
