// Pet answers the engine's pet commands need on ForeverCore: the typed action/abandon packets, autocast toggling, a
// dismiss through the abandon command, the stable's stored pets, and the guardians of a bot.
//
// Threading: world thread for engine and command helpers. CancelPetLoadBeforeDeath runs on the dying bot's update thread.
#pragma once

#include <cstdint>
#include <unordered_set>
#include <vector>

#include "runtime/policy/pet/PetResummonGuardPolicy.h"

#include "Creature.h"
#include "DB2Stores.h"
#include "GameTime.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "PetDefines.h"
#include "PetPackets.h"
#include "Player.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "CharmInfo.h"
#include "WorldSession.h"

namespace tbhost
{
namespace pet
{

inline void HandlePetAction(WorldSession* session, ObjectGuid const& petGuid, uint32 action, ObjectGuid const& targetGuid)
{
    WorldPackets::Pet::PetAction packet{ WorldPacket(CMSG_PET_ACTION) };
    packet.PetGUID = petGuid;
    packet.Action = action;
    packet.TargetGUID = targetGuid;
    session->HandlePetAction(packet);
}

inline void AbandonPet(WorldSession* session, ObjectGuid const& petGuid)
{
    WorldPackets::Pet::PetAbandon packet{ WorldPacket(CMSG_PET_ABANDON) };
    packet.Pet = petGuid;
    session->HandlePetAbandon(packet);
}

inline void LearnSpell(Pet* pet, uint32 spellId)
{
    pet->learnSpell(spellId);
}

// Toggle a pet spell's autocast: only a spell the pet knows and that is autocastable is toggled.
inline void ToggleAutocast(Pet* pet, uint32 spellId, bool on)
{
    SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info || !pet->HasSpell(spellId) || !info->IsAutocastable())
        return;
    pet->ToggleAutocast(info, on);
    if (CharmInfo* charm = pet->GetCharmInfo())
        charm->SetSpellAutocast(info, on);
}

// A non-hunter pet is dismissed through the abandon command; true when the pet is gone afterwards.
inline bool DismissCommand(Player* bot, Pet* pet)
{
    if (!pet || pet->getPetType() == HUNTER_PET)
        return false;
    uint32 const command = (uint32(ACT_COMMAND) << 24) | uint32(COMMAND_ABANDON);
    HandlePetAction(bot->GetSession(), pet->GetGUID(), command, ObjectGuid::Empty);
    return bot->GetPet() == nullptr;
}

// Is a pet sitting in one of the stable's active slots?
inline bool HasStoredPet(Player const* bot)
{
    PetStable const* stable = bot->GetPetStable();
    if (!stable)
        return false;
    for (Optional<PetStable::PetInfo> const& info : stable->ActivePets)
        if (info && ObjectMgr::instance()->GetCreatureTemplate(info->CreatureId))
            return true;
    return false;
}

// The spells a pet knows that are not removed, as a snapshot.
inline std::vector<uint32> SpellIds(Pet const* pet)
{
    std::vector<uint32> ids;
    for (auto const& entry : pet->m_spells)
        if (entry.second.state != PETSPELL_REMOVED)
            ids.push_back(entry.first);
    return ids;
}

// Calls the visitor for every guardian the bot controls (not a pet and not a totem), over a snapshot.
template <class Visitor>
inline void ForAllGuardians(Player* bot, Visitor&& visitor)
{
    std::vector<Unit*> const snapshot(bot->m_Controlled.begin(), bot->m_Controlled.end());
    for (Unit* unit : snapshot)
        if (unit && unit->HasUnitTypeMask(UNIT_MASK_GUARDIAN) && !unit->IsPet() && !unit->IsTotem())
            visitor(unit);
}

// Does a hunter have a pet, live or in one of the stable's active slots?
inline bool HasAnyHunterPet(Player const* bot)
{
    if (!bot)
        return false;
    if (bot->GetPet() || !bot->GetPetGUID().IsEmpty())
        return true;
    if (PetStable const* stable = bot->GetPetStable())
        for (Optional<PetStable::PetInfo> const& info : stable->ActivePets)
            if (info)
                return true;
    return false;
}

// The tame name's timestamp (a renamed pet's name is kept after a re-tame).
inline void SetNameTimestamp(Pet* pet, uint32 timestamp)
{
    if (pet)
        pet->SetPetNameTimestamp(timestamp);
}

// A pet load hands the owner the guid at once and the Pet object only when the async database load finishes.
// Until then GetPet() is null: a map change cancels the load and the pet is gone, and RemovePet only sees the
// stable rows, so callers wait instead of acting on the empty slot.
inline bool PetLoadPending(Player const* bot)
{
    return bot && !bot->GetPetGUID().IsEmpty() && !bot->GetPet();
}

// OnUnitDeath runs before Player::setDeathState clears the stable's current index.
// The pending pet is linked to the bot but is invisible to GetPet until its query completes.
inline void CancelPetLoadBeforeDeath(Player* bot)
{
    if (!PetLoadPending(bot))
        return;

    ObjectGuid const petGuid = bot->GetPetGUID();
    for (Unit* unit : bot->m_Controlled)
    {
        Pet* pet = unit->ToPet();
        if (!pet || pet->GetGUID() != petGuid || !pet->IsLoading())
            continue;

        PetStable const* stable = bot->GetPetStable();
        PetStable::PetInfo const* current = stable ? stable->GetCurrentPet() : nullptr;
        if (CharmInfo const* charm = pet->GetCharmInfo(); current && charm && current->PetNumber == charm->GetPetNumber())
            bot->RemovePet(pet, PET_SAVE_NOT_IN_SLOT);
        else
            // The load callback sees the cleared GUID and disposes of the pet.
            bot->SetMinion(pet, false);
        return;
    }
}

// The core brings the pet remembered at login back 4 s after the player enters the world (Player::Update reads
// Player::m_petResummonDelay, set by HandlePlayerLogin), and unlike every pet load the module starts, that one
// is not gated on combat. A pet load started in a tick that kills the bot aborts the core: the death's
// RemovePet(nullptr, PET_SAVE_NOT_IN_SLOT) resets the stable's current row while the load is in flight, then
// RemoveAllControlled UnSummons the loading pet, whose SavePetToDB no-ops while m_loading, so Player::RemovePet's
// "currentPet && currentPet->PetNumber == pet->GetCharmInfo()->GetPetNumber()" assert fires (8 Dec 2026 world
// crash, pool warlock Dotster). Push the core's timer out while the bot is in danger; it fires after the fight
// (the rule and its reasoning: runtime/policy/pet/PetResummonGuardPolicy.h).
//
// Called from BotMgr::Update, i.e. WorldScript::OnBeforeMapsUpdate, so the push lands before this tick's map
// update runs Player::Update and reads the timer.
inline void DeferPetResummonInDanger(Player* bot)
{
    if (!bot || !bot->IsInWorld())
        return;

    TortoiseBots::PetResummonGuardInputs inputs;
    inputs.alive = bot->IsAlive();
    inputs.inCombat = bot->IsInCombat();
    inputs.healthPct = bot->GetHealthPct();
    inputs.petRemembered = bot->GetTemporaryUnsummonedPetNumber() != 0;
    inputs.petGuidSet = !bot->GetPetGUID().IsEmpty();
    // Only the core's login timer is pushed: setting the delay when no timer runs would START a resummon (a pet parked
    // for travel or a mount). The core arms it 4 s after login; a timer this host pushed stays ours until the pet is back.
    static thread_local std::unordered_set<std::uint64_t> pushed;
    std::uint64_t const key = bot->GetGUID().GetCounter();
    if (!inputs.petRemembered || inputs.petGuidSet)
    {
        pushed.erase(key);
        return;
    }
    bool const loginWindow = GameTime::GetGameTime() - bot->m_logintime < TortoiseBots::PET_RESUMMON_LOGIN_WINDOW_S;
    if (!loginWindow && !pushed.count(key))
        return;
    if (TortoiseBots::ShouldDeferPetResummon(inputs))
    {
        bot->DelayPetResummon(TortoiseBots::PET_RESUMMON_DEFER_MS);
        pushed.insert(key);
    }
}

// A bot's pet removed for good: the hunter pet is saved as deleted, and its stable rows are removed.
inline bool RemovePet(Player* bot)
{
    if (!bot || PetLoadPending(bot))
        return false;
    if (Pet* pet = bot->GetPet())
        bot->RemovePet(pet, pet->getPetType() == HUNTER_PET ? PET_SAVE_AS_DELETED : PET_SAVE_NOT_IN_SLOT);
    if (PetStable const* stable = bot->GetPetStable())
    {
        std::vector<uint32> petNumbers;
        for (Optional<PetStable::PetInfo> const& info : stable->ActivePets)
            if (info && info->Type == HUNTER_PET)
                petNumbers.push_back(info->PetNumber);
        for (uint32 petNumber : petNumbers)
            bot->DeletePetFromDB(petNumber);
    }
    return true;
}

inline bool IsTameable(Player const* player, Creature const* creature)
{
    CreatureTemplate const* info = creature->GetCreatureTemplate();
    CreatureDifficulty const* difficulty = creature->GetCreatureDifficulty();
    return info && difficulty && info->IsTameable(player->CanTameExoticPets(), difficulty);
}

inline std::string CreatureFamilyName(CreatureTemplate const* info)
{
    CreatureFamilyEntry const* family = info ? sCreatureFamilyStore.LookupEntry(info->family) : nullptr;
    return (family && family->Name[LOCALE_enUS]) ? std::string(family->Name[LOCALE_enUS]) : std::string();
}

}
}
