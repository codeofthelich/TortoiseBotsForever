// Slice 1 (package R6B): the link stand-ins. Compiled only with TORTOISEBOTS_SLICE1 (forever/src/slice/*.cpp).
//
// The 127 slice files reference code that lives in files outside the slice (boss tactics, the travel manager, the loot stack,
// the random item and text managers, ...). Each definition below answers for one such symbol. They are NOT empty bodies that
// silence the linker: every one of them
//   * answers the value the caller already treats as "this feature is not there" (false, null, empty, 0, the neutral
//     multiplier 1.0), the same value the Turtle code returns when its tables hold nothing;
//   * counts itself under a feature of the unported list (ai/playerbot/UnportedFeatures.h), so `.tb unported` and the boot line
//     show which of them the engine actually reached and how often;
//   * is tagged with the file that owns the real definition, and listed in forever/docs/SLICE1-R6B-NOTES.md (section 3).
// If a file named here is ported into the slice, its stand-ins must go: a duplicate symbol at link says so.
//
// Choice (c) of the R6B brief in the notes: the slice does not need the call on the warrior's follow / assist / melee path
// (raid boss rules, travel, looting, pets, trade, guild orders), and routing every call site through a feature helper would
// edit about two hundred sites of shared files, so the symbol is answered here once instead.

#include "playerbot/playerbot.h"
#include "host/TbHostDowntime.h"   // the downtime gate forwards to the host window
#include "playerbot/BossStandMgr.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/BossTacticsStand.h"
#include "playerbot/CastCancelLog.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/FankrissGauntletPolicy.h"
#include "playerbot/GuildOrderEnchants.h"
#include "playerbot/GuildOrderSources.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotFactory.h"
#include "playerbot/RandomItemMgr.h"
#include "playerbot/Talentspec.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/strategy/actions/EquipAction.h"
#include "playerbot/strategy/actions/FankrissFocusActions.h"
#include "playerbot/strategy/actions/FankrissRaidActions.h"
#include "playerbot/strategy/actions/FankrissTankActions.h"
#include "playerbot/strategy/actions/FishAction.h"
#include "playerbot/strategy/actions/PatchwerkSafety.h"
#include "playerbot/strategy/actions/PatchwerkSoakerActions.h"
#include "playerbot/strategy/actions/PositionAction.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/strategy/values/MaintenanceValues.h"
#include "playerbot/strategy/values/BudgetValues.h"
#include "../../../runtime/GuildOrderStore.h"
#include "../../../runtime/GuildOrderAccess.h"
#include "playerbot/strategy/actions/GuildCreateActions.h"
#include "playerbot/strategy/actions/GuildOrderBuyAction.h"
#include "../../../runtime/DowntimeService.h"
#include "playerbot/strategy/triggers/RpgTriggers.h"
#include "playerbot/strategy/actions/TellLosAction.h"
#include "playerbot/strategy/actions/UseMeetingStoneAction.h"
#include "playerbot/strategy/actions/ViscidusActions.h"
#include "playerbot/strategy/generic/ThreatStrategy.h"
#include "playerbot/strategy/values/FankrissSpawnTarget.h"
#include "playerbot/strategy/values/GrindTargetValue.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/strategy/values/MountValues.h"
#include "playerbot/policy/combat/TauntHeldTargetPolicy.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <limits>
#include <cmath>
#include "GameTime.h"

namespace
{
// Boss and raid tactics is reached by per-tick checks in about 40 shared files (target filters, the taunt and hold gates, the anchor clamp), several
// hundred times per bot per tick: 1.9 million calls in 5 minutes with two bots (R8). The checks sit in shared code, so a guard at the call sites would be a
// shared change (and a Turtle proof for each); the stand-ins instead count once per second of world time, so the counter reads "seconds in which a check
// reached the feature" and no longer buries the other rows. (Counting once per world tick, about every millisecond, still gave 1.27 million in 22 minutes.)
inline void NoteBoss()
{
    static std::atomic<uint32_t> lastSecond{ 0xFFFFFFFFu };
    uint32_t const now = GameTime::GetGameTimeMS() / 1000u;
    if (lastSecond.exchange(now) != now)
        tbcompat::Unported(tbcompat::Feature::BossTactics);
}
inline void NoteItems()     { tbcompat::Unported(tbcompat::Feature::RandomItems); }
inline void NoteSpecs()     { tbcompat::Unported(tbcompat::Feature::TalentSpecs); }
inline void NotePool()      { tbcompat::Unported(tbcompat::Feature::PoolServices); }
inline void NoteMisc()      { tbcompat::Unported(tbcompat::Feature::MiscLegacyServices); }
}

