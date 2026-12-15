#include "playerbot/playerbot.h"
#include "../../runtime/PlayerbotAIStorage.h" // Headless storage shim
#include "RpgTriggers.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/strategy/actions/GuildCreateActions.h"
#include "SocialMgr.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/TravelMgr.h"
#include "../../runtime/HireLifecycle.h"
#include "../../runtime/policy/hire/HireQuestPolicy.h"
#include "../../../runtime/AltBotService.h"
#include "../../../runtime/DowntimeService.h"
#include "host/TbTownActionHelpers.h"
#include "host/TbHostTown.h"
#include "host/TbBotChat.h"
#include "host/TbBotChatPure.h"
#include "playerbot/strategy/values/TrainerValues.h"
#include "playerbot/CampMgr.h"
#include "playerbot/policy/rpg/CampPolicy.h"
#include "playerbot/policy/travel/TravelInstancePolicy.h"
#include "Timer.h"
#include "RestMgr.h"
#include "World.h"
#include <ctime>
using namespace ai;

namespace
{
    // Height of the ground at a point: searched from z + 2 (the floor is looked for above the point, as the camp scan wants),
    // and once more with an unlimited range when the vmap search finds none.
    float GroundHeight(Map* map, float x, float y, float z, bool vmap = true, float maxSearchDist = DEFAULT_HEIGHT_SEARCH)
    {
        PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
        float height = map->GetHeight(phaseShift, x, y, z + 2.0f, vmap, maxSearchDist);
        if (vmap && height <= INVALID_HEIGHT)
            height = map->GetHeight(phaseShift, x, y, z + 2.0f, vmap, 10000.0f);
        return height;
    }

    // Does the creature have gossip options at all? A script-set menu id and every id of the template are asked.
    bool GossipMenuIdHasItems(uint32 menuId)
    {
        auto bounds = sObjectMgr->GetGossipMenuItemsMapBounds(menuId);
        return bounds.begin() != bounds.end();
    }

    bool CreatureHasGossipMenu(Creature* creature, CreatureTemplate const* cInfo)
    {
        if (!creature || !cInfo)
            return false;
        if (uint32 const menuId = creature->GetGossipMenuId())
            return GossipMenuIdHasItems(menuId);
        for (uint32 const menuId : cInfo->GossipMenuIds)
            if (GossipMenuIdHasItems(menuId))
                return true;
        return false;
    }

    // The creature's own AI is the gossip hook; without one the menu is prepared by the player.
    void PrepareGossipMenu(Player* bot, Creature* creature)
    {
        if (!creature)
            return;
        CreatureAI* ai = creature->AI();
        if (!ai || !ai->OnGossipHello(bot))
            bot->PrepareGossipMenu(creature, bot->GetGossipMenuForSource(creature));
    }

    // The purse that pays for a rank. Class, talent and unknown trainers share the class budget; tradeskill and pet trainers keep theirs.
    TrainerType TrainerTypeOf(ai::GuidPosition const& guidP, Player* bot)
    {
        switch (bot ? tbhost::town::GetTrainerKind(guidP.GetCreature(bot->GetInstanceId())) : tbhost::town::TrainerKind::Class)
        {
            case tbhost::town::TrainerKind::Tradeskill:
                return TRAINER_TYPE_TRADESKILLS;
            case tbhost::town::TrainerKind::Pet:
                return TRAINER_TYPE_PETS;
            default:
                return TRAINER_TYPE_CLASS;
        }
    }

    std::vector<TrainerSpell> TrainerSpellsOf(Creature* creature)
    {
        std::vector<TrainerSpell> out;
        for (tbhost::town::TrainerSpellView const& sp : tbhost::town::GetTrainerSpells(creature))
        {
            TrainerSpell ts;
            ts.spell = sp.spellId;
            ts.spellCost = sp.moneyCost;
            ts.reqSkill = sp.reqSkillLine;
            ts.reqSkillValue = sp.reqSkillRank;
            ts.reqLevel = sp.reqLevel;
            out.push_back(ts);
        }
        return out;
    }

