
#include "MaintenanceValues.h"
#include <mutex>
#include <unordered_set>
#include "playerbot/strategy/actions/SellAction.h"
#include "runtime/policy/provision/NearbyServicePolicy.h"
#include "Mail.h"
#include "Bag.h"
#include "Player.h"
#include "ItemTemplate.h"
#include "host/TbBackpackSlots.h"
#include "host/TbHostAuction.h"
#include "playerbot/policy/ah/AhSellPolicy.h"
#include "runtime/GuildOrderStore.h"
#include "playerbot/strategy/values/GuildValues.h"
#include "TrainerValues.h"
#include "playerbot/strategy/actions/AcceptQuestAction.h"
#include "playerbot/strategy/triggers/RpgTriggers.h"
#include "playerbot/RandomBotFacade.h"
#include "runtime/HireLifecycle.h"
#include "runtime/AltBotService.h"
#include "playerbot/policy/gear/VendorWeaponUpgradePolicy.h"
#include "host/gear/TbGearRatingPure.h"
#include "host/gear/TbGearSourceTier.h"
#include "playerbot/playerbot.h"
#include "playerbot/TravelMgr.h"
#include "host/TbGuidKey.h"
#include "host/travel/TbTravelCore.h"
#include "host/TbTownActionHelpers.h"
#include "playerbot/WorldPosition.h"

using namespace ai;


//Cheapest green class rank the bot has not learned yet and the trainer would
//teach at its level, 0 when the trainer has nothing left to teach. Same rows
//and price as the "trainer class" trip and the visit (TrainerValues.h).
static uint32 MinTrainableSpellCost(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    if (!AI_VALUE2(uint32, "train cost", (uint32)TRAINER_TYPE_CLASS)) //Has nothing to train
        return 0;

    uint32 minSpellCost = UINT32_MAX;
    for (TrainerSpell const* trainable : AI_VALUE2(std::vector<TrainerSpell const*>, "trainable spells", TRAINER_TYPE_CLASS))
        if (trainable && TrainerSpellPrice(trainable, 1.0f) < minSpellCost)
            minSpellCost = TrainerSpellPrice(trainable, 1.0f);

    return minSpellCost == UINT32_MAX ? 0 : minSpellCost;
}

//Mirrors the partial-purse rule in ShouldTravelNamedValue ("trainer class"):
//the cheapest class rank must fit what the visit may spend
//(TrainerSpendableMoney). What the purse is missing for that rank, 0 when
//nothing is missing.
static uint32 SpellMoneyMissing(PlayerbotAI* ai)
{
    uint32 minSpellCost = MinTrainableSpellCost(ai);

    if (!minSpellCost)
        return 0;

    uint32 const freeMoney = TrainerSpendableMoney(ai, TRAINER_TYPE_CLASS);

    return freeMoney < minSpellCost ? minSpellCost - freeMoney : 0;
}

bool ShouldSellValue::CantAffordNextSpell(PlayerbotAI* ai)
{
    return SpellMoneyMissing(ai) > 0;
}