// =====================================================================================================================
// Boss and raid tactics. Owner files: ai/playerbot/strategy/actions/BossTacticsActions.cpp, Fankriss*Actions.cpp,
// PatchwerkSoakerActions.cpp, PatchwerkSafety.cpp, ViscidusActions.cpp,
// FankrissGauntletPolicy (header), BossTacticsMgr.cpp, BossStandMgr.cpp, DungeonPlanMgr.cpp.
// Answer: no boss rule applies (false / null / 0 / empty); the table getters return an empty table.
// =====================================================================================================================
namespace ai
{
// BossTacticsMgr.cpp / DungeonPlanMgr.cpp are real files now (slice 5): GetBossTactics, GetDungeonPlans, LoadBossTactics and LoadDungeonPlans
// and BossStandMgr.cpp now own their real loaders.

// BossTacticsActions.cpp
// The action layer's per-bot reads (the target gates, the anchor, the hold, the heal reserve, the taunt gate, the dispel
// ban and the potion) are real now in forever/src/slice/SliceBossTactics.cpp.
bool IsLiveWalkoutPuller(Player*) { NoteBoss(); return false; }
bool MeetSonChaseExempt(PlayerbotAI*, Player*, Unit*) { NoteBoss(); return false; }
void ReleaseWalkoutPet(Player*) { NoteBoss(); }
std::uint64_t SeekMeetHealPuller(std::uint32_t) { NoteBoss(); return 0; }
bool SeekMeetPrePlaceHoldsChase(PlayerbotAI*, Player*, Unit*, const char*) { NoteBoss(); return false; }
// Not boss logic (R9): a victim check through the shared policy; a taunt stands down when another tank or the party's pet holds the target. This is the function's only definition (the class taunt actions call it).
bool TauntTargetHeldByOtherTank(Player* bot, Unit* target)
{
    NoteBoss();
    if (!bot || !target)
        return false;
    Unit* victim = target->GetVictim();
    Player* victimPlayer = victim ? victim->ToPlayer() : nullptr;
    TauntHeldInputs in;
    in.victimIsPlayer = victimPlayer != nullptr;
    in.victimIsSelf = victimPlayer == bot;
    in.victimIsTank = victimPlayer && PlayerbotAI::IsTank(victimPlayer);
    in.victimIsFriendlyPet = PlayerbotAI::IsFriendlyPetHold(bot, victim);
    return TauntStandsDownForTank(in);
}

// The trap multiplier the slice's combat strategies push (CombatStrategy.cpp): 1.0 = no change.
// The engine evaluates every multiplier for every action candidate on every tick, so counting them made them the hottest boss-tactics
// counter by far; it answers 1.0 without a count, the rows above and below stay counted.
float TrapHoldMultiplier::GetValue(Action*) { return 1.0f; }

// Fankriss*Actions.cpp, FankrissSpawnTarget.cpp, FankrissGauntletPolicy
bool FankrissBlocksAoe(PlayerbotAI*, uint32) { NoteBoss(); return false; }
bool FankrissBurnSpawn(PlayerbotAI*, Unit*) { NoteBoss(); return false; }
bool FankrissDpsMayAttack(PlayerbotAI*, Unit*) { NoteBoss(); return true; }   // "may attack": no Fankriss rule forbids it
// The real function is a plain reach check (alive, in map, hurt, friendly, a heal in range), not a boss rule; its only caller here is behind FankrissHealingActive (false),
// and "not reachable" is the answer that does less (R9: was true).
bool FankrissHealReachable(PlayerbotAI*, Unit*) { NoteBoss(); return false; }
bool FankrissHealingActive(PlayerbotAI*) { NoteBoss(); return false; }
Unit* GetAssignedFankrissSpawnTankTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
Unit* GetAssignedFankrissTankTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
Unit* GetFankrissDpsTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
Unit* GetFankrissSpawnTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
bool IgnoreFankrissGauntlet(Player*, Unit*) { NoteBoss(); return false; }
bool RetainFankrissFocusTarget(PlayerbotAI*, Unit*) { NoteBoss(); return false; }
void UpdateFankrissFocus(PlayerbotAI*) { NoteBoss(); }
void UpdateFankrissHealing(PlayerbotAI*) { NoteBoss(); }

// PatchwerkSoakerActions.cpp, PatchwerkSafety.cpp
Unit* GetAssignedPatchwerkTankTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
Unit* GetPatchwerkSoakBoss(PlayerbotAI*) { NoteBoss(); return nullptr; }
Player* GetPatchwerkSoakPuller(PlayerbotAI*) { NoteBoss(); return nullptr; }
Player* PatchwerkHealingTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
bool PatchwerkDpsOpeningHold(PlayerbotAI*) { NoteBoss(); return false; }
bool PatchwerkOpeningBlocksSpell(PlayerbotAI*, uint32, Unit*) { NoteBoss(); return false; }
bool PatchwerkThreatTank(PlayerbotAI*, Unit*) { NoteBoss(); return false; }
bool UpdatePatchwerkSafety(PlayerbotAI*) { NoteBoss(); return false; }
void WakePatchwerkPullMain(PlayerbotAI*) { NoteBoss(); }
// The three actions UpdateAI builds on the stack when a Patchwerk fight is on (GetPatchwerkSoakBoss non-null, never here).
bool PatchwerkMainEngageAction::Execute(Event&) { NoteBoss(); return false; }
bool PatchwerkSoakStageAction::Execute(Event&) { NoteBoss(); return false; }
bool PatchwerkSoakEngageAction::isUseful() { NoteBoss(); return false; }
bool PatchwerkSoakEngageAction::Execute(Event&) { NoteBoss(); return false; }

// ViscidusActions.cpp
Unit* GetViscidusCombatTarget(PlayerbotAI*) { NoteBoss(); return nullptr; }
std::list<HazardPosition> GetViscidusToxinHazards(PlayerbotAI*) { NoteBoss(); return {}; }
bool IsViscidusShatterTarget(Player*, Unit*) { NoteBoss(); return false; }
void UpdateViscidus(PlayerbotAI*) { NoteBoss(); }
bool ViscidusBlocksSpell(PlayerbotAI*, uint32, Unit*) { NoteBoss(); return false; }

// ThreatResetHolds is the real function now (slice 3: ThreatStrategy.cpp is in the slice; its stand-in answered "never held" and is removed). Its
// readers of the boss table still end in the stand-ins above (GetBossTactics: no row for any map and entry), so on a target without a row it answers
// false exactly as before. StayWalkDueNow is the shared stay-walk rule and is no longer a stand-in either (R9): PositionAction.cpp is in the slice.

// =====================================================================================================================
// Startup tables of other managers. The farm-zone source index is real now
// (host/TbHostGuildOrderFarm.cpp) and owns both readers the engine's order
// travel pick asks: GuildOrderSourcesFor and GuildOrderZonesFor.
// (The enchant catalogue is real now: host/TbHostGuildOrderEnchantIndex.cpp.)

// =====================================================================================================================
// Misc legacy services. Owner files named per line.
// =====================================================================================================================
// FishAction.cpp
void EndFishingSession(PlayerbotAI*, char const*) { NoteMisc(); }

// UseMeetingStoneAction.cpp: no spot found beside the summoner.
bool SummonAction::FindSpotBeside(Player*, Player*, float, float, float&, float&, float&) { NoteMisc(); return false; }
// ItemUsageValue.cpp: the reagent and vendor tables are not built.

// LootObjectStack.cpp (slice 2): the real file is in the slice now; its seven stand-ins and the `loot object stack` row are gone (R3).

// ---------------------------------------------------------------------------------------------------------------------------------------------------
// Slice 2 (R3), link stand-ins of the priest, loot and item-use files. Each one names: the real function's "absent" answer, the value given here, and the
// effect at its callers (the findings rule: a fallback makes the bot do LESS).
// ---------------------------------------------------------------------------------------------------------------------------------------------------

// BossTacticsActions.cpp (feature "boss and raid tactics": counted once per second, like the slice-1 stand-ins above).
// The dispel predicate, the aura collectors and the clear-distance read are real now (SliceBossTactics.cpp); only the
// bot_events.csv rows stay unwritten here.
// Absent = nothing to log. Value: nothing. Effect: one bot_events.csv row not written.
void LogDispelPick(PlayerbotAI*, Player*, DispelVerdict const&, Unit*, float) {}
void LogDispelExcluded(PlayerbotAI*, Player*, DispelVerdict const&, Unit*, float) {}
// WorldBuffAction.cpp is in the slice: it answers NeedWorldBuffs from the AiPlayerbot.WorldBuff lines, so the feature
// no longer counts here.

// TellLosAction.cpp's three stand-ins (ParseLosModifiers, GoGuidListToObjList, FilterGameObjects) are gone: S1-R2 compiles the real file for
// the `los` chat command, so the "use gos <modifiers>" form of the use command reads the real ones too. The `GameObjectUse` counter itself
// stays: the use command still refuses a game object on ForeverCore (`GameObjectUseUnportedCompat`).

// ItemUsageValue.cpp is in the slice since slice 9 (package L9): its four stand-ins (IsNeededForQuest, IsFutureUpgrade, QueryItemUsageForEquip, GetRecipeSpell) are gone.
}