    // Whether the visit would teach this row now: the same core check the visit makes before it pays.
    bool TrainerRowEligible(Player* bot, Creature* trainer, TrainerSpell const& tSpell)
    {
        tbhost::town::TrainerSpellView view;
        view.spellId = tSpell.spell;
        view.moneyCost = tSpell.spellCost;
        view.reqSkillLine = tSpell.reqSkill;
        view.reqSkillRank = tSpell.reqSkillValue;
        view.reqLevel = tSpell.reqLevel;
        // Check eligibility without money (no discount) so the visit can track its cheapest unaffordable row.
        return tbhost::town::CanTeachTrainerSpell(bot, trainer, view, 0.0f);
    }

    // The unit's own outdoor flag, updated from the vmaps.
    bool IsOutdoors(Player* bot) { return bot->IsOutdoors(); }

    // The viewer ignores the other player, or the account of every character of it.
    bool IsIgnoredBy(Player* viewer, Player* ignored)
    {
        if (!viewer || !ignored || !viewer->GetSocial())
            return false;
        WorldSession* ignoredSession = ignored->GetSession();
        return viewer->GetSocial()->HasIgnore(ignored->GetGUID(),
            ignoredSession ? ignoredSession->GetAccountGUID() : ObjectGuid::Empty);
    }

    // The spell focus a game object serves.
    uint32 SpellFocusOf(GameObjectTemplate const* info)
    {
        return info && info->type == GAMEOBJECT_TYPE_SPELL_FOCUS ? info->spellFocus.spellFocusType : 0;
    }
}

bool RpgTrigger::IsActive()
{
    if (!ai->HasRealPlayerMaster())
        return true;


    if (AI_VALUE(GuidPosition, "rpg target").GetEntry())
    {
        if (AI_VALUE(GuidPosition, "rpg target").GetEntry() == AI_VALUE(TravelTarget*, "travel target")->GetEntry())
            return true;
    }

    return false;
};

bool RpgTaxiTrigger::IsActive()
{
    if (ai->IsInBotLedBotParty())
        return false;

    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_FLIGHTMASTER))
        return false;

    // An enemy flight master cannot be used anyway. Without this check bots
    // walk up to opposing faction flight masters (observed live: Alliance bots
    // inside the Horde town of The Crossroads). The other rpg triggers in this
    // file already perform the same check.
    if (guidP.IsHostileTo(bot))
        return false;

    uint32 node = sObjectMgr->GetNearestTaxiNode(guidP.getX(), guidP.getY(), guidP.getZ(), guidP.getMapId(), bot->GetTeam());

    if (!node)
        return false;

    if (!bot->m_taxi.IsTaximaskNodeKnown(node))
        return false;

    std::vector<uint32> nodes;
    for (uint32 i = 0; i < sTaxiPathStore.GetNumRows(); ++i)
    {
        TaxiPathEntry const* entry = sTaxiPathStore.LookupEntry(i);
        if (entry && entry->FromTaxiNode == node && (bot->m_taxi.IsTaximaskNodeKnown(entry->ToTaxiNode) || bot->isTaxiCheater()))
        {
            return true;
        }
    }

    return false;
}

bool RpgDiscoverTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_FLIGHTMASTER))
        return false;

    // See RpgTaxiTrigger: the bot can never discover an enemy flight point,
    // so walking there is wasted time (and leads into enemy settlements).
    if (guidP.IsHostileTo(bot))
        return false;

    if (bot->isTaxiCheater())
        return false;

    uint32 node = sObjectMgr->GetNearestTaxiNode(guidP.getX(), guidP.getY(), guidP.getZ(), guidP.getMapId(), bot->GetTeam());

    if (bot->m_taxi.IsTaximaskNodeKnown(node))
        return false;

    return true;
}

bool RpgStartQuestTrigger::IsActive()
{
    // Ordered errand window: trainer, junk and repair only.
    if (TortoiseBots::DowntimeService::IsDowntimeActive(ai))
        return false;
    GuidPosition guidP(getGuidP());

    if (AI_VALUE(uint8, "free quest log slots") == 0)
        return false;

    if (!guidP.IsCreature() && !guidP.IsGameObject())
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (guidP.IsUnit())
    {
        Unit* unit = guidP.GetUnit(bot->GetInstanceId());
        if (unit && !unit->HasNpcFlag(UNIT_NPC_FLAG_QUESTGIVER))
            return false;
    }

    int32 entry = guidP.IsCreature() ? guidP.GetEntry() : -1 * (int32)guidP.GetEntry();

    if (AI_VALUE(bool, "can fight equal"))
    {
        if (AI_VALUE2(bool, "can accept quest npc", entry))
            return true;

        if (!AI_VALUE2(bool, "can accept quest low level npc", entry) )
            return false;

        if (entry == AI_VALUE(TravelTarget*, "travel target")->GetEntry())
            return true;
    }
    else
    {
        if (AI_VALUE2(bool, "can accept quest low level npc", entry))
            return true;
    }

    return false;
}

