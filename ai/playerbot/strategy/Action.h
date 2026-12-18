#pragma once
#include <initializer_list>
#include "Event.h"
#include "Value.h"
#include "AiObject.h"
#include "AiObject.h"
#include "QueueProvenance.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/playerbotDefs.h"

class Unit;

namespace ai
{
    class NextAction;
    class Trigger;
    template<class T> class Value;
}

namespace ai
{
    class NextAction
    {
    public:
        NextAction(std::string name, float relevance = 0.0f)
        {
            this->name = name;
            this->relevance = relevance;
        }
        NextAction(const NextAction& o)
        {
            this->name = o.name;
            this->relevance = o.relevance;
        }

    public:
        // By reference, not by value. Engine::MultiplyAndPush calls this for
        // every action of every trigger that fires, on every tick of every bot,
        // and hands the result straight to CreateActionNode, which takes a const
        // reference. Returning a copy made that one call site the largest single
        // source of allocations on the server - heaptrack counted around 293000
        // string constructions a second with a thousand bots, and this stack was
        // the top contributor to them.
        //
        // Only safe here because `name` is a member and outlives the call. The
        // virtual AiObject::getName() must keep returning by value: overrides
        // such as CustomStrategy::getName() build their name at call time, and a
        // reference to that would dangle.
        const std::string& getName() const { return name; }
        const std::string& GetName() const { return getName(); }
        float getRelevance() const { return relevance; }
        float GetRelevance() const { return getRelevance(); }

    public:
        static int size(NextAction** actions);
        static NextAction** clone(NextAction** actions);
        static NextAction** merge(NextAction** what, NextAction** with);
        static NextAction** array(uint32 n,...);
        static NextAction** array(std::initializer_list<NextAction> actions);
        static void destroy(NextAction** actions);

    private:
        float relevance;
        std::string name;
    };

    //---------------------------------------------------------------------------------------------------------------------

    class ActionBasket;

    enum class ActionThreatType : uint8
    {
        ACTION_THREAT_NONE = 0,
        ACTION_THREAT_SINGLE= 1,
        ACTION_THREAT_AOE = 2
    };

    class Action : public AiNamedObject
	{
	public:
        Action(PlayerbotAI* ai, std::string name = "action", uint32 duration = sPlayerbotAIConfig.reactDelay) : AiNamedObject(ai, name), verbose(false), duration(duration) {}
        virtual ~Action(void) {}

    public:
        virtual bool Execute(Event& event) { return true; }
        virtual bool isPossible() { return true; }
        virtual bool isUseful() { return true; }
        bool IsPossible() { return isPossible(); }
        bool IsUseful() { return isUseful(); }
        virtual bool isUsefulWhenStunned() { return false; }
        // Side-effect-only actions (automatic chat calls) leave the tick's action budget and update delay untouched.
        virtual bool ConsumesTurn() const { return true; }
        // Appended to the action log's "FAILED" line (Engine.cpp): why Execute
        // returned false, when the action knows (MovementAction: MoveFailNotePolicy.h).
        virtual std::string GetFailNote() { return std::string(); }
        // Called by the engine right before Execute, for GetFailNote's bookkeeping.
        virtual void BeforeExecute() {}
        virtual NextAction** getPrerequisites() { return NULL; }
        virtual NextAction** getAlternatives() { return NULL; }
        virtual NextAction** getContinuers() { return NULL; }
        // The engine queues a node's alternatives after an impossible or failed
        // action, and execution can refuse a cast that passed the probe (a
        // moving bot without a real player master needs a turn first). An
        // action whose fallback would break a rule in that state stands it down
        // here (the raid Howl never walks the Hamstring alternative).
        virtual bool isAlternativeAllowed() { return true; }
        virtual ActionThreatType getThreatType() { return ActionThreatType::ACTION_THREAT_NONE; }
        virtual ActionThreatType GetThreatType() { return getThreatType(); }
        void Update() {}  //Nonfunctional see AiObjectContext::Update() to enable.
        void Reset() {}
        virtual Unit* GetTarget();
        virtual Value<Unit*>* GetTargetValue();
        virtual std::string GetTargetName() { return "self target"; }
        // Public capability metadata lets module-owned control surfaces query
        // the mature action graph without maintaining a parallel class table.
        // Concrete CC actions opt in and expose the spell they own.
        virtual bool IsCrowdControlAction() const { return false; }
        virtual std::string GetCrowdControlSpellName() const { return {}; }
        void MakeVerbose(bool enabled) { verbose = enabled; }

        void setRelevance(float relevance1) { relevance = relevance1; };
        virtual float getRelevance() { return relevance; }

        bool IsReaction() const { return reaction; }
        void SetReaction(bool inReaction) { reaction = inReaction; }