//An affordable class rank is still unlearned: the partial-purse rule the
//"trainer class" travel trigger uses, minus the journey.
static bool TrainerServiceNeeded(PlayerbotAI* ai)
{
    uint32 minSpellCost = MinTrainableSpellCost(ai);

    if (!minSpellCost)
        return false;

    return TrainerSpendableMoney(ai, TRAINER_TYPE_CLASS) >= minSpellCost;
}
// Organic AH buyer trip (issue #405 rework, review 2): a masterless pool
// bot, never a hire, walking to an auction house on its own continent on its
// own feet to bid on arrival (no buyer teleport).
//
// ONE money rule (review finding 4): the trip opens only when the bot holds
// spendable "free money for anything" - the same purse the arrival bid reads
// for ITEM_USAGE_AH / VENDOR / QUEST listings (AhBidAction maps all of them
// to NeedMoneyFor::anything). A bot that cannot clear the arrival budget
// gate never starts the walk, so no trip is futile on arrival.
//
// Safety (finding 3): level 10+ only (past the beginner death belt; the
// capital walk crosses real roads), same-map auction house only (the
// destination search has no cross-continent path; a cross-map house is
// FLT_MAX away and unpickable), parked-purpose aware (a failed/empty search
// parks purpose 1024 like every other purpose - respect it instead of
// re-requesting every tick), and one trip at a time (per-bot "ah buyer trip
// since" stamp, same pattern as the trainer/vendor trip stamps: the request
// gate stamps on pick, arrival boredom is bounded by ShouldLeaveOutgrownZone
// which already releases a capital-idle bot once the AH need lapses).
// Scope (minor 8): grouped, LFT-queued/in-offer, BG/instance bots never trip.
// Cost (finding 7): no RESET_AI_VALUE2 here - the cached "free money for"
// value (normal checkInterval) is read as-is; the cheap phase gate already
// ran in the caller before this is evaluated.
template <typename Fn>
static void ForEachBagItem(Player* bot, Fn&& fn)
{
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
    {
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            fn(item);
    }
    for (uint8 bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
    {
        Bag* bag = bot->GetBagByPos(bagSlot);
        if (!bag)
            continue;
        for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
        {
            if (Item* item = bag->GetItemByPos(slot))
                fn(item);
        }
    }
}

// TBF gear rating (issue #1284): per-slot against the level norm, with a
// PvP slot counted as exactly the norm so a WSG trinket never lifts the
// rating of weak slots around it.
static TortoiseBots::gear::GearRating RateBotGear(Player* bot)
{
    using namespace TortoiseBots::gear;
    GearRatingSlot slots[EQUIPMENT_SLOT_END] = {};
    size_t count = 0;
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        if (slot == EQUIPMENT_SLOT_BODY || slot == EQUIPMENT_SLOT_TABARD)
            continue;
        if (slot == EQUIPMENT_SLOT_OFFHAND)
        {
            Item* mainHand = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
            ItemTemplate const* mainProto = mainHand ? mainHand->GetTemplate() : nullptr;
            if (!mainProto || mainProto->GetInventoryType() == INVTYPE_2HWEAPON)
                continue;
        }
        if (slot == EQUIPMENT_SLOT_RANGED && bot->GetClass() != CLASS_HUNTER)
            continue;
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
        GearRatingSlot& sample = slots[count++];
        sample.empty = proto == nullptr;
        sample.itemLevel = proto ? static_cast<uint16>(proto->GetBaseItemLevel()) : 0;
        sample.pvp = proto && GearItemIsPvp(item->GetEntry());
    }
    return RateGearSlots(slots, count, bot->GetLevel());
}

static uint32 CountWeakGearSlots(Player* bot)
{
    return RateBotGear(bot).belowNormSlots;
}

struct MarketSellableScan
{
    uint32 count = 0;
    uint32 minDeposit = 0;
};

static MarketSellableScan ScanMarketSellables(Player* bot)
{
    MarketSellableScan out;
    ForEachBagItem(bot, [&](Item* item)
    {
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
        if (!proto)
            return;
        if (proto->GetClass() == ITEM_CLASS_QUEST || item->IsSoulBound() || item->IsEquipped())
            return;
        if (proto->GetQuality() < ITEM_QUALITY_UNCOMMON)
            return;
        if (ai::IsAhProfessionTool(proto->GetId(), false))
            return;
        if (proto->GetClass() == ITEM_CLASS_PROJECTILE)
            return;
        if (proto->GetClass() == ITEM_CLASS_CONSUMABLE &&
            (proto->GetSubClass() == ITEM_SUBCLASS_FOOD_DRINK || proto->GetSubClass() == ITEM_SUBCLASS_CONSUMABLE_OTHER))
            return;
        ++out.count;
        uint32 const deposit = ItemUsageValue::GetAhDepositCost(proto, item->GetCount());
        if (deposit && (out.minDeposit == 0 || deposit < out.minDeposit))
            out.minDeposit = deposit;
    });
    return out;
}

bool ai::AhBuyerTripNeeded(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();   // AI_VALUE2 reads it
    if (!sRandomBotFacade.IsFreeBot(bot) || !sRandomBotFacade.IsRandomBot(bot))
        return false;
    if (ai->HasActivePlayerMaster() || ai->HasRealPlayerMaster())
        return false;
    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()))
        return false;
    if (bot->GetLevel() < ai::kAhMarketTripMinLevel)
        return false;

    AhMarketTripFacts facts;
    facts.freePoolBot = true;
    facts.hasRealPlayerMaster = false;
    facts.hired = false;
    facts.grouped = bot->GetGroup() != nullptr;
    facts.alive = bot->IsAlive();
    facts.inCombat = bot->IsInCombat();
    facts.inBattleground = bot->InBattleground() || bot->InBattlegroundQueue();
    Map* map = bot->GetMap();
    facts.inDungeon = map && map->IsDungeon();
    facts.overworld = WorldPosition(bot).isOverworld();
    facts.auctionEnabled = tbhost::ah::IsWorldAuctionEnabled();
    facts.parked = AI_VALUE2(time_t, "manual time", "no travel purpose until::" +
        std::to_string((uint32)TravelDestinationPurpose::AH)) > time(0);
    if (facts.grouped || !facts.alive || facts.inCombat || facts.inBattleground || facts.inDungeon ||
        !facts.overworld || !facts.auctionEnabled || facts.parked)
        return false;
    facts.level = bot->GetLevel();
    facts.spendableCopper = AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::anything);
    facts.ahMoneyCopper = AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::ah);
    facts.weakOrEmptySlots = CountWeakGearSlots(bot);
    facts.underGeared = TortoiseBots::gear::GearRatingUnderGeared(RateBotGear(bot));
    MarketSellableScan const sellable = ScanMarketSellables(bot);
    facts.sellableLootCount = sellable.count;
    facts.depositCopper = sellable.minDeposit;

    // Same-continent reachability: the destination search has no cross-map
    // path; mirror it from the boot-built auctioneer map set.
    static std::unordered_set<uint32> ahMaps;
    static std::once_flag ahMapsInitOnce;
    std::call_once(ahMapsInitOnce, []() {
        for (uint32 mapId : tbhost::travel::AuctionHouseMaps())
            ahMaps.insert(mapId);
    });
    bool const sameMapHouse = ahMaps.find(bot->GetMapId()) != ahMaps.end();
    facts.sameContinentHouse = ai::BuyerTripSameContinent(bot->GetMapId(), sameMapHouse);

    return AhMarketTripNeeded(facts);
}