bool RpgEndQuestTrigger::IsActive()
{
    if (TortoiseBots::DowntimeService::IsDowntimeActive(ai))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.IsCreature() && !guidP.IsGameObject())
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    int32 entry = guidP.IsCreature() ? guidP.GetEntry() : -1 * (int32)guidP.GetEntry();

    if (AI_VALUE2(bool, "can turn in quest npc", entry))
        return true;

    return false;
}

bool RpgRepeatQuestTrigger::IsActive()
{
    if (TortoiseBots::DowntimeService::IsDowntimeActive(ai))
        return false;
    GuidPosition guidP(getGuidP());

    if (AI_VALUE(uint8, "free quest log slots") < 10)
        return false;

    if (!guidP.IsCreature() && !guidP.IsGameObject())
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (AI_VALUE2(bool, "can repeat quest npc", guidP.GetEntry()))
        return true;

    return false;
}

bool RpgBuyTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_VENDOR))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (!AI_VALUE(bool, "can buy"))
        return false;

    if (!AI_VALUE2(bool, "vendor has useful item", guidP.GetEntry()))
        return false;

    return true;
}

bool RpgSellTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_VENDOR))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (!AI_VALUE(bool, "can sell"))
        return false;

    return true;
}

bool RpgAHSellTrigger::IsActive()
{
    // Issue #872: autonomous alts never touch the AH (B9).
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_AUCTIONEER))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (GuidPosition(bot).IsHostileTo(guidP, bot->GetInstanceId()))
        return false;

    if (!AI_VALUE(bool, "can ah sell"))
        return false;

    return true;
}

bool RpgAHBuyTrigger::IsActive()
{
    // Issue #872: autonomous alts never touch the AH (B9).
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_AUCTIONEER))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (GuidPosition(bot).IsHostileTo(guidP, bot->GetInstanceId()))
        return false;

    if (!AI_VALUE(bool, "can ah buy"))
        return false;

    return true;
}

bool RpgGetMailTrigger::IsActive()
{
    // Issue #872: autonomous alts never touch mail (B9).
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.isGoType(GAMEOBJECT_TYPE_MAILBOX))
        return false;

    if (!AI_VALUE(bool, "can get mail"))
        return false;

    return true;
}

bool RpgRepairTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_REPAIR))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (bot->GetGroup() && bot->GetGroup()->IsLeader(bot->GetGUID()) && AI_VALUE2_LAZY(bool, "group or", "can repair,following party,near leader"))
        return true;

    if (AI_VALUE(bool, "can repair"))
        return true;

    return false;
}

bool RpgTrainTrigger::IsTrainerOf(GuidPosition const& guidP, Player* pPlayer)
{
    return pPlayer && tbhost::town::IsTrainerOf(guidP.GetCreature(pPlayer->GetInstanceId()), pPlayer);
}

bool RpgTrainTrigger::TeachesAffordableSpell(PlayerbotAI* ai, GuidPosition guidP, Player* bot)
{
    if (!guidP.GetCreatureTemplate())
        return false;

    // The live creature is what both cores read the trainer rows from: the visit (TrainerAction) and the trip decision
    // must agree on the rows, so both ask the same object the bot is standing next to.
    Creature* trainer = guidP.GetCreature(bot->GetInstanceId());

    if (!trainer)
        return false;

    float const fDiscountMod = bot->GetReputationPriceDiscount(trainer);
    uint32 const spendable = TrainerSpendableMoney(ai, TrainerTypeOf(guidP, bot));

    for (TrainerSpell const& tSpell : TrainerSpellsOf(trainer))
    {
        // Same rows, price and budget as the visit (TrainerAction) and the
        // trip decision: a row the trainer would refuse to teach at this
        // level is not a reason to walk over.
        if (!TrainerRowEligible(bot, trainer, tSpell))
            continue;

        if (TrainerSpellPrice(&tSpell, fDiscountMod) > spendable)
            continue;

        return true;
    }

    return false;
}

