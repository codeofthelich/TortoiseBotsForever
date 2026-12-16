
#include "playerbot/playerbot.h"
#include "Action.h"
#include "Queue.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/SchoolSwitchCast.h"
#include "playerbot/policy/combat/SpellSchoolChoicePolicy.h"

#include <algorithm>

using namespace ai;


// Merges one request into the queue entry of the same spell: the one rule for a push and for the fold of two baskets
// already queued (a reload that turned the school switch off leaves a spell's plain and filler baskets side by side).
// Consumes `action` (the request basket and its node). `name` is the request's action name.
static void MergeIntoEntry(ActionBasket* basket, ActionBasket* action)
{
    std::string const name = action->getAction()->getName();
    bool const lender = action->getOrigin() == Origin::Trigger || action->getOrigin() == Origin::Default;
    // A loan lasts the tick that lent it: a request of a later tick ranks against the chain's own relevance and event,
    // not against a stale trigger's (the trigger that is still active lends again below, with its fresh event).
    if (basket->isLent() && basket->getLentTick() < action->getCreatedTick())
        basket->restoreLent();
    // A command, explicit order or chain request takes the entry against the chain's own relevance, not the transient
    // loan's, and only when it outranks it: a request that loses leaves this tick's loan standing. A loan set below the
    // owner (the requeue a relevance multiplier downranked) must not let a weaker request take the entry on the loan's
    // low rank, nor a stronger one wait behind it, so owners rank against the entry's own request below. A borrowed push
    // only lends its rank for the tick, so it keeps ranking against the visible one.
    bool const order = IsOrderOrigin(action->getOrigin());
    if (basket->isLent() && order && basket->getOwnRelevance() < action->getRelevance())
        basket->restoreLent();
    bool const owner = !lender && !action->isBorrowed();
    float const entryRelevance = (owner && basket->isLent()) ? basket->getOwnRelevance() : basket->getRelevance();
    bool const entryWasOrder = IsOrderOrigin(basket->getOrigin());
    // A chain, command or explicit request carries its own relevance and event: record them as the entry's own.
    // A borrowed request (pushed from a lent entry) records its own chain's fallback, never the borrowed rank and event.
    if (!lender)
    {
        if (action->isBorrowed())
            basket->noteOwnRequest(action->getFallbackRelevance(), action->getFallbackEvent());
        else
            basket->noteOwnRequest(action->getRelevance(), action->getEvent());
    }
    // A borrowed request (pushed from a lent entry) carries the lender's rank and event for that tick only. An entry
    // already on loan ranks at it like any request, but keeps its loan: its own request is what the next sweep puts
    // back, so the borrowed pair never becomes the entry's own rank and event.
    bool const borrowedIntoLoan = action->isBorrowed() && basket->isLent();
    // A borrowed push reaches the entry on the lending entry's rank. That rank is no claim on an order: when the
    // request behind the loan ranks no higher than the order, the order keeps the entry, its event and its origin.
    bool const orderKeepsEntry = action->isBorrowed() && IsOrderOrigin(basket->getOrigin()) &&
                                 action->getFallbackRelevance() <= basket->getRelevance();
    if (!orderKeepsEntry && entryRelevance < action->getRelevance())
    {
        // A trigger or default request lends its relevance and event to a chain-owned entry only while it keeps
        // re-pushing (a tick without the refresh puts the chain's own back, Engine::RevalidateQueue).
        if (EntryKeepsChainOwnership(basket->getOrigin(), action->getOrigin()))
            basket->lend(action->getRelevance(), action->getEvent(), action->getCreatedTick());
        else
        {
            // A request borrowed from another lent entry only lends its rank and event for this tick: taken as the
            // entry's own they would drop the destination's saved state for the rest of its expiry.
            if (borrowedIntoLoan)
                basket->lend(action->getRelevance(), action->getEvent(), action->getCreatedTick());
            else
            {
                basket->setRelevance(action->getRelevance());
                basket->setEvent(action->getEvent());
                basket->setRankTick(action->getCreatedTick());
                basket->clearLent();  // a non-lending owner (chain, order) replaced the loan: its payload and rank stay
            }
        }
        // The higher-relevance request is the entry's, as if it had been pushed first (dev kept one node, the same
        // action either way). A leftover filler basket must not run its switch where the plain row asked this tick.
        if (name != basket->getAction()->getName())
        {
            delete basket->getAction();
            basket->setAction(action->getAction());
            basket->setSkipPrerequisites(action->isSkipPrerequisites());
        }
        // A chain request that outranks a trigger/default entry also starts the entry's expiry clock afresh.
        if (ChainTakesEntry(basket->getOrigin(), action->getOrigin()))
            basket->setCreatedMs(action->getCreatedMs());
        // A chain-owned entry stays the chain's when a trigger or default request outranks it: the trigger lends
        // its relevance while it is active, and the entry still outlives it once it goes quiet.
        if (!EntryKeepsChainOwnership(basket->getOrigin(), action->getOrigin()))
            basket->setOrigin(action->getOrigin(), action->getSource());
    }
    // A chain request (continuer, prerequisite, again, alternative) merging into a trigger or default entry
    // takes the entry over whatever the relevance: a lower-relevance continuer that lost above would leave
    // the entry on its trigger origin, and the next tick's revalidation drops it once that trigger is quiet
    // (stand pull: "pull start" clears its own condition, the chained "pull action" was dropped unrun). The
    // action a chain asked for stays until its normal expiry. A quiet observation's relevance and event do not
    // survive the takeover: they are no longer the world's, and the entry must not run ahead of the work that
    // ended the trigger (a pull-end cleanup queued at that rank would lose a tie to the older entry). An entry whose
    // rank is this tick's observation still ranks as that request left it: it keeps the relevance and event for this
    // tick as a loan, with the chain's own request saved aside (a walk-up a trigger asks for at a high rank and a low
    // action also pushes as a prerequisite at +0.02 keeps its rank and event until the sweep).
    else if (ChainTakesEntry(basket->getOrigin(), action->getOrigin()))
    {
        if (basket->getRankTick() >= action->getCreatedTick())
        {
            float const ownRelevance = action->isBorrowed() ? action->getFallbackRelevance() : action->getRelevance();
            Event const ownEvent = action->isBorrowed() ? action->getFallbackEvent() : action->getEvent();
            basket->markLoan(ownRelevance, ownEvent, action->getCreatedTick());
        }
        else
        {
            basket->setRelevance(action->getRelevance());
            basket->setEvent(action->getEvent());
            basket->setRankTick(action->getCreatedTick());
        }
        // The chain's own request time starts the expiry clock: kept at the trigger entry's creation time, a
        // chain asked for at the end of its five seconds expires in the sweep before its first run (a delayed
        // "pull start" merges "pull action" into the old entry, then ends the turn). Only a chain takeover
        // resets it; a trigger or default observation that merges keeps the original cap.
        basket->setCreatedMs(action->getCreatedMs());
        basket->setOrigin(action->getOrigin(), action->getSource());
        basket->setLastSeenTick(action->getCreatedTick());
    }
    // A borrowed push is its chain's own request behind this tick's rank. When that request outranks the entry's own,
    // the entry keeps it, however low the borrowed rank was, so the loan ending never drops the stronger request. A
    // chain entry takes it as its own fallback and resumes it once the loan ends; an order's entry is handed to the
    // chain now, rank, event and origin together, so the expiry never leaves the order running the chain's payload.
    if (action->isBorrowed() &&
        action->getFallbackRelevance() > (basket->isLent() ? basket->getOwnRelevance() : basket->getRelevance()))
    {
        if (entryWasOrder)
        {
            basket->setRelevance(action->getFallbackRelevance());
            basket->setEvent(action->getFallbackEvent());
            basket->setCreatedMs(action->getCreatedMs());
            basket->setOrigin(action->getOrigin(), action->getSource());
            basket->clearLent();
            if (name != basket->getAction()->getName())
            {
                delete basket->getAction();
                basket->setAction(action->getAction());
                basket->setSkipPrerequisites(action->isSkipPrerequisites());
            }
        }
        else
        {
            basket->setOrigin(action->getOrigin(), action->getSource());
            basket->markLoan(action->getFallbackRelevance(), action->getFallbackEvent(), action->getCreatedTick());
        }
    }
    // A fresh request (trigger, default, alternative, continuer)
    // re-arms the prerequisites. The skip mark only belongs to the
    // PushAgain after a prerequisite: kept across ticks, every other
    // tick ran the action without its walk-up (out of reach, so
    // impossible) and a lower action such as follow ran instead.
    if (!action->isSkipPrerequisites())
        basket->clearSkipPrerequisites();
    // A trigger or default request that merges proves its condition is
    // current even when it loses on relevance; it does not extend the
    // entry's ms expiry, which stays the original request's cap. An
    // observation at a trigger/default entry's own rank takes the fresh
    // event with it and makes that rank this tick's, so a chain request below
    // it keeps today's payload instead of an older one. Orders and totem
    // reruns keep their own event even on a tie, and the fresh observation's
    // origin and source move with the event it refreshes. Within the same
    // tick, two equal-rank observations keep the earlier-registered trigger's
    // event and source (first-wins), while an order still overrides an
    // equal-rank trigger or default. A chain-owned entry keeps its own
    // payload: a trigger or default request only lends through the branch above.
    if (OriginObservesWorld(action->getOrigin()))
    {
        basket->setLastSeenTick(action->getCreatedTick());
        if ((basket->getOrigin() == Origin::Trigger || basket->getOrigin() == Origin::Default) &&
            action->getRelevance() >= basket->getRelevance() &&
            (basket->getRankTick() < action->getRankTick() || IsOrderOrigin(action->getOrigin())))
        {
            basket->setEvent(action->getEvent());
            basket->setRankTick(action->getRankTick());
            basket->setOrigin(action->getOrigin(), action->getSource());
        }
    }
    if (basket->getAction() != action->getAction())
    {
        ActionNode *actionNode = action->getAction();
        if (actionNode)
            delete actionNode;
    }
    delete action;
}