bool CanBuyValue::Calculate()
{
    if (!ai->HasStrategy("rpg vendor", BotState::BOT_STATE_NON_COMBAT))
        return false;
    if (AI_VALUE(bool, "should repair"))
        return false;
    if (AI_VALUE(uint8, "bag space") >= 90)
        return false;
    if (AI_VALUE(bool, "can get mail"))
        return false;
    if (AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::ammo) ||
        AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::consumables) ||
        AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::gear) ||
        AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::tradeskill))
        return true;
    // Weapon-upgrade path only: a masterless pool bot (never a hire) that can
    // afford a real upgrade above the trainer reserve may buy even when every
    // free-money bucket above is empty. No other buy is loosened.
    return CanBuyValue::CanAffordVendorWeaponUpgrade(ai);
}

bool CanBuyValue::CanAffordVendorWeaponUpgrade(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();
    if (ai->HasActivePlayerMaster() || ai->HasRealPlayerMaster())
        return false;
    if (!sRandomBotFacade.IsRandomBot(bot))
        return false;
    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()))
        return false;
    RESET_AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::spells);
    uint32 spellReserve = AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::spells);
    // Nearest-vendor stock scan is done by "vendor has useful item" (the rpg
    // buy trigger checks it right after "can buy"); here only the purse side
    // is answered: any weapon at all affordable above the reserve suffices.
    // Cheapest gear weapon in the world DB is ~15c (thrown excluded); use a
    // 1c floor so the gate never blocks on price granularity.
    return VendorWeaponUpgradeAffordable(1, bot->GetMoney(), spellReserve);
}

bool CanSellValue::Calculate()
{
    if (!ai->HasStrategy("rpg vendor", BotState::BOT_STATE_NON_COMBAT))
        return false;

    // The usage classifier can label an item VENDOR while its SellPrice is 0
    // (a nonzero expected-AH-price manual value opens the VENDOR/AH branch),
    // and the sell errand then finds nothing to sell. So "can sell" is the
    // sale's own list (SellAction::VendorSaleStock): one bag walk per 2 s
    // cache window, the same walk SellableStockWorthAVendorTrip does below.
    return !SellAction::VendorSaleStock(ai).empty();
}

//Sellable stock plus either the bag-pressure valve or the existing "should
//sell" rule (a real batch has piled up, or the stock funds the next spell
//rank). A vendor errand that already found nothing a vendor buys stays parked
//for a while (ParkVendorErrand), exactly like the trainer half below, so a bot
//cannot walk to the same vendor every five seconds to sell nothing.
static bool VendorServiceNeeded(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    if (!AI_VALUE(bool, "can sell"))
        return false;

    if (AI_VALUE2(time_t, "manual time", "no travel purpose until::" + std::to_string((uint32)TravelDestinationPurpose::Vendor)) > time(0))
        return false;

    return NearbyServiceBagPressure(AI_VALUE(uint8, "bag space")) || AI_VALUE(bool, "should sell");
}

//A finished quest the bot can actually be paid for. A quest that is complete but
//cannot be rewarded (full bags, a money requirement) is left to the travel layer
//and the log upkeep instead of parking the bot at the taker.
bool ai::HasRewardableFinishedQuest(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();

    for (auto& [questId, status] : bot->getQuestStatusMap())
    {
        if (status.Status != QUEST_STATUS_COMPLETE)
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

        if (quest && bot->CanRewardQuest(quest, false))
            return true;
    }

    return false;
}

