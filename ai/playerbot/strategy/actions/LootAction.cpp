
#include "playerbot/playerbot.h"
#include "host/TbSpellHelpers.h"
#include "host/TbGuidKey.h"
#include "host/TbLootHelpers.h"
#include "host/TbQuestHelpers.h"
#include "../../policy/loot/SkinningLootPolicy.h"
#include "../../policy/loot/LootWindowPolicy.h"
#include "../../policy/loot/LootHistoryPolicy.h"
#include "../../policy/loot/LootSlotRightPolicy.h"
#include "../../policy/loot/CorpseLootPolicy.h"
#include "../../policy/loot/GameObjectPickupPolicy.h"
#include "../../policy/loot/LootRollPolicy.h"
#include "LootAction.h"
#include "LootAddonPush.h"
#include "LootRollAction.h"
#include "playerbot/CastKeepsRunningPolicy.h"

#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/LootStrategyValue.h"
#include "playerbot/strategy/values/LootValues.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/quest/QuestLogPolicy.h"
#include "playerbot/strategy/values/SharedValueContext.h"
#include "../../../../runtime/RemoteCommanderTasks.h"
#include "../../../../runtime/CommandedGroupQuery.h"
#include "playerbot/GuildOrderSources.h"
#include "../../../../runtime/GuildOrderStore.h"


using namespace ai;

bool LootAction::Execute(Event& event)
{
    // The gather cast clears the loot target when it starts, so without this
    // the chain re-selected the node mid-cast and "open loot" re-fired into
    // the cast gate every tick, burning the three open attempts before the
    // running cast finished (#1062).
    if (ai::LootChainBlockedByCast(bot->IsNonMeleeSpellCast(false, true, true)))
        return false;

    if (!AI_VALUE(bool, "has available loot"))
        return false;

    LootObject prevLoot = AI_VALUE(LootObject, "loot target");

    // The stack already dropped corpses this bot may not loot (round robin, another player's
    // tap) and corpses out of the master's safe range, so the nearest remaining entry is the
    // target. Re-filtering here duplicated those rules, and when they drifted apart the loot
    // action kept firing without ever selecting anything.
    LootObject lootObject = AI_VALUE(LootObjectStack*, "available loot")->GetLoot(sPlayerbotAIConfig.lootDistance);

    if (lootObject.IsEmpty())
    {
        // The stack filtered to nothing (stale corpses, master-range, TTL):
        // the trigger cache still offers "loot" for up to 5 s, and every
        // tick failed at full speed (ACTION_LOOP). Reset the caches so the
        // next tick re-evaluates instead of failing again on the same stale
        // answer.
        RESET_AI_VALUE(LootObject, "loot target");
        RESET_AI_VALUE(bool, "has available loot");
        return false;
    }

    bool released = false;
    if (!prevLoot.IsEmpty() && prevLoot.guid != lootObject.guid)
    {
        tbhost::loot::ReleaseWindow(bot, prevLoot.guid);
        released = true;
    }

    sLog.outDebug("[BOT LOOT] %s: select target=%llu (prev=%llu released=%d)",
        (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid), (unsigned long long)tbhost::GuidKey(prevLoot.guid), released ? 1 : 0);

    context->GetValue<LootObject>("loot target")->Set(lootObject);
    return true;
}

enum ProfessionSpells
{
    HERB_GATHERING               = 2366,
    MINING                       = 2575,
    SKINNING                      = 8613
};

bool OpenLootAction::Execute(Event& event)
{
    // First, before any early return: LastRefusal() names this call's refusal or none, never an earlier call's.
    refusal = nullptr;
    // mod-playerbots parity (OpenLootAction::Execute): never re-issue the
    // gather cast while one is running. The failure count below must not see
    // this tick either, or the three-strike abandon wedged the node before
    // the running cast finished (#1062).
    if (ai::LootChainBlockedByCast(bot->IsNonMeleeSpellCast(false, true, true)))
        return false;

    LootObject lootObject = AI_VALUE(LootObject, "loot target");
    // DoLoot re-validates the object (Refresh), which empties lootObject.guid when it is
    // no longer lootable; keep the guid the attempt was made on.
    ObjectGuid const lootGuid = lootObject.guid;

    // A bot in a commanded group opens a chest or quest object only on the commander's
    // order (that order watches the object): a chest it picked before the bind
    // is dropped, not opened. The stack offers no other chest (OrderByDistance); the node
    // its own gather sweep queued is its own, so the two rules agree.
    if (lootGuid.IsGameObject())
    {
        uint32 onlyItem = 0;
        bool const ordered = TortoiseBots::RemoteCommander::LootOrders().Watching(
            tbhost::GuidKey(bot->GetGUID()), tbhost::GuidKey(lootGuid), onlyItem);
        if (!TortoiseBots::RemoteCommander::OwnLootTakesObject(true,
                !ordered && TortoiseBots::BotCommands::IsInCommandedGroup(bot), ordered,
                lootObject.skillId != SKILL_NONE))
        {
            context->GetValue<LootObject>("loot target")->Set(LootObject());
            return false;
        }
    }

    stoppedForCast = false;
    // The duration is a member: a corpse open set it to lootDelay, and a cast
    // must not inherit that (or any earlier value) as its sleep.
    SetDuration(sPlayerbotAIConfig.reactDelay);
    bool result = DoLoot(lootObject);

    // A cast on the object (gather, skin, open) sleeps through its cast time,
    // like any cast action; waking after 1 s let "update follow" walk the bot
    // off the node and the core cancelled the cast (#1062).
    {
        Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        uint32 const castMs = (result && cast && cast->getState() == SPELL_STATE_PREPARING && cast->GetCastTime() > 0)
            ? ai->GetSpellCastDuration(cast) : 0;
        SetDuration(ai::DecideOpenLootDuration(result, castMs, GetDuration()));
    }
    LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");

    // Bounded give-up: count every open attempt per object on the stack's failure memory
    // (the same one "move to loot" uses for unreachable corpses). A failed DoLoot
    // ("not now": failed cast, contended game object, no opening spell) is an attempt,
    // and so is a "successful" one: for a skin/herb/ore/lock open, success only means the
    // cast started, and a CMSG_LOOT only means the request was sent. When that cast never
    // completes or the server refuses the window, the object stays gatherable, the next
    // "add gathering loot"/"add all loot" sweep re-queues it, and the bot cycled
    // open -> add -> select -> open on the spot for minutes (live: 11 of 108 standstill runs
    // of 3+ min, no loot and no skill-up). StoreLootAction forgets the count once a window
    // pays out, so only opens that never yield anything add up; after three the object is
    // abandoned for 120 s and the bot moves on. Player-ordered looting only issues the
    // action once per order, so a counter that needs repeated attempts can never veto a
    // fresh order.
    // A stop before the cast (DoLoot, StopForObjectCast) is no attempt: the
    // cast comes on the next tick.
    if (!lootGuid.IsEmpty() && lootStack && !stoppedForCast)
        lootStack->NoteApproachFailure(lootGuid);

    // An object the bot cannot loot (IsLootPossible named why) is dropped like a finished open, but the action reports the
    // refusal: it used to answer true with no cast and no window, and an ordered chest read that as an open under way (#874).
    ai::OpenLootEnd const end = ai::DecideOpenLootEnd(result, refusal != nullptr);
    if (end.dropTarget)
    {
        if (lootStack)
            lootStack->Remove(lootGuid);
        context->GetValue<LootObject>("loot target")->Set(LootObject());
        return end.answer;
    }

    if (!lootGuid.IsEmpty() && lootStack && lootStack->IsAbandoned(lootGuid))
    {
        sLog.outDebug("[BOT LOOT] %s: giving up on guid=%llu after repeated failed opens",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootGuid));
        lootStack->Remove(lootGuid);
        context->GetValue<LootObject>("loot target")->Set(LootObject());
    }
    return false;
}