bool RpgTrainTrigger::IsActive()
{
    // A bot following a real player in a dungeon or raid follows its player, never a passing trainer.
    Map* map = bot->GetMap();
    bool const inInstance = map && (map->IsDungeon() || map->IsRaid());
    if (ai::TravelSelectionBlockedByInstance(ai->HasRealPlayerMaster(), inInstance))
        return false;

    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_TRAINER))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (!IsTrainerOf(guidP, bot))
        return false;
    // Issue #872: autonomous alts train class spells only - never mount,
    // pet or tradeskill trainers (B11 spends gold on trainer spells, but
    // riding/pet training is a mount purchase by another name).
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()) &&
        TrainerTypeOf(guidP, bot) != TRAINER_TYPE_CLASS)
        return false;

    return TeachesAffordableSpell(ai, guidP, bot);
}

bool RpgHealTrigger::IsActive()
{
    if (!ai->IsHeal(bot))
        return false;

    GuidPosition guidP(getGuidP());

    if (guidP.IsPlayer())
        return false;

    Unit* unit = guidP.GetUnit(bot->GetInstanceId());

    if (!unit)
        return false;

    if (!sServerFacade.IsFriendlyTo(unit, bot))
        return false;

    if (unit->isDead() || unit->GetHealthPct() >= 100)
        return false;

    return true;
}

bool RpgHomeBindTrigger::IsActive()
{
    // Issue #872: autonomous alts never rebind their hearthstone.
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_INNKEEPER))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    //Do not update for realplayers/always online when at max level.
    if ((ai->IsRealPlayer() || sPlayerbotAIConfig.IsFreeAltBot(bot)) && bot->GetLevel() == sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL))
        return false;

    WorldPosition currentBind = AI_VALUE(WorldPosition, "home bind");
    WorldPosition newBind = (guidP.sqDistance2d(bot) > INTERACTION_DISTANCE * INTERACTION_DISTANCE) ? guidP : bot;

    //Do not update if there's almost not change.
    if (newBind.fDist(currentBind) < INTERACTION_DISTANCE * 2)
        return false;

    //Update if the new bind is closer to the group leaders bind than the old one.
    if (bot->GetGroup() && !ai->IsGroupLeader() && ai->GetGroupMaster() && PlayerbotAIStorage::Instance().GetAI(ai->GetGroupMaster()))
    {
        Player* player = ai->GetGroupMaster();

        if (!ai->IsSafe(player))
            return false;

        WorldPosition leaderBind = PAI_VALUE(WorldPosition, "home bind");

        float newBindDistanceToMasterBind = newBind.fDist(leaderBind);
        float oldBindDistanceToMasterBind = currentBind.fDist(leaderBind);

        return newBindDistanceToMasterBind < oldBindDistanceToMasterBind;
    }

    //Do not update if the new bind is pretty close already.
    if (currentBind.fDist(bot) < 500.0f)
        return false;

    return true;
}

bool RpgQueueBGTrigger::IsActive()
{
    // skip bots not in continents
    if (!WorldPosition(bot).isOverworld()) // bg, raid, dungeon
        return false;

    GuidPosition guidP(getGuidP());

    if (!guidP.IsCreature())
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (bot->GetGroup() && !bot->GetGroup()->IsLeader(bot->GetGUID()))
        return false;

    if (AI_VALUE(BattlegroundTypeId, "rpg bg type") == BATTLEGROUND_TYPE_NONE)
        return false;

    Action* action = context->GetAction("free bg join");

    if (!action || !action->IsUseful())
        return false;

    return true;
}

bool RpgBuyPetitionTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.HasNpcFlag(UNIT_NPC_FLAG_PETITIONER))
        return false;

    if (guidP.IsHostileTo(bot))
        return false;

    if (!BuyPetitionAction::canBuyPetition(bot))
        return false;

    return true;
}

