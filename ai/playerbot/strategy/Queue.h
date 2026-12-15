#pragma once
#include "ActionBasket.h"

#include <cstddef>
#include <cstdint>
#include <list>
#include <string>
#include <vector>

namespace ai
{
// One action still queued when a tick ended, as the `.bot why` trace names it.
struct PendingAction
{
    std::string name;
    float relevance = 0.0f;
};

// What one Queue::Push did to its queue entry, for the engine's loan hand-over (Queue::MarkLoan).
struct QueuePushInfo
{
    uint64_t entryId = 0;            // the entry that now holds the request, by id: a fold can free it mid-batch
    bool created = false;            // the request created the entry
    bool onLoan = false;             // the entry was already lent to this tick (it keeps that loan)
    bool raised = false;             // an existing entry ranks higher than before the push
    bool priorChain = false;         // the entry was chain-owned before the push
    float priorRelevance = 0.0f;     // the entry's own relevance and event before the push
    Event priorEvent;
};

class Queue
{
public:
    Queue(void) {}
public:
    ~Queue(void) {}
public:
	ActionBasket* Push(ActionBasket *action, QueuePushInfo* info = nullptr);
	ActionNode* Pop(ActionBasket* action = nullptr);
    ActionBasket* Peek();
    // A request pushed from a lent entry (prerequisite, retry) carries the loan, but only into the entry that push created
    // or raised and that is not already on loan: an entry another chain or trigger owns is left alone. The record names
    // that entry by id, because a fold can free it mid-batch. The fallback is the lending entry's own state for a created
    // entry, the stronger of the entry's prior state and the lending entry's own for a raised one.
    void MarkLoan(QueuePushInfo const& info, float pushedRelevance, float ownRelevance, const Event& ownEvent, uint32_t tick);
	int Size();
	void RemoveExpired();
    // Removes and deletes every basket the predicate returns true for. The
    // predicate must not touch the queue.
    template <class Predicate>
    void RemoveIf(Predicate const& predicate)
    {
        for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end();)
        {
            ActionBasket* basket = *iter;
            if (!predicate(basket))
            {
                ++iter;
                continue;
            }
            iter = actions.erase(iter);
            delete basket->getAction();
            delete basket;
        }
    }
    // The highest-relevance baskets left in the queue, at most `limit`, for the
    // why trace: these were triggered but a more relevant action ran first.
    void Snapshot(std::vector<PendingAction>& out, size_t limit);
private:
	std::list<ActionBasket*> actions;
};
}
