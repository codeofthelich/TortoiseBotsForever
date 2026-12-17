// Slice 9, package O9 (object, loot and use tasks): see TbRunTasks.h and forever/docs/SLICE9-DOORS-NOTES.md. Built with TORTOISEBOTS_SLICE1 only.
//
// The decisions are in TbRunTasksPure.h (forever/tools/test_run_tasks.cpp); this file reads the world, queues the walk, starts the act and keeps the
// per-run task table. One task per bot, the run's own bots only. Nothing here changes a bot that the run does not command.
#include "host/TbCoreGlue.h"
#include "host/run/TbRunTasks.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1


#include "host/TbH4.h"
#include "DisableMgr.h"
#include "MapManager.h"
#include "Pet.h"
#include "playerbot/SummonPetFollowPolicy.h"
#include "host/TbH3.h"
#include "host/TbOrdersApi.h"
#include "host/cmd/TbCmdBinding.h"
#include "host/run/TbRun.h"
#include "host/run/TbRunFacts.h"
#include "host/run/TbRunOrdersPure.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <list>
#include <map>
#include <utility>
#include <vector>
#include "StringConvert.h"

#include "Creature.h"
#include "GameTime.h"
#include "DB2Stores.h"
#include "DB2Structure.h"
#include "GameObject.h"
#include "GameObjectData.h"
#include "GameObjectPackets.h"
#include "GossipDef.h"
#include "Group.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "InstanceScript.h"
#include "host/run/TbRunRitualPure.h"
#include "Loot.h"
#include "Map.h"
#include "NPCPackets.h"
#include "ObjectAccessor.h"
#include "PartyPackets.h"
#include "Player.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "WorldSession.h"

#include "TbBotMgr.h"
#include "host/TbHostTown.h"
#include "host/TbItemCast.h"
#include "host/TbLootActionHelpers.h"
#include "host/TbLootRollHelpers.h"
#include "host/TbQuestHelpers.h"
#include "host/TbUnitHelpers.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/strategy/actions/LootAction.h"
#include "PlayerbotAIStorage.h"
#include "runtime/DungeonRunPolicy.h"

