#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Pure decision rules for death fix B (rest stop + pool-only escape +
// death telemetry). No core includes: callers in strategy/ and PlayerbotAI
// translate game state into these plain inputs, so the rules stay testable
// in tools/test_survive_policy.cpp without the server.

namespace ai
{
    // Rest stop: a bot with free rations (the item cheat) keeps eating until
    // almostFullHealth instead of stopping at mediumHealth. Start threshold
    // untouched: the trigger band still opens at critical/low/medium.
    inline std::uint32_t RestStopHealthPct(bool hasItemCheat, std::uint32_t mediumHealth,
        std::uint32_t lowHealth, std::uint32_t almostFullHealth)
    {
        // mediumHealth is the unchanged START threshold (the trigger band
        // still opens there); only the stop moves. Named so callers pass
        // all three bands and the invariant stays visible.
        (void)mediumHealth;
        if (hasItemCheat)
            return almostFullHealth;
        return lowHealth;
    }

    // Drink stop, the mana analogue of the rest stop above. The drink trigger
    // still opens at its old line; only the stop rises to the almost-full
    // level so a cheat-bot caster does not re-pull half-oom. Bots without
    // the cheat keep the old 85 stop.
    inline std::uint32_t DrinkStopManaPct(bool hasItemCheat, std::uint32_t almostFullHealth,
        std::uint32_t normalStop = 85)
    {
        return hasItemCheat ? almostFullHealth : normalStop;
    }

    inline bool ShouldDrinkAtManaPct(bool usesMana, std::uint32_t manaPct,
        std::uint32_t stopManaPct)
    {
        return usesMana && manaPct < stopManaPct;
    }

    // A drink cut short (the master walked off) left mana above the drink
    // start line, so the normal trigger would wait for the next fight: an
    // unfinished drink resumes until the stop line instead.
    inline bool ShouldResumeDrink(bool drinkUnfinished, bool usesMana, std::uint32_t manaPct,
        std::uint32_t stopManaPct, bool drinkingNow)
    {
        return drinkUnfinished && !drinkingNow && ShouldDrinkAtManaPct(usesMana, manaPct, stopManaPct);
    }

    // Why a bot did not start resting on `.bot action rest` (issue #916). The
    // order already ran the drink/food actions; this only names the first
    // gate that held, so the refusal can say why instead of the generic
    // fallback. shouldDrink/shouldEat are the actions' own "should drink" /
    // "should eat" values, so the text cannot drift from the real check.
    struct RestRefusalInput
    {
        bool alive = true;
        bool inCombat = false;        // the bot itself is in combat
        bool groupFighting = false;   // has attackers or a party member near in combat
        bool usesMana = false;
        std::uint32_t manaPct = 100;
        std::uint32_t drinkStopPct = 85;
        std::uint32_t healthPct = 100;
        std::uint32_t eatStopPct = 50;
        bool hasDrink = true;         // a drink in the bags, or the item cheat
        bool hasFood = true;          // food in the bags, or the item cheat
        bool shouldDrink = true;      // AI value "should drink"
        bool shouldEat = true;        // AI value "should eat"
    };

    inline std::string RestRefusalReason(RestRefusalInput const& in)
    {
        if (!in.alive)
            return "dead";
        if (in.inCombat)
            return "in combat";
        if (in.groupFighting)
            return "party still fighting";

        bool const needsDrink = in.usesMana && in.manaPct < in.drinkStopPct;
        bool const needsFood = in.healthPct < in.eatStopPct;
        if (!needsDrink && !needsFood)
        {
            // Above both stop lines but not full: the drink and food actions
            // have nothing to do, so the bot does not sit down.
            std::string text = "nothing to rest (";
            if (in.usesMana)
                text += "mana " + std::to_string(in.manaPct) + "% >= " +
                    std::to_string(in.drinkStopPct) + "%, ";
            text += "health " + std::to_string(in.healthPct) + "% >= " +
                std::to_string(in.eatStopPct) + "%)";
            return text;
        }
        bool const canDrink = needsDrink && in.hasDrink;
        bool const canEat = needsFood && in.hasFood;
        if (!canDrink && !canEat)
            return needsDrink && needsFood ? "no food or drink" : needsDrink ? "no drink" : "no food";
        // Under the stop line with the item at hand, but the should-value
        // says no: the only extra gate there is following a moving leader
        // (ShouldDrinkValue / ShouldEatValue).
        if ((!canDrink || !in.shouldDrink) && (!canEat || !in.shouldEat))
            return "leader is moving";
        // A gate the list above does not know (e.g. the eat-side CC hold).
        return "other: not useful now";
    }