ActionBasket* Queue::Push(ActionBasket *action, QueuePushInfo* info)
{
	if (action)
    {
        // One entry per spell. With the switch off a kit's school-switch filler row is the plain "<spell>" row's cast, so the
        // two share its entry as dev's merge by name had them (a plain row that failed this tick does not leave the filler
        // retrying the same spell). With it on the filler may cast another school's nuke, so it keeps its own entry: the plain
        // row owns only its own basket, and when it cannot land (an immune main school) the filler still gets its turn.
        std::string const name = action->getAction()->getName();
        bool const switchOn = SchoolSwitchOn();
        std::string_view const entry = QueueEntry(name, switchOn);

        // One basket per entry, also right after a reload flipped the switch: the same spell then sits under both "<spell>
        // filler" and "<spell>", and the extra basket would let the cast be tried twice a tick for its lifetime. The later
        // basket folds into the first with the same merge rule a push uses (ownership, relevance, payload and expiry).
        ActionBasket* basket = nullptr;
        for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end();)
        {
            ActionBasket* queued = *iter;
            if (entry != QueueEntry(queued->getAction()->getName(), switchOn))
            {
                ++iter;
                continue;
            }
            if (!basket)
            {
                basket = queued;
                ++iter;
                continue;
            }
            iter = actions.erase(iter);
            // A folded basket's loan ends with the fold: it ranks by its own relevance and event like any other request.
            queued->restoreLent();
            uint32_t const queuedSeen = queued->getLastSeenTick();
            MergeIntoEntry(basket, queued);
            basket->setLastSeenTick(std::max(basket->getLastSeenTick(), queuedSeen));
        }

        if (basket)
        {
            if (info)
            {
                // The entry's own state before this request: the chain's own when it is on loan.
                bool const loanNow = basket->isLent() && basket->getLentTick() >= action->getCreatedTick();
                info->entryId = basket->getEntryId();
                info->onLoan = loanNow;
                info->priorChain = IsChainOrigin(basket->getOrigin());
                info->priorRelevance = basket->isLent() ? basket->getOwnRelevance() : basket->getRelevance();
                info->priorEvent = basket->isLent() ? basket->getOwnEvent() : basket->getEvent();
            }
            MergeIntoEntry(basket, action);
            if (info)
                info->raised = basket->getRelevance() > info->priorRelevance;
            return basket;
        }
		actions.push_back(action);
        if (info)
        {
            info->entryId = action->getEntryId();
            info->created = true;
        }
        return action;
    }
    return nullptr;
}