GuidPosition ai::NearbyServiceTarget(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();

    //Random pool bots only, and only while idle: a bot with a player master or a
    //fight on its hands is not waiting for anything. Hired companions never
    //service NPCs on their own: they follow their master (the ledger check,
    //not master presence, so the strip holds through grace-period guard duty
    //while owned alts keep their orders).
    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()))
        return GuidPosition();
    if (!sRandomBotFacade.IsFreeBot(bot) || ai->HasRealPlayerMaster())
        return GuidPosition();

    if (!bot->IsAlive() || bot->IsInCombat() || !WorldPosition(bot).isOverworld())
        return GuidPosition();

    //A journey in flight owns the bot; a target it has already reached does not.
    //Only PREPARE/TRAVEL are blocked, so a bot parked at its destination (READY),
    //working there (WORK) or waiting out the cooldown services the NPC next to
    //it instead of standing still until the target expires.
    static_assert((int)TravelStatus::TRAVEL_STATUS_PREPARE == NEARBY_SERVICE_TRAVEL_STATUS_PREPARE,
        "NearbyServicePolicy travel statuses must match TravelStatus");
    static_assert((int)TravelStatus::TRAVEL_STATUS_TRAVEL == NEARBY_SERVICE_TRAVEL_STATUS_TRAVEL,
        "NearbyServicePolicy travel statuses must match TravelStatus");

    if (JourneyInFlightOwnsBot((int)AI_VALUE(TravelTarget*, "travel target")->GetStatus()))
        return GuidPosition();

    if (!AI_VALUE(bool, "can move around"))
        return GuidPosition();

    bool const needsTurnIn = HasRewardableFinishedQuest(ai);
    bool const needsAccept = AI_VALUE(uint8, "free quest log slots") > 0;
    bool const needsVendor = VendorServiceNeeded(ai);
    bool const needsTrainer = TrainerServiceNeeded(ai) &&
        AI_VALUE2(time_t, "manual time", "no travel purpose until::trainer class") <= time(0); //Respect the fruitless-visit park.

    if (!needsTurnIn && !needsAccept && !needsVendor && !needsTrainer)
        return GuidPosition();

    std::vector<GuidPosition> nearby;
    std::vector<NearbyServiceCandidate> candidates;

    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "possible rpg targets"))
    {
        GuidPosition guidP(guid, bot->GetMapId(), bot->GetInstanceId());

        if (!guidP.IsCreature())
            continue;

        // A dead NPC serves nothing, and the executor refuses it every tick
        // without recording a verb fail - so without this the action fails at
        // tick speed, with no park to trip, until the corpse is gone.
        Creature* serviceCreature = guidP.GetCreature(bot->GetInstanceId());
        if (!serviceCreature || !serviceCreature->IsAlive())
            continue;

        float const sqDistance = guidP.sqDistance(bot);

        if (sqDistance > NearbyServiceRangeSq())
            continue;

        //Not a service target: a random NPC, a quest giver with nothing to
        //offer, a wrong-class trainer. The order below is the ranking order in
        //NearbyServicePolicy.h, so an NPC that could serve two kinds gets the
        //stronger one. A verb parked after repeated failures (issue #407) is
        //skipped in its own branch, so the NPC stays eligible for its other
        //verbs - a parked hand-in never hides a vendor on the same NPC.
        NearbyServiceKind kind = NearbyServiceKind::None;
        bool const isQuestGiver = guidP.HasNpcFlag(UNIT_NPC_FLAG_QUESTGIVER);
        NearbyServiceFailParks const parks = AI_VALUE(NearbyServiceFailParks, "nearby service fail parks");

        // The walk leg records here when MoveNear keeps failing out of range
        // (indoor NPC, unreachable ledge): the NPC is skipped for all verbs
        // until the park expires instead of failing at tick speed with no
        // verb park to trip.
        if (parks.Parked(TortoiseBots::guid::Key(guidP), NearbyServiceRankOf(NearbyServiceKind::Approach), time(0)))
            continue;

        if (needsTurnIn && isQuestGiver && AI_VALUE2(bool, "can turn in quest npc", guidP.GetEntry()) &&
            !parks.Parked(TortoiseBots::guid::Key(guidP), NearbyServiceRankOf(NearbyServiceKind::TurnIn), time(0)))
            kind = NearbyServiceKind::TurnIn;
        else if (needsAccept && isQuestGiver && AI_VALUE2(bool, "can accept quest npc", guidP.GetEntry()) &&
            AcceptAllQuestsAction::OffersAcceptableQuest(ai, bot, guidP.GetWorldObject(bot->GetInstanceId())) &&
            !parks.Parked(TortoiseBots::guid::Key(guidP), NearbyServiceRankOf(NearbyServiceKind::Accept), time(0)))
            kind = NearbyServiceKind::Accept;
        else if (needsVendor && guidP.HasNpcFlag(UNIT_NPC_FLAG_VENDOR))
        {
            // #404: a flagged-but-stockless NPC (entry 1650) is not a vendor for this rule: the
            // bot would walk 50 yd to it, sell nothing, and spam the core error on gossip. Quest
            // verbs on the same NPC (turn-in/accept above) are untouched.
            Creature* vendorCreature = serviceCreature;
            if (vendorCreature && SellAction::HasVendorStock(vendorCreature) &&
                !parks.Parked(TortoiseBots::guid::Key(guidP), NearbyServiceRankOf(NearbyServiceKind::Vendor), time(0)))
                kind = NearbyServiceKind::Vendor;
        }
        else if (needsTrainer && guidP.HasNpcFlag(UNIT_NPC_FLAG_TRAINER) &&
            RpgTrainTrigger::IsTrainerOf(guidP, bot) &&
            RpgTrainTrigger::TeachesAffordableSpell(ai, guidP, bot) &&
            !parks.Parked(TortoiseBots::guid::Key(guidP), NearbyServiceRankOf(NearbyServiceKind::Trainer), time(0)))
            kind = NearbyServiceKind::Trainer;

        nearby.push_back(guidP);
        candidates.push_back(NearbyServiceCandidate{ NearbyServiceRankOf(kind), sqDistance });
    }

    int const best = BestNearbyServiceCandidate(candidates);

    return best < 0 ? GuidPosition() : nearby[best];
}

