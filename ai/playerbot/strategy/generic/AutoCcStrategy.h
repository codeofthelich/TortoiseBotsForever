#pragma once
#include "playerbot/strategy/Strategy.h"

namespace ai
{
    // Smart auto CC ("auto cc" strategy). A plain marker strategy: while
    // present on the combat engine, CcTargetValue may pick the loose-add auto
    // target and HasCcTargetTrigger bypasses the 5-man dungeon mark gate.
    // Default on for a bot owned by a real player in a party (open world and
    // 5-man dungeons); raids, battlegrounds and a guided dungeon run keep
    // their own rules. Toggled via `.bot action auto cc [on|off]` (persisted
    // through PlayerbotDbStore) or `.bot strategy +/-auto cc`. No triggers of
    // its own.
    class AutoCcStrategy : public Strategy
    {
    public:
        AutoCcStrategy(PlayerbotAI* ai) : Strategy(ai) {}
        std::string getName() override { return "auto cc"; }

    private:
        void InitCombatTriggers(std::list<TriggerNode*>& triggers) override { (void)triggers; }
        void InitNonCombatTriggers(std::list<TriggerNode*>& triggers) override { (void)triggers; }
    };

    // The player's explicit "turn auto CC off" choice. While present on the
    // combat engine the shared default never adds "auto cc" back.
    class AutoCcOffStrategy : public Strategy
    {
    public:
        AutoCcOffStrategy(PlayerbotAI* ai) : Strategy(ai) {}
        std::string getName() override { return "auto cc off"; }

    private:
        void InitCombatTriggers(std::list<TriggerNode*>& triggers) override { (void)triggers; }
        void InitNonCombatTriggers(std::list<TriggerNode*>& triggers) override { (void)triggers; }
    };
}