// =====================================================================================================================
// Slice 9 (package L9): ItemUsageValue.cpp and LootRollAction.cpp are in the slice, and what they call outside it is answered here. Every answer is
// the "not there" value of the legacy code, so the item usage value classifies LESS: no equip upgrade is ever found (the stat weights are 0 and no
// spec may wear anything), so nothing is looted or rolled for equipping, and no mount, auction listing or repair price is known.
// =====================================================================================================================
// RandomItemMgr.cpp (feature "random item tables"): weights and spec rules now live in RandomItemWeights.cpp.
// RandomBotFacade (runtime/PlayerbotRuntimeFacade.cpp): the auction prices and the unseen-item equip check. Absent = no
// listing, the equip is refused. (The per-bot value store, price multipliers and trade discount live in
// host/pool/TbPoolValues.cpp.)
std::vector<AuctionEntry> RandomBotFacade::GetAhPrices(uint32, Player*) const { NotePool(); return {}; }
// The core checks an item it has not created through a temporary Item (Player::CanEquipNewItem); swap=true as on Turtle:
// the caller compares old and new itself, and an occupied slot must not reject every upgrade.
InventoryResult RandomBotFacade::CanEquipUnseenItem(Player* player, uint8 slot, uint16& dest, uint32 item)
{
    return player ? player->CanEquipNewItem(slot, dest, item, true) : EQUIP_ERR_ITEM_NOT_FOUND;
}
// GuildOrderStore.cpp (feature "pool and hire services"): the keep set is the host's (host/TbHostGuildOrders.cpp);
// the bag-full note comes from the engine's own call and is not stored.
namespace TortoiseBots { namespace GuildOrders {
void NoteBagsFull(uint32_t) { NotePool(); }
} }
// GuildOrderSources.cpp (same feature): no order is planned, so no bot carries a farm item, waits for a mail or uses a source.
std::pair<uint32_t, uint32_t> ai::GuildOrderFarmItemFor(Player*) { NotePool(); return {}; }
bool ai::GuildOrderMailWaiting(Player*) { NotePool(); return false; }
bool ai::GuildOrderEntryUsableFor(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool) { NotePool(); return false; }
// RandomBotFacade (runtime/PlayerbotRuntimeFacade.cpp): no teleport cache is built, so the overlay export writes nothing.
void RandomBotFacade::PrintTeleportCache() { NotePool(); }

