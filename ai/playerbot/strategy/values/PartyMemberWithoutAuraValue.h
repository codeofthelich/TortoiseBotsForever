#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "PartyMemberValue.h"
#include "playerbot/PlayerbotAIConfig.h"

namespace ai
{
    // A party-wide buff (greater buff, prayer, group blessing) covers players only: its target search
    // asks for this qualifier suffix so a pet is never picked. Single-target buff searches omit it and
    // let PetRefusesBuff decide which pets the core refuses.
    inline constexpr char const* kPartyBuffPlayersOnlySuffix = "-players";

    inline std::string PartyMemberAuraQualifier(std::string const& auras, bool ignoreTanks, bool playersOnly = false)
    {
        return auras + "-" + (ignoreTanks ? "1" : "0") + (playersOnly ? kPartyBuffPlayersOnlySuffix : "");
    }

    class FriendlyUnitWithoutAuraValue : public PartyMemberValue, public Qualified
    {
    public:
        FriendlyUnitWithoutAuraValue(PlayerbotAI* ai, std::string name = "friendly unit without aura", float range = sPlayerbotAIConfig.sightDistance) :
            PartyMemberValue(ai, name), Qualified() {}

    protected:
        virtual Unit* Calculate() override;
    };

    class PartyMemberWithoutAuraValue : public PartyMemberValue, public Qualified
	{
	public:
        PartyMemberWithoutAuraValue(PlayerbotAI* ai, std::string name = "party member without aura", float range = sPlayerbotAIConfig.sightDistance) :
          PartyMemberValue(ai, name), Qualified() {}

    protected:
        virtual Unit* Calculate() override;
	};

    class PartyMemberWithoutMyAuraValue : public PartyMemberValue, public Qualified
    {
    public:
        PartyMemberWithoutMyAuraValue(PlayerbotAI* ai, std::string name = "party member without my aura", float range = 30.0f) :
            PartyMemberValue(ai, name), Qualified() {}

    protected:
        virtual Unit* Calculate() override;
    };

    class PartyTankWithoutAuraValue : public PartyMemberValue, public Qualified
    {
    public:
        PartyTankWithoutAuraValue(PlayerbotAI* ai, std::string name = "party tank without aura", float range = 30.0f) :
            PartyMemberValue(ai, name), Qualified() {}

    protected:
        virtual Unit* Calculate() override;
    };
}
