
#include "playerbot/playerbot.h"
#include "Action.h"
#include "Queue.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/SchoolSwitchCast.h"
#include "playerbot/policy/combat/SpellSchoolChoicePolicy.h"

#include <algorithm>

using namespace ai;


void Queue::Push(ActionBasket *action)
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
        // basket folds into the first with the same rule the merge below applies (the higher-relevance request owns the node).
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
            if (basket->getRelevance() < queued->getRelevance())
            {
                basket->setRelevance(queued->getRelevance());
                basket->setEvent(queued->getEvent());
                if (basket->getAction()->getName() != queued->getAction()->getName())
                {
                    delete basket->getAction();
                    basket->setAction(queued->getAction());
                    basket->setSkipPrerequisites(queued->isSkipPrerequisites());
                    queued->setAction(nullptr);
                }
                basket->setOrigin(queued->getOrigin(), queued->getSource());
                basket->setLastSeenTick(queued->getLastSeenTick());
            }
            delete queued->getAction();
            delete queued;
        }

        if (basket)
        {
            if (basket->getRelevance() < action->getRelevance())
            {
                basket->setRelevance(action->getRelevance());
                basket->setEvent(action->getEvent());
                // The higher-relevance request is the entry's, as if it had been pushed first (dev kept one node, the same
                // action either way). A leftover filler basket must not run its switch where the plain row asked this tick.
                if (name != basket->getAction()->getName())
                {
                    delete basket->getAction();
                    basket->setAction(action->getAction());
                    basket->setSkipPrerequisites(action->isSkipPrerequisites());
                }
                basket->setOrigin(action->getOrigin(), action->getSource());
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
            // entry's ms expiry, which stays the original request's cap.
            if (OriginObservesWorld(action->getOrigin()))
                basket->setLastSeenTick(action->getCreatedTick());
            if (basket->getAction() != action->getAction())
            {
                ActionNode *actionNode = action->getAction();
                if (actionNode)
                    delete actionNode;
            }
            delete action;
            return;
        }
		actions.push_back(action);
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