//Is a vendor among the NPCs the bot can reach on foot right now? The same
//"possible rpg targets" set the near-service rule walks, so the two rules
//cannot disagree about what "within reach" means.
static bool VendorWithinNearbyServiceRange(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();

    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "possible rpg targets"))
    {
        GuidPosition guidP(guid, bot->GetMapId(), bot->GetInstanceId());

        if (!guidP.IsCreature() || !guidP.HasNpcFlag(UNIT_NPC_FLAG_VENDOR))
            continue;
        // #404: stockless flagged NPCs are not vendors for this answer either.
        Creature* vendorCreature = guidP.GetCreature(bot->GetInstanceId());
        if (!vendorCreature || !SellAction::HasVendorStock(vendorCreature))
            continue;

        if (guidP.sqDistance(bot) <= NearbyServiceRangeSq())
            return true;
    }

    return false;
}

//Bag pressure valve (travel half, issue #379). The near-service rule above only
//covers a vendor within 50 yd; a bot grinding in the field has none, and the
//Vendor travel purpose never fired for the pool at all - measured over 90
//minutes of stage-1 data: 46 % of the bots sat above 80 % bag fill with half
//their bags vendor trash, yet 0 SellAction rows, 0 BuyAction rows and not one
//Vendor travel target, while 279 trainer errands ran. So the bags reach a
//vendor only if something asks for the journey, and this is that ask.
//
//The stock test is `can sell`, the same vendor-usage answer the sell action
//hands over - and the rpg vendor strategy it requires, without which the bot
//would arrive and not sell at all. The old crude test ("any item with a sell
//price") counted the bot's own food and drink, so a bot at the pressure line
//with nothing but rations walked to town to sell nothing; the usage answer had
//to become trustworthy first, see ItemUsageValue's consumable branch (the item
//cheat no longer hides what the bot eats). The ten-minute park after a fruitless
//errand is read here too: the old request ignored it and re-armed on the very
//next tick.

//Slot counts the BagSpaceValue way (StatsValues.cpp): the backpack's real slots plus
//each equipped plain container bag. Used by the order-stock valve below to
//decide whether a vendor sale actually relieves the bags.
static void CountBagSlots(Player* bot, uint32& used, uint32& total)
{
    used = 0;
    total = bot->GetInventorySlotCount();
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); slot++)
    {
        if (bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            used++;
    }

    for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
    {
        Bag const* pBag = (Bag const*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bag);
        if (pBag)
        {
            ItemTemplate const* pBagProto = pBag->GetTemplate();
            if (pBagProto && pBagProto->GetClass() == ITEM_CLASS_CONTAINER && pBagProto->GetSubClass() == ITEM_SUBCLASS_CONTAINER)
            {
                total += pBag->GetBagSize();
                uint32 const free = pBag->GetFreeSlots();
                used += pBag->GetBagSize() > free ? pBag->GetBagSize() - free : 0;
            }
        }
    }
}

//One sellable stock slot per held vendor-usage item a vendor actually buys
//(the same test as CanSellValue above): a stack is one slot, not its count.
static uint32 SellableVendorSlots(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    uint32 sellable = 0;

    for (Item* item : AI_VALUE2(std::list<Item*>, "inventory items", "usage " + std::to_string((uint8)ItemUsage::ITEM_USAGE_VENDOR)))
    {
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;

        if (proto && proto->GetSellPrice() > 0)
            sellable++;
    }

    return sellable;
}