    // "No bot rested: no drink: Anna, Bert; in combat: Cara." Bots are grouped
    // under their reason in first-seen order. PSendSysMessage formats into a
    // 2048-byte buffer and addon chat lines are shorter still, so the text is
    // capped at maxBytes and ends with "+K more" for the bots left out.
    inline std::string FormatRestRefusal(
        std::vector<std::pair<std::string, std::string>> const& reasons,
        std::size_t maxBytes = 240)
    {
        std::vector<std::pair<std::string, std::vector<std::string>>> groups;
        for (auto const& entry : reasons)
        {
            std::string const reason = entry.second.empty() ? "other: not useful now" : entry.second;
            auto it = groups.begin();
            while (it != groups.end() && it->first != reason)
                ++it;
            if (it == groups.end())
            {
                groups.push_back({ reason, {} });
                it = groups.end() - 1;
            }
            it->second.push_back(entry.first);
        }
        if (groups.empty())
            return "";

        std::string text = "No bot rested: ";
        std::size_t const reserve = 16; // room for "; +NN more."
        std::size_t left = reasons.size();
        bool cut = false;
        bool firstGroup = true;
        for (auto const& group : groups)
        {
            std::string head = (firstGroup ? "" : "; ") + group.first + ": ";
            bool firstName = true;
            for (std::string const& name : group.second)
            {
                std::string piece = firstName ? head + name : ", " + name;
                if (text.size() + piece.size() + reserve > maxBytes)
                {
                    cut = true;
                    break;
                }
                text += piece;
                firstName = false;
                --left;
            }
            if (cut)
                break;
            firstGroup = false;
        }
        if (left)
            text += (text.back() == ' ' ? "" : "; ") + std::string("+") + std::to_string(left) + " more";
        return text + ".";
    }

    // Drink is only for mana users: warriors (rage) and rogues (energy) get
    // no water, druids/shamans/paladins/hunters (mana) do. Callers pass
    // bot->GetPowerType() == POWER_MANA.
    inline bool ShouldSeedDrink(bool usesMana)
    {
        return usesMana;
    }

    // Pool-only low-HP escape: the restored donor "critical health -> flee"
    // node must not fire for owned/hired bots answering to a real player
    // master (dungeon/raid groups). Pool bots have no real master.
    inline bool ShouldFleeAtCriticalHealth(bool hasRealPlayerMaster)
    {
        return !hasRealPlayerMaster;
    }

    // The bot stands in the run's own instance: on the plan's map and in the
    // copy of it the run started in. A party member still grouped while back
    // outside the entrance, or in another copy of the map, is in an ordinary
    // fight there (the run's fight rules leave it out too). planMap 0 = no
    // plan: never inside. The critical-health hold reads it through the run's
    // own tank query, so the run, not the engine's stored role, says who its
    // tank is.
    inline bool InRunInstance(std::uint32_t botMap, std::uint32_t botInstance,
        std::uint32_t planMap, std::uint32_t runInstance)
    {
        return planMap != 0 && botMap == planMap && botInstance == runInstance;
    }

    // Pool melee hold ground (AiPlayerbot.PoolMeleeHoldGround, off by
    // default): with the key on, warriors and rogues are not granted the
    // generic "flee" combat strategy. Its panic node has no mana gate for
    // rage/energy users and none of its nodes can outrun a mob, so the flee
    // only stopped the swings. mod-playerbots has no such strategy; its
    // melee fight on with their defensive cooldowns. Key off: unchanged.
    inline bool ShouldGrantPoolFlee(bool meleeHoldGround, bool isRageOrEnergyClass)
    {
        return !(meleeHoldGround && isRageOrEnergyClass);
    }