bool RpgUseTrigger::IsActive()
{
    if (ai->HasActivePlayerMaster())
        return false;

    GuidPosition guidP(getGuidP());

    if (!guidP.IsGameObject())
        return false;

    GameObjectTemplate const* goInfo = guidP.GetGameObjectTemplate();

    switch (goInfo->type) {
    case GAMEOBJECT_TYPE_DOOR:                          // 0
    case GAMEOBJECT_TYPE_BUTTON:                        // 1
    case GAMEOBJECT_TYPE_QUESTGIVER:                    // 2
    case GAMEOBJECT_TYPE_CHEST:                         // 3
    case GAMEOBJECT_TYPE_GENERIC:                       // 5
    case GAMEOBJECT_TYPE_TRAP:                          // 6
    case GAMEOBJECT_TYPE_CHAIR:                         // 7 Sitting: Wooden bench, chairs
    case GAMEOBJECT_TYPE_SPELL_FOCUS:                   // 8
    case GAMEOBJECT_TYPE_GOOBER:                        // 10
    // No GAMEOBJECT_TYPE_CAMERA (13): using one starts a cinematic
    // (GameObject::Use -> SendCinematicStart) that a Headless bot can never
    // finish, leaving it untargetable until logout. The per-tick backstop in
    // PlayerbotAI::UpdateAI would end it, but do not seek cameras out.
    case GAMEOBJECT_TYPE_FISHINGNODE:                   // 17 fishing bobber
    case GAMEOBJECT_TYPE_RITUAL:              // 18
    // The auction-house and lottery-kiosk types are Turtle's: the Forever client has no such object, so no bot can meet
    // one (the same two rows of the list answer nothing there).
    case GAMEOBJECT_TYPE_SPELLCASTER:                   // 22
    case GAMEOBJECT_TYPE_MEETINGSTONE:                  // 23
    case GAMEOBJECT_TYPE_FLAGSTAND:                     // 24
    case GAMEOBJECT_TYPE_FISHINGHOLE:                   // 25
    case GAMEOBJECT_TYPE_FLAGDROP:                      // 26
        return true;
    default:
        return false;
    }
}

bool RpgQuestUseTrigger::IsActive()
{
    if (!RpgUseTrigger::IsActive())
        return false;

    GuidPosition guidP(getGuidP());

    switch (guidP.GetEntry())
    {
    case 190767: return AI_VALUE2(bool, "need quest objective", "12701"); //Only when we need "Inconspicuous mine car"
    }

    return false;
}

bool RpgAIChatTrigger::IsActive()
{
    if (!tbhost::botchat::RpgEnabled())
        return false;
    if (!RpgTrigger::IsActive())
        return false;
    if (FarFromRpgTargetTrigger::IsActive())
        return false;
    // The action spaces bots five minutes apart; checking the stamp here keeps the nearby-player scan off the cooldown.
    if (!TortoiseBots::botchat::pure::MaySay(AI_VALUE2(time_t, "last said", "rpg ai chat"), time(nullptr),
            TortoiseBots::botchat::pure::kRpgRepeatSeconds))
        return false;
    if (!ai->HasPlayerNearby(sWorld->getFloatConfig(CONFIG_LISTEN_RANGE_SAY)))
        return false;

    return true;
}


bool RpgSpellTrigger::IsActive()
{
    //GuidPosition guidP(getGuidP());

    return (!urand(0, 10));
}

bool RpgCraftTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (AI_VALUE(uint8, "bag space") > 80)
        return false;

    if (ai->HasCheat(BotCheatMask::item) && AI_VALUE(uint8, "bag space") > 60)
        return false;

    if (!guidP.GetWorldObject(bot->GetInstanceId()))
        return false;

    std::vector<uint32> spellIds = AI_VALUE(std::vector<uint32>, "craft spells");

    for (uint32 spellId : spellIds)
    {
        SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!pSpellInfo)
            continue;

        if (pSpellInfo->RequiresSpellFocus)
        {
            if (!guidP.IsGameObject())
                continue;

            if (guidP.GetGameObjectTemplate()->type != GAMEOBJECT_TYPE_SPELL_FOCUS)
                continue;

            if (SpellFocusOf(guidP.GetGameObjectTemplate()) != pSpellInfo->RequiresSpellFocus)
                continue;
        }

        if (!AI_VALUE2(bool, "can craft spell", spellId))
            continue;

        if (!AI_VALUE2(bool, "should craft spell", spellId))
            continue;

        return true;
    }

    return false;
}