bool OpenLootAction::DoLoot(LootObject& lootObject)
{
    if (lootObject.IsEmpty())
        return false;

    sLog.outDebug("[BOT LOOT] %s: DoLoot target=%llu", (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid));

    Creature* creature = ai->GetCreature(lootObject.guid);

    // Re-confirm the creature is still a fresh, lootable corpse before sending CMSG_LOOT.
    // The cached UNIT_DYNFLAG_LOOTABLE can lag behind a corpse that has despawned or
    // respawned while the bot was busy chain-killing (corpses age up to 30s in the loot
    // stack). A stale entry makes the server reply with a loot error (DIDNT_KILL) and the
    // bot kneel/abort on a non-corpse. Same predicate LootObjectStack::Refresh uses.
    if (creature && sServerFacade.getDeathState(creature) != CORPSE)
    {
        sLog.outDebug("[BOT LOOT] %s: not a fresh CORPSE (deathstate=%d), dropping guid=%llu",
            (bot->GetName()).c_str(), (int)sServerFacade.getDeathState(creature), (unsigned long long)tbhost::GuidKey(lootObject.guid));
        AI_VALUE(LootObjectStack*, "available loot")->Remove(lootObject.guid);
        RESET_AI_VALUE(LootObject, "loot target");
        return false;
    }

    // Gate the loot send on the SERVER's exact loot-range rule (LootObject::IsInLootRange: 3D
    // GetMaxLootDistance for corpses, INTERACTION_DISTANCE for game objects). The old creature
    // gate here was 3D but "can loot" still compared 2D distance, so on a slope the bot fired
    // CMSG_LOOT from a few yards above/below a corpse it had not reached, the server replied
    // TOO_FAR, and the same 8.0-priority action re-fired every tick while "move to loot" (7.0)
    // never got to walk the last yards.
    if (!lootObject.IsInLootRange(bot))
    {
        if (creature)
            sLog.outDebug("[BOT LOOT] %s: not in loot range (dist2d=%.1f maxLoot=%.1f), keep approaching guid=%llu",
                (bot->GetName()).c_str(), sServerFacade.GetDistance2d(bot, creature), 30.0f, (unsigned long long)tbhost::GuidKey(lootObject.guid));
        else
            sLog.outDebug("[BOT LOOT] %s: not in loot range, keep approaching guid=%llu",
                (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid));
        return false;
    }

    // Items first, also on a corpse the core already flagged skinnable: skinning is refused
    // while any corpse loot is left (Spell::CheckCast -> SPELL_FAILED_TARGET_NOT_LOOTED), so the
    // old !UNIT_FLAG_SKINNABLE requirement made beast corpses unlootable (non-skinners ignored
    // them) and left skinners casting Skinning on an unlooted corpse every tick forever.
    // ai::CorpseHasBodyLootFor also matches the viewer's own loot right, so an allowed corpse
    // without the raw flag (its only loot left this bot's quest item) sends CMSG_LOOT here,
    // not a skinning/gather spell.
    if (creature && ai::CorpseHasBodyLootFor(bot, creature))
    {
        // Dismount in the open step (mod-playerbots LootAction.cpp): "loot available"
        // selects loot while mounted, so this is where a mounted bot gets off.
        if (bot->IsMounted())
            ai->Unmount();

        if (!lootObject.IsLootPossible(bot, &refusal)) //Clear loot if bot can't loot it (Execute drops the target).
        {
            sLog.outDebug("[BOT LOOT] %s: IsLootPossible=false (%s) on lootable corpse, clearing (corpse stays lootable -> may re-add)",
                (bot->GetName()).c_str(), refusal);
            return false;
        }

        sLog.outDebug("[BOT LOOT] %s: loot ctx guid=%llu alive=%d tapped=%d dist2d=%.1f maxLoot=%.1f",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid),
            creature->IsAlive() ? 1 : 0, (creature)->isTappedBy(bot) ? 1 : 0,
            sServerFacade.GetDistance2d(bot, creature), 30.0f);

        sLog.outDebug("[BOT LOOT] %s: sending CMSG_LOOT (crouch emote) guid=%llu lootDelay=%u",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid), sPlayerbotAIConfig.lootDelay);

        // Open the window (T: the packet; F: the core's own handler and the "loot response" event, TbCompat_I2.h). A corpse the core
        // refuses to open (F sends nothing back) is a failed open: false, counted by OpenLootAction's attempt memory.
        bool const windowOpened = tbhost::loot::OpenWindow(ai, bot, lootObject.guid);
        SetDuration(sPlayerbotAIConfig.lootDelay);

        if ((bot && bot->GetSession() && !bot->GetSession()->IsBot()))
        {
            WorldPacket data(SMSG_EMOTE, 4 + 8);
            data << uint32(EMOTE_ONESHOT_LOOT);
            data << bot->GetGUID();
            bot->GetSession()->SendPacket(&data);
        }

        return windowOpened;
    }

    // The corpse's skin (a cast and the window that follows) is ported; herb and ore nodes through this open path are not ("loot: game objects,
    // pickpocketing and disenchant loot"); a chest is (slice 9: the opening cast, its window read like a corpse's). False = the open failed, which
    // OpenLootAction counts and abandons after three tries.
    if (tbhost::loot::GatherUnported(ai->GetWorldObject(lootObject.guid)))
        return false;

    if (creature)
    {
        SkillType skill = (SkillType)tbhost::loot::RequiredLootSkill(creature->GetCreatureTemplate());
        sLog.outDebug("[BOT LOOT] %s: gather/skin path skill=%u reqValue=%u", (bot->GetName()).c_str(), skill, lootObject.reqSkillValue);
        if (!CanOpenLock(skill, lootObject.reqSkillValue))
        {
            sLog.outDebug("[BOT LOOT] %s: CanOpenLock=false (skill %u), abort", (bot->GetName()).c_str(), skill);
            return false;
        }

        switch (skill)
        {
        case SKILL_ENGINEERING:
            return false;
        case SKILL_HERBALISM:
            return ai->HasSkill(SKILL_HERBALISM) ? ai->CastSpell(HERB_GATHERING, creature) : false;
        case SKILL_MINING:
            return ai->HasSkill(SKILL_MINING) ? ai->CastSpell(MINING, creature) : false;
        default:
            return ai->HasSkill(SKILL_SKINNING) ? ai->CastSpell(SKINNING, creature) : false;
        }
    }

    // Dismount for a game-object node like the corpse path above: a bot that
    // rode to its node would otherwise burn its approach failures on casts
    // that never start, the node is abandoned, and the travel action
    // re-walks the same last yards.

    if (bot->IsMounted())
        ai->Unmount();
    if (lootObject.skillId != SKILL_NONE)
        ai->RemoveShapeshift();

    GameObject* go = ai->GetGameObject(lootObject.guid);
    // A chest stays GO_ACTIVATED while any rolled item remains unlooted (DoLootRelease only
    // leaves that state once the loot is fully taken), so the win the core kept for this bot
    // is opened again while activated; every other activated object or running door is refused.
    if (go && go->GetGoState() == GO_STATE_ACTIVE)
        return false;
    if (go && go->getLootState() != GO_READY &&
        !ai::AllowActivatedChestLoot(go->GetGoType() == GAMEOBJECT_TYPE_CHEST,
            go->getLootState() == GO_ACTIVATED, LootObject::HoldsWonLoot(bot, go)) &&
        !LootObject::ReopenableByOrder(bot, go, lootObject.playerOrder))
        return false;

    // The cast on the object (Opening, Mining, Herb Gathering, a key) breaks on
    // the first step, and a bot that just walked here may still be on its last
    // yards. Stop it and cast on a later tick, once it stands still.
    if (ai->StopForObjectCast())
    {
        stoppedForCast = true;
        sLog.outDebug("[BOT LOOT] %s: still moving, stopped before the cast on guid=%llu", (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(lootObject.guid));
        return false;
    }

    if (lootObject.skillId == SKILL_MINING)
        return ai->HasSkill(SKILL_MINING) ? ai->CastSpell(MINING, bot) : false;

    if (lootObject.skillId == SKILL_HERBALISM)
    {
        // herb-like quest objects
        bool isForQuest = false;
        if (go && sObjectMgr->IsGameObjectForQuests(lootObject.guid.GetEntry()))
        {
            if (go->ActivateToQuest(bot))
            {
                std::list<uint32> lootItems = GAI_VALUE2_COMPAT(std::list<uint32>, "entry loot list", -1*int32(go->GetEntry()));
                isForQuest = !lootItems.empty() || go->getLootState() != GO_READY;
            }
        }

        if (!isForQuest)
        {
            return ai->HasSkill(SKILL_HERBALISM) ? ai->CastSpell(HERB_GATHERING, bot) : false;
        }
    }

    uint32 spellId = GetOpeningSpell(lootObject);
    if (!spellId)
    {
        sLog.outDebug("[BOT LOOT] %s: GO no opening spell, abort", (bot->GetName()).c_str());
        return false;
    }

    if (!lootObject.IsLootPossible(bot, &refusal)) //Clear loot if bot can't loot it (Execute drops the target).
    {
        sLog.outDebug("[BOT LOOT] %s: GO IsLootPossible=false (%s), clearing", (bot->GetName()).c_str(), refusal);
        return false;
    }

    sLog.outDebug("[BOT LOOT] %s: GO opening with spell=%u guid=%llu", (bot->GetName()).c_str(), spellId, (unsigned long long)tbhost::GuidKey(lootObject.guid));

    //Keys need to use the key
    if (spellId == sPlayerbotAIConfig.openGoSpell && go && lootObject.reqItem && bot->HasItemCount(lootObject.reqItem,1,false))
    {
        return ai->DoSpecificAction("use", Event("do loot", chat->formatQItem(lootObject.reqItem) + " " + chat->formatGameobject(go)));
    }

    return ai->CastSpell(spellId, bot);
}