bool ai::BagPressureVendorTrip(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();

    if (!sRandomBotFacade.IsRandomBot(bot) || ai->HasRealPlayerMaster())
        return false;

    if (!bot->IsAlive() || bot->IsInCombat() || !WorldPosition(bot).isOverworld())
        return false;

    if (!NearbyServiceBagPressure(AI_VALUE(uint8, "bag space")))
        return false;

    if (AI_VALUE2(time_t, "manual time", "no travel purpose until::" + std::to_string((uint32)TravelDestinationPurpose::Vendor)) > time(0))
        return false;

    if (!AI_VALUE(bool, "can sell"))
        return false;

    // Bags held full by a running guild order: walk only for a sale that
    // relieves them, or every looted grey sends the bot to town again.
    std::optional<TortoiseBots::GuildOrders::OrderRecord> order =
        TortoiseBots::GuildOrders::Find(bot->GetGUID().GetCounter());
    if (order && !order->cancelled && !TortoiseBots::GuildOrders::IsFinished(order->state))
    {
        uint32 used = 0, total = 0;
        CountBagSlots(bot, used, total);
        if (!BagPressureSaleRelievesBags(used, total, SellableVendorSlots(ai), NEARBY_SERVICE_BAG_PRESSURE))
            return false;
    }

    return !VendorWithinNearbyServiceRange(ai);
}

//Nothing left to eat or drink: no hp food and, for a mana user, no mana drink
//the bot can actually use. Restocking is a real vendor errand only when the bot
//can pay for it, which the caller checks.
static bool OutOfRations(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();
    bool const usesMana = bot->GetPowerType() == POWER_MANA;
    bool hasFood = false;
    bool hasDrink = false;

    for (Item* item : AI_VALUE2(std::list<Item*>, "inventory items", "inventory"))
    {
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;

        if (!proto || proto->GetClass() != ITEM_CLASS_CONSUMABLE || bot->CanUseItem(proto) != EQUIP_ERR_OK)
            continue;

        if (ItemUsageValue::IsHpFoodOrDrink(proto))
            hasFood = true;
        else if (usesMana && ItemUsageValue::IsManaFoodOrDrink(proto))
            hasDrink = true;
    }

    return !hasFood || (usesMana && !hasDrink);
}

//The real vendor need (issue #379 follow-up). The `should sell` && `can sell`
//pair that ranked the Vendor travel row collapsed, for a masterless pool bot, to
//"holds at least one item the usage classifier calls vendor trash" - `group or
//{should sell, can sell, following party}` is that pair (the bot wanders, so
//"following party" is true) and the row that needed the "free" strategy is dead
//for the pool. What it counted was the bot's own food: the random pool runs with
//RndBotCheats = repair,breath,item, and the consumable decision block was gated
//on `!HasCheat(item)`, so every pool bot's rations fell through to VENDOR. Live
//cycle 4: 2,300 Vendor picks in 65 minutes (4.18 per bot-hour, 112 bots at five
//picks or more, median 78 s between picks for the bots that churned, worst bot
//188), 1,286 of the 4,394 sale rows were the bot's own food and drink, and
//BuyAction never fired once. A journey is now worth it only for stock a vendor
//pays for and that is worth the walk, a durability below the repair threshold,
//or an empty food/drink bag - and never while the purpose is parked after a
//fruitless errand (ParkVendorErrand), which the old request ignored on the very
//next tick.
bool ai::VendorTripNeeded(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    if (AI_VALUE2(time_t, "manual time", "no travel purpose until::" + std::to_string((uint32)TravelDestinationPurpose::Vendor)) > time(0))
        return false;

    if (AI_VALUE(bool, "should repair"))
        return true;

    //A bot with a player master follows the player's journeys: it keeps the
    //loose `should sell` && `can sell` pair it always had - now that `can sell`
    //no longer counts the bot's own rations - and gets no solo food errand.
    if (ai->HasActivePlayerMaster())
        return AI_VALUE(bool, "should sell") && AI_VALUE(bool, "can sell");

    if (SellableStockWorthAVendorTrip(ai))
        return true;

    return OutOfRations(ai) && AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::consumables) > 0;
}

//May the bag-pressure vendor errand start while the bot already has a travel
//target? Only while that target is merely parked at its destination - and only
//for the Vendor purpose, so a relaxed guard cannot let gather/grind requests
//churn targets the way the "no active target" gate was written to prevent.
bool ai::VendorErrandWhileParked(PlayerbotAI* ai, const std::string& qualifier)
{
    if (qualifier != std::to_string((uint32)TravelDestinationPurpose::Vendor))
        return false;

    if (!BagPressureVendorTrip(ai))
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();

    // The errand is already underway: re-requesting re-picks the same vendor
    // and restarts the walk (travel churn). The walk needs engine visits,
    // not new picks.
    TravelTarget* held = AI_VALUE(TravelTarget*, "travel target");
    TravelDestination* heldDest = held ? held->GetDestination() : nullptr;
    if (VendorTripAlreadyUnderway(heldDest != nullptr,
        heldDest ? (uint32)heldDest->GetPurpose() : 0))
        return false;

    return !JourneyInFlightOwnsBot((int)AI_VALUE(TravelTarget*, "travel target")->GetStatus());
}