bool RpgTradeUsefulTrigger::isFriend(Player* player)
{
    if (ai->IsAlt() && GetMaster() == player)
        return true;

    if (PlayerbotAIStorage::Instance().GetAI(player) && PlayerbotAIStorage::Instance().GetAI(player)->GetMaster() == bot && PlayerbotAIStorage::Instance().GetAI(player)->IsAlt())
        return true;

    if (player->GetGuildId() && player->GetGuildId() == bot->GetGuildId())
        return true;

    if (bot->GetGroup() == player->GetGroup() && !urand(0, 5))
        return true;

    if (!urand(0, 20))
        return true;

    return false;
}

bool RpgTradeUsefulTrigger::IsActive()
{
    // Issue #872: autonomous alts never trade (B9).
    if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return false;
    GuidPosition guidP(getGuidP());

    if (!guidP.IsPlayer())
        return false;

    Player* player = guidP.GetPlayer();


    if (!player)
        return false;

    if (player->GetTrader() == bot && bot->GetTrader() == player) //Continue trading please.
        return true;

    if (!isFriend(player))
        return false;

    if (!player->IsWithinLOSInMap(bot))
        return false;

    //Trading with someone else
    if (player->GetTrader() && player->GetTrader() != bot)
        return false;

    if (bot->GetTrader() && bot->GetTrader() != player)
        return false;

    if (AI_VALUE(std::list<Item*>, "items useful to give").empty())
        return false;

    return true;
}

bool RpgEnchantTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.IsPlayer())
        return false;

    Player* player = guidP.GetPlayer();


    if (!player)
        return false;

    //if (player->GetTrader() == bot && bot->GetTrader() == player) //Continue trading please.
    //    return true;

    if (!isFriend(player))
        return false;

    if (!player->IsWithinLOSInMap(bot))
        return false;

    //Trading with someone else
    //if (player->GetTrader() && player->GetTrader() != bot)
     //   return false;

    //if (bot->GetTrader() && bot->GetTrader() != player)
    //    return false;

    if (AI_VALUE(std::list<Item*>, "items useful to enchant").empty())
        return false;

    return true;
}

bool RpgDuelTrigger::IsActive()
{
    if(!ai->HasStrategy("start duel", BotState::BOT_STATE_NON_COMBAT))
        return false;

    // Less spammy duels
    if (bot->GetLevel() < 3)
        return false;

    if (ai->HasRealPlayerMaster())
    {
        // do not auto duel if master is not afk
        if (ai->GetMaster() && !ai->GetMaster()->isAFK())
            return false;
    }

    // do not auto duel with low hp
    if (AI_VALUE2(uint8, "health", "self target") < 90)
        return false;

    GuidPosition guidP(getGuidP());

    if (!guidP.IsPlayer())
        return false;

    Player* player = guidP.GetPlayer();

    if (!player)
        return false;

    if (player->GetLevel() > bot->GetLevel() + 3)
        return false;

    if (bot->GetLevel() > player->GetLevel() + 10)
        return false;

    // caster or target already have requested duel
    if ((bot && bot->duel != nullptr) || (player && player->duel != nullptr) || !player->GetSocial() || IsIgnoredBy(player, bot))
        return false;

    AreaTableEntry const* targetAreaEntry = sAreaTableStore.LookupEntry(sServerFacade.GetAreaId(player));
    if (targetAreaEntry && !targetAreaEntry->GetFlags().HasFlag(AreaFlags::AllowDueling))
    {
        // Dueling isn't allowed here
        return false;
    }

    if (!AI_VALUE(std::list<ObjectGuid>, "all targets").empty())
        return false;

    return true;
}

bool RpgItemTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (guidP.IsPlayer())
        return false;

    std::list<Item*> questItems = AI_VALUE2(std::list<Item*>, "inventory items", "quest");

    for (auto item : questItems)
    {
        if (AI_VALUE2(bool, "can use item on", Qualified::MultiQualify({ std::to_string(item->GetTemplate()->GetId()),guidP.to_string() }, ",")))
            return true;
    }

    return false;
}

bool RandomJumpTrigger::IsActive()
{
    return bot->IsInWorld() && ai->HasPlayerNearby() && !ai->IsJumping() && frand(0.0f, 1.0f) < sPlayerbotAIConfig.jumpRandomChance;
}