void Queue::MarkLoan(QueuePushInfo const& info, float pushedRelevance, float ownRelevance, const Event& ownEvent, uint32_t tick)
{
    if (info.onLoan)
        return;
    // The entry a push named must still be queued: a fold can free it mid-batch (the school switch flipped) and a
    // later basket of that batch can be handed its address, so the record names it by id, never by address.
    std::list<ActionBasket*>::iterator const queued = std::find_if(actions.begin(), actions.end(),
        [&info](ActionBasket* basket) { return basket->getEntryId() == info.entryId; });
    if (queued == actions.end())
        return;
    ActionBasket* const entry = *queued;
    // Only the chain-owned entry the push set to the pushed rank holds a loan; one that kept a higher rank is another
    // chain's or trigger's and is not ours to put on loan.
    if (entry->isLent() || !IsChainOrigin(entry->getOrigin()) || entry->getRelevance() != pushedRelevance)
        return;
    // An entry this push created or first put on the chain's own state stands for the chain's own request whatever rank
    // it ranked at: a retry a multiplier cut below that rank still carries the loan, or the borrowed event would stay
    // past the tick that lent it.
    if (info.created || !info.priorChain)
        entry->markLoan(ownRelevance, ownEvent, tick);
    else if (info.raised)
    {
        // The entry falls back to the stronger of its prior own request and the borrowed push's: a chain that asked
        // for this action at a higher rank than the pushing chain keeps its rank and event past the loan.
        if (info.priorRelevance < ownRelevance)
            entry->markLoan(ownRelevance, ownEvent, tick);
        else
            entry->markLoan(info.priorRelevance, info.priorEvent, tick);
    }
}