// =====================================================================================================================
// Managers with tables (owner files: ai/playerbot/RandomItemMgr.cpp, PlayerbotTextMgr.cpp, Talentspec.cpp,
// PlayerbotFactory.cpp, PlayerbotDbStore.cpp, RandomBotFacade loaders in runtime/PlayerbotRuntimeFacade.cpp).
// =====================================================================================================================
RandomItemMgr::RandomItemMgr() {}
RandomItemMgr::~RandomItemMgr() {}
void RandomItemMgr::Init() { LoadWeightScales(); }
uint32 RandomItemMgr::GetStatWeight(Player*, uint32) { NoteItems(); return 0; }
uint32 RandomItemMgr::GetStatWeight(uint32, uint32) { NoteItems(); return 0; }
uint32 RandomItemMgr::GetFood(uint32, uint32, uint32) { NoteItems(); return 0; }
uint32 RandomItemMgr::GetRandomPotion(uint32, uint32) { NoteItems(); return 0; }
uint32 RandomItemMgr::GetLiveStatWeight(Player*, uint32, uint32) { NoteItems(); return 0; }
uint8 RandomItemMgr::GetSourceFlags(uint32) { NoteItems(); return ITEM_SOURCE_FLAG_NONE; }

// PlayerbotTextMgr is real (slice/SliceBotTexts.cpp, host/text/TbBotTexts.*): it answers the rows of `ai_playerbot_texts`
// when TortoiseBots.BotTexts.Enable = 1 and the stand-in's empty text when it is 0.