    // Pool melee flee grant: a warrior or rogue gets the generic "flee"
    // combat strategy when it is ungrouped or has no real player master - it
    // then answers to itself or its own bot party. A bot grouped under a real
    // player stands with that player instead, and the flee's own triggers
    // still decide whether a fight is lost. Casters and healers get the flee
    // from their kits and do not go through this rule.
    inline bool ShouldGrantPoolMeleeFlee(bool ungrouped, bool hasRealPlayerMaster, bool meleeHoldGround)
    {
        return (ungrouped || !hasRealPlayerMaster) && ShouldGrantPoolFlee(meleeHoldGround, true);
    }

    // A flee only gains ground when nothing chasing the bot can keep up: every
    // attacker that has the bot as its victim is held (rooted, stunned, feared,
    // confused) or slower than the bot. Otherwise the mob runs as fast, hits the
    // bot's back and the bot stops dealing damage: live 2026-12-05, a flee was the
    // last action in 34% of pool deaths (warriors 22 of 26, rogues 29 of 31).
    // The class kits make the flee real first (Frost Nova, Wing Clip, Fear,
    // Hamstring, the pet's taunt, Feign Death), and the bot fights on until then.
    inline bool FleeCanGainDistance(int chasersOnBot, int chasersHeldOrSlower)
    {
        return chasersHeldOrSlower >= chasersOnBot;
    }

    // Self-defence memory: a unit that dealt damage to the bot this recently is
    // still attacking it for target choice, even after the core dropped the fight
    // from getAttackers() (evade / not-reachable reset) and every attacker scan
    // stopped listing it. The damage hook fires on the hit itself, so it cannot
    // miss a fight the way a scan can.
    inline constexpr std::uint32_t AttackerAnswerWindowMs = 10000;
    inline bool AttackedBotRecently(std::uint32_t lastDamageAgeMs)
    {
        return lastDamageAgeMs <= AttackerAnswerWindowMs;
    }

    // Revenge (self-defence) answers before every other gate in
    // AttackAnythingAction::isUseful: a mob that already holds the bot as
    // its victim, or that damaged it in the answer window above, is fought
    // while travelling, while wounded, and by healers that otherwise start no
    // fights. Answering pulls nothing new.
    inline bool ShouldAnswerAttacker(bool victimIsBot, bool damagedBotRecently = false)
    {
        return victimIsBot || damagedBotRecently;
    }

    // The self-defence order (DefendSelfAction and its trigger): the damage
    // memory is the only record of a unit the bot is not allowed to leave
    // unanswered, so the order fires for a remembered damager even when no
    // target chain resolves one (possible attack targets drops an unseen,
    // unreachable or CC'd unit before the pick; the grind row loses to travel
    // and to pass-through actions). It never starts a new fight: the target is
    // the damager itself. A bot that already fights somebody else keeps that
    // fight - switching between two attackers only spreads the damage - and an
    // already-engaged damager needs no order.
    inline bool SelfDefenceOrderDue(bool hasDamager, bool damagerIsPlayer, bool damagerIsVictim,
        bool fightingSomebodyElse)
    {
        if (!hasDamager || damagerIsPlayer || damagerIsVictim)
            return false;
        return !fightingSomebodyElse;
    }

    // The order's movement half. Attack() arms the core victim but carries no
    // movement of its own: the bot keeps the travel/follow spline it was on, so
    // its cast is refused while moving and a swing never gets in range, and the
    // attacker keeps its full health. The reach stops the bot inside its kit's
    // range or walks it there, the same movement every other attack order
    // carries. An evading creature is walking home invulnerable, where damage
    // is dropped; the reach refuses that chase on purpose, so the order is not
    // walked.
    inline bool SelfDefenceOrderCarriesWalk(bool targetEvading)
    {
        return !targetEvading;
    }

    // Hard-mob ignore (AttackersValue::IgnoreTarget): a +6 mob on a long
    // trip is walked past - unless it is already fighting the bot (victim
    // or threat), in which case it stays a valid attacker so combat state
    // and revenge engage. Without the carve-out the bot could die to it
    // without a swing.
    inline bool ShouldIgnoreHardHostile(int targetLevel, int botLevel, bool alreadyFightingBot)
    {
        return !alreadyFightingBot && targetLevel > botLevel + 5;
    }