ActionNode* Queue::Pop(ActionBasket* action)
{
    ActionBasket* selection = action;
    if (selection == nullptr)
    {
        float max = -400;
        for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
        {
            ActionBasket* basket = *iter;
            if (basket->getRelevance() > max)
            {
                max = basket->getRelevance();
                selection = basket;
            }
        }
    }

    if (selection != nullptr)
    {
        ActionNode* action = selection->getAction();
        actions.remove(selection);
        delete selection;
        return action;
    }

    return nullptr;
}

ActionBasket* Queue::Peek()
{
    float max = -400;
    ActionBasket* selection = NULL;
    for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
    {
        ActionBasket* basket = *iter;
        if (basket->getRelevance() > max)
        {
            max = basket->getRelevance();
            selection = basket;
        }
    }
    return selection;
}

int Queue::Size()
{
	return actions.size();
}

void Queue::RemoveExpired()
{
    std::list<ActionBasket*> expired;
    uint32_t const nowMs = WorldTimer::getMSTime();
    for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
    {
        ActionBasket* basket = *iter;
        if (sPlayerbotAIConfig.expireActionTime && basket->isExpired(nowMs, sPlayerbotAIConfig.expireActionTime))
            expired.push_back(basket);
    }

    for (std::list<ActionBasket*>::iterator iter = expired.begin(); iter != expired.end(); iter++)
    {
        ActionBasket* basket = *iter;
        actions.remove(basket);
        ActionNode* action = basket->getAction();
        if (action)
        {
            sLog.outDebug("Action %s is expired", action->getName().c_str());
            delete action;
        }
        delete basket;
    }
}

void Queue::Snapshot(std::vector<PendingAction>& out, size_t limit)
{
    out.clear();
    for (ActionBasket* basket : actions)
    {
        ActionNode* node = basket ? basket->getAction() : nullptr;
        if (!node)
            continue;
        out.push_back(PendingAction{ node->getName(), basket->getRelevance() });
    }
    std::sort(out.begin(), out.end(),
        [](PendingAction const& a, PendingAction const& b) { return a.relevance > b.relevance; });
    if (out.size() > limit)
        out.resize(limit);
}
