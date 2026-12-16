#pragma once

// Pure rules for "the party's pet holds this mob, so the tank stands down". Both tank taunt rules read them
// through PlayerbotAI::UpdatePetHoldForTank: the "lose aggro" trigger (LoseAggroPolicy.h) and the queued taunt's
// cast-time check (TauntHeldTargetPolicy.h). Kept std-only so the standalone g++ policy test compiles the real rules.

namespace ai
{
    // Whose pet the mob's victim is, as PlayerbotAI::IsFriendlyPetHold reads it from the core.
    struct PetOwnerFacts
    {
        bool victimIsPlayer = false;
        // Unit::IsPet(): the core's UNIT_MASK_PET, which only a real pet carries (a hunter pet, a warlock demon). A
        // guardian (a mage's water elemental, an Infernal, a trinket or engineering summon) has UNIT_MASK_GUARDIAN
        // without UNIT_MASK_PET, so it reads false here.
        bool victimIsPet = false;
        bool hasOwnerPlayer = false;    // GetCharmerOrOwnerPlayerOrPlayerItself() found a player
        bool ownerIsBot = false;        // the owner is the reading bot itself
        bool ownerIsMaster = false;     // the owner is the reading bot's master
        bool ownerInBotsGroup = false;  // the owner is in the bot's group or raid (Player::IsInSameRaidWith)
    };

    // A pet counts for the party when it is a real pet (not a player, not a guardian) owned by the bot, its master or
    // a member of its group, bot or real player. A guardian never counts: it has no taunt and no pet bar to hold a
    // mob with, its owner cannot tell it to stay on the mob, and it despawns on a timer, so the tank collects whatever
    // it was hitting.
    inline bool IsFriendlyPet(PetOwnerFacts const& in)
    {
        if (in.victimIsPlayer || !in.victimIsPet || !in.hasOwnerPlayer)
            return false;
        return in.ownerIsBot || in.ownerIsMaster || in.ownerInBotsGroup;
    }

    // What the stand-down reads once the victim is known to be the party's pet.
    struct PetHoldFacts
    {
        bool friendlyPet = false;           // IsFriendlyPet
        float petHealthPct = 100.0f;        // the pet's health, 0-100
        int takeBackBelowPct = 35;          // AiPlayerbot.TankTakesFromPetBelowPct; 0 = never on health
        bool mobIsBoss = false;             // a world boss or a dungeon plan's boss (IsBossEntry), as the other boss checks
        bool planLeavesMobToPet = false;    // a `tank_ignore` row has the tanks leave this creature while its boss fights
        bool mobIsElite = false;
        bool inRaidInstance = false;
        bool takeRaidElites = true;
        bool wasRecovering = false;
    };

    // Once below the floor, a small heal must not immediately cancel the rescue.
    inline bool PetNeedsRescue(PetHoldFacts const& in)
    {
        if (in.takeBackBelowPct == 0)
            return false;
        int const threshold = in.takeBackBelowPct + (in.wasRecovering ? 5 : 0);
        return in.petHealthPct < static_cast<float>(threshold > 100 ? 100 : threshold);
    }

    // A plan's tank_ignore already forbids taunting, even during a rescue or on a raid elite.
    inline bool PetHoldStandsTankDown(PetHoldFacts const& in)
    {
        if (!in.friendlyPet)
            return false;
        if (in.planLeavesMobToPet)
            return true;
        if (in.mobIsBoss || (in.takeRaidElites && in.inRaidInstance && in.mobIsElite))
            return false;
        return !PetNeedsRescue(in);
    }
}