uint32 OpenLootAction::GetOpeningSpell(LootObject& lootObject)
{
    GameObject* go = ai->GetGameObject(lootObject.guid);
    if (go && sServerFacade.isSpawned(go))
        return GetOpeningSpell(lootObject, go);

    return 0;
}

uint32 OpenLootAction::GetOpeningSpell(LootObject& lootObject, GameObject* go)
{
    for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
    {
        uint32 spellId = itr->first;

		if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled || TbSpellHelpers::IsPassive(spellId))
			continue;

		if (spellId == MINING || spellId == HERB_GATHERING)
			continue;

		SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
		if (!pSpellInfo)
			continue;

        if (CanOpenLock(lootObject, pSpellInfo, go))
            return spellId;
    }

    uint32 foundSpellId = 0;
    sSpellMgr->ForEachSpellInfo([&](SpellInfo const* pSpellInfo)
    {
        if (foundSpellId || !pSpellInfo || pSpellInfo->Difficulty != DIFFICULTY_NONE)
            return;

        if (pSpellInfo->Id == MINING || pSpellInfo->Id == HERB_GATHERING)
            return;

        if (CanOpenLock(lootObject, pSpellInfo, go))
            foundSpellId = pSpellInfo->Id;
    });
    if (foundSpellId)
        return foundSpellId;

    return sPlayerbotAIConfig.openGoSpell;
}