static_assert((uint32)TravelDestinationPurpose::Vendor == ai::VENDOR_TRIP_PURPOSE_ID,
    "VendorTripPolicy mirrors the Vendor purpose id");

void ai::ParkVendorErrand(PlayerbotAI* ai, uint32 minutes)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    std::string const purposeKey = std::to_string((uint32)TravelDestinationPurpose::Vendor);

    SET_AI_VALUE2(bool, "no active travel destinations", purposeKey, true);
    SET_AI_VALUE2(time_t, "manual time", "no travel purpose until::" + purposeKey, time(0) + (time_t)minutes * MINUTE);
}

//A broke bot that picks up one grey pelt is not a reason to leave the grind
//spot: it sells the pelt, is still broke, and walks back. So a small stock is
//only worth the walk when it actually buys the missing spell rank. A real
//batch is worth the walk on its own: the bags are filling anyway, and a bot
//with nothing left to train (a fresh level 1 has no green class rank yet)
//must still turn its loot into coin instead of hoarding it until the bags are
//full.
bool ai::SellableStockWorthAVendorTrip(PlayerbotAI* ai)
{
    //A vendor trip is an overworld errand: never worth it in the middle of a
    //run, and never worth overruling an explicit player master.
    if (!WorldPosition(ai->GetBot()).isOverworld() || ai->HasActivePlayerMaster())
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();

    //Count exactly what the sale will sell (SellAction::VendorSaleStock). The
    //trip used to count VENDOR-usage items while the sale walked its own
    //filter, and a quarter of the vendor errands on the live pool arrived with
    //nothing to sell.
    uint32 sellValue = 0;
    uint32 sellableCount = 0;
    for (Item* item : SellAction::VendorSaleStock(ai))
    {
        ItemTemplate const* proto = item->GetTemplate();

        sellValue += proto->GetSellPrice() * item->GetCount();
        sellableCount += item->GetCount();
    }

    if (!sellableCount)
        return false;

    //The batch thresholds scale down below level 5: a fresh bot's stock is one or
    //two greys (eight items and 60% bags are unreachable before level 5), so the
    //LowLevel* pair is what makes the batch rule fire for the starting pool.
    bool const beginner = ai->GetBot()->GetLevel() < 5;
    uint32 const minBatchCount = beginner ? sPlayerbotAIConfig.lowLevelVendorBatchMinCount : sPlayerbotAIConfig.vendorBatchMinCount;
    uint32 const minBatchBagSpace = beginner ? sPlayerbotAIConfig.lowLevelVendorBatchMinBagSpace : sPlayerbotAIConfig.vendorBatchMinBagSpace;

    if (sellableCount >= minBatchCount && AI_VALUE(uint8, "bag space") >= minBatchBagSpace)
        return true; //A real batch has piled up; the bags are filling anyway.

    uint32 moneyMissing = SpellMoneyMissing(ai);

    return moneyMissing > 0 && sellValue >= moneyMissing; //Selling this stock buys the spell.
}

//A member that is about to leave the party for a vendor must not be dragged
//into an elite or boss fight. Bag pressure is the only veto: "should sell" is
//also true for a broke bot that merely plans to liquidate its stock at the
//next vendor, and one such member must never freeze the whole party.
bool ShouldSellValue::GroupMemberLeavingForVendor(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    if (!WorldPosition(ai->GetBot()).isOverworld()) //A dungeon run cannot detour to a vendor.
        return false;

    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
    {
        Player* player = ObjectAccessor::FindPlayer(guid);

        if (!player || !ai->IsSafe(player))
            continue;

        if (!PlayerbotAIStorage::Instance().GetAI(player))
            continue;

        if (PAI_VALUE(uint8, "bag space") > 80 && PAI_VALUE(bool, "can sell"))
            return true;
    }

    return false;
}

//"Should ah sell" means AH stock worth a trip of its own, nothing else. It used
//to inherit "should sell", which is also true for a broke bot whose VENDOR
//stock covers a missing spell rank (SellableStockWorthAVendorTrip): that is a
//reason to walk to a vendor, not to an auction house, and it sent broke bots
//on most auction-house trips, many with no listing at all. Two reasons remain,
//both about AH
//stock: the bags are under pressure (the same line "should sell" uses) while
//the bot holds stock worth listing (the "can ah sell" count), or an AH item is
//damaged enough that repairing it would cost real money. The city trip reads
//this value on its own, so the stock test cannot be left to "can ah sell".
bool ai::CanAHSellMarket(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !ai->HasStrategy("rpg vendor", BotState::BOT_STATE_NON_COMBAT))
        return false;
    MarketSellableScan const sellable = ScanMarketSellables(bot);
    if (sellable.count == 0)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();   // AI_VALUE2 reads it
    return AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::ah) >= sellable.minDeposit;
}