        // Used when this action is executed as a reaction
        virtual bool ShouldReactionInterruptCast() const { return false; }
        virtual bool ShouldReactionInterruptMovement() const { return false; }
        // A positioning reaction whose typical pass ends without a step (the seek at the gather, a held spread
        // slot) stands down for a healer's heal that has not got far instead of breaking it at pick time
        // (ReactionCastGuardPolicy.h, AiPlayerbot.ReactionHealCastGuardPct). Every emergency keeps cutting.
        virtual bool ReactionYieldsToHealCast() const { return false; }

#ifdef GenerateBotHelp
        virtual std::string GetHelpName() { return "dummy"; } //Must equal internal name
        virtual std::string GetHelpDescription() { return "This is an action."; }
        virtual std::vector<std::string> GetUsedActions() { return {}; }
        virtual std::vector<std::string> GetUsedValues() { return {}; }
#endif

        uint32 GetDuration() const { return duration; }

    protected:
        void SetDuration(uint32 inDuration) { duration = inDuration; }

    protected:
        bool verbose;
        float relevance = 0;
        bool reaction = false;

    private:
        uint32 duration;
	};

    //---------------------------------------------------------------------------------------------------------------------

    class ActionNode
    {
    public:
        ActionNode(std::string name, NextAction** prerequisites = NULL, NextAction** alternatives = NULL, NextAction** continuers = NULL)
        {
            this->action = NULL;
            this->name = name;
            this->prerequisites = prerequisites;
            this->alternatives = alternatives;
            this->continuers = continuers;
        }

        ActionNode(std::string name,
                   std::initializer_list<NextAction> prerequisites,
                   std::initializer_list<NextAction> alternatives,
                   std::initializer_list<NextAction> continuers)
        {
            this->action = NULL;
            this->name = name;
            this->prerequisites = NextAction::array(prerequisites);
            this->alternatives = NextAction::array(alternatives);
            this->continuers = NextAction::array(continuers);
        }

        virtual ~ActionNode()
        {
            NextAction::destroy(prerequisites);
            NextAction::destroy(alternatives);
            NextAction::destroy(continuers);
        }

        // Engine-owned copy. Strategy action-node factories cache and own the
        // nodes they hand out, so the engine must never delete one of those
        // directly: the factory kept the freed pointer and the next lookup
        // double-freed it (heap corruption, SIGABRT on .bot action commands).
        // Callers that queue or delete a node take a copy and own it; the
        // NextAction arrays are cloned so each side destroys only its own.
        // The same node under another name (a filler row reuses the alternatives and prerequisites of the plain action's node).
        ActionNode(ActionNode const& other, std::string const& newName) : ActionNode(other)
        {
            this->name = newName;
            this->action = NULL;
        }

        ActionNode(ActionNode const& other)
        {
            this->action = other.action;
            this->name = other.name;
            this->prerequisites = NextAction::clone(other.prerequisites);
            this->alternatives = NextAction::clone(other.alternatives);
            this->continuers = NextAction::clone(other.continuers);
        }

    public:
        Action* getAction() { return action; }
        void setAction(Action* action) { this->action = action; }
        std::string getName() { return name; }

    public:
        NextAction** getContinuers() { return NextAction::merge(NextAction::clone(continuers), action->getContinuers()); }
        NextAction** getAlternatives() { return NextAction::merge(NextAction::clone(alternatives), action->getAlternatives()); }
        NextAction** getPrerequisites() { return NextAction::merge(NextAction::clone(prerequisites), action->getPrerequisites()); }

    private:
        std::string name;
        Action* action;
        NextAction** continuers;
        NextAction** alternatives;
        NextAction** prerequisites;
    };

    //---------------------------------------------------------------------------------------------------------------------