bool OpenLootAction::CanOpenLock(LootObject& lootObject, SpellInfo const* pSpellInfo, GameObject* go)
{
    auto const& effects = pSpellInfo->GetEffects();
    size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
    for (size_t effIndex = 0; effIndex < effectCount; effIndex++)
    {
        if (effects[effIndex].Effect != SPELL_EFFECT_OPEN_LOCK && effects[effIndex].Effect != SPELL_EFFECT_SKINNING)
            return false;

        uint32 lockId = go->GetGOInfo()->GetLockId();
        if (!lockId)
            return false;

        LockEntry const *lockInfo = sLockStore.LookupEntry(lockId);
        if (!lockInfo)
            return false;

        bool reqKey = false;                                    // some locks not have reqs

        for(int j = 0; j < 8; ++j)
        {
            switch(lockInfo->Type[j])
            {
            /*
            case LOCK_KEY_ITEM:
                return true;
            */
            case LOCK_KEY_SKILL:
                {
                    if(uint32(effects[effIndex].MiscValue) != lockInfo->Index[j])
                        continue;

                    uint32 skillId = SkillByLockType(LockType(lockInfo->Index[j]));
                    if (skillId == SKILL_NONE)
                        return true;

                    if (CanOpenLock(skillId, lockInfo->Skill[j]))
                        return true;
                }
            }
        }
    }

    return false;
}

bool OpenLootAction::CanOpenLock(uint32 skillId, uint32 reqSkillValue)
{
    uint32 skillValue = bot->GetSkillValue(skillId);
    return skillValue >= reqSkillValue || !reqSkillValue;
}

// The gathering skill a game object's lock asks for (herbalism / mining / ...), i.e. the value
// LootObject::Refresh derives when it classifies the node. Refresh only looks at an object that
// is still GO_READY, so it returns nothing for the node whose loot window is open right now.
uint32 ai::GetNodeGatherSkill(GameObject* go)
{
    if (!go)
        return SKILL_NONE;

    LockEntry const* lockInfo = sLockStore.LookupEntry(go->GetGOInfo()->GetLockId());
    if (!lockInfo)
        return SKILL_NONE;

    for (int i = 0; i < 8; ++i)
    {
        if (lockInfo->Type[i] != LOCK_KEY_SKILL)
            continue;

        if (uint32 skillId = SkillByLockType(LockType(lockInfo->Index[i])))
            return skillId;
    }

    return SKILL_NONE;
}

// Where one loot window came from, for the history row: the corpse, chest or
// gathering node name the addon shows. The object's live name wins (it carries
// any rename), the template name is the fallback once the object is gone. A
// skin keeps its corpse: the GatherLoot row already says it was skinned.
static void DescribeLootSource(PlayerbotAI* ai, ObjectGuid guid, uint32 gatherSkill,
    std::string& type, std::string& name)
{
    type = "other";
    name.clear();

    if (guid.IsCreature())
    {
        type = "corpse";
        if (Creature* creature = ai->GetCreature(guid))
            name = creature->GetName();
        if (name.empty())
            if (CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(guid.GetEntry()))
                name = (info)->Name;
        return;
    }

    GameObjectTemplate const* goInfo = nullptr;
    if (GameObject* go = ai->GetGameObject(guid))
        goInfo = go->GetGOInfo();
    if (!goInfo)
        goInfo = sObjectMgr->GetGameObjectTemplate(guid.GetEntry());

    if (goInfo && goInfo->type == GAMEOBJECT_TYPE_CHEST)
        type = "chest";
    else if (gatherSkill != SKILL_NONE)
        type = "gathering";
    else if (guid.IsGameObject())
        type = "object";

    if (goInfo)
        name = goInfo->name;
}