    // Outnumbered hold ground for the hybrid self-healers (OutNumberedTrigger):
    // a solo shaman, paladin or druid heals through an outnumbered fight like a
    // solo priest instead of breaking off, but only while it still has the
    // mana to heal (at or above LowMana, the same line PanicTrigger treats as
    // "mana to fight on"). Out of mana, or in a group, it keeps the flee.
    inline bool ShouldSelfHealerHoldGround(bool isHybridSelfHealer, bool inGroup,
        bool hasMana, std::uint32_t manaPct, std::uint32_t lowManaPct)
    {
        return isHybridSelfHealer && !inGroup && hasMana && manaPct >= lowManaPct;
    }

    // Hopeless single fight (outnumbered escape): a lone attacker far above
    // the bot is as unwinnable as two fair ones - a +6 mob versus the bot's
    // own level hits the damage-vs-health curve past the point where the
    // pool's fair-fight win rate holds (2026-11-01 window: +6-or-more PvE
    // was 12.6 % of all deaths while fair fights were lost at killer 69 %
    // HP). The count gate below stays, but a single attacker this far above
    // counts as outnumbered. PvP attackers keep the old rule: players kite,
    // lose interest and can be answered by guards, so a lone player never
    // forces a flee on level gap alone.
    inline bool IsHopelessSingleAttacker(bool attackerIsPlayer, int attackerLevel, int botLevel)
    {
        return !attackerIsPlayer && attackerLevel >= botLevel + 6;
    }

    // Outnumbered flee line (OutNumberedTrigger, R3 fair-fight losses):
    // cloth (mage/priest/warlock) starts weighing the disengage at 85%
    // instead of the 70% medium line — the second attacker's burst lands
    // on cloth mitigation, so waiting for 70% leaves nothing to spend on
    // the way out. Everyone else keeps the configured medium line.
    inline std::uint32_t OutnumberedFleeHealthLine(bool isClothCaster, std::uint32_t mediumHealth)
    {
        // Clamp at the cloth line: a custom medium above 85 would otherwise
        // make cloth flee later than everyone else (inverted).
        return isClothCaster ? std::max(mediumHealth, 85u) : mediumHealth;
    }

    // Death telemetry: the deaths.csv 'adds' loop used to count victim-
    // filtered "all targets" entries, but SetDeathState drains the attacker
    // set and clears victim pointers before OnDeath runs, so it was
    // structurally always 0. Instead PlayerbotAI samples the live attacker
    // set while fighting (NoteFightAttackers) and the death writer reads the
    // snapshot below. Entries cap the per-tick copy; the window bounds how
    // old a sample may be and still count.
    struct DeathAttackerEntry
    {
        std::string name;
        std::uint32_t level = 0;
    };

    std::uint32_t const kDeathAttackerSnapshotWindowMs = 30000;
    std::size_t const kDeathAttackerListCap = 8;

    // Wrap-safe freshness like DeathClusterPolicy: unsigned subtraction stays
    // correct across the ~49 d WorldTimer wrap; 0 means no sample yet.
    inline bool IsDeathAttackerSnapshotFresh(std::uint32_t nowMs, std::uint32_t snapshotMs,
        std::uint32_t windowMs = kDeathAttackerSnapshotWindowMs)
    {
        if (snapshotMs == 0)
            return false;
        return (nowMs - snapshotMs) <= windowMs;
    }

    // Formats the snapshot the way the old loop did — Name(level) entries
    // concatenated with no separator, killer excluded by name (same-kind
    // adds sharing the killer's name stay excluded, as before), count of the
    // kept entries. Keeps the deaths.csv schema and dashboard stable.
    inline std::pair<std::string, std::uint32_t> FormatDeathAttackers(
        std::vector<DeathAttackerEntry> const& entries, std::string const& killerName)
    {
        std::string text;
        std::uint32_t count = 0;
        for (DeathAttackerEntry const& entry : entries)
        {
            if (!killerName.empty() && entry.name == killerName)
                continue;
            if (count >= kDeathAttackerListCap)
                break;
            text += entry.name + "(" + std::to_string(entry.level) + ")";
            ++count;
        }
        return { text, count };
    }
}