namespace TortoiseBots
{
namespace run
{
namespace tasks
{
namespace
{
namespace od = orders;

// One running task. Guids and plain data only.
struct Task
{
    OwnerKind ownerKind = OwnerKind::Run;
    Verb verb = Verb::Open;
    ObjectGuid bot;
    std::string botName;
    ObjectGuid target;
    TaskRec rec;
    uint32 entry = 0;               // the target's entry (for the events and the texts)
    uint32 count = 0;               // Buy: how many to buy
    uint32 spellId = 0;             // Use: the item's on-use spell, so only its own cast counts as the act
    uint64 failureSerial = 0;       // Use: the bot's failed-cast serial when the cast started (an older failure is not this cast's)
    bool useAtPoint = false;
    bool castBroken = false;        // Use: the core reported this cast broken
    bool npcHeld = false;           // Buy/Quest: the NPC was paused for interaction once on entering range
    bool goTarget = false;          // a game object
    bool npcTarget = false;         // a living NPC (gossip)
    GossipOrder::Request gossip;    // Gossip: the entry, the bot and the menu line the order named (both empty: list the menu)
    uint32 walkSeq = 0;             // the order seq of the newest `come`
    float walkX = 0.0f, walkY = 0.0f, walkZ = 0.0f;   // the stand that `come` was queued to
    uint32 walkMap = 0;
    std::string order;              // the order the policy sent
    uint32 startedMs = 0;
};

struct RitualMember
{
    ObjectGuid guid;
    std::string name;
    uint32 commandSeq = 0;
    uint32 walkSeq = 0;
    float walkX = 0.0f, walkY = 0.0f, walkZ = 0.0f;   // the gather walk's stand, so its stay is only cleared while it is still the row's
    uint32 walkMap = 0;
};

struct RitualTask
{
    bool active = false;
    uint64 token = 0;
    uint32 runId = 0, map = 0, instance = 0;
    size_t step = 0;
    ObjectGuid target;
    uint32 entry = 0, eventId = 0, doneValue = 0, animSpell = 0, ritualSpell = 0;
    ritual::State state;
    std::vector<RitualMember> members;
};

struct RunTasks
{
    std::map<ObjectGuid, Task> byBot;
    std::map<ObjectGuid, BotTaskState> lastByBot;
    uint32 accumulatedMs = 0;
    uint32 queuedOrders = 0;        // `come` orders queued by tasks since TakeQueuedOrders
    TaskState state;
    RitualTask ritual;
};

std::map<ObjectGuid, RunTasks>& Table()
{
    static std::map<ObjectGuid, RunTasks> table;
    return table;
}

Totals& TotalsRw()
{
    static Totals totals;
    return totals;
}

PlayerbotAI* AiOf(Player* bot)
{
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    return ai && ai->GetAiObjectContext() ? ai : nullptr;
}

std::string NameOf(Player* player)
{
    return player ? std::string(player->GetName()) : std::string();
}

// A run takes loot under group loot or need-before-greed (TbRollMethodsPure.h), for its whole life. The run tick pauses on a changed method once a second, but a task's act comes up
// to four times a second: the method is read again right before every act, so no loot or object use starts under rules the policy does not know.
bool LeadGroupLoot(Player* lead, std::string& why)
{
    Group* group = lead ? lead->GetGroup() : nullptr;
    if (!group)
    {
        why = "the lead bot is not in a group";
        return false;
    }
    return RunLootMethodOk(PolicyLootMethod(uint32(group->GetLootMethod())), why);
}

OrderAnswer Refuse(std::string const& code, std::string const& message)
{
    OrderAnswer a;
    a.code = code;
    a.text = od::RefusalText(code, message);
    return a;
}

OrderAnswer Accepted(std::string const& scope, uint32 count)
{
    OrderAnswer a;
    a.accepted = true;
    a.text = od::AckText(scope, count);
    a.bots = count;
    return a;
}

// ---- the lock of a game object, as the core's lock row says it (T: GoLockFacts, Commander.cpp:4303) ----
// A key item the bot carries, or skill it has; a lock with neither row is open. The core's `Use` of a door or a lever does not look at the lock (GameObject.cpp:
// 2724-2728, :2949), a chest's opening spell does: the host judges first and refuses what the core would let through (do less).
RC::LockFacts GoLockFacts(Player* bot, GameObject* go)
{
    RC::LockFacts facts;
    if (!go || !go->GetGOInfo())
        return facts;
    LockEntry const* lock = sLockStore.LookupEntry(go->GetGOInfo()->GetLockId());
    if (!lock)
        return facts;
    for (uint32 i = 0; i < MAX_LOCK_CASE; ++i)
    {
        if (lock->Type[i] == LOCK_KEY_ITEM && lock->Index[i] > 0)
        {
            if (!facts.hasKey)
            {
                facts.keyItem = uint32(lock->Index[i]);
                facts.hasKey = bot->HasItemCount(facts.keyItem, 1, false);
            }
        }
        else if (lock->Type[i] == LOCK_KEY_SKILL && !facts.skillId)
        {
            uint32 const skillId = uint32(SkillByLockType(LockType(lock->Index[i])));
            if (skillId > 0)
            {
                facts.skillId = skillId;
                facts.reqSkill = std::max<uint32>(1, lock->Skill[i]);
                facts.skillValue = bot->GetSkillValue(skillId);
            }
        }
    }
    return facts;
}

uint32 PackedState(GameObject* go)
{
    return go ? PackState(uint32(go->getLootState()), uint32(go->GetGoState())) : 0u;
}

float Dist2d(float ax, float ay, float bx, float by)
{
    return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
}

// ---- the target ----
struct Target
{
    GameObject* go = nullptr;
    Creature* corpse = nullptr;
    Creature* npc = nullptr;
    WorldObject* object() const
    {
        if (go) return go;
        if (corpse) return corpse;
        return npc;
    }
};

Target TargetOf(Player* bot, ObjectGuid guid, bool corpsesToo, bool npcsToo = false)
{
    Target t;
    Map* map = bot->FindMap();
    if (!map || guid.IsEmpty())
        return t;
    if (guid.IsGameObject())
    {
        GameObject* go = map->GetGameObject(guid);
        if (go && go->isSpawned())
            t.go = go;
    }
    else if ((corpsesToo || npcsToo) && guid.IsAnyTypeCreature())
    {
        Creature* creature = ObjectAccessor::GetCreature(*bot, guid);
        if (creature)
        {
            if (corpsesToo && !creature->IsAlive())
                t.corpse = creature;
            else if (npcsToo && creature->IsAlive())
                t.npc = creature;
        }
    }
    return t;
}

// By entry: the spawned game objects of the entry (then, for a loot order, the corpses of it) within kEntrySearchYd of the plan's point; the nearest wins
// (PickEntryTarget); none: refused, never another object of the entry. The search is around the bot, so its range covers the point's distance too.
// `skip`: the corpse guids a loot order leaves out (DungeonRunPolicy.h LootOrderText's `skip:` handles, resolved to guid keys): a body
// the run already answered gone or empty is never the nearest again while another corpse of the entry lies at the point.
bool FindByEntry(Player* bot, RC::TargetSpec const& spec, bool corpsesToo, ObjectGuid& out, std::vector<uint64> const& skip)
{
    float px = spec.hasPoint ? spec.point.x : bot->GetPositionX();
    float py = spec.hasPoint ? spec.point.y : bot->GetPositionY();
    float pz = spec.hasPoint ? spec.point.z : bot->GetPositionZ();
    float const range = bot->GetDistance(px, py, pz) + kEntrySearchYd + 1.0f;
    std::vector<Candidate> found;
    std::map<uint64, ObjectGuid> keys;
    std::list<GameObject*> objects;
    bot->GetGameObjectListWithEntryInGrid(objects, spec.entry, range);
    for (GameObject* go : objects)
        if (go && go->isSpawned())
        {
            uint64 const key = GuidKeyCompat(go->GetGUID());
            keys[key] = go->GetGUID();
            found.push_back(Candidate{ key, ai::PlanDistance(go->GetPositionX(), go->GetPositionY(), go->GetPositionZ(), px, py, pz) });
        }
    uint64 key = 0;
    if (PickEntryTarget(found, key))
    {
        out = keys[key];
        return true;
    }
    if (!corpsesToo)
        return false;
    found.clear();
    std::list<Creature*> bodies;
    bot->GetCreatureListWithEntryInGrid(bodies, spec.entry, range);
    for (Creature* creature : bodies)
        if (creature && !creature->IsAlive())
        {
            uint64 const k = GuidKeyCompat(creature->GetGUID());
            if (std::find(skip.begin(), skip.end(), k) != skip.end())
                continue;
            keys[k] = creature->GetGUID();
            found.push_back(Candidate{ k, ai::PlanDistance(creature->GetPositionX(), creature->GetPositionY(), creature->GetPositionZ(), px, py, pz) });
        }
    if (!PickEntryTarget(found, key))
        return false;
    out = keys[key];
    return true;
}

// ---- finishing ----
void SetReply(RunTasks& rt, bool ok, std::string const& text)
{
    rt.state.reply = ok ? 1 : 2;
    rt.state.text = text;
}

void ReleaseItemWalk(Task const& task)
{
    if (task.useAtPoint && task.walkSeq)
        if (Player* bot = ObjectAccessor::FindPlayer(task.bot))
        {
            h3::ReleasePlacePassive(bot, task.walkSeq);
            h3::ReleasePlaceStay(bot, task.walkSeq, task.walkX, task.walkY, task.walkZ, task.walkMap);
        }
}

void Finish(ObjectGuid owner, RunTasks& rt, Task const& task, bool ok, std::string const& code, std::string const& message, uint32 nowMs)
{
    ReleaseItemWalk(task);
    Totals& totals = TotalsRw();
    // The ledger watch is given back whatever the result (a window that never closes must not hold the bot's next corpse).
    RC::LootOrders().Forget(GuidKeyCompat(task.bot));
    // A failed loot-like task can leave its window open: under group loot the open window keeps the corpse's round-robin
    // claim, so no other bot could take the item until it was released (uld-full-1200 step 21: a drinking bot's window
    // opened, took nothing and timed out empty; only the resume let the lead bot loot). Released here, the policy's
    // next answer asks the next bot (DungeonRunPolicy.h LootWindowEmptyText). A task that ends because the bot left
    // this commander's party is not a failed loot attempt of this run: a window that bot holds belongs to its new
    // commander, so that Finish never releases it.
    if (!ok && task.rec.lootLike && code != RC::kCodeUnavailable)
        if (Player* bot = ObjectAccessor::FindPlayer(task.bot))
            if (bot->IsInWorld() && bot->GetLootByWorldObjectGUID(task.target))
                LootReleaseCompat(bot, task.target);
    std::string const text = ok ? message : code + ": " + message;
    if (rt.state.carrier == task.bot)
        SetReply(rt, ok, text);
    BotTaskState& bts = rt.lastByBot[task.bot];
    bts.bot = task.bot;
    bts.botName = task.botName;
    bts.busy = false;
    bts.reply = ok ? 1 : 2;
    bts.verb = VerbName(task.verb);
    bts.entry = task.entry;
    bts.text = (ok ? "done: " : "failed: ") + text;
    if (ok)
        ++totals.done;
    else
        ++totals.failed;
    if (task.ownerKind == OwnerKind::Run)
        if (RunRec* rec = Find(owner))
            NoteTaskEvent(*rec, nowMs, task.rec.kind == Kind::Gossip ? "gossip" : task.rec.kind == Kind::Use ? "use"
                    : task.rec.kind == Kind::Buy ? "buy" : task.rec.kind == Kind::Quest ? "quest"
                    : task.rec.lootLike ? "loot" : "open",
                int32(task.entry), (ok ? "done: " : "failed: ") + text);
}

// ---- the act ----
enum class ActStart : uint8 { Started, Retry, Failed, Done };

struct ActResult
{
    ActStart how = ActStart::Failed;
    std::string code, message;
    std::string payload;            // Done: the success text (no act was needed)
};

ActResult ActFailed(char const* code, std::string const& message, ActStart how = ActStart::Failed)
{
    ActResult r;
    r.how = how;
    r.code = code;
    r.message = message;
    return r;
}

ActResult Started()
{
    ActResult r;
    r.how = ActStart::Started;
    return r;
}

// The act is over inside this call (a purchase, a quest hand-in): the payload is the answer's text.
ActResult ActDone(std::string payload)
{
    ActResult r;
    r.how = ActStart::Done;
    r.payload = std::move(payload);
    return r;
}

// A door or a lever: the typed GameObjUse packet, what a client's click sends (SpellHandler.cpp:201). The core runs GetGameObjectIfCanInteractWith (the
// interaction range, Player.cpp:2074) and `Use`. Judged first, by the host: the lock row (RC CheckLock), and the state (a door that is not at rest is open
// already, and the core's Use TOGGLES it).
ActResult BeginObjectAct(Task& task, Player* bot, PlayerbotAI* ai, GameObject* go)
{
    LockJudgement const lock = JudgeLock(GoLockFacts(bot, go));
    if (!lock.ok)
        return ActFailed(lock.code.c_str(), lock.text);
    if (AlreadyUsed(uint32(go->GetGoState())))
    {
        ActResult r;
        r.how = ActStart::Done;
        r.payload = "already open (state " + std::to_string(uint32(go->GetGoState())) + "): not used again";
        return r;
    }
    if (!go->IsWithinDistInMap(bot))
        return ActFailed(RC::kCodeUnreachable, "The bot is not within the object's interaction range.", ActStart::Retry);
    if (bot->IsMounted())
        ai->Unmount();
    task.rec.baseline = PackedState(go);
    WorldSession* session = bot->GetSession();
    if (!session)
        return ActFailed(RC::kCodeFailed, "The bot has no session.");
    WorldPackets::GameObject::GameObjUse packet{ WorldPacket(CMSG_GAME_OBJ_USE) };
    packet.Guid = go->GetGUID();
    session->HandleGameObjectUseOpcode(packet);
    return Started();
}

// A use_item step: the item's own on-use spell through the core's cast (Player::CastItemUseSpell, the call a client's use-item
// packet ends in). On use_item_at the carrier has already walked to the stand. The run checks the result after the cast.
// The cast returns nothing, so what it did is read from the world (tbhost::itemcast::CastItemSpell): the item spent, a bar up,
// its aura or its cooldown. Not one of them: the core refused the cast, and the order is sent again (TaskResendable).
ActResult BeginItemUseAct(Task& task, Player* bot, PlayerbotAI* ai)
{
    Item* item = bot->GetItemByEntry(task.entry, ItemSearchLocation::Inventory);
    if (!item)
        return ActFailed(RC::kCodeNoItem, "The bot no longer carries item " + std::to_string(task.entry) + ".");
    if (item->GetTemplate()->HasFlag(ITEM_FLAG_LEGACY))
        return ActFailed(RC::kCodeNoItem, "Item " + std::to_string(task.entry) + " is a legacy item: the core ignores its on-use effect.");
    uint32 spellId = 0;
    for (ItemEffectEntry const* effect : item->GetEffects())
        if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE && effect->SpellID > 0)
        {
            spellId = uint32(effect->SpellID);
            break;
        }
    if (!spellId)
        return ActFailed(RC::kCodeNoItem, "Item " + std::to_string(task.entry) + " has no on-use effect.");
    if (bot->IsMounted())
        ai->Unmount();
    auto* session = dynamic_cast<TortoiseBots::BotSession*>(bot->GetSession());
    if (!session)
        return ActFailed(RC::kCodeUnavailable, "The bot has no module session.");
    // The cast is made the way the engine makes its own: a synchronous refusal is this call's answer (the in-tick
    // refusal slot), never the engine's, so a refused use is not taken for a started one through an old cooldown.
    task.failureSerial = session->CastFailureSerial();
    tbhost::itemcast::ItemSpellUse used;
    {
        TortoiseBots::BotSession::EngineTickScope tick(session);
        used = tbhost::itemcast::CastItemSpell(ai, bot, spellId, task.entry, 0, item, nullptr, nullptr, nullptr, false);
    }
    if (!used.cast)
        return ActFailed(RC::kCodeFailed, ItemCastNotStartedText());
    task.spellId = spellId;
    return Started();
}

// A chest (loot or open) or a corpse: the engine's own loot machinery, with the ledger watching the window (StoreLootAction reports into it).
ActResult BeginLootAct(Task& task, Player* bot, PlayerbotAI* ai, Player* lead, Target const& target)
{
    ObjectGuid const guid = task.target;
    ai::LootObject lootObject(bot, guid, true);
    if (lootObject.IsEmpty())
    {
        if (target.corpse)
        {
            Loot* loot = target.corpse->GetLootForPlayer(bot);
            // No loot view for this bot says nothing about the corpse (another member's turn, the loot not generated for it
            // this instant): the loot rules' own answer keeps the corpse for the party, and the policy asks the next bot.
            if (!loot)
                return ActFailed(RC::kCodeFailed, std::string("This corpse has ") + LootRightsText() +
                    " under the group's loot rules (no loot view for this bot: another member's turn, or not tapped by the group).");
            // This bot's own view is all taken: a personal view says nothing about the other members' (the policy holds it against
            // this bot only, and the facts read every member's view for the corpse itself).
            if (loot->isLooted())
                return ActFailed(RC::kCodeFailed, std::string(LootEmptyText()) + " on this corpse.");
            return ActFailed(RC::kCodeFailed, std::string("This corpse has ") + LootRightsText() + " under the group's loot rules (another member's turn, already looted, or not tapped by the group).");
        }
        GameObject* go = target.go;
        static_assert(GO_NOT_READY == kLootStateNotReady && GO_READY == kLootStateReady && GO_ACTIVATED == kLootStateActivated &&
            GO_JUST_DEACTIVATED == kLootStateJustDeactivated, "ChestReadsOpen reads the core's LootState numbers");
        if (go && ChestReadsOpen(go->GetGoType() == GAMEOBJECT_TYPE_CHEST, go->isSpawned(), uint32(go->getLootState()), go->HasFlag(GO_FLAG_IN_USE),
                go->GetGoState() == GO_STATE_READY))
            return ActFailed(RC::kCodeFailed, LootChestOpenText());
        return ActFailed(RC::kCodeFailed, LootObjectSkippedText());
    }
    ai::LootObjectStack* stack = ai->GetAiObjectContext()->GetValue<ai::LootObjectStack*>("available loot")->Get();
    if (target.go)
    {
        LockJudgement const lock = JudgeLock(GoLockFacts(bot, target.go));
        if (!lock.ok)
            return ActFailed(lock.code.c_str(), lock.text);
        char const* why = nullptr;
        if (!lootObject.IsLootPossible(bot, &why))
            return ActFailed(RC::kCodeFailed, LootRefusalText(why ? why : ""));
    }
    if (bot->IsMounted())
        ai->Unmount();
    RC::LootOrders().Watch(GuidKeyCompat(bot->GetGUID()), GuidKeyCompat(guid), task.rec.itemId);
    if (stack)
        stack->NotePlayerOrder(guid);
    if (target.corpse)
    {
        // The corpse window at once: an explicit order, so the strategy's "is it worth the bags" filter does not apply (the loot rights were checked by
        // the loot object above). The core refuses silently (rights, range): the window is read back from the player's loot view.
        if (LootOpenCompat(ai, bot, guid))
            return Started();
        RC::LootOrders().Forget(GuidKeyCompat(bot->GetGUID()));
        return ActFailed(RC::kCodeFailed, std::string("The core did not open the corpse's loot window for this bot: ") + LootRightsText() +
            " (not its turn, already looted, not tapped by the group, or out of range).", ActStart::Retry);
    }
    // A chest opens through the bot's own opening code (its lock spell, a key it carries); the window comes back through the loot window handler.
    ai->ClearLastCastCheckFail();
    ai->GetAiObjectContext()->GetValue<ai::LootObject>("loot target")->Set(lootObject);
    // The order runs the action itself (the Turtle ExecuteOrderedAction, commands/BotCommandContext.cpp:112): through the engine's DoSpecificAction the action's
    // own isPossible / isUseful gates refuse a chest the bot stands at ("can loot" wants it queued by the strategy), and the order then ended before a cast was tried.
    ai::Action* openLoot = ai->GetAiObjectContext()->GetAction("open loot");
    ai::Event openEvent("cmd loot", "", lead);
    if (openLoot && openLoot->Execute(openEvent))
    {
        // The Opening cast of a locked chest runs inside the act stage: give the stage the cast time it just started, on top of the window wait.
        if (Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
        {
            NoteActCast(task.rec, uint32(cast->GetTimer()));
            task.rec.openSpell = cast->GetSpellInfo()->Id;
            task.rec.castSeen = true;
        }
        return Started();
    }
    RC::LootOrders().Forget(GuidKeyCompat(bot->GetGUID()));
    // The loot code refused the chest itself (IsLootPossible, rechecked at the open): no cast was tried, so this is the bot's answer, not a retry (#874).
    if (auto const* open = dynamic_cast<ai::OpenLootAction const*>(openLoot))
        if (char const* why = open->LastRefusal())
            return ActFailed(RC::kCodeFailed, LootRefusalText(why));
    uint32 const castFail = uint32(ai->GetLastCastCheckFail());
    char const* reason = nullptr;
    if (castFail == uint32(SPELL_CAST_OK) && (target.go->getLootState() != GO_READY || target.go->HasFlag(GO_FLAG_IN_USE)))
        reason = "in-use";
    if (!reason && castFail == uint32(SPELL_CAST_OK) && !lootObject.IsInLootRange(bot))
        reason = "range";
    std::string const why = reason ? reason : "";
    return ActFailed(RC::CastReasonCode(why), RC::OpenRefusalText(why, castFail), ActStart::Retry);
}

// Gossip on an NPC: HandleGossipHelloOpcode -> PrepareGossipMenu -> match option via GossipOrderPolicy -> HandleGossipSelectOptionOpcode.
// The menu is the core's own (Player::PrepareGossipMenu and AddMenuItem(item, MenuID, OrderIndex) here: a database option's sender is the menu id and its
// action the order index, so the option's TYPE (GossipOptionNpc) is what tells a service line; MakeGossipOption maps it, never the sender). The guards of
// the Turtle act are kept: the run's own gossip step is re-checked at act time, the NPC must take interaction, and the bot faces it.
ActResult BeginGossipAct(Task& task, Player* bot, PlayerbotAI* ai, Creature* npc, ObjectGuid owner)
{
    if (!npc || !npc->IsAlive())
        return ActFailed(GossipOrder::kCodeNoNpc, "The NPC died or despawned.");
    if (task.ownerKind == OwnerKind::Run)
    {
        RunRec* rec = Find(owner);
        if (rec && !GossipOrder::MayTalkTo(sPlayerbotAIConfig.botGossipNpcs, DungeonRun::RunGossipStepOf(&rec->run), npc->GetEntry()))
            return ActFailed(GossipOrder::kCodeNotAllowed, GossipOrder::NotAllowedText(sPlayerbotAIConfig.botGossipNpcs));
    }
    if (!npc->IsWithinDistInMap(bot, INTERACTION_DISTANCE))
        return ActFailed(RC::kCodeUnreachable, "The bot is not within the NPC's interaction range.", ActStart::Retry);
    if (!bot->GetNPCIfCanInteractWith(npc->GetGUID(), UNIT_NPC_FLAG_GOSSIP, UNIT_NPC_FLAG_2_NONE))
        return ActFailed(GossipOrder::kCodeNpcBusy, "The bot cannot interact with that NPC (not a gossip NPC, hostile, or busy).");
    if (task.ownerKind == OwnerKind::Commander && !sPlayerbotAIConfig.botGossipNpcs.empty() &&
        !GossipOrder::IsAllowedNpc(sPlayerbotAIConfig.botGossipNpcs, npc->GetEntry()))
        return ActFailed(GossipOrder::kCodeNotAllowed, GossipOrder::NotAllowedText(sPlayerbotAIConfig.botGossipNpcs));
    if (bot->IsMounted())
        ai->Unmount();
    bot->SetFacingToObject(npc);
    WorldSession* session = bot->GetSession();
    if (!session)
        return ActFailed(RC::kCodeFailed, "The bot has no session.");

    bot->PlayerTalkClass->ClearMenus();
    WorldPackets::NPC::Hello hello{ WorldPacket(CMSG_TALK_TO_GOSSIP) };
    hello.Unit = npc->GetGUID();
    session->HandleGossipHelloOpcode(hello);

    GossipMenu const& menu = bot->PlayerTalkClass->GetGossipMenu();
    std::vector<GossipOrder::Option> options;
    options.reserve(menu.GetMenuItemCount());
    for (GossipMenuItem const& item : menu.GetMenuItems())
        options.push_back(MakeGossipOption(item.OptionText, uint32(item.OptionNpc), item.BoxCoded));

    if (!task.gossip.byIndex && task.gossip.text.empty())
    {
        ActResult r;
        r.how = ActStart::Done;
        r.payload = GossipOrder::DescribeMenu(options);
        return r;
    }

    GossipOrder::Request req = task.gossip;
    req.entry = npc->GetEntry();
    req.bot = task.botName;
    GossipOrder::Match const match = GossipOrder::MatchOption(options, req);
    if (!match.ok)
    {
        bot->PlayerTalkClass->SendCloseGossip();
        return ActFailed(match.code.c_str(), match.message);
    }
    GossipMenuItem const* item = menu.GetItemByIndex(match.listIndex);
    if (!item)
        return ActFailed(GossipOrder::kCodeNoOption, "The selected gossip option is no longer in the menu.");

    task.rec.gossipPicked = item->OptionText;
    WorldPackets::NPC::GossipSelectOption sel{ WorldPacket(CMSG_GOSSIP_SELECT_OPTION) };
    sel.GossipUnit = npc->GetGUID();
    sel.GossipID = int32(menu.GetMenuId());
    sel.GossipOptionID = item->GossipOptionID;
    session->HandleGossipSelectOptionOpcode(sel);

    ActResult r;
    r.how = ActStart::Started;      // the core runs the choice inside the select handler: the act is over at the next look
    return r;
}

// The vendor's slot carrying `item`, from the vendor's own list (the row names the item; the slot is the core's).
bool VendorSlotOf(Creature* vendor, uint32_t item, uint32_t& slot)
{
    VendorItemData const* items = vendor ? vendor->GetVendorItems() : nullptr;
    if (!items)
        return false;
    for (uint32_t i = 0; i < items->GetItemCount(); ++i)
    {
        VendorItem const* vItem = items->GetItem(i);
        if (vItem && vItem->item == item)
        {
            slot = i;
            return true;
        }
    }
    return false;
}

// The restock line of an out-of-stock vendor item: its own incrtime, so the pause says how long the row would have to wait.
std::string VendorRestockText(Creature* vendor, uint32_t item)
{
    uint32_t slot = 0;
    VendorItemData const* items = vendor ? vendor->GetVendorItems() : nullptr;
    if (!items || !VendorSlotOf(vendor, item, slot) || !items->GetItem(slot))
        return std::string();
    VendorItem const* vItem = items->GetItem(slot);
    return vItem->incrtime ? " (" + std::to_string(vItem->incrtime) + " s per restock)" : std::string();
}

// The client's SendListInventory stops a walking NPC for the interaction pause; the run must not move the NPC's home.
void HoldNpcForInteraction(Creature* npc)
{
    if (!npc)
        return;
    if (uint32 pause = npc->GetMovementTemplate().GetInteractionPauseTimer())
        npc->PauseMovement(pause);
}

// buy: the run's own quest step walks the bot to the vendor and buys what one turn-in needs. The purchase is the act: the
// vendor's stock is read from its own list, sold out is a resendable answer (the row waits for the restock), and the bags
// are the proof (the core's return value is "the row has a limited stock", not "the purchase went through").
ActResult BeginBuyAct(Task& task, Player* bot, PlayerbotAI* ai, Creature* npc)
{
    if (!npc || !npc->IsAlive())
        return ActFailed(GossipOrder::kCodeNoNpc, "The vendor is gone or dead.");
    if (!npc->IsWithinDistInMap(bot, INTERACTION_DISTANCE))
        return ActFailed(RC::kCodeUnreachable, "The bot is not within the vendor's interaction range.", ActStart::Retry);
    if (!tbhost::town::NpcIfCanInteract(bot, npc->GetGUID(), UNIT_NPC_FLAG_VENDOR))
        return ActFailed(GossipOrder::kCodeNpcBusy, "The bot cannot trade with that NPC (not a vendor, hostile, or busy).");
    HoldNpcForInteraction(npc);
    uint32_t slot = 0;
    if (!VendorSlotOf(npc, task.rec.itemId, slot))
        return ActFailed("not-sold", "The vendor does not sell item " + std::to_string(task.rec.itemId) + ".");
    if (bot->IsMounted())
        ai->Unmount();
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(task.rec.itemId);
    uint64_t const unitPrice = proto
        ? VendorUnitPrice(proto->GetBuyPrice(), proto->GetBuyCount(), bot->GetReputationPriceDiscount(npc),
            bot->GetTotalAuraModifier(SPELL_AURA_MOD_VENDOR_ITEMS_PRICES),
            int32_t(bot->GetTotalAuraModifierByMiscValue(SPELL_AURA_620, 0)))
        : 0;
    uint32_t const before = bot->GetItemCount(task.rec.itemId, false);
    uint32_t bought = 0;
    if (unitPrice && bot->GetMoney() < unitPrice * uint64_t(task.count))
    {
        uint64_t const cost = unitPrice * uint64_t(task.count);
        return ActFailed("no-money", VendorMoneyShortText(task.botName, bot->GetMoney(), task.count, task.rec.itemId, cost), ActStart::Failed);
    }
    while (bought < task.count)
    {
        VendorItemData const* items = npc->GetVendorItems();
        VendorItem const* vItem = items && slot < items->GetItemCount() ? items->GetItem(slot) : nullptr;
        if (!vItem || vItem->item != task.rec.itemId)
            break;
        if (vItem->maxcount != 0 && npc->GetVendorItemCurrentCount(vItem) < 1)
        {
            std::string const restock = VendorRestockText(npc, task.rec.itemId);
            // A partial purchase is kept (the bags hold it); the order asks only for the rest on the next try.
            if (bought)
                return ActFailed("out-of-stock", "The vendor sold " + std::to_string(bought) + " of the " + std::to_string(task.count) +
                    " " + std::to_string(task.rec.itemId) + " asked for and has no more in stock right now" + restock +
                    "; the rest waits for a restock.", ActStart::Failed);
            return ActFailed("out-of-stock", "The vendor has no " + std::to_string(task.rec.itemId) + " in stock right now" +
                restock + "; waiting for a restock.", ActStart::Retry);
        }
        std::string why;
        if (!tbhost::town::BuyItemFromVendorSlot(bot, npc, slot, task.rec.itemId, 1, &why))
        {
            if (why == "sold-out")
                return ActFailed("out-of-stock", "The vendor has no " + std::to_string(task.rec.itemId) + " in stock right now" +
                    VendorRestockText(npc, task.rec.itemId) + "; waiting for a restock.", bought ? ActStart::Failed : ActStart::Retry);
            if (why == "buy-failed" && unitPrice && bot->GetMoney() < unitPrice)
            {
                uint32_t const left = task.count - bought;
                uint64_t const cost = unitPrice * uint64_t(left);
                return ActFailed("no-money", VendorMoneyShortText(task.botName, bot->GetMoney(), left, task.rec.itemId, cost), ActStart::Failed);
            }
            return ActFailed(RC::kCodeFailed, "The vendor refused the purchase of item " + std::to_string(task.rec.itemId) +
                " (" + (why.empty() ? std::string("no answer") : why) + ")" +
                (why == "buy-failed" ? ": the bot may lack the money or the bag room" : std::string()) + ".");
        }
        ++bought;
    }
    uint32_t const after = bot->GetItemCount(task.rec.itemId, false);
    if (after <= before && task.count)
        return ActFailed(RC::kCodeFailed, "The purchase left no " + std::to_string(task.rec.itemId) + " in the bot's bags (the core refused it).");
    return ActDone("bought " + std::to_string(bought) + " x " + std::to_string(task.rec.itemId) + " (carrying " + std::to_string(after) + ")");
}

// quest: accept the row's quest from its NPC when the bot has not taken it, then turn it in, and read the result back: the
// ACK is the core's own quest log (rewarded, or gone for a repeatable quest) and every required item the objective names,
// never the first reply. A quest that cannot be taken or is not ready is an answer, not a silent success.
ActResult BeginQuestAct(Task& task, Player* bot, PlayerbotAI* ai, Creature* npc)
{
    uint32_t const questId = task.rec.itemId;
    if (!npc || !npc->IsAlive())
        return ActFailed(GossipOrder::kCodeNoNpc, "The quest giver is gone or dead.");
    if (!npc->IsWithinDistInMap(bot, INTERACTION_DISTANCE))
        return ActFailed(RC::kCodeUnreachable, "The bot is not within the quest giver's interaction range.", ActStart::Retry);
    if (!tbhost::town::NpcIfCanInteract(bot, npc->GetGUID(), UNIT_NPC_FLAG_QUESTGIVER))
        return ActFailed(GossipOrder::kCodeNpcBusy, "The bot cannot interact with that NPC (not a quest giver, hostile, or busy).");
    HoldNpcForInteraction(npc);
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest)
        return ActFailed("bad-quest", "No quest " + std::to_string(questId) + " exists on this server.");
    if (bot->IsMounted())
        ai->Unmount();
    bot->SetFacingToObject(npc);
    QuestStatus status = bot->GetQuestStatus(questId);
    if (status == QUEST_STATUS_REWARDED)
        return ActFailed("already-rewarded", "Quest " + std::to_string(questId) + " is rewarded already for " + task.botName + ".");
    // The core's normal turn-in path requires the NPC's quest-involved relation (the creature that ends this quest)
    // unless the quest auto-completes. The bot both takes and hands the quest in at this one NPC, so a row pointing at a
    // giver that cannot finish it refuses here, before the accept, instead of doing half the errand.
    if (!quest->HasFlag(QUEST_FLAGS_AUTO_COMPLETE) && !npc->hasInvolvedQuest(questId))
        return ActFailed("not-ender", "The NPC does not end quest " + std::to_string(questId) +
            " (it is not the quest's turn-in NPC).");
    bool accepted = false;
    if (status == QUEST_STATUS_NONE)
    {
        if (!npc->hasQuest(questId))
            return ActFailed("not-offered", "The NPC does not offer quest " + std::to_string(questId) + ".");
        if (!bot->CanTakeQuest(quest, false))
            return ActFailed("cannot-take", "The bot cannot take quest " + std::to_string(questId) +
                " (its prerequisites, level, class or a rewarded copy).");
        if (!tbhost::quest::AcceptDirect(bot, quest, npc))
            return ActFailed("accept-failed", "The core refused to give quest " + std::to_string(questId) + " to " + task.botName + ".");
        status = bot->GetQuestStatus(questId);
        accepted = status != QUEST_STATUS_NONE;
        if (!accepted)
            return ActFailed("accept-failed", "Quest " + std::to_string(questId) + " is still not in " + task.botName + "'s log after the accept.");
    }
    if (!bot->CanRewardQuest(quest, false))
    {
        std::string needs;
        for (auto const& item : tbhost::quest::RequiredItems(quest))
        {
            if (!needs.empty())
                needs += ", ";
            needs += std::to_string(item.second) + " x item " + std::to_string(item.first) + " (carrying " +
                std::to_string(bot->GetItemCount(item.first, false)) + ")";
        }
        return ActFailed("not-ready", "Quest " + std::to_string(questId) + " is not ready to turn in" +
            (needs.empty() ? std::string(" (its objectives are not complete)") : ": it needs " + needs) + ".");
    }
    // The bag room the hand-in needs, checked before the quest is completed and for the chosen choice AND every fixed
    // reward together (the core's RewardQuest stores the fixed items one by one and skips any it cannot store, so a
    // check per reward would let two rewards each pass against the same last free slot). No choice fits: refused.
    uint32_t choice = 0;
    if (quest->GetRewChoiceItemsCount() > 0)
    {
        bool hasItemChoice = false;
        bool found = false;
        for (uint32_t i = 0; i < quest->GetRewChoiceItemsCount(); ++i)
        {
            if (quest->RewardChoiceItemType[i] != LootItemType::Item)
                continue;
            hasItemChoice = true;
            if (tbhost::quest::CanStoreReward(bot, quest, i, false))
            {
                choice = i;
                found = true;
                break;
            }
        }
        if (!hasItemChoice)
            return ActFailed("currency-reward", "Quest " + std::to_string(questId) +
                " only offers non-item reward choices (skipped instead of handing out as an item).");
        if (!found)
            return ActFailed("bags-full", "The bot cannot store any of quest " + std::to_string(questId) +
                "'s reward choices (a full bag or a unique-item limit).");
    }
    else if (!tbhost::quest::CanStoreReward(bot, quest, 0, false))
        return ActFailed("bags-full", "The bot cannot store quest " + std::to_string(questId) +
            "'s reward (a full bag or a unique-item limit).");
    if (!tbhost::quest::RewardDirect(bot, quest, choice, npc, true))
        return ActFailed("currency-reward", "Quest " + std::to_string(questId) +
            "'s reward choice is not an item reward (skipped instead of handing out as an item).");
    QuestStatus const after = bot->GetQuestStatus(questId);
    bool const rewarded = after == QUEST_STATUS_REWARDED || (quest->IsRepeatable() && after == QUEST_STATUS_NONE);
    if (!rewarded)
        return ActFailed("reward-failed", "The core did not reward quest " + std::to_string(questId) + " for " + task.botName +
            " (its status is still " + std::to_string(uint32(after)) + ").");
    return ActDone("rewarded quest " + std::to_string(questId) + (accepted ? " (accepted and turned in)" : " (turned in)"));
}

// Before each start the bot stands still: it stopped at its stand already (the stay position is the stand), a bot still on the last yards is stopped and the
// start comes on the next look (RC::ActWaitsForStop).
bool HoldForAct(PlayerbotAI* ai, Player* bot)
{
    ai->DropQueuedMovementOrders();
    if (bot->HasUnitState(UNIT_STATE_LOST_CONTROL))
        return false;
    if (bot->IsNonMeleeSpellCast(false))
        bot->InterruptNonMeleeSpells(false);
    bool const moving = RC::ActWaitsForStop(sServerFacade.isMoving(bot), !bot->movespline->Finalized());
    // A flight in the air is not the bot's walk: stopping it cuts the spline and leaves it hovering. `moving` still holds
    // this look, and the next sees a landed bot.
    if (moving && !ai->IsJumping())
        ai->StopMoving();
    return moving;
}

// ---- the stand: kApproachBackoff short of the object on the bot's side, on the floor ----
bool StandPoint(Player* bot, WorldObject* object, float& x, float& y, float& z)
{
    RC::Point3 const stand = RC::StandingPoint(bot->GetPositionX(), bot->GetPositionY(), object->GetPositionX(), object->GetPositionY(), object->GetPositionZ());
    x = stand.x;
    y = stand.y;
    z = stand.z;
    Map* map = bot->FindMap();
    if (!map)
        return false;
    // The object's height may be above the floor (a door's centre): the floor under the stand, within a few yards of the object's height and the bot's.
    float const base = std::max(object->GetPositionZ(), bot->GetPositionZ());
    float const ground = GetHeightCompat(map, x, y, base + 1.0f, true, 12.0f);
    z = ground > INVALID_HEIGHT ? ground : bot->GetPositionZ();
    return true;
}

// Queues the walk to the stand. False (with the task failed by the caller) when the host refuses the order.
bool OrderWalk(RunTasks& rt, Task& task, Player* bot, WorldObject* object, std::string& code, std::string& detail)
{
    h3::OrderSpec spec;
    spec.verb = "come";
    spec.fromRun = true;
    spec.map = bot->GetMapId();
    if (task.useAtPoint)
    {
        spec.precisePoint = true;
        spec.x = task.walkX;
        spec.y = task.walkY;
        spec.z = task.walkZ;
    }
    else if (!StandPoint(bot, object, spec.x, spec.y, spec.z))
    {
        code = "unreachable";
        detail = "The bot is on no map.";
        return false;
    }
    uint32 seq = 0;
    if (!h3::QueueOrder(bot, spec, code, detail, seq))
        return false;
    task.walkSeq = seq;
    task.walkX = spec.x;
    task.walkY = spec.y;
    task.walkZ = spec.z;
    task.walkMap = spec.map;
    ++rt.queuedOrders;
    return true;
}

// ---- aggregate ritual task: normal target lookup, movement and result ledger ----
bool RitualOwns(RunRec const& rec, Player* bot, Player* lead)
{
    if (!bot || !lead || !BotMgr::Instance().IsBot(bot->GetGUID()) || !AiOf(bot) ||
        !bot->IsInWorld() || !bot->IsAlive() || bot->IsBeingTeleported() || bot->IsInFlight() ||
        bot->HasUnitState(UNIT_STATE_LOST_CONTROL) || bot->FindMap() != lead->FindMap() || !lead->GetGroup() || !lead->GetGroup()->IsMember(bot->GetGUID()))
        return false;
    if (!rec.commander.IsEmpty() && bot != lead && !rec.bound.count(bot->GetGUID()))
        return false;
    ObjectGuid const commander = rec.commander.IsEmpty() ? rec.leader : rec.commander;
    return (bot == lead && rec.commander.IsEmpty()) || h3::CommanderGuid(bot->GetGUID()) == commander;
}

InstanceScript* RitualScript(Player* lead)
{
    Map* map = lead ? lead->FindMap() : nullptr;
    InstanceMap* instance = map ? map->ToInstanceMap() : nullptr;
    return instance ? instance->GetInstanceScript() : nullptr;
}

void EndRitual(ObjectGuid owner, RunTasks& rt, bool ok, std::string const& reason, uint32 nowMs)
{
    RitualTask& task = rt.ritual;
    RunRec* rec = Find(owner);
    Player* lead = ObjectAccessor::FindPlayer(owner);
    for (RitualMember const& m : task.members)
    {
        uint64 const key = GuidKeyCompat(m.guid);
        if (RC::RitualHolds().ReservedBy(key, task.token))
        {
            Player* bot = ObjectAccessor::FindPlayer(m.guid);
            ritual::EndCleanup const cleanup = ritual::EndRelease(rec && RitualOwns(*rec, bot, lead),
                h3::LastCommandSeq(m.guid) == m.commandSeq, m.walkSeq, h3::LastOrder(m.guid).seq);
            // Never interrupt a replacement order or an unrelated spell.
            if (bot && cleanup.interruptCast)
                for (CurrentSpellTypes type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
                    if (Spell* spell = bot->GetCurrentSpell(type))
                        if (spell->GetSpellInfo() &&
                            ((task.animSpell && spell->GetSpellInfo()->Id == task.animSpell) ||
                             (task.ritualSpell && spell->GetSpellInfo()->Id == task.ritualSpell)))
                            bot->InterruptNonMeleeSpells(false, spell->GetSpellInfo()->Id);
            // The gather walk's own stay and passive go with the task on every end, the bad ones too (a fight first, a
            // participant stunned, dead or moved away): the release helpers match the walk's order sequence themselves.
            if (bot && cleanup.releaseWalk)
            {
                h3::ReleasePlacePassive(bot, m.walkSeq);
                h3::ReleasePlaceStay(bot, m.walkSeq, m.walkX, m.walkY, m.walkZ, m.walkMap);
                h3::CancelRunOrders(m.guid);
                if (PlayerbotAI* ai = AiOf(bot))
                {
                    ai->DropQueuedMovementOrders();
                    if (!ai->IsJumping()) ai->StopMoving();
                }
            }
            RC::RitualHolds().ReleaseReserved(key, task.token);
        }
        BotTaskState& state = rt.lastByBot[m.guid];
        state.busy = false;
        state.reply = ok ? 1 : 2;
        state.text = reason;
    }
    task.active = false;
    SetReply(rt, ok, ok ? reason : "ritual: " + reason);
    if (ok) ++TotalsRw().done;
    else if (reason != "cancelled") ++TotalsRw().failed;
    if (rec) NoteTaskEvent(*rec, nowMs, "ritual", int32(task.entry), (ok ? "done: " : "failed: ") + reason);
}

static_assert(ritual::kEventNotStarted == NOT_STARTED && ritual::kEventInProgress == IN_PROGRESS &&
    ritual::kEventFail == FAIL, "TbRunRitualPure.h mirrors the core's EncounterState");

OrderAnswer BeginRitualTask(RunRec& rec, Player* lead, std::vector<Player*> const& bots,
    RC::RitualOrder const& order, uint32 nowMs)
{
    ai::PlanStep const* step = DungeonRun::Current(rec.run);
    ai::PlanStep const* hold = DungeonRun::EventHoldAhead(rec.run);
    if (!step || step->kind != ai::PlanStepKind::Ritual || !hold ||
        !(hold->flags & ai::kPlanFlagDoneData) || !(hold->flags & ai::kPlanFlagEncounter) || hold->param != DONE ||
        !order.spec.ByEntry() || !order.spec.hasPoint || order.spec.entry != step->entry ||
        ai::PlanDistance(order.spec.point.x, order.spec.point.y, order.spec.point.z, step->x, step->y, step->z) > 0.1f)
        return Refuse("invalid", "ritual requires the current plan altar and an encounter-data hold.");
    if (!lead || lead->GetGUID() != rec.leader || rec.run.state != DungeonRun::State::Running ||
        !lead->IsInWorld() || !RitualScript(lead))
        return Refuse("unavailable", "No instance script is available for the ritual.");
    RunTasks& rt = Table()[rec.leader];
    if (rt.ritual.active || !rt.byBot.empty())
        return Refuse("busy", "The run already has an active task.");
    if (char const* notReset = ritual::StartRefusal(RitualScript(lead)->GetData(hold->entry)))
        return Refuse("busy", notReset);
    uint32 const required = step->param ? step->param : ai::kPlanDefaultRitualBots;
    if (order.bots.size() != required || required < 2 || required > RC::kRitualMaxBotNames)
        return Refuse("invalid", "The ritual participant count does not match the plan.");
    if (!RC::EntryPointInReach(lead->GetDistance(step->x, step->y, step->z), sPlayerbotAIConfig.reactDistance))
        return Refuse("too-far", "Move the group closer to the ritual altar.");
    ObjectGuid guid;
    if (!FindByEntry(lead, order.spec, false, guid, {}))
        return Refuse("invalid-target", "The plan's ritual altar was not found.");
    GameObject* go = TargetOf(lead, guid, false).go;
    if (!go || go->GetGoType() != GAMEOBJECT_TYPE_RITUAL || !go->GetOwnerGUID().IsEmpty() ||
        go->GetGOInfo()->ritual.casters != required || go->GetUniqueUseCount() != 0)
        return Refuse("invalid-target", "The altar is not an unused, unsummoned ritual of the required size.");
    RitualTask task;
    task.runId = rec.runId;
    task.step = rec.run.step;
    task.target = guid;
    task.entry = go->GetEntry();
    task.map = lead->GetMapId();
    task.instance = lead->GetInstanceId();
    task.eventId = hold->entry;
    task.doneValue = hold->param;
    task.animSpell = go->GetGOInfo()->ritual.animSpell;
    task.ritualSpell = go->GetGOInfo()->ritual.spell;
    for (std::string const& name : order.bots)
    {
        Player* bot = nullptr;
        for (Player* candidate : bots)
            if (candidate && StringEqualI(candidate->GetName(), name)) bot = candidate;
        if (!RitualOwns(rec, bot, lead) || bot->IsInCombat())
            return Refuse("not-bound", name + " is not an available owned ritual participant.");
        for (auto const& m : task.members)
            if (m.guid == bot->GetGUID()) return Refuse("invalid", "A ritual participant was named twice.");
        for (auto const& run : Table())
            if (Busy(run.first, bot->GetGUID())) return Refuse("busy", name + " has another task.");
        if (RC::RitualHolds().Claimed(GuidKeyCompat(bot->GetGUID())))
            return Refuse("busy", name + " already belongs to another ritual.");
        task.members.push_back({bot->GetGUID(), NameOf(bot), h3::LastCommandSeq(bot->GetGUID()), 0});
    }
    static uint64 nextToken = 0;
    task.token = ++nextToken;
    if (!task.token) task.token = ++nextToken;
    for (auto const& m : task.members)
        if (!RC::RitualHolds().Reserve(GuidKeyCompat(m.guid), task.token))
        {
            for (auto const& reserved : task.members)
                RC::RitualHolds().ReleaseReserved(GuidKeyCompat(reserved.guid), task.token);
            return Refuse("busy", "A ritual participant could not be reserved.");
        }
    task.active = true;
    rt.ritual = std::move(task);
    rt.state = TaskState();
    rt.state.carrier = rt.ritual.members.front().guid;
    for (auto const& m : rt.ritual.members)
    {
        BotTaskState& state = rt.lastByBot[m.guid];
        state.bot = m.guid;
        state.botName = m.name;
        state.verb = "ritual";
        state.entry = go->GetEntry();
        state.busy = true;
        state.reply = 0;
        state.text.clear();
    }
    ++TotalsRw().began;
    NoteTaskEvent(rec, nowMs, "ritual", int32(go->GetEntry()), "accepted owned group; waiting for gathering and instance event");
    return Accepted("party", required);
}

void LookRitual(ObjectGuid owner, RunTasks& rt, uint32 dt, uint32 nowMs)
{
    RitualTask& task = rt.ritual;
    RunRec* rec = Find(owner);
    Player* lead = ObjectAccessor::FindPlayer(owner);
    if (!rec || rec->runId != task.runId || rec->run.step != task.step ||
        rec->run.state != DungeonRun::State::Running || !lead || !lead->IsInWorld() || !lead->IsAlive() ||
        lead->IsBeingTeleported() || lead->IsInFlight() || lead->GetMapId() != task.map || lead->GetInstanceId() != task.instance)
    {
        EndRitual(owner, rt, false, "run, step or instance changed", nowMs);
        return;
    }
    GameObject* go = TargetOf(lead, task.target, false).go;
    InstanceScript* script = RitualScript(lead);
    if (!script)
    {
        EndRitual(owner, rt, false, "instance script disappeared", nowMs);
        return;
    }
    ritual::Observation o;
    o.allReady = true;
    uint32 const event = script->GetData(task.eventId);
    ritual::ObserveEvent(o, event, task.doneValue);
    if (!go && !o.eventStarted)
    {
        EndRitual(owner, rt, false, "ritual altar disappeared before event confirmation", nowMs);
        return;
    }
    o.uniqueUsers = go ? go->GetUniqueUseCount() : 0;
    // The members not at the altar, with their distance to it: the gather timeout's reason names them so the run can
    // retry once without them (GatherTimeoutText, DungeonRunPolicy.h RitualStep).
    std::vector<std::pair<std::string, float>> away;
    for (auto& m : task.members)
    {
        Player* bot = ObjectAccessor::FindPlayer(m.guid);
        if (!RitualOwns(*rec, bot, lead) || !RC::RitualHolds().ReservedBy(GuidKeyCompat(m.guid), task.token) ||
            h3::LastCommandSeq(m.guid) != m.commandSeq)
        {
            o.valid = false;
            break;
        }
        // The final use may despawn the altar or start combat in this same tick.
        if (o.eventStarted) continue;
        o.inCombat = o.inCombat || bot->IsInCombat();
        // The core's own use rule and nothing more: CMSG_GAME_OBJ_USE (WorldSession::HandleGameObjectUseOpcode) asks
        // only GetGameObjectIfCanInteractWith (the display's box grown by the interaction distance), and
        // GameObject::Use(GAMEOBJECT_TYPE_RITUAL) checks no line of sight. A LOS test here can never pass: for a
        // gameobject IsWithinLOSInMap aims at its hit-sphere point, which is its own origin (combat reach 0), inside
        // the altar's collision model (display 2490: a 2.3 x 2.6 x 1.5 yd box), so the ray hits the altar itself
        // (Uldaman keepers and Archaedas altars, Dec 4 2026: gathering timed out with the party 1.3-3.5 yd away).
        bool const inRange = bot->GetGameObjectIfCanInteractWith(task.target) == go;
        bool const held = RC::RitualHolds().Holds(GuidKeyCompat(m.guid));
        if (!inRange && go)
            away.push_back({m.name, bot->GetDistance(go)});
        if (!inRange)
        {
            o.allReady = false;
            if (task.state.phase == ritual::Phase::Gather && !held && !m.walkSeq && !o.inCombat && !o.eventStarted)
            {
                Task walk;
                std::string code, detail;
                if (!OrderWalk(rt, walk, bot, go, code, detail))
                {
                    EndRitual(owner, rt, false, "gather refused for " + m.name + ": " + code + " " + detail, nowMs);
                    return;
                }
                m.walkSeq = walk.walkSeq;
                m.walkX = walk.walkX;
                m.walkY = walk.walkY;
                m.walkZ = walk.walkZ;
                m.walkMap = walk.walkMap;
                m.commandSeq = h3::LastCommandSeq(m.guid);
            }
            if (held) o.valid = false;
        }
        else if (!held && task.state.phase == ritual::Phase::Gather)
        {
            if (bot->HasUnitState(UNIT_STATE_LOST_CONTROL) || AiOf(bot)->IsJumping())
                o.allReady = false;
            else if (HoldForAct(AiOf(bot), bot))
                o.allReady = false;
            else
                RC::RitualHolds().HoldReserved(GuidKeyCompat(m.guid), task.token);
        }
        else if (sServerFacade.isMoving(bot) || !bot->movespline->Finalized())
            o.allReady = false;
        if (m.walkSeq)
        {
            h3::OrderStatus const status = h3::LastOrder(m.guid);
            if (status.seq == m.walkSeq && status.result.compare(0, 5, "fail:") == 0) o.valid = false;
        }
    }
    ritual::Decision const decision = ritual::Advance(task.state, o, task.members.size(), dt);
    if (decision.action == ritual::Action::Done)
    {
        EndRitual(owner, rt, true, decision.reason, nowMs);
        return;
    }
    if (decision.action == ritual::Action::Fail)
    {
        // The gather timeout names the members that stayed away (uld-full-1200 step 121: Ulrog 23 yd off, and the reason
        // said only "ritual gathering timed out"); the run policy retries once without them.
        if (std::strcmp(decision.reason, "ritual gathering timed out") == 0)
            EndRitual(owner, rt, false, ritual::GatherTimeoutText(away), nowMs);
        else
            EndRitual(owner, rt, false, decision.reason, nowMs);
        return;
    }
    if (decision.action != ritual::Action::Use) return;
    RitualMember const& member = task.members.at(task.state.used);
    Player* bot = ObjectAccessor::FindPlayer(member.guid);
    if (!bot || bot->GetGameObjectIfCanInteractWith(task.target) != go || !SendGameObjectUse(bot, go))
    {
        EndRitual(owner, rt, false, "ritual object use refused for " + member.name, nowMs);
        return;
    }
    ritual::Used(task.state, task.members.size());
    NoteTaskEvent(*rec, nowMs, "ritual", int32(task.entry), "use sent: " + member.name + "; waiting for instance event");
}

// ---- one look at one task ----
// Returns true when the task is over.
bool Look(ObjectGuid owner, RunTasks& rt, Task& task, uint32 diffMs, uint32 nowMs)
{
    Player* bot = ObjectAccessor::FindPlayer(task.bot);
    Player* lead = ObjectAccessor::FindPlayer(owner);
    PlayerbotAI* ai = bot && bot->IsInWorld() ? AiOf(bot) : nullptr;
    // A fight only with units the group cannot attack is no fight to the task either (DungeonRun::CombatLetGo): the
    // walk and the act do not stop in it, as the policy's own step does.
    RunRec* const runRec = task.ownerKind == OwnerKind::Run ? Find(owner) : nullptr;
    bool const combatLetGo = runRec && DungeonRun::CombatLetGo(runRec->run);
    auto runTaskOwns = [&](ObjectGuid botGuid)
    {
        bool const playerLed = runRec && !runRec->commander.IsEmpty();
        ObjectGuid const expectedCommander = playerLed ? runRec->commander : owner;
        bool const isLead = lead ? botGuid == lead->GetGUID() : botGuid == owner;
        bool const inRoster = runRec && runRec->bound.count(botGuid) != 0;
        return RunTaskBotOwned(playerLed, isLead, inRoster, h3::CommanderGuid(botGuid) == expectedCommander);
    };
    Obs o;
    o.botAvailable = ai && bot->FindMap() && bot->IsAlive() && !bot->IsBeingTeleported() && !bot->IsInFlight();
    o.teleporting = bot && bot->IsAlive() && (!bot->IsInWorld() || bot->IsBeingTeleported());
    // A follower that left the commanded party is not ours to order any more.
    if (o.botAvailable)
    {
        if (task.ownerKind == OwnerKind::Run)
        {
            if (!runTaskOwns(task.bot))
            {
                Finish(owner, rt, task, false, RC::kCodeUnavailable, "The bot left the commanded party.", nowMs);
                return true;
            }
        }
        else if (!lead || !cmd::IsCommandedBy(lead, bot))
        {
            Finish(owner, rt, task, false, RC::kCodeUnavailable, "The bot is no longer bound to this commander.", nowMs);
            return true;
        }
    }
    Target target;
    if (o.botAvailable)
    {
        target = TargetOf(bot, task.target, task.rec.corpse || task.rec.lootLike, task.npcTarget);
        o.targetPresent = target.object() != nullptr;
        o.inCombat = bot->IsInCombat() && !combatLetGo;
        if (task.useAtPoint)
        {
            ai::PlanStep const* step = runRec ? DungeonRun::Current(runRec->run) : nullptr;
            if (!step || !step->openProof || step->kind != ai::PlanStepKind::UseItem || step->entry != task.entry ||
                step->x != task.walkX || step->y != task.walkY || step->z != task.walkZ ||
                task.walkMap != bot->GetMapId() || !lead || !bot->IsInMap(lead))
            {
                Finish(owner, rt, task, false, RC::kCodeUnavailable, "The item step or instance changed.", nowMs);
                return true;
            }
            o.targetPresent = true;
            o.distance = bot->GetExactDist(task.walkX, task.walkY, task.walkZ);
            o.inRange = o.distance <= kItemPointReach;
        }
        else if (WorldObject* object = target.object())
        {
            o.distance = bot->GetDistance(object);
            if (target.go)
                o.inRange = target.go->IsWithinDistInMap(bot);
            else if (target.npc)
                o.inRange = target.npc->IsWithinDistInMap(bot, INTERACTION_DISTANCE);
            else
                o.inRange = o.distance <= kCorpseRangeYd;
        }
        if ((task.rec.kind == Kind::Buy || task.rec.kind == Kind::Quest) && !task.npcHeld && o.inRange && target.npc)
        {
            HoldNpcForInteraction(target.npc);
            task.npcHeld = true;
        }
        o.moving = sServerFacade.isMoving(bot) || !bot->movespline->Finalized();
        o.hostBot = h3::IsHostBot(bot);
        // An item use watches its own spell's bar only: another spell of the bot's is not the act.
        Spell* generic = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        Spell* channeled = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
        if (task.rec.kind == Kind::Use && task.spellId)
            o.casting = (generic && generic->GetSpellInfo() && generic->GetSpellInfo()->Id == task.spellId) ||
                (channeled && channeled->GetSpellInfo() && channeled->GetSpellInfo()->Id == task.spellId);
        else
            o.casting = generic != nullptr || channeled != nullptr;
        // A cast the core broke (an interrupt, a failed check at its end): its failure is kept beside the engine's
        // queue, so the act is a resendable failure and never read as a use that completed. A failure that arrives
        // while this bot's bar is still up belongs to another request of the spell (a duplicate use is refused while
        // the first one prepares) and is dropped, never taken for this cast's end.
        if (task.rec.kind == Kind::Use && task.rec.actStarted && task.spellId)
        {
            bool failed = false;
            if (auto* session = dynamic_cast<TortoiseBots::BotSession*>(bot->GetSession()))
            {
                TortoiseBots::CastResult failure;
                while (session->TakeSpellFailure(task.spellId, task.failureSerial, failure))
                    failed = true;
            }
            if (failed && !o.casting)
                task.castBroken = true;
            o.castInterrupted = task.castBroken;
        }
        if (task.walkSeq)
        {
            h3::OrderStatus const status = h3::LastOrder(task.bot);
            if (status.seq == task.walkSeq && status.result.compare(0, 5, "fail:") == 0)
            {
                o.walkOrderFailed = true;
                o.walkOrderText = status.result;
            }
        }
        // Nothing to walk to (a use_item from the bags): the task clock's walk stage passes at this first look, so the cast
        // starts at once (RC::MakeInPlaceTask).
        if (!task.rec.state.walks)
        {
            o.targetPresent = true;
            o.inRange = true;
            o.distance = 0.0f;
        }
        o.objectPresent = target.go != nullptr;
        o.objectState = PackedState(target.go);
        if (task.rec.lootLike)
        {
            o.lootViewPresent = bot->GetLootByWorldObjectGUID(task.target) != nullptr;
            o.openingCastActive = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL) != nullptr;
            RC::LootWatch const* watch = RC::LootOrders().Find(GuidKeyCompat(task.bot));
            o.watchFound = watch != nullptr;
            if (watch)
            {
                o.windowFinished = watch->finished;
                o.windowRefused = watch->refused;
                o.itemsTaken = RC::LootedItemCount(*watch);
                o.looted = RC::FormatLootedItems(*watch);
            }
        }
    }
    Step step = Advance(task.rec, o, diffMs);
    switch (step.what)
    {
        case Do::Wait:
            return false;
        case Do::OrderWalk:
        {
            if (!task.useAtPoint && !target.object())
                return false;
            std::string code, detail;
            if (!OrderWalk(rt, task, bot, target.object(), code, detail))
            {
                Finish(owner, rt, task, false, RC::kCodeUnreachable, "The bot could not be sent to the object (" + code + ": " + detail + ").", nowMs);
                return true;
            }
            return false;
        }
        case Do::BeginAct:
        {
            ActResult result;
            std::string methodWhy;
            if (task.ownerKind == OwnerKind::Run && !LeadGroupLoot(lead ? lead : bot, methodWhy))
                result = ActFailed("loot-method", methodWhy + ": no loot or object is used while the group's loot method is not group loot or need-before-greed.");
            else if (HoldForAct(ai, bot))
                result = ActFailed(RC::CastReasonCode("moving"), RC::OpenRefusalText("moving", 0), ActStart::Retry);
            else if (task.rec.kind == Kind::Gossip)
            {
                if (target.npc)
                    result = BeginGossipAct(task, bot, ai, target.npc, owner);
                else
                    result = ActFailed(GossipOrder::kCodeNoNpc, "The NPC is gone.");
            }
            else if (task.rec.kind == Kind::Buy)
            {
                if (target.npc)
                    result = BeginBuyAct(task, bot, ai, target.npc);
                else
                    result = ActFailed(GossipOrder::kCodeNoNpc, "The vendor is gone.");
            }
            else if (task.rec.kind == Kind::Quest)
            {
                if (target.npc)
                    result = BeginQuestAct(task, bot, ai, target.npc);
                else
                    result = ActFailed(GossipOrder::kCodeNoNpc, "The quest giver is gone.");
            }
            else if (task.rec.kind == Kind::Use)
            {
                auto cast = [&] { return BeginItemUseAct(task, bot, ai); };
                if (task.useAtPoint)
                {
                    ItemPointProof const proof = runRec ? ReadItemPointProof(lead, *runRec) : ItemPointProof{};
                    result = proof.UseUnlessPresent(
                        ActFailed(RC::kCodeUnavailable, "Cannot confirm the summon is absent. Item held."),
                        ActDone("summon already alive"), cast);
                }
                else
                    result = cast();
            }
            else if (task.rec.lootLike)
                result = BeginLootAct(task, bot, ai, lead ? lead : bot, target);
            else if (target.go)
                result = BeginObjectAct(task, bot, ai, target.go);
            else
                result = ActFailed(RC::kCodeInvalidTarget, "The object is gone.");
            if (result.how == ActStart::Done)
            {
                Finish(owner, rt, task, true, "", result.payload, nowMs);
                return true;
            }
            NoteActStart(task.rec, result.how == ActStart::Started, result.how == ActStart::Failed, result.code, result.message);
            return false;
        }
        case Do::Succeed:
            Finish(owner, rt, task, true, "", step.message, nowMs);
            return true;
        case Do::Fail:
            Finish(owner, rt, task, false, step.code, step.message, nowMs);
            return true;
    }
    return false;
}
}

// The nearest living creature of the entry around the bot (a run's own NPC, by what a client would see in range).
bool FindNpcByEntry(Player* bot, uint32 entry, float yd, ObjectGuid& out)
{
    std::vector<RC::EntryCandidate> found;
    std::map<uint64, ObjectGuid> keys;
    std::list<Creature*> bodies;
    bot->GetCreatureListWithEntryInGrid(bodies, entry, yd + 1.0f);
    for (Creature* creature : bodies)
        if (creature && creature->IsAlive() && creature->IsInWorld())
        {
            uint64 const key = GuidKeyCompat(creature->GetGUID());
            keys[key] = creature->GetGUID();
            found.push_back(RC::EntryCandidate{ key, bot->GetDistance(creature) });
        }
    uint64 key = 0;
    if (!RC::PickNearestEntry(found, yd, key))
        return false;
    out = keys[key];
    return true;
}

// What the instance script knows of a gossip NPC the by-entry search did not find (#1018, zf-13/zf-14: Weegli Blastfuse never came within
// 40 yd of the party after the pyramid event, and the refusal could not say whether he lay dead on the stairs or stood alive somewhere
// else). Only a script that keys its creatures BY ENTRY answers (Zul'Farrak's keeps its five freed prisoners that way, GetGuidData(7607));
// any other script reads the entry as one of its own data indices and returns another guid or none, so the creature the guid names must
// carry the asked entry (checked here) or the answer is empty, as it is for a script with no creature, one out of the world, or none at all.
// A body is worded with its distance (it may lie far beyond the 40 yd search) and the respawn timer the creature carries; the format is
// GossipNpcWhereText (tested in test_run_tasks).
std::string GossipNpcWhereabouts(Player* bot, uint32 entry)
{
    InstanceScript* const script = bot->GetInstanceScript();
    if (!script)
        return std::string();
    ObjectGuid const guid = script->GetGuidData(entry);
    if (guid.IsEmpty() || !guid.IsCreature())
        return std::string();
    Creature* const npc = ObjectAccessor::GetCreature(*bot, guid);
    if (!npc || !npc->IsInWorld() || npc->GetEntry() != entry)
        return std::string();
    int64 respawnInS = 0;
    if (!npc->IsAlive() && npc->GetRespawnTime() > GameTime::GetGameTime())
        respawnInS = int64(npc->GetRespawnTime() - GameTime::GetGameTime());
    return GossipNpcWhereText(npc->GetName(), entry, npc->IsAlive(), bot->GetDistance(npc), npc->GetPositionX(), npc->GetPositionY(),
        npc->GetPositionZ(), respawnInS);
}

// ======================================================================================================================================================
// the orders (shared by run and commander)
// ======================================================================================================================================================
namespace
{
OrderAnswer BeginTask(OwnerKind ownerKind, ObjectGuid owner, Player* lead, std::vector<Player*> const& bots, TaskOrder const& order, ObjectGuid resolvedTarget, uint32 nowMs)
{
    bool const isLoot = order.verb == Verb::Loot;
    bool const isGossip = order.verb == Verb::Gossip;
    bool const isBuy = order.verb == Verb::Buy;
    bool const isQuest = order.verb == Verb::Quest;
    bool const isNpc = isGossip || isBuy || isQuest;
    if ((isBuy || isQuest) && ownerKind != OwnerKind::Run)
        return Refuse("unsupported", "buy and quest orders are the run's own quest step, not a `.tb cmd` order.");
    Player* bot = nullptr;
    for (Player* candidate : bots)
        if (candidate && StringEqualI(candidate->GetName(), order.bot))
            bot = candidate;
    if (!bot)
        return Refuse("no-bot", "That bot is not in your commanded group.");
    PlayerbotAI* ai = AiOf(bot);
    if (!ai || !bot->IsAlive() || bot->IsInFlight() || bot->IsBeingTeleported())
        return Refuse("unavailable", NameOf(bot) + " is dead, on a taxi, teleporting or has no AI.");
    RunTasks& rt = Table()[owner];
    if (rt.ritual.active || RC::RitualHolds().Claimed(GuidKeyCompat(bot->GetGUID())) || rt.byBot.count(bot->GetGUID()))
        return Refuse(RC::kCodeBusy, NameOf(bot) + " is carrying out an earlier order.");
    // A run that let its whole fight go (a unit the party cannot attack holds it) is no fight: the task goes ahead,
    // as the policy's own step does (DungeonRun::CombatLetGo).
    RunRec* const runRec = ownerKind == OwnerKind::Run ? Find(owner) : nullptr;
    bool const combatLetGo = runRec && DungeonRun::CombatLetGo(runRec->run);
    if (bot->IsInCombat() && !combatLetGo)
        return Refuse(RC::kCodeInCombat, NameOf(bot) + " is in combat.");
    if (ownerKind == OwnerKind::Run)
    {
        bool const playerLed = runRec && !runRec->commander.IsEmpty();
        ObjectGuid const expectedCommander = playerLed ? runRec->commander : owner;
        bool const inRoster = runRec && runRec->bound.count(bot->GetGUID()) != 0;
        if (!RunTaskBotOwned(playerLed, bot == lead, inRoster, h3::CommanderGuid(bot->GetGUID()) == expectedCommander))
            return Refuse("not-bound", playerLed
                ? NameOf(bot) + " is not in the run's commanded party."
                : NameOf(bot) + " is not bound to the lead bot as its commander (`.tb master`).");
    }
    if (isBuy || isQuest)
    {
        // Only the run's own quest row may be served: the vendor, item and NPC the order names are the row's, so a stray
        // order cannot make a bot buy or hand in anything the plan did not choose.
        PlanStep const* step = runRec ? DungeonRun::RunQuestStepOf(&runRec->run) : nullptr;
        if (!step)
            return Refuse("not-allowed", "buy and quest orders are the run's own quest step, and no quest step is current.");
        if (isBuy && (step->vendor != order.spec.entry || step->vendorItem != order.itemId))
            return Refuse("not-allowed", "The run's quest step does not buy item " + std::to_string(order.itemId) + " from entry " +
                std::to_string(order.spec.entry) + ".");
        if (isQuest && (step->entry != order.spec.entry || step->item != order.itemId))
            return Refuse("not-allowed", "The run's quest step does not hand in quest " + std::to_string(order.itemId) + " at entry " +
                std::to_string(order.spec.entry) + ".");
    }

    // A use with no object target is cast from the bags, at the current row’s stand for use_item_at.
    bool const itemUse = order.verb == Verb::Use && resolvedTarget.IsEmpty() && order.spec.guid == 0 && !order.spec.ByEntry();
    if (itemUse && !bot->GetItemByEntry(order.itemId, ItemSearchLocation::Inventory))
        return Refuse(RC::kCodeNoItem, NameOf(bot) + " does not carry item " + std::to_string(order.itemId) + ".");

    // The target: pre-resolved guid (commander), or a handle of ReadFacts / entry@point (run).
    ObjectGuid guid = resolvedTarget;
    Target target;
    float distance = 0.0f;
    // A loot order's `skip:` handles name bodies its entry search must leave out (a corpse this run answered gone or empty).
    // A handle that no longer resolves is no unit any more: nothing to leave out.
    std::vector<uint64> skipKeys;
    for (uint64 handle : order.skip)
    {
        ObjectGuid skipped;
        if (ResolveHandle(owner, handle, skipped))
            skipKeys.push_back(GuidKeyCompat(skipped));
    }
    if (!itemUse)
    {
        if (guid.IsEmpty())
        {
            if (order.spec.ByEntry())
            {
                float const px = order.spec.hasPoint ? order.spec.point.x : bot->GetPositionX();
                float const py = order.spec.hasPoint ? order.spec.point.y : bot->GetPositionY();
                float const pz = order.spec.hasPoint ? order.spec.point.z : bot->GetPositionZ();
                if (!RC::EntryPointInReach(bot->GetDistance(px, py, pz), sPlayerbotAIConfig.reactDistance))
                    return Refuse(RC::kCodeTooFar, "That point is farther from the bot than AiPlayerbot.ReactDistance. Move the group closer first.");
                if (isNpc)
                {
                    if (!FindNpcByEntry(bot, order.spec.entry, GossipOrder::kSearchYards, guid))
                        return Refuse(GossipOrder::kCodeNoNpc, "No living NPC of entry " + std::to_string(order.spec.entry) +
                            " is within " + std::to_string(int(GossipOrder::kSearchYards)) + " yd of " + NameOf(bot) + "." +
                            (isGossip ? GossipNpcWhereabouts(bot, order.spec.entry) : std::string()));
                }
                else if (!FindByEntry(bot, order.spec, isLoot, guid, skipKeys))
                    return Refuse(RC::kCodeInvalidTarget, NotFoundText(order.spec.entry));
            }
            else if (!ResolveHandle(owner, order.spec.guid, guid))
                return Refuse(RC::kCodeInvalidTarget, "No corpse or game object with that handle is on the group's map (the handle came from an earlier read and no longer resolves).");
        }

        target = TargetOf(bot, guid, isLoot, isNpc);
        if (!target.object())
        {
            if (isNpc)
                return Refuse(GossipOrder::kCodeNoNpc, "No living NPC with that GUID is on the bot's map.");
            return Refuse(RC::kCodeInvalidTarget, isLoot ? "No corpse or game object with that GUID is on the bot's map." : "No game object with that GUID is on the bot's map.");
        }
        distance = bot->GetDistance(target.object());
        if (!RC::WithinReactDistance(distance, sPlayerbotAIConfig.reactDistance))
            return Refuse(RC::kCodeTooFar, "The object is farther from the bot than AiPlayerbot.ReactDistance. Move the group closer first.");
        if (target.go)
        {
            LockJudgement const lock = JudgeLock(GoLockFacts(bot, target.go));
            if (!lock.ok)
                return Refuse(lock.code, lock.text);
        }
        // A run's own gossip step passed MayTalkTo (BeginGossip), which knows the step's NPC; a commander's gossip needs the allowlist.
        if (ownerKind == OwnerKind::Commander && target.npc && !sPlayerbotAIConfig.botGossipNpcs.empty() &&
            !GossipOrder::IsAllowedNpc(sPlayerbotAIConfig.botGossipNpcs, target.npc->GetEntry()))
            return Refuse(GossipOrder::kCodeNotAllowed, GossipOrder::NotAllowedText(sPlayerbotAIConfig.botGossipNpcs));
    }

    Task task;
    task.ownerKind = ownerKind;
    task.verb = order.verb;
    task.bot = bot->GetGUID();
    task.botName = NameOf(bot);
    task.target = guid;
    task.entry = itemUse ? order.itemId : target.object()->GetEntry();
    ai::PlanStep const* point = itemUse && runRec ? DungeonRun::Current(runRec->run) : nullptr;
    if (point && point->kind == ai::PlanStepKind::UseItem && point->openProof)
    {
        if (point->entry != order.itemId || !lead || !bot->IsInMap(lead))
            return Refuse(RC::kCodeUnavailable, "The item or carrier does not match the run.");
        distance = bot->GetExactDist(point->x, point->y, point->z);
        if (!RC::EntryPointInReach(distance, sPlayerbotAIConfig.reactDistance))
            return Refuse(RC::kCodeTooFar, "Move the group closer to the item use point.");
        task.useAtPoint = true;
        task.walkX = point->x;
        task.walkY = point->y;
        task.walkZ = point->z;
        task.walkMap = bot->GetMapId();
    }
    task.goTarget = target.go != nullptr;
    task.npcTarget = target.npc != nullptr;
    bool const chest = target.go && target.go->GetGoType() == GAMEOBJECT_TYPE_CHEST;
    bool const lootLike = !isNpc && (isLoot || chest);
    Kind const kind = itemUse ? Kind::Use : isGossip ? Kind::Gossip : isBuy ? Kind::Buy : isQuest ? Kind::Quest
        : (isLoot ? Kind::Loot : Kind::Open);
    task.rec = MakeRec(kind, lootLike, target.corpse != nullptr, (isLoot || isBuy || isQuest) ? order.itemId : 0, distance,
        target.go && target.go->GetGoType() == GAMEOBJECT_TYPE_GOOBER && !lootLike, task.useAtPoint);
    task.count = order.count;
    task.gossip = order.gossip;
    task.order = order.sourceOrder;
    task.startedMs = nowMs;
    rt.byBot[task.bot] = task;
    rt.state.carrier = task.bot;
    rt.state.reply = 0;
    rt.state.text.clear();
    rt.state.order = order.sourceOrder;
    BotTaskState& bts = rt.lastByBot[task.bot];
    bts.bot = task.bot;
    bts.botName = task.botName;
    bts.busy = true;
    bts.reply = 0;
    bts.verb = VerbName(order.verb);
    bts.entry = task.entry;
    bts.text.clear();
    ++TotalsRw().began;
    return Accepted("bot:" + NameOf(bot), 1);
}
}

// The pinned core has no transition from Behemoth to Varrox. This is a
// bot-led run order only, using a fixed same-copy landing after encounter 5.
static OrderAnswer BringToCave(RunRec& rec, Player* lead, std::vector<Player*> const& bots, ai::PlanStep const& gate)
{
    auto const& r = rec.run;
    auto const& rt = Table()[rec.leader];
    Map* map = lead->FindMap();
    auto* instance = map ? map->ToInstanceMap() : nullptr;
    InstanceScript* script = RitualScript(lead);
    if (!rec.commander.IsEmpty() || r.state != DungeonRun::State::Running || !r.caveBringPending ||
        r.portalRow != r.step || !DungeonRun::CaveBringGate(r, gate) ||
        !rt.byBot.empty() || rt.ritual.active || !instance || map->GetId() != 2974 ||
        !rec.instanceId || map->GetInstanceId() != rec.instanceId || instance->GetOwningGroup() != lead->GetGroup() ||
        !script || script->GetBossState(5) != DONE)
        return Refuse("unavailable", "Cave bring requires the owning bot party and a defeated Blackmaw Behemoth.");

    WorldLocation const landing(2974, 3508.0f, 3030.0f, -60.687f, 4.0f);
    if (!MapManager::IsValidMapCoord(landing) ||
        !(std::abs(GetHeightCompat(map, gate.x, gate.y, gate.z + 2.0f, true, 5.0f) - gate.z) <= 1.5f))
        return Refuse("unreachable", "The cave floor could not be confirmed.");

    h3::OrderSpec stay;
    stay.verb = "stay";
    stay.fromRun = true;
    auto ready = [&](Player* bot)
    {
        // Mirror the same-map TeleportTo refusal checks for every member first.
        if (!RitualOwns(rec, bot, lead) || (bot != lead && !rec.bound.count(bot->GetGUID())) ||
            !bot->GetSession() || bot->GetTransport() || bot->GetVehicle() ||
            bot->IsInCombat() || bot->IsFalling() || (bot->GetPet() && bot->GetPet()->IsInCombat()) ||
            !DungeonRun::AtBehemothRoom(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()) ||
            bot->GetSession()->GetExpansion() < map->GetEntry()->Expansion() ||
            DisableMgr::IsDisabledFor(DISABLE_TYPE_MAP, 2974, bot))
            return false;
        std::string code, detail;
        return h3::PreflightOrder(bot, stay, code, detail);
    };
    auto send = [&](Player* bot)
    {
        // TeleportBotNextTo refuses a self target. The lead uses the same
        // core primitive and explicit instance as the followers.
        if (bot == lead)
        {
            if (!bot->TeleportTo(landing, TELE_TO_NONE, map->GetInstanceId()))
                return false;
            BotMgr::Instance().NoteTeleportStarted(bot->GetGUID(), "setup", 2974);
        }
        else
        {
            h3::Rec record("bring");
            if (!h4::TeleportBotNextTo(bot, lead, false, record, &landing))
                return false;
        }
        if (PlayerbotAI* ai = AiOf(bot))
            ai->DropQueuedMovementOrders();
        uint32 seq = 0;
        std::string code, detail;
        h3::QueueOrder(bot, stay, code, detail, seq);
        return true;
    };
    auto identify = [](Player* bot) { return bot ? GuidKeyCompat(bot->GetGUID()) : 0; };
    uint32 const sent = BringPortalParty(r.portalMembers, bots, lead, identify, ready, send);
    if (!sent)
        return Refuse("unavailable", "The original bot party must be ready together in Behemoth's room.");
    return Accepted("party", sent);
}

OrderAnswer UsePortal(RunRec& rec, Player* lead, std::vector<Player*> const& bots, bool gather)
{
    ai::PlanStep const* step = DungeonRun::Current(rec.run);
    if (!step || step->kind != ai::PlanStepKind::Portal || !lead || rec.leader != lead->GetGUID() ||
        !lead->GetGroup() || bots.empty() || bots.size() + rec.run.portalPlayers.size() != lead->GetGroup()->GetMembersCount())
        return Refuse("unavailable", "The whole bot party must gather at the current portal.");
    if (step->flags & ai::kPlanFlagLandingOnly)
        return Refuse("unsupported", "A manual landing checkpoint cannot issue portal orders.");
    if (step->flags & ai::kPlanFlagPartyBring)
    {
        if (gather || !rec.run.portalPlayers.empty() || bots.size() != lead->GetGroup()->GetMembersCount())
            return Refuse("unsupported", "Only the complete bot party may cross to the cave.");
        return BringToCave(rec, lead, bots, *step);
    }
    // A binding player or guest crosses manually. Prove the same humans
    // still occupy the remaining slots, never submit a click on their behalf.
    std::vector<std::uint64_t> players;
    auto const* stand = rec.run.step ? &rec.run.plan->steps[rec.run.step - 1] : nullptr;
    for (auto const& slot : lead->GetGroup()->GetMemberSlots())
    {
        if (BotMgr::Instance().IsBot(slot.guid))
            continue;
        Player* human = ObjectAccessor::FindPlayer(slot.guid);
        if (!human || !human->IsInWorld() || human->FindMap() != lead->FindMap() || !human->IsAlive() ||
            human->IsBeingTeleported() || human->IsInCombat() || !stand ||
            (human->GetExactDist(stand->x, stand->y, stand->z) > 8.0f &&
             human->GetExactDist(step->x, step->y, step->z) > step->radius))
            return Refuse("unavailable", "Gather each player at the portal or destination.");
        players.push_back(GuidKeyCompat(slot.guid));
    }
    std::sort(players.begin(), players.end());
    if (players != rec.run.portalPlayers)
        return Refuse("unavailable", "The players changed before the portal order.");
    GameObject* portal = lead->FindNearestGameObject(step->entry, 15.0f);
    if (!portal || !portal->isSpawned() || portal->GetGoType() != GAMEOBJECT_TYPE_SPELLCASTER)
        return Refuse("invalid-target", "No matching spell portal is in reach.");
    ObjectGuid const guid = portal->GetGUID();
    RunTasks const& rt = Table()[rec.leader];
    if (!rt.byBot.empty() || rt.ritual.active)
        return Refuse("busy", "An earlier task is still running.");
    for (Player* bot : bots)
        if (!RitualOwns(rec, bot, lead) || bot->IsInCombat() || !bot->GetSession() ||
            (!gather && (bot->GetGameObjectIfCanInteractWith(guid) != portal || !JudgeLock(GoLockFacts(bot, portal)).ok)))
            return Refuse("unavailable", "Every bound bot must be out of combat and able to click the portal.");
    if (gather)
    {
        if (!stand || (stand->kind != ai::PlanStepKind::Rest && stand->kind != ai::PlanStepKind::Move) ||
            portal->GetExactDist(stand->x, stand->y, stand->z) > 15.0f)
            return Refuse("invalid-target", "No portal departure stand.");
        for (Player* bot : bots)
            if (bot->GetExactDist(stand->x, stand->y, stand->z) > 40.0f)
                return Refuse("unavailable", "Gather on the departure floor first.");
        uint32 queued = 0;
        for (Player* bot : bots)
        {
            if (bot->GetGameObjectIfCanInteractWith(guid) == portal)
                continue;
            Task walk;
            walk.useAtPoint = true;
            walk.walkX = stand->x;
            walk.walkY = stand->y;
            walk.walkZ = stand->z;
            std::string code, detail;
            if (!OrderWalk(Table()[rec.leader], walk, bot, portal, code, detail))
                return Refuse(code.c_str(), detail);
            ++queued;
        }
        return Accepted("party", queued);
    }
    auto identify = [](Player* bot) { return GuidKeyCompat(bot->GetGUID()); };
    auto click = [&](Player* bot)
    {
        GameObject* object = bot->GetGameObjectIfCanInteractWith(guid);
        if (!(object == portal && object->isSpawned() && RitualOwns(rec, bot, lead) &&
                !bot->IsInCombat() && bot->GetSession() && JudgeLock(GoLockFacts(bot, object)).ok && SendGameObjectUse(bot, object)))
            return false;
        // The portal's gossip near-teleports the clicker only, and the click itself starts it (IsBeingTeleported). A controlled
        // pet is then handed over as a summon hands it over (TbH4's movePet): cached here, and the client's landing ack loads it
        // beside its bot. The floors are 166 yd apart, so a pet left behind would stay downstairs. A click that started no
        // transfer leaves the pet where it stands, so there is nothing to restore on a refusal.
        if (bot->IsBeingTeleported())
        {
            Pet* const pet = bot->GetPet();
            if (ai::SummonTeleportMovesPet(pet != nullptr, pet && pet->IsAlive(), bot->GetTemporaryUnsummonedPetNumber() == 0,
                    !bot->IsPetNeedBeTemporaryUnsummoned()))
                bot->UnsummonPetTemporaryIfAny();
        }
        return true;
    };
    // Once even one click went out, the crossing needs landing proof for
    // the entire original roster. Only a zero-click failure is a refusal.
    uint32 const sent = rec.run.portalRow == rec.run.step
        ? ClickPortalParty(rec.run.portalMembers, bots, identify, click) : 0;
    if (!sent)
        return Refuse("unavailable", "The party changed or a member could not use the portal.");
    return Accepted("party", sent);
}

OrderAnswer Begin(RunRec& rec, Player* lead, std::vector<Player*> const& bots, TaskOrder const& order, uint32 nowMs)
{
    return BeginTask(OwnerKind::Run, rec.leader, lead, bots, order, ObjectGuid::Empty, nowMs);
}

OrderAnswer BeginRitual(RunRec& rec, Player* lead, std::vector<Player*> const& bots,
    RC::RitualOrder const& order, uint32 nowMs)
{
    return BeginRitualTask(rec, lead, bots, order, nowMs);
}

OrderAnswer BeginCommander(ObjectGuid commander, Player* lead, std::vector<Player*> const& bots, TaskOrder const& order, ObjectGuid resolvedTarget, uint32 nowMs)
{
    return BeginTask(OwnerKind::Commander, commander, lead, bots, order, resolvedTarget, nowMs);
}

OrderAnswer BeginGossip(RunRec& rec, Player* lead, std::vector<Player*> const& bots, TaskOrder const& order, uint32 nowMs)
{
    // The gate before the walk: the NPC of the run's own gossip step, or one of AiPlayerbot.BotGossipNpcs. The hello runs the NPC's scripts.
    if (!GossipOrder::MayTalkTo(sPlayerbotAIConfig.botGossipNpcs, DungeonRun::RunGossipStepOf(&rec.run), order.gossip.entry))
        return Refuse(GossipOrder::kCodeNotAllowed, GossipOrder::NotAllowedText(sPlayerbotAIConfig.botGossipNpcs));
    return BeginTask(OwnerKind::Run, rec.leader, lead, bots, order, ObjectGuid::Empty, nowMs);
}

OrderAnswer SetLootMethodForParty(Player* lead, Player* caller, std::vector<Player*> const& bots, TaskOrder const& order)
{
    MethodVerdict const verdict = JudgeLootMethod(order);
    if (!verdict.ok)
        return Refuse(verdict.code, verdict.text);
    Group* group = lead ? lead->GetGroup() : nullptr;
    if (!group)
        return Refuse("lead-unavailable", "The lead bot is not in a group.");
    // The core's handler acts for the session's own character and only when it leads the group, so a player-led party (an
    // in-party binding) is set through the caller's session and a bot-led one (a remote binding, a run) through the lead bot's.
    Player* actor = nullptr;
    switch (LootMethodActorFor(caller && group->IsLeader(caller->GetGUID()), group->IsLeader(lead->GetGUID())))
    {
        case LootMethodActor::Caller: actor = caller; break;
        case LootMethodActor::Lead: actor = lead; break;
        case LootMethodActor::None: break;
    }
    if (!actor || !actor->IsInWorld() || !actor->GetSession())
        return Refuse("lead-unavailable", "Neither you nor the lead bot leads the group any more.");
    int threshold = order.hasThreshold ? order.threshold : int(group->GetLootThreshold());
    threshold = std::max(2, std::min(5, threshold));
    ObjectGuid masterGuid = h3::CommanderGuid(lead->GetGUID());
    if (masterGuid.IsEmpty())
        masterGuid = BotMgr::Instance().MasterOf(lead->GetGUID());
    bool const boundHumanMasterInGroup = !masterGuid.IsEmpty() && !BotMgr::Instance().IsBot(masterGuid) && group->IsMember(masterGuid);
    ObjectGuid lootMaster = ObjectGuid::Empty;
    switch (ChooseLootMaster(order.method, boundHumanMasterInGroup))
    {
        case LootMasterTarget::BoundMaster: lootMaster = masterGuid; break;
        case LootMasterTarget::GroupLeader: lootMaster = group->GetLeaderGUID(); break;
        case LootMasterTarget::Empty: break;
    }
    WorldPackets::Party::SetLootMethod packet{ WorldPacket(CMSG_SET_LOOT_METHOD) };
    packet.LootMethod = uint8(order.method);
    packet.LootMasterGUID = lootMaster;
    packet.LootThreshold = uint32(threshold);
    actor->GetSession()->HandleSetLootMethodOpcode(packet);
    // The answer is read back from the group: a change the core refused is not reported as made.
    if (int(group->GetLootMethod()) != order.method)
        return Refuse(RC::kCodeFailed, "The group's loot method did not change.");
    return Accepted("party", uint32(bots.size()));
}

OrderAnswer SetLootMethod(RunRec& /*rec*/, Player* lead, std::vector<Player*> const& bots, TaskOrder const& order)
{
    return SetLootMethodForParty(lead, nullptr, bots, order);
}

bool RestoreLootMethod(RunRec& rec, uint32 nowMs)
{
    if (!rec.run.lootFfaLive || rec.run.lootRestore <= 0)
        return false;
    auto clearSaved = [&rec]()
    {
        rec.run.lootFfaLive = false;
        rec.run.lootFfa = DungeonRun::LootFfa::Idle;
        rec.run.lootRestore = -1;
        rec.run.lootRestoreThreshold = 0;
        rec.run.lootRestoreGroup = 0;
        rec.run.lootRestoreTries = 0;
        rec.lootRestoreRefusedLogMs = 0;
    };
    std::string const text = DungeonRun::LootRestoreOrder(rec.run);
    od::Parsed parsed;
    std::string code, message;
    if (!od::ParseOrder(text, parsed, code, message) || parsed.verb != od::Verb::LootMethod)
        return false;
    Player* leader = ObjectAccessor::FindPlayer(rec.leader);
    if (leader && !leader->IsInWorld())
        leader = nullptr;
    Player* commander = rec.commander.IsEmpty() ? nullptr : ObjectAccessor::FindPlayer(rec.commander);
    if (commander && !commander->IsInWorld())
        commander = nullptr;
    Player* holder = leader ? leader : commander;
    Group* group = holder ? holder->GetGroup() : nullptr;
    LootRestoreCheck const check = JudgeLootRestore(rec.run.lootRestoreGroup,
        group ? GuidKeyCompat(group->GetGUID()) : 0u,
        group ? int(group->GetLootMethod()) : -1);
    if (check == LootRestoreCheck::WaitNoGroup)
        return false;
    if (check == LootRestoreCheck::ClearDrop)
    {
        // Different group (never overwrite another party's settings) or method changed since the detour: drop saved state.
        clearSaved();
        return false;
    }
    std::vector<Player*> bots;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (Player* member = ObjectAccessor::FindPlayer(slot.guid))
            if (member->IsInWorld())
                bots.push_back(member);
    OrderAnswer const answer = SetLootMethodForParty(leader ? leader : commander, commander, bots, parsed.task);
    if (!answer.accepted)
    {
        uint32 const clock = nowMs ? nowMs : 1;
        if (LootRestoreLogDue(clock, rec.lootRestoreRefusedLogMs))
        {
            rec.lootRestoreRefusedLogMs = clock;
            sLog.outString("TortoiseBots run: loot method restore \"%s\" for %s refused: %s", text.c_str(),
                rec.leaderName.c_str(), answer.text.c_str());
        }
        return false;
    }
    sLog.outString("TortoiseBots run: loot method of %s restored (%s)", rec.leaderName.c_str(), text.c_str());
    clearSaved();
    return true;
}

// ======================================================================================================================================================
// the clock
// ======================================================================================================================================================
void Update(uint32 diffMs)
{
    auto& table = Table();
    if (table.empty())
        return;
    uint32 const nowMs = GameTime::GetGameTimeMS();
    for (auto it = table.begin(); it != table.end();)
    {
        RunTasks& rt = it->second;
        if (rt.byBot.empty() && !rt.ritual.active)
        {
            ++it;
            continue;
        }
        rt.accumulatedMs += diffMs;
        if (rt.accumulatedMs < RC::kTaskTickMs)
        {
            ++it;
            continue;
        }
        uint32 const dt = rt.accumulatedMs;
        rt.accumulatedMs = 0;
        if (rt.ritual.active)
            LookRitual(it->first, rt, dt, nowMs);
        std::vector<ObjectGuid> bots;
        for (auto const& entry : rt.byBot)
            bots.push_back(entry.first);
        for (ObjectGuid guid : bots)
        {
            auto task = rt.byBot.find(guid);
            if (task == rt.byBot.end())
                continue;
            if (Look(it->first, rt, task->second, dt, nowMs))
                rt.byBot.erase(task);
        }
        ++it;
    }
}

bool TakeQueuedOrders(ObjectGuid leader)
{
    auto found = Table().find(leader);
    if (found == Table().end() || !found->second.queuedOrders)
        return false;
    found->second.queuedOrders = 0;
    return true;
}

void Cancel(ObjectGuid leader)
{
    auto found = Table().find(leader);
    if (found == Table().end())
        return;
    if (found->second.ritual.active)
    {
        EndRitual(leader, found->second, false, "cancelled", GameTime::GetGameTimeMS());
        ++TotalsRw().cancelled;
    }
    for (auto const& entry : found->second.byBot)
    {
        ReleaseItemWalk(entry.second);
        RC::LootOrders().Forget(GuidKeyCompat(entry.first));
        ++TotalsRw().cancelled;
    }
    found->second.byBot.clear();
    found->second.state = TaskState();
}

bool CancelMatching(ObjectGuid leader, std::string const& botName, std::string const& sourceOrder)
{
    auto found = Table().find(leader);
    if (found == Table().end())
        return false;
    RunTasks& rt = found->second;
    for (auto it = rt.byBot.begin(); it != rt.byBot.end(); ++it)
    {
        Task const& task = it->second;
        if (!MatchesTaskCancel(task.botName, task.order, botName, sourceOrder))
            continue;
        RC::LootOrders().Forget(GuidKeyCompat(task.bot));
        Player* bot = ObjectAccessor::FindPlayer(task.bot);
        if (task.rec.lootLike && bot && bot->IsInWorld() && bot->GetLootByWorldObjectGUID(task.target))
            LootReleaseCompat(bot, task.target);
        if (task.walkSeq != 0 && h3::LastOrder(task.bot).seq == task.walkSeq)
        {
            if (bot)
            {
                h3::ReleasePlaceStay(bot, task.walkSeq, task.walkX, task.walkY, task.walkZ, task.walkMap);
                if (PlayerbotAI* ai = AiOf(bot))
                {
                    ai->DropQueuedMovementOrders();
                    if (!ai->IsJumping())
                        ai->StopMoving();
                }
            }
            h3::CancelRunOrders(task.bot);
        }
        if (rt.state.carrier == task.bot && rt.state.order == task.order)
            rt.state = TaskState();
        BotTaskState& bts = rt.lastByBot[task.bot];
        bts.bot = task.bot;
        bts.botName = task.botName;
        bts.busy = false;
        bts.reply = 2;
        bts.verb = VerbName(task.verb);
        bts.entry = task.entry;
        bts.text = "cancelled: retired by policy";
        ++TotalsRw().cancelled;
        if (RunRec* rec = Find(leader))
            NoteTaskEvent(*rec, GameTime::GetGameTimeMS(), task.rec.lootLike ? "loot" : VerbName(task.verb),
                int32(task.entry), "cancelled: retired by policy");
        rt.byBot.erase(it);
        return true;
    }
    return false;
}

void Forget(ObjectGuid leader)
{
    Cancel(leader);
    Table().erase(leader);
}

TaskState StateOf(ObjectGuid leader)
{
    auto found = Table().find(leader);
    if (found == Table().end())
        return TaskState();
    TaskState state = found->second.state;
    state.busy = found->second.ritual.active || (!state.carrier.IsEmpty() && found->second.byBot.count(state.carrier) != 0);
    return state;
}

std::vector<BotTaskState> BotStatesOf(ObjectGuid owner, std::vector<Player*> const& bots)
{
    std::vector<BotTaskState> out;
    auto found = Table().find(owner);
    for (Player* bot : bots)
    {
        if (!bot)
            continue;
        BotTaskState s;
        s.bot = bot->GetGUID();
        s.botName = NameOf(bot);
        if (found != Table().end())
        {
            auto it = found->second.lastByBot.find(s.bot);
            if (it != found->second.lastByBot.end())
                s = it->second;
            s.busy = Busy(owner, s.bot);
        }
        out.push_back(std::move(s));
    }
    return out;
}

bool Busy(ObjectGuid leader, ObjectGuid bot)
{
    auto found = Table().find(leader);
    if (found == Table().end()) return false;
    if (found->second.ritual.active)
        for (auto const& member : found->second.ritual.members)
            if (member.guid == bot) return true;
    return found->second.byBot.count(bot) != 0;
}

Totals const& TotalsSinceBoot()
{
    return TotalsRw();
}

bool SendGameObjectUse(Player* bot, GameObject* go)
{
    WorldSession* session = bot && go ? bot->GetSession() : nullptr;
    if (!session)
        return false;
    WorldPackets::GameObject::GameObjUse packet{ WorldPacket(CMSG_GAME_OBJ_USE) };
    packet.Guid = go->GetGUID();
    session->HandleGameObjectUseOpcode(packet);
    return true;
}
}
}
}

namespace tbcompat
{
bool UseGameObject(Player* bot, GameObject* object)
{
    if (!bot || !object)
        return false;
    if (!bot->GetGameObjectIfCanInteractWith(object->GetGUID()))
        return false;
    return TortoiseBots::run::tasks::SendGameObjectUse(bot, object);
}
}

#else

namespace TortoiseBots
{
namespace run
{
namespace tasks
{
// Option OFF: the tasks are slice-only code (their callers are too); this object is empty.
}
}
}

#endif