bool StoreLootAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    WorldPacket p(event.GetPacket()); // (8+1+4+1+1+4+4+4+4+4+1)
    ObjectGuid guid;
    uint8 loot_type = 0;
    uint32 gold = 0;
    uint8 items = 0;
    uint8 lootError = 0;

    // The head of the loot response: T reads it from SMSG_LOOT_RESPONSE; F's event carries only the corpse guid and the money
    // comes from the core's Loot object (LootWindowReadCompat, TbCompat_I2.h). False = no window (T: a loot error packet).
    if (!tbhost::loot::ReadWindow(bot, p, guid, loot_type, gold, items, lootError))
    {
        // Not a loot response but a loot ERROR packet from Player::SendLootError:
        // [guid][uint8 loot_type=0][uint8 errorCode]. A real loot response (even an empty
        // one) always carries the gold + item-count block, so size <= 10 means the server
        // rejected the loot. Decode the trailing error byte so the rejection isn't a mystery.

        const char* errName =
            lootError == 0 ? "DIDNT_KILL/no-permission" :
            lootError == 4 ? "TOO_FAR" : "other";
        sLog.outDebug("[BOT LOOT] %s: loot REJECTED guid=%llu error=%u (%s)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), lootError, errName);

        // Drop the corpse so the bot stops retrying a loot the server won't grant. Abandon it
        // rather than just unqueue it: the core still shows it lootable, so "add all loot"
        // re-queued it on the next sweep and the refused open repeated on the same spot. A
        // player's explicit loot order is only unqueued, so the order is never silently
        // vetoed by a transient refusal (TOO_FAR, a scripted mob not yet lootable).
        LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
        if (DecideAfterLootWindow(true, false, lootStack->TakePlayerOrder(guid)) == LootWindowVerdict::Abandon)
            lootStack->Abandon(guid);
        else
            lootStack->Remove(guid);
        RESET_AI_VALUE(LootObject, "loot target");
        // A remote commander's loot order waits for this window: tell it the server refused.
        TortoiseBots::RemoteCommander::LootOrders().NoteWindowEnd(tbhost::GuidKey(bot->GetGUID()),
            tbhost::GuidKey(guid), true);
        return false;
    }

    sLog.outDebug("[BOT LOOT] %s: StoreLoot guid=%llu type=%u gold=%u items=%u",
        (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), loot_type, gold, items);

    // Profession loot is worth its own event: a StoreLootAction row cannot be told apart from
    // ordinary corpse loot afterwards, and skinning/gathering had no telemetry at all - the
    // "zero leather in five weeks" reading had to be dug out of item ids in loot.log. The wire
    // loot_type cannot identify a skin (#403): the core rewrites LOOT_SKINNING to LOOT_PICKPOCKETING
    // for the 1.12 client (Player::SendLoot), so every skin arrives as LOOT_PICKPOCKETING. The
    // server-side Loot still carries the real type (loot->loot_type), which is what marks a skin.
    // A node window (herb, ore, opened chest) also arrives as LOOT_SKINNING (EffectOpenLock), so a
    // game object's skill comes from its lock, never from the loot type.

    Loot* loot = tbhost::loot::WindowOf(bot, guid);

    if (!loot)
    {
        sLog.outDebug("[BOT LOOT] %s: StoreLoot GetLoot returned null, releasing to avoid crouch loop", (bot->GetName()).c_str());
        // Release the corpse so the bot stops the loot (kneel) animation instead of staying
        // crouched forever, and drop it from the loot stack so it isn't retried next tick.
        tbhost::loot::ReleaseWindow(bot, guid);
        AI_VALUE(LootObjectStack*, "available loot")->Remove(guid);
        RESET_AI_VALUE(LootObject, "loot target");
        TortoiseBots::RemoteCommander::LootOrders().NoteWindowEnd(tbhost::GuidKey(bot->GetGUID()),
            tbhost::GuidKey(guid), true);
        return false;
    }

    static_assert((uint32)LOOT_SKINNING == ai::kSkinningLootType, "SkinningLootPolicy kSkinningLootType drifted from core LOOT_SKINNING");
    static_assert((uint32)SKILL_HERBALISM == ai::kHerbalismSkillId, "SkinningLootPolicy kHerbalismSkillId drifted from core SKILL_HERBALISM");
    static_assert((uint32)SKILL_MINING == ai::kMiningSkillId, "SkinningLootPolicy kMiningSkillId drifted from core SKILL_MINING");
    static_assert((uint32)SKILL_SKINNING == ai::kSkinningSkillId, "SkinningLootPolicy kSkinningSkillId drifted from core SKILL_SKINNING");
    LootType const internalLootType = LootAccess(loot).lootType();
    uint32 gatherSkill = ai::DecideGatherSkillForLoot((uint32)internalLootType, guid.IsGameObject(),
        guid.IsGameObject() ? ai::GetNodeGatherSkill(ai->GetGameObject(guid)) : (uint32)SKILL_NONE);

    uint32 itemsTaken = 0;

    // A remote commander's loot order on this very object (cmd loot / cmd open): an explicit
    // order takes its item (or everything the group rules give this bot) without the strategy's
    // loot filter, and the window reports what it took.
    uint64 const botRaw = tbhost::GuidKey(bot->GetGUID());
    uint32 orderedItem = 0;
    bool const commanderOrder = TortoiseBots::RemoteCommander::LootOrders().Watching(botRaw, tbhost::GuidKey(guid), orderedItem);

    std::string lootSourceType;
    std::string lootSourceName;
    DescribeLootSource(ai, guid, gatherSkill, lootSourceType, lootSourceName);

    // An order for one item leaves the money on the corpse.
    // T: the packet, always taken. F: the core's own handler, refused (false) only for a window the core would divide by zero on
    // (LootMoneyCompat); nothing was taken then, so the window "gave nothing" below.
    if (gold > 0 && !(commanderOrder && orderedItem) && !tbhost::loot::TakeMoney(bot))
        gold = 0;
    else if (gold > 0 && !(commanderOrder && orderedItem))
    {
        if (commanderOrder)
            TortoiseBots::RemoteCommander::LootOrders().NoteCopper(botRaw, tbhost::GuidKey(guid), gold);

        // Money taken before the item loop, so gold-only corpses (most low-level
        // kills) used to leave no trace: income was unmeasurable and a bot that
        // opened a corpse but took only money looked identical to one that never
        // opened it. Log the copper amount so bot_events.csv can correlate kills
        // with looting.
        sPlayerbotAIConfig.logEvent(ai, "LootMoney", std::to_string(gold), std::to_string(guid.GetEntry()),
            lootSourceType, lootSourceName);
    }

    for (uint8 i = 0; i < items; ++i)
    {
        uint32 itemid;
        uint32 randomPropertyId;
        uint32 itemcount;
        uint8 lootslot_type;
        uint8 itemindex;
        bool grab = false;

        p >> itemindex;
        p >> itemid;
        p >> itemcount;
        p.read_skip<uint32>();  // display id
        p.read_skip<uint32>();  // randomSuffix
        p >> randomPropertyId;  // randomPropertyId
        p >> lootslot_type;     // 0 = can get, 1 = look only, 2 = master get

        ItemQualifier itemQualifier(itemid, ((int32)randomPropertyId));

        // A roll this bot won that the core kept on this source because the bags were full
        // (LootItem::rollWinnerGUID): the item is the bot's, so neither the loot filter nor
        // the bag floor may talk the window out of it. All slot checks must pass before
        // room is made and the pickup is attempted.
        LootItem const* wonSlot = tbhost::loot::WonLootSlot(loot, bot, itemindex);
        bool const isWonItem = wonSlot != nullptr && wonSlot->itemid == itemid;

		if (lootslot_type != LOOT_SLOT_TYPE_ALLOW_LOOT
            )
		{
			sLog.outDebug("[BOT LOOT] %s: skip item=%u slot_type=%u (not normal/owner)", (bot->GetName()).c_str(), itemid, lootslot_type);
			continue;
		}

        // A single-item commander order does not cover a won item: the roll already made it
        // this bot's, and a commanded bot leaves chests to the commander, so skipping it here
        // would strand the win instead of letting the pending-loot pass come back for it.
        if (commanderOrder && !isWonItem)
        {
            if (!TortoiseBots::RemoteCommander::LootItemWanted(orderedItem, itemid))
                continue;
            ItemTemplate const* orderedProto = sObjectMgr->GetItemTemplate(itemid);
            if (!orderedProto || (orderedProto->GetMaxCount() > 0 && bot->HasItemCount(itemid, orderedProto->GetMaxCount(), true)))
                continue;
        }
        else if (!isWonItem &&
            !ai::ShouldSkipLootFilter((uint32)internalLootType, guid.IsGameObject(), gatherSkill) &&
            !IsLootAllowed(itemQualifier, ai))
        {
            // A Working skin or drop order needs the corpse empty (the skin)
            // or the ordered item taken (the drop), so kills of order mobs
            // give up their grey loot too.
            if (!guid.IsCreature() || (!GuildOrderSkinMobFor(bot, guid.GetEntry()) &&
                !GuildOrderDropMobFor(bot, guid.GetEntry())))
            {
                sLog.outDebug("[BOT LOOT] %s: skip item=%u (IsLootAllowed=false)", (bot->GetName()).c_str(), itemid);
                continue;
            }
        }

        // The bag floor (F: an item that needs a new slot is left when two or fewer slots are free; T never). An ordered item is exempt.
        if (!commanderOrder && !isWonItem && tbhost::loot::BagFloor(bot, itemid, itemcount))
        {
            sLog.outDebug("[BOT LOOT] %s: skip item=%u (bag floor)", (bot->GetName()).c_str(), itemid);
            continue;
        }

        if (!isWonItem && AI_VALUE2(uint32, "stack space for item", itemid) < itemcount)
        {
            sLog.outDebug("[BOT LOOT] %s: skip item=%u (no stack space, need=%u)", (bot->GetName()).c_str(), itemid, itemcount);
            std::optional<TortoiseBots::GuildOrders::OrderRecord> order =
                TortoiseBots::GuildOrders::Find(bot->GetGUID().GetCounter());
            if (order && order->itemId == itemid && order->state == TortoiseBots::GuildOrders::OrderState::Working &&
                bot->GetItemCount(itemid) > 0)
                TortoiseBots::GuildOrders::NoteBagsFull(bot->GetGUID().GetCounter());
            continue;
        }

        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemid);
        if (!proto)
            continue;

        // The facts of the slot in the loot view behind the take decision (T: the 1.12 view; F: the core's loot window for this bot, TbCompat_I2.h).
        bool slotAllowedForPlayer = false, slotIsQuest = false, slotIsFfa = false, slotIsBlocked = false, slotSharedAllowed = false;
        if (!tbhost::loot::SlotFacts(bot, loot, itemindex, slotAllowedForPlayer, slotIsQuest, slotIsFfa, slotIsBlocked, slotSharedAllowed))
            continue;

        if (!ai::BotMayTakeLootSlot(slotAllowedForPlayer, slotIsQuest, slotIsFfa, slotIsBlocked, slotSharedAllowed))
        {
            sLog.outDebug("[BOT LOOT] %s: skip item=%u (no right: blocked=%u quest=%u ffa=%u)", (bot->GetName()).c_str(), itemid,
                slotIsBlocked ? 1 : 0, slotIsQuest ? 1 : 0, slotIsFfa ? 1 : 0);
            continue;
        }

        Player* master = ai->GetMaster();
        uint32 const countBefore = commanderOrder ? bot->GetItemCount(itemid) : 0;
        auto performAutostore = [&]()
        {
            if (sRandomBotFacade.IsRandomBot(bot) && master)
            {
                uint32 price = itemcount * ItemUsageValue::GetBotBuyPrice(proto, bot) + gold;
                if (price)
                    sRandomBotFacade.AddTradeDiscount(bot, master, price);
            }
            tbhost::loot::Autostore(bot, loot, itemindex);
        };

        if (isWonItem)
        {
            // The packet's slot entry is a snapshot; the loot is the authority by the time
            // inventory may be destroyed, so re-ask for the won slot: a slot taken or
            // released in the meantime must not cost a bag item.
            LootItem const* wonSlotNow = tbhost::loot::WonLootSlot(loot, bot, itemindex);
            bool const wonSlotValid = wonSlotNow && wonSlotNow->itemid == itemid;
            ai::WonLootPickupStatus const status = ai::AttemptWonLootSlotPickup(
                wonSlotValid,
                [&]()
                {
                    if (!ai::CanMakeRoomForWonLoot(ai, bot, itemid, itemcount))
                        return false;
                    if (!ai::MakeRoomForWonLoot(ai, bot, itemid, itemcount))
                        return false;
                    ItemPosCountVec dest;
                    return bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemid, itemcount) == EQUIP_ERR_OK;
                },
                performAutostore,
                [&]()
                {
                    LootItem const* slotAfter = loot->GetItemInSlot(itemindex);
                    return !slotAfter || slotAfter->is_looted;
                });

            if (status == ai::WonLootPickupStatus::FullBags)
            {
                PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
                for (PendingWonLootEntry& entry : pending)
                {
                    if (entry.lootGuid == guid && entry.slot == itemindex && !entry.announcedFullBags)
                    {
                        Player* recipient = master ? master : bot;
                        ai->TellPlayerNoFacing(recipient,
                            "I won " + ChatHelper::formatItem(itemQualifier) + " but my bags can not hold it - make room and tell me to loot",
                            PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
                        entry.announcedFullBags = true;
                    }
                }
                SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
                sLog.outDebug("[BOT LOOT] %s: skip won item=%u (no bag room after window checks, need=%u)", (bot->GetName()).c_str(), itemid, itemcount);
                continue;
            }

            if (status != ai::WonLootPickupStatus::Taken)
            {
                sLog.outDebug("[BOT LOOT] %s: skip won item=%u (slot=%u not consumed)", (bot->GetName()).c_str(), itemid, itemindex);
                continue;
            }

            // The win's pickup is done: a later service pass must not re-queue this source.
            PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
            for (auto itr = pending.begin(); itr != pending.end();)
            {
                if (itr->lootGuid == guid && itr->slot == itemindex)
                    itr = pending.erase(itr);
                else
                    ++itr;
            }
            SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
        }
        else
        {
            performAutostore();
        }
        ++itemsTaken;
        if (commanderOrder)
        {
            // Only what really reached the bags counts (the core refuses a full bag or a unique item).
            uint32 const countAfter = bot->GetItemCount(itemid);
            if (countAfter > countBefore)
                TortoiseBots::RemoteCommander::LootOrders().NoteItem(botRaw, tbhost::GuidKey(guid), itemid,
                    std::min(itemcount, countAfter - countBefore));
        }
        sLog.outDebug("[BOT LOOT] %s: take item=%u x%u", (bot->GetName()).c_str(), itemid, itemcount);

        if (proto->GetQuality() > ITEM_QUALITY_NORMAL && !urand(0, 50) && ai->HasStrategy("emote", BotState::BOT_STATE_NON_COMBAT)) ai->PlayEmote(TEXT_EMOTE_CHEER);
        if (proto->GetQuality() >= ITEM_QUALITY_RARE && !urand(0, 1) && ai->HasStrategy("emote", BotState::BOT_STATE_NON_COMBAT)) ai->PlayEmote(TEXT_EMOTE_CHEER);

        if (requester && (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT) || (requester->GetMapId() != bot->GetMapId() || WorldPosition(requester).sqDistance2d(bot) > (sPlayerbotAIConfig.sightDistance * sPlayerbotAIConfig.sightDistance))))
        {
            std::map<std::string, std::string> args;
            args["%item"] = chat->formatItem(itemQualifier);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("loot_command", args), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        sPlayerbotAIConfig.logEvent(ai, "StoreLootAction", proto->GetDefaultLocaleName(), std::to_string(proto->GetId()),
            lootSourceType, lootSourceName, std::to_string(proto->GetQuality()));

        TortoiseBots::lootlog::LootWireRow wire;
        wire.event = "StoreLootAction";
        wire.info2 = std::to_string(proto->GetId());
        wire.item = proto->GetDefaultLocaleName();
        wire.sourceType = lootSourceType;
        wire.source = lootSourceName;
        wire.quality = std::to_string(proto->GetQuality());
        PushLootAddonRow(ai, std::move(wire));

        if (gatherSkill != SKILL_NONE)
            sPlayerbotAIConfig.logEvent(ai, "GatherLoot", std::to_string(gatherSkill), std::to_string(proto->GetId()));
    }

    // The open paid out: forget the attempts OpenLootAction counted on this object, so a
    // multi-use ore vein or a loot-then-skin corpse is never cut short. A window that gave
    // this bot nothing (every item under a roll, view-only, unwanted, or no bag room) leaves
    // the corpse lootable for the core: abandon it so the next "add all loot" sweep does not
    // re-queue it and re-open the same empty window. A player's explicit order is only
    // unqueued and keeps its open count (LootWindowPolicy).
    LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
    bool const playerOrdered = lootStack->TakePlayerOrder(guid);
    switch (DecideAfterLootWindow(false, itemsTaken || gold, playerOrdered))
    {
    case LootWindowVerdict::ForgetFailures:
        lootStack->ForgetFailures(guid);
        break;
    case LootWindowVerdict::Abandon:
        sLog.outDebug("[BOT LOOT] %s: abandoning guid=%llu (window gave nothing)",
            (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
        lootStack->Abandon(guid);
        break;
    case LootWindowVerdict::KeepCount:
        break;
    }

    lootStack->Remove(guid);
    RESET_AI_VALUE(LootObject, "loot target");
    RESET_AI_VALUE2(bool, "should loot object", GuidQualifierCompat(guid));

    sLog.outDebug("[BOT LOOT] %s: StoreLoot done guid=%llu items_taken=%u gold=%u, release sent",
        (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid), itemsTaken, gold);

    // release loot (every window of the loot view: an area-loot core opened the neighbours' windows with this one)
    tbhost::loot::ReleaseAllWindows(bot, guid);

    // A skinnable corpse has a second window after its body loot: the skin. Dropping the guid
    // above made that window depend on a later "add all loot" sweep finding the same corpse
    // again while the bot was still near it, so a bot that walked off after the kill left the
    // corpse to decay unskinned. Keep it queued: the next Refresh sees the emptied loot and the
    // skin flag, and the skin cast follows in this same visit.
    if ((itemsTaken || gold) && guid.IsCreature())
    {
        if (Creature* creature = ai->GetCreature(guid))
        {
            if (tbhost::loot::SkinnableBy(bot, creature))
            {
                sLog.outDebug("[BOT LOOT] %s: keep guid=%llu queued for its skin", (bot->GetName()).c_str(), (unsigned long long)tbhost::GuidKey(guid));
                lootStack->Add(guid);
            }
        }
    }

    ai->AccelerateRespawn(guid);

    if (commanderOrder)
        TortoiseBots::RemoteCommander::LootOrders().NoteWindowEnd(botRaw, tbhost::GuidKey(guid), false);

    return true;
}

bool StoreLootAction::IsLootAllowed(ItemQualifier& itemQualifier, PlayerbotAI *ai)
{
    AiObjectContext *context = ai->GetAiObjectContext();

    // (T and F, since slice 9: false, the checks below run.)
    if (false)
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemQualifier.GetId());
    if (!proto)
        return false;

    std::set<uint32>& lootItems = AI_VALUE(std::set<uint32>&, "always loot list");
    if (lootItems.find(itemQualifier.GetId()) != lootItems.end())
        return true;

    // Bone Chew Toy (item 51751): the only quest needing it is the inactive
    // 40298, so it is never worth a bag slot. Keyed off the item id, not a
    // generic quest-class rule, so quest starters (Free Ticket Voucher
    // 19338 etc.) keep looting normally.
    if (itemQualifier.GetId() == ai::kBoneChewToyItemId)
        return false;

    std::set<uint32>& skipItems = AI_VALUE(std::set<uint32>&, "skip loot list");
    if (skipItems.find(itemQualifier.GetId()) != skipItems.end())
        return false;

    uint32 max = proto->GetMaxCount();
    if (max > 0 && ai->GetBot()->HasItemCount(itemQualifier.GetId(), max, true))
        return false;

    if (proto->GetStartQuest())
    {
        if (sPlayerbotAIConfig.syncQuestWithPlayer)
            return false; //Quest is autocomplete for the bot so no item needed.
        else
            return true;
    }

    for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        uint32 entry = ((ai->GetBot()) && (slot) < MAX_QUEST_LOG_SIZE ? (ai->GetBot())->GetQuestSlotQuestId(slot) : 0);
        Quest const* quest = sObjectMgr->GetQuestTemplate(entry);
        if (!quest)
            continue;

        for (int i = 0; i < 4; i++)
        {
            uint32 questItemId = 0;
            uint32 questItemCount = 0;
            if (!tbhost::quest::RequiredItem(quest, i, questItemId, questItemCount))
                continue;

            if (questItemId == itemQualifier.GetId())
            {
                if (ai->GetMaster() && sPlayerbotAIConfig.syncQuestWithPlayer)
                    return false; //Quest is autocomplete for the bot so no item needed.

                if (AI_VALUE2(uint32, "item count", proto->GetDefaultLocaleName()) >= questItemCount)
                    return false;
            }
        }
    }

    //if (proto->Bonding == BIND_QUEST_ITEM ||  //Still testing if it works ok without these lines.
    //    proto->Bonding == BIND_QUEST_ITEM1 || //Eventually this has to be removed.
    //    proto->Class == ITEM_CLASS_QUEST)
    //{

    bool canLoot = LootStrategyValue::CanLoot(itemQualifier, ai);

    //if (canLoot && proto->Bonding == BIND_WHEN_PICKED_UP && ai->HasActivePlayerMaster())
    //    canLoot = sPlayerbotAIConfig.IsInRandomAccountList(sObjectMgr.GetPlayerAccountIdByGUID(ai->GetBot()->getObjectGuid()));

    return canLoot;
}

bool ReleaseLootAction::Execute(Event& event)
{
    std::list<ObjectGuid> gos = context->GetValue<std::list<ObjectGuid> >("nearest game objects no los")->Get();
    for (std::list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
    {
        tbhost::loot::ReleaseWindow(bot, *i);
    }

    std::list<ObjectGuid> corpses = context->GetValue<std::list<ObjectGuid> >("nearest corpses")->Get();
    for (std::list<ObjectGuid>::iterator i = corpses.begin(); i != corpses.end(); i++)
    {
        tbhost::loot::ReleaseWindow(bot, *i);
    }

    return true;
}