bool RpgGossipTalkTrigger::IsActive()
{
    GuidPosition guidP(getGuidP());

    if (!guidP.IsCreature())
        return false;

    // A hired companion never opens gossip on its own at a <Mercenary Hire>
    // recruiter. Pool bots and owned alts are untouched.
    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) &&
        TortoiseBots::IsHireQuestRecruiterEntry((uint32)guidP.GetEntry()))
        return false;

    Creature* creature = guidP.GetCreature(bot->GetInstanceId());

    if (!creature)
        return false;

    if (!CreatureHasGossipMenu(creature, guidP.GetCreatureTemplate()))
        return false;

    if (!creature->IsGossip())
        return false;

    PrepareGossipMenu(bot, creature);

    if (!bot->PlayerTalkClass)
        return false;

    GossipMenu& menu = bot->PlayerTalkClass->GetGossipMenu();

    if (!menu.GetMenuItemCount())
        return false;

    return true;
}

bool RpgCampTrigger::IsActive()
{
    if (!ai || !bot)
        return false;

    PlayerbotAI::CampSessionState& state = ai->GetCampState();
    if (!bot->IsAlive())
    {
        if (state.phase != PlayerbotAI::CampPhase::Idle)
            ai->AbandonCamp("dead");
        return false;
    }

    if (state.phase != PlayerbotAI::CampPhase::Idle)
        return true;

    if (sServerFacade.IsInCombat(bot) || !ai->IsAutonomousCampEligible())
        return false;

    uint32 const now = WorldTimer::getMSTime();
    if (state.cooldownUntilMs && now < state.cooldownUntilMs)
        return false;
    if (state.lastScanMs && (now - state.lastScanMs) < TortoiseBots::CAMP_SCAN_COOLDOWN_MS)
        return false;
    state.lastScanMs = now;

    std::optional<TortoiseBots::CampSpot> spot = sCampMgr.FindNearestSpot(
        bot->GetMapId(),
        bot->GetPositionX(),
        bot->GetPositionY(),
        bot->GetPositionZ(),
        TortoiseBots::CAMP_SPOT_DETECT_RANGE_YD);
    if (!spot)
        return false;

    static uint32 const tentEntries[] = {
        TortoiseBots::CAMP_TENT_GO_ALLIANCE,
        TortoiseBots::CAMP_TENT_GO_HORDE,
        TortoiseBots::CAMP_TENT_GO_ALT_1,
        TortoiseBots::CAMP_TENT_GO_ALT_2
    };
    float const searchRange = TortoiseBots::CAMP_SPOT_DETECT_RANGE_YD + TortoiseBots::CAMP_TENT_EXCLUSION_RANGE_YD;
    bool tentNearby = false;
    for (uint32 entry : tentEntries)
    {
        if (GameObject* go = bot->FindNearestGameObject(entry, searchRange))
        {
            if (go->isSpawned() && go->GetDistance(spot->x, spot->y, spot->z) <= TortoiseBots::CAMP_TENT_EXCLUSION_RANGE_YD)
            {
                tentNearby = true;
                break;
            }
        }
    }

    // The spot is inside the camp scan radius (40 yd), so the unit's own outdoor flag answers for it: ForeverCore
    // keeps no point query (Object::IsOutdoors is updated from the vmaps per unit).
    bool const outdoors = IsOutdoors(bot);
    bool const blockedZone = TortoiseBots::IsCampBlockedZone(spot->zoneId ? spot->zoneId : bot->GetZoneId());

    if (tentNearby)
    {
        if (!TortoiseBots::ShouldJoinExistingCamp(
                true,
                true,
                bot->IsInWater(),
                outdoors,
                blockedZone,
                sPlayerbotAIConfig.campJoinChancePct,
                urand(0, 99)))
        {
            state.cooldownUntilMs = now + TortoiseBots::CAMP_ROLL_RETRY_COOLDOWN_MS;
            return false;
        }

        state.phase = PlayerbotAI::CampPhase::MovingToSpot;
        state.isJoiner = true;
        state.moveStartedMs = now;
        if (!state.hasSavedRestBonus)
        {
            state.savedRestBonus = bot->GetRestMgr().GetRestBonus(REST_TYPE_XP);
            state.hasSavedRestBonus = true;
        }
        state.stayCapMs = TortoiseBots::ComputeJoinSitDurationMs(
            sPlayerbotAIConfig.campJoinMinSec,
            sPlayerbotAIConfig.campJoinMaxSec,
            urand(0, 10000));
        state.spotId = spot->id;
        state.mapId = spot->map;
        state.zoneId = spot->zoneId ? spot->zoneId : bot->GetZoneId();
        state.x = spot->x;
        state.y = spot->y;
        state.z = spot->z;
        state.orientation = spot->orientation;
        state.spotName = spot->name;
        sLog.outDetail("TortoiseBots: [Camp] %s: join -> MovingToSpot (spot %u: %s).",
            bot->GetName().c_str(), state.spotId, state.spotName.c_str());
        return true;
    }

    if (bot->GetSpellHistory()->HasCooldown(TortoiseBots::CAMP_TENT_SPELL_ID) ||
        !bot->HasItemCount(TortoiseBots::CAMP_TENT_ITEM_ID, 1))
        return false;

    time_t const gameTime = GameTime::GetGameTime();
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &gameTime);
#else
    localtime_r(&gameTime, &tmBuf);