// PlayerbotHelpMgr is real (slice/SliceHelpTexts.cpp, host/text/TbHelpTexts.*): it answers the topics of
// `ai_playerbot_help_texts`, formatted into clickable chat links.

// Talentspec.cpp: no spec is read, no spec checks pass or fail (the premade spec config is not loaded).
void TalentSpec::GetTalents(uint32) { NoteSpecs(); }
void TalentSpec::ReadTalents(std::string) { NoteSpecs(); }
void TalentSpec::ReadTalents(Player*) { NoteSpecs(); }
bool TalentSpec::CheckTalents(uint32, std::ostringstream*) { NoteSpecs(); return false; }
bool TalentSpec::CheckTalentLink(std::string, std::ostringstream*) { NoteSpecs(); return false; }
uint32 TalentSpec::LeveltoPoints(uint32) { NoteSpecs(); return 0; }
void TalentSpec::SetPublicNote(Player*) { NoteSpecs(); }

// PlayerbotFactory.cpp: the five pet and ammo members are real since slice 11 (forever/src/host/TbHostPetFactory.cpp); InitThrown is real there too now.

// PlayerbotDbStore.cpp: real implementation lives in forever/src/slice/SliceDbStore.cpp.

// RandomBotFacade loaders (runtime/PlayerbotRuntimeFacade.cpp): the pool caches are not built.
void RandomBotFacade::LoadNamedLocationCache() { NotePool(); }
void RandomBotFacade::LoadBattleMastersCache() { NotePool(); }
void RandomBotFacade::LoadAuctionPrices() { NotePool(); }

// =====================================================================================================================
// Slice 3 (porting worker): the three symbols the ten new files (SLICE3.txt) reference that no slice file defines. Found by the option-ON
// module build of the slice-3 list in slot 2 (`nm -u` of the module objects minus every symbol a module object defines; the rest of the
// undefined names are the core's). Each is the real function's answer when its feature is absent, read in the owner file.
// =====================================================================================================================
namespace ai
{
// PatchwerkSoakerActions.cpp:212 (read by PullAction::Execute, PullActions.cpp:455): "may the puller fire?". The real body is
// `if (!PatchwerkMainPull(puller)) return true;` and PatchwerkMainPull needs map 533, the strategy `patchwerk main` (unregistered here) and an
// active command pull: on every other pull the answer is true, which is also the value here ("no soaker to wait for"; the pull window still ends
// the pull). A Patchwerk fight is not in the slice, so there is nothing a `false` could protect.
bool PatchwerkSoakersReadyForPull(PlayerbotAI*) { NoteBoss(); return true; }

// BossTacticsActions.cpp:10085 (read by ThreatResetHolds, behind AiPlayerbot.DungeonRunThreatResetWindow = off and a boss-table row that never
// exists here): the real function empties `out` and returns false when it holds no record of the fight, which is always the case without the
// seek-cycle bookkeeping of the boss tactics. Same value, same effect ("no snapshot": the reset hold clears its latch and holds nothing).
bool SeekCycleSnapshot(std::uint32_t, std::uint64_t, SeekCycleView& out) { NoteBoss(); out = SeekCycleView(); return false; }

}

// =====================================================================================================================
// W2 (town: sell, buy, repair, trainer, mail read): symbols referenced by the W2 action files whose owners (MaintenanceValues,
// GuildOrders, TravelMgr) are not in the slice yet (waits for W1/W4).
// =====================================================================================================================
#include "playerbot/strategy/values/MaintenanceValues.h"
#include "host/TbTownActionHelpers.h"
#include "playerbot/strategy/values/TrainerValues.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/TravelMgr.h"
namespace ai
{
// The trainer values are host-backed (SliceTrainerValues.cpp); these shared helpers stay here because the town actions,
// the trainer trigger and the host travel answers call them without one owning the other.
uint32 TrainerSpellPrice(TrainerSpell const* tSpell, float discountMod) { return uint32(floor(tSpell->spellCost * discountMod)); }
bool TrainerTrainsForFree(PlayerbotAI* ai) { return sPlayerbotAIConfig.autoTrainSpells == "free" || ai->HasCheat(BotCheatMask::gold); }
uint32 TrainerSpendableMoney(PlayerbotAI* ai, TrainerType type)
{
    if (TrainerTrainsForFree(ai))
        return UINT32_MAX;
    NeedMoneyFor budget = NeedMoneyFor::anything;
    if (type == TRAINER_TYPE_CLASS)
        budget = NeedMoneyFor::spells;
    else if (type == TRAINER_TYPE_MOUNTS)
        budget = NeedMoneyFor::mount;
    else if (type == TRAINER_TYPE_TRADESKILLS)
        budget = NeedMoneyFor::skilltraining;
    AiObjectContext* context = ai->GetAiObjectContext();
    return AI_VALUE2(uint32, "free money for", (uint32)budget);
}
}