bool ShouldAHSellValue::Calculate()
{
    if (AI_VALUE(uint8, "bag space") > 80 && //We need space so we want to try to AH items anyway.
        bot && ScanMarketSellables(bot).count > 0)
        return true;

    std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", "inventory");

    for (auto& item : items)
    {
        if (!*item->m_itemData->Durability) //Fully broken or no durability: skipped, as before.
            continue;

        //What repairing it would cost now: the damage only, 0 when nothing is
        //damaged. The old rule priced the full durability, so an undamaged
        //piece (every piece under the repair cheat) looked expensive to a poor bot.
        uint32 const costs = RepairCostValue::RepairCost(item);

        if (!costs)
            continue;

        if (bot->GetMoney() && (costs * 100) / bot->GetMoney() <= 1) //Would repairing this item use more than 1% of our current gold?
            continue;

        if (!WorldPosition(bot).HasAreaFlag(AreaFlags::LinkedChat) && //We are not in a city so not easy to repair now.
            bot->GetMoney() && (costs * 100) / bot->GetMoney() <= 10) //Would repairing this item use more than 10% of our current gold?
            continue;

        ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", ItemQualifier(item).GetQualifier());

        if (usage != ItemUsage::ITEM_USAGE_AH && usage != ItemUsage::ITEM_USAGE_BROKEN_AH) //Do we want to AH this item?
            continue;

        return true; //We have a damaged item (with a significant repair cost) that we want to auction. We should auction it now!
    }

    return false;
}


//A mail that carries items in its attachment list.
static bool MailHasItems(Mail const* mail)
{
    return mail && !mail->items.empty();
}

bool CanGetMailValue::Calculate() {
    if (!ai->HasStrategy("rpg vendor", BotState::BOT_STATE_NON_COMBAT))
        return false;

    if (AI_VALUE(bool, "should sell"))
        return false;

    // A player-owned character walks to a mailbox only for its own auction
    // deliveries; personal mail stays where the owner left it.
    bool const owned = ai->IsOwnedBot();

    time_t cur_time = time(0);
    Player* master = bot;
    if (!master)
        return false;

    for (auto itr = master->GetMails().begin(); itr != master->GetMails().end(); ++itr)
    {
        if ((*itr)->state == MAIL_STATE_DELETED || cur_time < (*itr)->deliver_time)
            continue;

        if (owned && (*itr)->messageType != MAIL_AUCTION)
            continue;

        if (MailHasItems(*itr) || (*itr)->money)
        {
            return true;
        }
    }

    return false;
}

bool ShouldGetMailValue::Calculate() {
    time_t cur_time = time(0);

    Player* master = bot;
    if (!master)
        return false;

    std::optional<TortoiseBots::GuildOrders::OrderRecord> stored =
        TortoiseBots::GuildOrders::Find(bot->GetGUID().GetCounter());
    bool hasBuyOrder = stored && stored->type == TortoiseBots::GuildOrders::OrderType::Buy &&
        !TortoiseBots::GuildOrders::IsFinished(stored->state);
    // A relist still on the auction house collects its sale gold or returned
    // stack by mail: that mail is guild-funded value, so it never waits out
    // the normal mailbox hibernation below. A claimed row also wakes the
    // read: its mail may already be gone, and the read settles it.
    std::vector<TortoiseBots::GuildOrders::RelistLedgerEntry> relistRows =
        TortoiseBots::GuildOrders::RelistEntries(bot->GetGUID().GetCounter());
    bool hasRelistLedger = !relistRows.empty();
    if (TortoiseBots::GuildOrders::RelistClaimPending(relistRows))
        return true;

    for (auto itr = master->GetMails().begin(); itr != master->GetMails().end(); ++itr)
    {
        if ((*itr)->state == MAIL_STATE_DELETED || cur_time < (*itr)->deliver_time)
            continue;

        int32 waitingInBoxTime = cur_time - (*itr)->deliver_time;

        if (hasBuyOrder && MailHasItems(*itr) && (*itr)->stationery == MAIL_STATIONERY_AUCTION)
        {
            return true;
        }

        if (hasRelistLedger && (*itr)->stationery == MAIL_STATIONERY_AUCTION &&
            (MailHasItems(*itr) || (*itr)->money))
        {
            return true;
        }

        if (waitingInBoxTime < HOUR) //Let mail sit in the inbox for atleast 1 hour
        {
            return false;
        }

        if (MailHasItems(*itr) && waitingInBoxTime > HOUR * 4) //Items are allowed to sit in the mail for max 4 hours.
        {
            return true;
        }

        if ((*itr)->money && AI_VALUE(bool, "should get money")) //We need money so we should get it.
        {
            return true;
        }
    }

    return false;
}