#endif
    bool const isNight = TortoiseBots::IsCampNightHour(static_cast<uint32_t>(tmBuf.tm_hour));
    uint32_t const chancePct = TortoiseBots::EffectiveCampChancePct(
        sPlayerbotAIConfig.campChancePct,
        sPlayerbotAIConfig.campNightChancePct,
        isNight);

    if (!TortoiseBots::ShouldStartCampAtSpot(
            true,
            false,
            true,
            true,
            bot->IsInWater(),
            outdoors,
            blockedZone,
            chancePct,
            urand(0, 99)))
    {
        state.cooldownUntilMs = now + TortoiseBots::CAMP_ROLL_RETRY_COOLDOWN_MS;
        return false;
    }

    auto snapGroundZ = [player = bot](float x, float y, float z) -> float
    {
        if (Map* map = player->GetMap())
        {
            float const floor = GroundHeight(map, x, y, z + 5.0f);
            if (floor > INVALID_HEIGHT)
                return floor;
        }
        return z;
    };

    TortoiseBots::CampPoint const castPt = TortoiseBots::ComputeTentCastPoint(spot->x, spot->y, spot->z, spot->orientation);
    TortoiseBots::CampPoint const firePt = TortoiseBots::ComputeFireCastPoint(spot->x, spot->y, spot->z, spot->orientation);
    TortoiseBots::CampPoint const seatPt = TortoiseBots::ComputeOwnerSeatPoint(spot->x, spot->y, spot->z, spot->orientation);
    float const castZ = snapGroundZ(castPt.x, castPt.y, castPt.z);
    float const fireZ = snapGroundZ(firePt.x, firePt.y, firePt.z);
    float const seatZ = snapGroundZ(seatPt.x, seatPt.y, seatPt.z);
    if (!TortoiseBots::IsCampTerrainLevel(castZ, fireZ, seatZ))
    {
        state.cooldownUntilMs = now + TortoiseBots::CAMP_ROLL_RETRY_COOLDOWN_MS;
        sLog.outDetail("TortoiseBots: [Camp] %s: skipped spot %u (%s) due to slope (castZ=%.1f fireZ=%.1f seatZ=%.1f).",
            bot->GetName().c_str(), spot->id, spot->name.c_str(), castZ, fireZ, seatZ);
        return false;
    }

    state.phase = PlayerbotAI::CampPhase::MovingToSpot;
    state.isJoiner = false;
    state.moveStartedMs = now;
    if (!state.hasSavedRestBonus)
    {
        state.savedRestBonus = bot->GetRestMgr().GetRestBonus(REST_TYPE_XP);
        state.hasSavedRestBonus = true;
    }
    state.stayCapMs = sPlayerbotAIConfig.campSitDurationSec * 1000;
    state.spotId = spot->id;
    state.mapId = spot->map;
    state.zoneId = spot->zoneId ? spot->zoneId : bot->GetZoneId();
    state.x = spot->x;
    state.y = spot->y;
    state.z = spot->z;
    state.orientation = spot->orientation;
    state.spotName = spot->name;
    sLog.outDetail("TortoiseBots: [Camp] %s: start -> MovingToSpot (spot %u: %s).",
        bot->GetName().c_str(), state.spotId, state.spotName.c_str());
    return true;
}