	class ActionBasket
	{
	public:
        ActionBasket(ActionNode* action, float relevance, bool skipPrerequisites, const Event& event,
                     Origin origin, uint32_t createdMs, uint32_t createdTick, Trigger* source = nullptr) :
          action(action), relevance(relevance), skipPrerequisites(skipPrerequisites), event(event),
          origin(origin), source(source), createdMs(createdMs), createdTick(createdTick), lastSeenTick(createdTick),
          rankTick(createdTick) {}
        virtual ~ActionBasket(void) {}
	public:
		float getRelevance() {return relevance;}
		ActionNode* getAction() {return action;}
        // The entry's identity for a push record (Queue::MarkLoan): stable across a fold's freed address.
        uint64_t getEntryId() const { return entryId; }
        Event getEvent() { return event; }
        bool isSkipPrerequisites() { return skipPrerequisites; }
        void clearSkipPrerequisites() { skipPrerequisites = false; }
        // The queue entry's request is replaced when a higher-relevance row of the same spell merges into it (Queue::Push).
        void setAction(ActionNode* action) { this->action = action; }
        void setSkipPrerequisites(bool skip) { skipPrerequisites = skip; }
        void AmendRelevance(float k) {relevance *= k; }
        void setRelevance(float relevance) { this->relevance = relevance; }
        void setEvent(Event event) { this->event = event; }
        Origin getOrigin() const { return origin; }
        Trigger* getSource() const { return source; }
        uint32_t getCreatedTick() const { return createdTick; }
        uint32_t getCreatedMs() const { return createdMs; }
        // A chain request that takes over a trigger/default entry starts the expiry clock from its own request time.
        void setCreatedMs(uint32_t ms) { createdMs = ms; }
        uint32_t getLastSeenTick() const { return lastSeenTick; }
        // A trigger/default request that outranks a chain-owned entry lends its relevance and event only while it keeps
        // re-pushing; the chain's own are kept aside and put back by restoreLent() (Engine::RevalidateQueue).
        // A loan is good for the tick that lent it (lentTick): a later tick's first push or the revalidation sweep ends it.
        void lend(float lentRelevance, const Event& lentEvent, uint32_t tick)
        {
            if (!lent) { ownRelevance = relevance; ownEvent = event; ownTick = rankTick; lent = true; }
            relevance = lentRelevance;
            event = lentEvent;
            lentTick = tick;
            rankTick = tick;
        }
        // A request that does not lend (chain, command, explicit) merging into a lent entry updates what it falls back to.
        void noteOwnRequest(float ownRel, const Event& ownEv)
        {
            if (lent && ownRelevance < ownRel) { ownRelevance = ownRel; ownEvent = ownEv; }
        }
        // A request pushed from a lent entry is borrowed: it carries the fallback (the chain's own rank and event) it
        // stands for, and only that may update a destination entry's saved state, never the borrowed rank and event.
        void setBorrowed(float fallbackRel, const Event& fallbackEv) { borrowed = true; fallbackRelevance = fallbackRel; fallbackEvent = fallbackEv; }
        bool isBorrowed() const { return borrowed; }
        float getFallbackRelevance() const { return fallbackRelevance; }
        Event getFallbackEvent() const { return fallbackEvent; }
        bool isLent() const { return lent; }
        float getOwnRelevance() const { return ownRelevance; }
        Event getOwnEvent() const { return ownEvent; }
        // The requeue of a lent entry (a prerequisite retry) carries the same loan: the chain's own state comes back
        // with the lender's tick, so a retry never turns the loan into the entry's own rank and event.
        void markLoan(float own, const Event& ownEv, uint32_t tick)
        {
            lent = true; ownRelevance = own; ownEvent = ownEv; ownTick = tick; lentTick = tick; rankTick = tick;
        }
        uint32_t getLentTick() const { return lentTick; }
        void restoreLent() { if (lent) { relevance = ownRelevance; event = ownEvent; rankTick = ownTick; lent = false; } }
        // The entry's owner replaced the loan: keep the owner's relevance and event, drop the snapshot.
        void clearLent() { lent = false; }
        // A higher-relevance request owns the entry's provenance, as if it had been pushed first.
        void setOrigin(Origin origin, Trigger* source) { this->origin = origin; this->source = source; }
        // A fresh request re-observes the entry, but expiry stays the original entry's hard cap.
        void setLastSeenTick(uint32_t tick) { if (tick > lastSeenTick) lastSeenTick = tick; }
        // The tick of the request whose relevance and event the entry holds: a loan moves it to the lender's tick, and
        // the sweep gives the owner's back. A re-observation older than this one is quiet for the rank it kept.
        uint32_t getRankTick() const { return rankTick; }
        void setRankTick(uint32_t tick) { rankTick = tick; }
        bool isExpired(uint32_t nowMs, uint32_t msecs) const { return BasketExpired(createdMs, nowMs, msecs); }
	private:
		ActionNode* action;
		float relevance;
        bool skipPrerequisites;
        Event event;
        Origin origin;
        Trigger* source;              // Trigger origin only; NULL otherwise
        uint32_t createdMs;           // expiry clock (WorldTimer::getMSTime())
        uint32_t createdTick;         // engine tick when first queued
        uint32_t lastSeenTick;        // last tick a fresh request re-observed it
        uint32_t rankTick;            // tick of the request whose relevance and event the entry holds
        bool lent = false;            // relevance/event are borrowed from a trigger/default refresh of a chain-owned entry
        bool borrowed = false;        // pushed from a lent entry; fallbackRelevance/fallbackEvent are the chain's own
        float fallbackRelevance = 0.0f;
        Event fallbackEvent;
        uint32_t lentTick = 0;        // the engine tick that lent them
        uint32_t ownTick = 0;         // request tick of the saved own relevance and event, restored with them
        float ownRelevance = 0.0f;    // the chain's own, restored when the lender stops re-pushing
        Event ownEvent;
        uint64_t entryId = NextEntryId();  // identity for a push record, which must survive a fold freeing the entry
	};
}

using ai::Action;
using ai::ActionBasket;
using ai::ActionNode;
using ai::ActionThreatType;
using ai::NextAction;
