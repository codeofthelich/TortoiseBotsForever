#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"

namespace ai
{
    class FindPlayerPredicate
    {
    public:
        virtual ~FindPlayerPredicate() {}
        virtual bool Check(Unit*) = 0;
    };

    class SpellEntryPredicate
    {
    public:
        virtual bool Check(SpellInfo const*) = 0;
    };

    class PartyMemberValue : public UnitCalculatedValue
	{
	public:
        PartyMemberValue(PlayerbotAI* ai, std::string name = "party member") : UnitCalculatedValue(ai, name) {}

    public:
        bool IsTargetOfSpellCast(Unit* target, SpellEntryPredicate &predicate);

    protected:
        Unit* FindPartyMember(FindPlayerPredicate &predicate, bool ignoreOutOfGroup = false, bool ignoreTanks = false);
        Unit* FindPartyMember(std::list<Player*>* party, FindPlayerPredicate &predicate, bool ignoreTanks, Unit*& outOfSight);
        bool Check(Unit* player);

        // Whether a search also offers each member's pet. Buff searches turn it off: the Forever core lands no party
        // buff on a pet (a blessing cast on one leaves no aura), so a bot that offered pets recast forever.
        bool includePets = true;
	};
}

using ai::PartyMemberValue;