// =====================================================================================================================
// The travel chooser and walker call the order store, the guild bank access and the trainer trigger helpers. The guild
// order store and its relist ledger are the host's (host/TbHostGuildOrders.cpp, bridged in TbHostOwnership.cpp), and the
// auction-leg cycle lives in the host's auction provider: what the legacy travel path still asks here answers "nothing
// exists" (no legacy supply step, no bank, no trainer).
// =====================================================================================================================
namespace TortoiseBots
{
namespace GuildOrders
{
void SetState(uint32_t, OrderState, OrderReason) { NotePool(); }
void SetSupply(uint32_t, SupplyStep, uint32_t, uint32_t, SupplyStep, OrderReason, uint32_t) { NotePool(); }
void CommitAuctionZone(uint32_t, uint32_t) { NotePool(); }
uint32_t GuildBankTabCount(uint32_t) { NotePool(); return 0; }
void NoteBankEmpty(uint32_t, uint32_t) { NotePool(); }
void NoteMailEmpty(uint32_t, uint32_t) { NotePool(); }
uint32_t NoteSupplySearchFailed(uint32_t, SupplyStep, uint32_t) { NotePool(); return 0; }
uint32_t NoteArrivedAuctionVisit(uint32_t, bool) { NotePool(); return 0; }
bool AuctionReentryAllowed(uint32_t, uint32_t) { NotePool(); return true; }
}
}

namespace ai
{
// FishValues.cpp (the fishing order session) is not in the slice: no order fishes, so the rpg walk never stands down for
// one. Owner: ai/playerbot/strategy/values/FishValues.cpp.
bool IsOrderFishing(PlayerbotAI*) { NoteMisc(); return false; }
// GuildCreateActions.cpp (the charter errands) is not in the slice: no petition can be bought. Owner:
// ai/playerbot/strategy/actions/GuildCreateActions.cpp.
bool BuyPetitionAction::canBuyPetition(Player*) { NoteMisc(); return false; }
Unit* GuildOrderAuctioneerNear(PlayerbotAI*, Player*) { NotePool(); return nullptr; }
uint32 OrderMailboxItems(Player*, uint32) { NotePool(); return 0; }
// GuildOrderPreyAttackableByBot is no longer a stand-in: the farm source index (host/TbHostGuildOrderFarm.cpp) owns it.
// No spot is screened: every fishing destination counts as guarded and is skipped (LESS: none is walked).
bool IsFishingSpotGuarded(Player*, WorldPosition const&, float) { NoteMisc(); return true; }
void AdvanceGuildOrderAfterAuction(PlayerbotAI*, Player*, TortoiseBots::GuildOrders::OrderRecord const&, TortoiseBots::GuildOrders::OrderReason) { NotePool(); }
}

// DowntimeService (runtime/DowntimeService.cpp) is not in the slice: the window is the host's (host/TbHostDowntime.cpp),
// so the rpg quest verbs ask it through the same one-line gate.
namespace TortoiseBots
{
bool DowntimeService::IsDowntimeActive(PlayerbotAI* ai)
{
    return ai && ai->GetBot() && tbhost::downtime::IsActive(ai->GetBot()->GetGUID());
}
}

// =====================================================================================================================
// W3 (quests): the alt-bot service is real since #299 (host/TbHostAltBots.cpp): AddTakenQuest/IsTakenQuest record the
// quests an autonomous alt took. The random-bot value store the quest actions read and write is host/pool/TbPoolValues.cpp.
// =====================================================================================================================

// =====================================================================================================================
// Free-bot life: the shared value context the rpg/quest/town values reach also builds the trainer table and the
// battlemaster list. Neither is ported (no trainer travel, no battleground queue from the open world), so both are empty.
// =====================================================================================================================
#include "playerbot/strategy/values/PvpValues.h"
ai::trainableSpellMap* ai::TrainableSpellMapValue::Calculate() { NoteMisc(); return new trainableSpellMap(); }
std::list<std::pair<ObjectGuid::LowType const, CreatureData> const*> ai::BgMastersValue::Calculate() { NoteMisc(); return {}; }
