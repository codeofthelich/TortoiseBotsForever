#pragma once
#include "PlayerbotAIBase.h"
#include "strategy/AiObjectContext.h"
#include "strategy/ReactionEngine.h"
#include "strategy/ExternalEventHelper.h"
#include "ChatFilter.h"
#include "PlayerbotSecurity.h"
#include "PlayerbotTextMgr.h"
#include "BotState.h"
#include "PlayerTalentSpec.h"
#include <queue>
#include <stack>
#include <vector>
#include "strategy/IterateItemsMask.h"
#include "BotDiagnostics.h"
#include "HealerDiagnostics.h"
#include "playerbot/DeathClusterPolicy.h"
#include "playerbot/CastKeepsRunningPolicy.h"
#include "playerbot/GatherSpotPolicy.h"
#include "playerbot/policy/heal/DispelTargetPolicy.h"
#include "playerbot/policy/travel/OrderFocusPolicy.h"
#include "playerbot/policy/travel/BotPartyLeaderTravelPolicy.h"
#include "playerbot/PullJoinWindowPolicy.h"
#include "playerbot/SurvivePolicy.h"
#include "playerbot/ThreatCapPolicy.h"
#include "playerbot/BotAreaTriggerPolicy.h"
#include "playerbot/FollowTrailPolicy.h"
#include "../../runtime/PublicNotePolicy.h"
#include "playerbot/CastEventPolicy.h"
#include "playerbot/ReactionMetricsPolicy.h"
#include "../../runtime/BotManager.h"

class Player;
class Group;
class ChatHandler;

using namespace ai;

enum DRUID_TABS
{
    DRUID_TAB_BALANCE,
    DRUID_TAB_FERAL,
    DRUID_TAB_RESTORATION,
};

enum MAGE_TABS
{
    MAGE_TAB_ARCANE,
    MAGE_TAB_FIRE,
    MAGE_TAB_FROST,
};

enum PALADIN_TABS
{
    PALADIN_TAB_HOLY,
    PALADIN_TAB_PROTECTION,
    PALADIN_TAB_RETRIBUTION,
};

enum SHAMAN_TABS
{
    SHAMAN_TAB_ELEMENTAL,
    SHAMAN_TAB_ENHANCEMENT,
    SHAMAN_TAB_RESTORATION,
};

bool IsAlliance(uint8 race);

class PlayerbotChatHandler: protected ChatHandler
{
public:
    explicit PlayerbotChatHandler(Player* pMasterPlayer) : ChatHandler(pMasterPlayer->GetSession()) {}
    void sysmessage(std::string str) { SendSysMessage(str.c_str()); }
    uint32 extractQuestId(std::string str);
    uint32 extractSpellId(std::string str);
};

class ChannelAcces
{
public:
    struct PlayerInfo
    {
        ObjectGuid player;
        uint8 flags;
    };

    typedef std::map<ObjectGuid, PlayerInfo> PlayerList;

    bool IsOn(ObjectGuid who) const { return m_players.find(who) != m_players.end(); }
    std::string                 m_name;
    std::string                 m_password;
    ObjectGuid                  m_ownerGuid;
    PlayerList                  m_players;
    GuidSet                     m_banned;
    const ChatChannelsEntry* m_entry = nullptr;
    bool                        m_announcements = false;
    bool                        m_moderation = false;
    uint8                       m_flags = 0x00;
    // Custom features:
    bool                        m_static = false;
    bool                        m_realmzone = false;
};

namespace ai
{
    class WorldPosition;
    class GuidPosition;
    class IterateItemsVisitor;
    class FindItemVisitor;

	class MinValueCalculator {
	public:
		MinValueCalculator(float def = 0.0f) {
			param = NULL;
			minValue = def;
		}

	public:
		void probe(float value, void* p) {
			if (!param || minValue >= value) {
				minValue = value;
				param = p;
			}
		}

	public:
		void* param;
		float minValue;
	};
};

enum ImportantAreaId
{
    CITY = 3459
};

enum ChatChannelId
{
    GENERAL = 1,
    TRADE = 2,
    LOCAL_DEFENSE = 22,
    WORLD_DEFENSE = 23,
    //Yes, for 1.12 it is 24
    LOOKING_FOR_GROUP = 24,
    GUILD_RECRUITMENT = 25,
};

enum ChatChannelSource
{
    SRC_GUILD,
    SRC_WORLD,
    SRC_GENERAL,
    SRC_TRADE,
    SRC_LOOKING_FOR_GROUP,
    SRC_LOCAL_DEFENSE,
    SRC_WORLD_DEFENSE,
    SRC_GUILD_RECRUITMENT,

    SRC_SAY,
    SRC_WHISPER,
    SRC_EMOTE,
    SRC_TEXT_EMOTE,
    SRC_YELL,

    SRC_PARTY,
    SRC_RAID,

    SRC_UNDEFINED
};

enum HealingItemDisplayId
{
   HEALTHSTONE_DISPLAYID = 8026,
   MAJOR_HEALING_POTION = 24152,
   WHIPPER_ROOT_TUBER = 21974,
   NIGHT_DRAGON_BREATH = 21975,
   LIMITED_INVULNERABILITY_POTION = 24213,
   GREATER_DREAMLESS_SLEEP_POTION = 17403,
   SUPERIOR_HEALING_POTION = 15714,
   CRYSTAL_RESTORE = 2516,
   DREAMLESS_SLEEP_POTION = 17403,
   GREATER_HEALING_POTION = 15713,
   HEALING_POTION = 15712,
   LESSER_HEALING_POTION = 15711,
   DISCOLORED_HEALING_POTION = 15736,
   MINOR_HEALING_POTION = 15710,
   VOLATILE_HEALING_POTION = 24212,
};

enum RoguePoisonDisplayId
{
   DEADLY_POISON_DISPLAYID = 13707,
   CRIPPLING_POISON_DISPLAYID = 13708,
   CRIPPLING_POISON_DISPLAYID_II = 2947,
   MIND_POISON_DISPLAYID = 13709,
   INSTANT_POISON_DISPLAYID = 13710,
   WOUND_POISON_DISPLAYID = 13708
};

enum SharpeningStoneDisplayId
{
   ROUGH_SHARPENING_DISPLAYID = 24673,
   COARSE_SHARPENING_DISPLAYID = 24674,
   HEAVY_SHARPENING_DISPLAYID = 24675,
   SOLID_SHARPENING_DISPLAYID = 24676,
   DENSE_SHARPENING_DISPLAYID = 24677,
   CONSECRATED_SHARPENING_DISPLAYID = 24674,    // will not be used because bot can not know if it will face undead targets
   ELEMENTAL_SHARPENING_DISPLAYID = 21072,
};

enum WeightStoneDisplayId
{
   ROUGH_WEIGHTSTONE_DISPLAYID = 24683,
   COARSE_WEIGHTSTONE_DISPLAYID = 24684,
   HEAVY_WEIGHTSTONE_DISPLAYID = 24685,
   SOLID_WEIGHTSTONE_DISPLAYID = 24686,
   DENSE_WEIGHTSTONE_DISPLAYID = 24687,
};

// m_zero
enum WizardOilDisplayId
{
    MINOR_WIZARD_OIL = 33194,
    LESSER_WIZARD_OIL = 33450,
    BRILLIANT_WIZARD_OIL = 33452,
    WIZARD_OIL = 33451,
    /// Blessed Wizard Oil is not part of the active consumable set.
};
// m_zero
enum ManaOilDisplayId
{
    MINOR_MANA_OIL = 33453,
    LESSER_MANA_OIL = 33454,
    BRILLIANT_MANA_OIL = 33455,
};

enum class BotTypeNumber : uint8
{
    ACTIVITY_TYPE_NUMBER = 1,
    GROUPER_TYPE_NUMBER = 2,
    GUILDER_TYPE_NUMBER = 3,
    CHATFILTER_NUMBER = 4 ,
    DUMMY_ATTACK_NUMBER = 5,
    RPG_PHASE_NUMBER = 6,
    RPG_STYLE_NUMBER = 7,
    WORLD_PVP_LOCATION = 8
};

enum class GrouperType : uint8
{
    SOLO = 0,
    MEMBER = 1,
    LEADER_2 = 2,
    LEADER_3 = 3,
    LEADER_4 = 4,
    LEADER_5 = 5,
    RAIDER_20 = 20,
    RAIDER_MAX = 40
};

enum class GuilderType : uint8
{
    SOLO = 0,
    TINY = 30,
    SMALL = 50,
    MEDIUM = 70,
    LARGE = 120,
    MASSIVE = 250
};

enum class ActivePiorityType : uint8
{
    IS_REAL_PLAYER = 0,
    HAS_REAL_PLAYER_MASTER = 1,
    IN_GROUP_WITH_REAL_PLAYER,
    IS_RUNNING_TEST,
    IN_BATTLEGROUND,
    IN_INSTANCE,
    VISIBLE_FOR_PLAYER,
    IS_ALWAYS_ACTIVE,
    IN_COMBAT,
    IN_BG_QUEUE,
    NEARBY_PLAYER,
    PLAYER_FRIEND,
    PLAYER_GUILD,
    NO_PATH,
    IN_ACTIVE_AREA,
    IN_ACTIVE_MAP,
    IN_INACTIVE_MAP,
    IN_EMPTY_SERVER,
    MAX_TYPE
};

enum ActivityType
{
    GRIND_ACTIVITY = 1,
    RPG_ACTIVITY = 2,
    TRAVEL_ACTIVITY = 3,
    OUT_OF_PARTY_ACTIVITY = 4,
    PACKET_ACTIVITY = 5,
    DETAILED_MOVE_ACTIVITY = 6,
    PARTY_ACTIVITY = 7,
    REACT_ACTIVITY = 8,
    ALL_ACTIVITY = 9,
    MAX_ACTIVITY_TYPE
};

class PacketHandlingHelper
{
public:
    void AddHandler(uint16 opcode, std::string handler, bool shouldDelay = false);
    void Handle(ExternalEventHelper &helper);
    void AddPacket(const WorldPacket& packet);
    // Drop every queued packet with this opcode, keeping the rest in order.
    // Used by hire provisioning (issue #382): the provision jump's
    // SMSG_LEVELUP_INFO must not fire the levelup automation echo later.
    void DropQueuedOpcode(uint16 opcode);

private:
    std::map<uint16, std::string> handlers;
    std::map<uint16, bool> delay;
    // Penqle WorldPacket is move-only; stack of values fails copy-assign.
    // Use unique_ptr to keep the stack copyable-by-value-of-element.
    std::stack<std::unique_ptr<WorldPacket>> queue;
    std::mutex m_botPacketMutex;
};

class ChatCommandHolder
{
public:
    ChatCommandHolder(std::string command, Player* owner = NULL, uint32 type = CHAT_MSG_WHISPER, time_t time = 0) : command(command), owner(owner), type(type), time(time) {}
    ChatCommandHolder(ChatCommandHolder const& other)
    {
        this->command = other.command;
        this->owner = other.owner;
        this->type = other.type;
        this->time = other.time;
    }

public:
    std::string GetCommand() { return command; }
    Player* GetOwner() { return owner; }
    uint32 GetType() { return type; }
    time_t GetTime() { return time; }

private:
    std::string command;
    Player* owner;
    uint32 type;
    time_t time;
};

class PlayerbotAI : public PlayerbotAIBase
{
public:
	PlayerbotAI();
	PlayerbotAI(Player* bot);
	virtual ~PlayerbotAI();

    using PlayerbotAIBase::UpdateAI;
    virtual void UpdateAI(uint32 elapsed, bool minimal = false);

    // The leader's and the bot's own recent positions as this bot saw them
    // (AiPlayerbot. RaidFollowWedge). Sampled every AI tick: the follow action
    // runs only when the core follow has to be replaced, which is too late to
    // know the path the leader took. The bot's own out-of-combat steps join
    // when the leader camps at the entrance, so the trail still covers the
    // ground the bot walked in on.
    std::vector<FollowTrailPoint> const& GetLeadTrail() const { return leadTrail; }

    void HandleCommands();
    // Chat commands waiting for the next reaction pass (HandleCommands drains them).
    size_t QueuedChatCommandCount() const { return chatCommands.size(); }
    void QueueChatCommand(std::string const& command, Player* owner, time_t at) { chatCommands.push(ChatCommandHolder(command, owner, CHAT_MSG_WHISPER, at)); }
private:
    void UpdateAIInternal(uint32 elapsed, bool minimal = false) override;
public:
    static std::string BotStateToString(BotState state);
    std::string GetDefaultMovementStrategy();
    void SetMovementStrategy(const std::string& movement);
    bool HasActiveMovementStrategy();
    void EnsureDefaultMovementStrategy(Player* requester = nullptr);
    // Drop a pull's anchor hold ("pull hold" + the stay it owns) and go back to
    // the bot's default movement. A no-op when no hold is placed, and never
    // touches a stay the player asked for (that drops the hold marker first).
    void ReleasePullHold();
    // The join window an ordered pull places on a held DPS bot
    // (PullJoinWindowPolicy.h). In memory only, never stored with the bot.
    // StartPullWindow writes the pull's delay into "wait for attack time" and
    // adds "wait for attack" to the engines that lack it; the window owns only
    // those copies and puts the old delay back when it ends.
    // pullerGuid: the bot whose pull opened the window (StartPullWindow). A live mob on that bot is the pull landing, not a party
    // add, so a hunter's or rogue's own pull is not ended at once by PullHoldExpiredTrigger.
    void StartPullWindow(uint8 windowSeconds, bool leadKeyed = false, uint8 minSeconds = 0, bool fightStart = false, uint64_t pullerGuid = 0);
    void StartEngageWindow(uint64_t requesterGuid, uint32 delaySeconds = ai::kEngageDefaultDelaySeconds, uint32 timeoutSeconds = ai::kEngageTimeoutSeconds);
    bool HasEngagePullWindow() const { return pullWindow_.Running() && pullWindow_.engage; }
    uint64_t EngageRequesterGuid() const { return pullWindow_.engageRequesterGuid; }
    uint64_t PullWindowPullerGuid() const { return pullWindow_.pullerGuid; }
    void MarkEngageCombatStarted() { pullWindow_.MarkEngageCombatStarted(time(0)); }
    bool EngageCombatStarted() const { return pullWindow_.engageCombatStart != 0; }
    uint32 EngageCombatElapsed() const { return pullWindow_.engageCombatStart ? uint32(time(0) - pullWindow_.engageCombatStart) : 0; }
    uint32 EngageDelaySeconds() const { return pullWindow_.engageDelaySeconds; }
    uint32 EngageTimeoutSeconds() const { return pullWindow_.engageTimeoutSeconds; }
    // A fight no pull window covers (a walk-in, a pick-up): hold a bot-only
    // running-run DPS for up to kFightStartHoldSeconds, lead-keyed like a
    // run-leader pull. Opens in SetCombatStateAction::Execute, never in
    // OnCombatStarted (a bot's own attack is never held afterwards).
    void StartFightStartHold();
    bool PullWindowFightStart() const { return pullWindow_.fightStart; }
    void SetPullReleaseReason(const char* reason) { pullReleaseReason_ = reason ? reason : ""; }
    std::string const& PullReleaseReason() const { return pullReleaseReason_; }
    void RestampPullWindow(bool landedNow) { pullWindow_.Restamp(time(0), landedNow); }
    bool LandPullWindowLate(ai::PullEndLandingFacts const& facts); // see ai::PullEndLandsWindow
    bool HasPullWindow() const { return pullWindow_.Running(); }
    // The run leader (.bot run) keeps a healer to heals while a run is going:
    // its off-spec damage rows (healer should attack / healer should wand) and
    // the wand stay off, and a pull's join window never gates its heals. Memory
    // only, set and cleared by the run leader's sync (commands/BotCommands.cpp).
    bool RunHealOnly() const { return runHealOnly_; }
    void SetRunHealOnly(bool on) { runHealOnly_ = on; }
    bool PullWindowExpired(uint8 seconds) const { return pullWindow_.Expired(time(0), seconds); }
    bool PullWindowAdded(BotState type) const { return pullWindow_.Added(static_cast<unsigned>(type)); }
    uint8 PullWindowSavedSeconds() const { return static_cast<uint8>(pullWindow_.savedWaitSeconds); }
    bool PullWindowLeadKeyed() const { return pullWindow_.leadKeyed; }
    bool PullWindowLanded() const { return pullWindow_.landed; }
    uint8 PullWindowMinSeconds() const { return static_cast<uint8>(pullWindow_.minSeconds); }
    uint32 PullWindowElapsed() const { return pullWindow_.start ? uint32(time(0) - pullWindow_.start) : 0; }
    // The player's own "wait for attack time": set now, or kept for the end
    // of a running pull window, which puts it in place then.
    void SetPlayerWaitForAttackTime(uint8 seconds);
    // End the window: remove the pull's own copies of "wait for attack", put
    // the player's "wait for attack time" back and release the anchor hold.
    // A "wait for attack" the player set stays. Also the end of any pull on a
    // reload of stored strategies (relog, reset, preset), and the release of
    // the puller's own anchor, which never had a window. Logs the release
    // exactly once (nothing when no window runs) and clears the stored
    // reason; every caller passes its explicit reason.
    void EndPullWindow(const char* reason);
    // An order that sends the bot at a target ends a stay and a flee's
    // passive hold: drop "passive" and "stay", then, when that leaves no
    // movement mode, put the default (follow for a player's bot) back so it
    // rejoins after the fight. Used by the .bot tactical orders and the
    // whispered attack.
    void EndStayForOrder();
    // The run's own hold (`.tb run`'s stay, come and direct steps, and the
    // lead bot's stand between pulls) is marked on the bot it holds, so a
    // fight can lift it without touching a `stay` a player gave the bot. The
    // flag follows the last order that placed a hold: a run order sets it, any
    // other movement order clears it (a `co`/`nc` naming a movement mode
    // included, chat or `.tb order`).
    bool RunHoldActive() const { return runHoldActive_; }
    void SetRunHoldActive(bool on) { runHoldActive_ = on; }
    // Lift the run's hold: drop "stay" from every engine. restoreDefault puts the bot's own movement mode back when that leaves none. A lift in a fight of a run that is still going passes false,
    // because the default (`follow` of a real player master) runs in the reaction engine in combat and would walk the lead toward its commander mid-pull.
    // The hold's position entry stays; only the rooting goes. A player's own stay was never marked, so this never reaches it. The pull's anchor hold
    // ("pull hold") is not the run's and is left to its own release.
    void LiftRunHold(bool restoreDefault);
    // Put a movement mode back after a lifted run hold leaves none: the one the hold replaced (a follower follows its lead again), else the bot's own
    // default. A mode the bot gained meanwhile is someone else's order and is left alone.
    void RestoreRunHoldMovement(std::string const& replaced);
    // A run's sight-pull straggler hold writes "stay" into the engines without the generic stop-on-add: StayStrategy::OnStrategyAdded stops any
    // motion the bot has, which would cancel a point move the hold must leave alone. The hold stops the follow walk itself.
    void ChangeStrategyWithoutStayStop(std::string const& names, BotState type);
    // Whether adding "stay" to an engine stops the bot's motion; false only while ChangeStrategyWithoutStayStop writes it.
    bool StayStopOnAddActive() const { return stayStopOnAdd_; }
    // #1248: a run's temporary sight-pull hold on a straggler is an OVERLAY on the live engines, owned here and nowhere else: one install, one release,
    // never part of the bot's saved AI settings (neither its strategies nor its anchor point). Installed: its stay stands in the reaction and non-combat
    // engines and the modes it took out of them are owed, engine by engine. Owed: the stay is gone (the pull ended in a fight) and those modes go back
    // when the fight ends. The host's record only says which
    // pull placed it (TbOrders.cpp). Every strategy edit that names a movement mode releases an installed hold first (ChangeStrategy), so a player's
    // edit - a combat-only one included - never leaves the stay behind; a settings snapshot leaves the hold out (SightHoldSnapshot).
    bool SightHoldInstalled() const { return sightHold_ == SightHoldState::Installed; }
    bool SightHoldOwed() const { return sightHold_ == SightHoldState::Owed; }
    bool SightHoldActive() const { return sightHold_ != SightHoldState::None; }
    // The movement generation: one more with every edit of a movement mode (chat shortcut, `co`/`nc`, order, the hold's own writes). A deferred cleanup
    // owed by an earlier hold compares the epoch it noted with this one and runs only while nothing newer set the bot's movement.
    uint32 MovementEpoch() const { return movementEpoch_; }
    // Installs the hold at this point (or refreshes an installed one: the modes it took stay the ones it took). The point is the hold's own anchor,
    // kept in no position entry: the bot's stay point (saved with its settings) is never touched. False: the engines would not take the stay; nothing
    // is left installed and the modes are back.
    bool InstallSightHold(float x, float y, float z, uint32 map);
    // The hold's anchor while its stay stands: the stay walk reads it instead of the stay point (ai::EffectiveStayPoint).
    bool SightHoldAnchor(float& x, float& y, float& z, uint32& map) const;
    // Releases the hold: the stay goes. restoreNow gives back what the hold took, in the engine it took it from (the combat engine is never written, so a
    // player's combat-only stay survives); otherwise it is owed until the fight ends (ResolveOwedSightHold). Nothing here stops a motion generator.
    void ReleaseSightHold(bool restoreNow);
    // Out of combat, the owed movement goes back (a mode the bot has meanwhile is someone else's order and is left alone). True: it was owed.
    bool ResolveOwedSightHold();
    // The engines are being wiped (a settings reload, a strategy reset): the hold's stay goes with them and nothing is owed afterwards.
    void DropSightHold();
    // The list a settings snapshot may store for an engine while the hold is on the bot (ai::SightHoldPersistable).
    void SightHoldSnapshot(BotState type, std::vector<std::string>& names) const;
    // An explicit `.bot` movement order supersedes the movement orders still
    // waiting from chat ("stay", "follow", ...): drops them from the queued
    // chat commands and clears their triggers, so an older `/p stay` cannot
    // run after a newer `.bot action follow` (runtime/QueuedOrderPolicy.h).
    // World thread. Returns how many queued commands were dropped.
    size_t DropQueuedMovementOrders();
	std::string HandleRemoteCommand(std::string command);
    void HandleCommand(uint32 type, const std::string& text, Player& fromPlayer, const uint32 lang = LANG_UNIVERSAL);
	void HandleBotOutgoingPacket(const WorldPacket& packet);
    // Issue #382: drop a queued outgoing packet (e.g. the provisioning level-up echo).
    void DropQueuedOutgoingOpcode(uint16 opcode) { botOutgoingPacketHandlers.DropQueuedOpcode(opcode); }
    void HandleMasterIncomingPacket(const WorldPacket& packet);
    void HandleMasterOutgoingPacket(const WorldPacket& packet);
    // Any thread, no AI needed (issue #844): whether an opcode reaches one of
    // the Handle*Packet paths above, so packet hooks copy only those packets.
    static bool HandlesBotOutgoingOpcode(uint16 opcode);
    static bool HandlesMasterIncomingOpcode(uint16 opcode);
    static bool HandlesMasterOutgoingOpcode(uint16 opcode);
	void HandleTeleportAck();
    // Any teleport moves the bot off the route it planned from its old position. Drops the stored leg and its rebuild
    // cache (LastMovementValue.h ClearRoute) without a reset, so a Blink or a GM/command teleport is not followed by
    // replaying that leg. HandleTeleportAck calls it for every acknowledged teleport, near or far.
    void ForgetStoredRoute();
    void ChangeEngine(BotState type);
    // Run one engine decision. Module-owned human commands can force this
    // single decision to use the full activity path without changing the
    // normal autonomous/random-bot throttle.
    void DoNextAction(bool minimal = false, bool forceActivity = false);
    ai::HealerDiagnostics& GetHealerDiagnostics() { return healerDiagnostics; }
    bool CanDoSpecificAction(const std::string& name, bool isUseful = true, bool isPossible = true);
    virtual bool DoSpecificAction(const std::string& name, ai::Event event = ai::Event(), bool silent = false);
    void ChangeStrategy(const std::string& name, BotState type);
    void PrintStrategies(Player* requester, BotState type);
    void ClearStrategies(BotState type);
    std::list<std::string_view> GetStrategies(BotState type);
    bool ContainsStrategy(StrategyType type);
    bool HasStrategy(const std::string& name, BotState type);
    template<class T>
    T* GetStrategy(const std::string& name, BotState type);
    BotState GetState() { return currentState; };
    void ResetStrategies(bool autoLoad = true);
    void ReInitCurrentEngine();
    void Reset(bool full = false);
    static bool IsTank(Player* player, bool inGroup = true);
    // Whether `victim` is the party's pet: a real pet (UNIT_MASK_PET, never a guardian) owned by the bot, its master,
    // or a group member (PetHoldPolicy.h IsFriendlyPet).
    static bool IsFriendlyPetHold(Player* bot, Unit* victim);
    // Update the pet's recovery state and return whether the tank should leave this mob to the pet.
    static bool UpdatePetHoldForTank(Player* bot, Unit* mob);
    static bool HasExplicitNonTankRole(Player* player);
    static bool IsHeal(Player* player, bool inGroup = true);
    // This bot's white-damage stop on a boss whose `threat_successor` row carries `strict`
    // (AiPlayerbot.DungeonRunThreatSuccessorStrict,
    // ThreatCapPolicy.h SuccessorWhiteLatch): stops at 92 % of the reference, resumes under 85 %.
    ai::SuccessorWhiteLatch& SuccessorWhiteCap() { return successorWhiteCap_; }
    // This bot's hold around a boss's Cause Insanity reset window (AiPlayerbot.DungeonRunThreatResetWindow,
    // ThreatCapPolicy.h ThreatResetLatch): holds at stopPct of the reset reference, resumes 5 points under it.
    ai::ThreatResetLatch& ThreatResetCap() { return threatResetCap_; }
    bool IsRanged(Player* player, bool inGroup = true);
    bool IsMelee(Player* player, bool inGroup = true);
    Creature* GetCreature(ObjectGuid guid) const;
    Creature* GetAnyTypeCreature(ObjectGuid guid) const;
    Unit* GetUnit(ObjectGuid guid);
    static Unit* GetUnit(std::pair<ObjectGuid::LowType const, CreatureData> const* creatureDataPair);
    GameObject* GetGameObject(ObjectGuid guid);
    static GameObject* GetGameObject(std::pair<ObjectGuid::LowType const, GameObjectData> const* gameObjectDataPair);
    WorldObject* GetWorldObject(ObjectGuid guid);
    std::vector<Player*> GetPlayersInGroup();
    void DropQuest(uint32 questId);
    std::vector<const Quest*> GetAllCurrentQuests();
    std::vector<const Quest*> GetCurrentIncompleteQuests();
    std::set<uint32> GetAllCurrentQuestIds();
    std::set<uint32> GetCurrentIncompleteQuestIds();
    const Quest* GetCurrentIncompleteQuestWithId(uint32 questId);
    bool HasCurrentIncompleteQuestWithId(uint32 questId);
    std::vector<std::pair<const Quest*, uint32>> GetCurrentQuestsRequiringItemId(uint32 itemId);
    const AreaTableEntry* GetCurrentArea();
    const AreaTableEntry* GetCurrentZone();
    std::string GetLocalizedAreaName(const AreaTableEntry* entry);
    bool IsInCapitalCity();
    ChatChannelSource GetChatChannelSource(Player* bot, uint32 type, std::string channelName);
    bool SayToGuild(std::string msg, bool likePlayer = false);
    bool SayToWorld(std::string msg);
    bool SayToGeneral(std::string msg);
    bool SayToTrade(std::string msg);
    bool SayToLFG(std::string msg);
    bool SayToLocalDefense(std::string msg);
    bool SayToWorldDefense(std::string msg);
    bool SayToGuildRecruitment(std::string msg);
    bool SayToParty(std::string msg, bool likePlayer = false);
    bool SayToRaid(std::string msg);
    bool Yell(std::string msg, bool likePlayer = false);
    bool Say(std::string msg, bool likePlayer = false);
    bool Whisper(std::string msg, std::string receiverName, bool likePlayer = false);
    bool TellPlayer(Player* player, std::ostringstream &stream, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, bool isPrivate = true, bool ignoreSilent = false) { return TellPlayer(player, stream.str(), securityLevel, isPrivate, ignoreSilent); }
    bool TellPlayer(Player* player, std::string text, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, bool isPrivate = true, bool ignoreSilent = false);
    bool TellPlayerNoFacing(Player* player, std::ostringstream& stream, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, bool isPrivate = true, bool noRepeat = true, bool ignoreSilent = false) { return TellPlayerNoFacing(player, stream.str(), securityLevel, isPrivate, noRepeat, ignoreSilent); }
    bool TellPlayerNoFacing(Player* player, std::string text, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, bool isPrivate = true, bool noRepeat = true, bool ignoreSilent = false);
    bool TellDebug(Player* player, std::string text, std::string strategy = "debug", BotState state = BotState::BOT_STATE_NON_COMBAT){ if (HasStrategy(strategy, state)) return TellPlayerNoFacing(player, text, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false); return false;}
    bool TellError(Player* player, std::string text, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, bool ignoreSilent = false);
    void SpellInterrupted(uint32 spellid);
    // A pushback the core reported on the bot's own cast bar (SMSG_SPELL_DELAYED): the engine waits that much longer before it plans again,
    // so it does not act while the bar is still running. A delay of 0 adds nothing (the caller clamps what it does not trust).
    void NoteSpellDelayed(uint32 delayMs);
    // The ForeverCore host's re-arm after a cast of the bot ended badly: the engine's wait becomes `waitMs` (SetAIInternalUpdateDelay is protected in
    // PlayerbotAIBase). Unused on Turtle, so no Turtle behaviour changes.
    void NoteCastFailureWait(uint32 waitMs) { SetAIInternalUpdateDelay(waitMs); }
    int32 CalculateGlobalCooldown(uint32 spellid);
    // What is left of the global cooldown of the bot's last own cast
    // (StartRecoveryCategory 133); the core keeps the real one private.
    // Set right after a successful prepare, a few ms after the core's own.
    uint32 SpellGlobalCooldownRemainingMs() const;
    // `site` names the caller in the CastCancel row (null: the choke point's own "ai"), `movedYd` the distance its
    // cancel moves the bot.
    void InterruptSpell(bool withMeleeAndAuto = true, const char* site = nullptr, float movedYd = 0.0f);
    // A bot that walks ends its own channel when that channel breaks on movement (Cannibalize, Drain Life, ...): a
    // player's client move does that through the core, a server-side spline does not, so the channel ran on while
    // the bot walked. Returns true when a channel was cancelled.
    bool InterruptMoveBreakingChannel(const char* site = nullptr, float movedYd = 0.0f);
    bool RemoveAura(const std::string& name);
    void RemoveShapeshift();
    void WaitForSpellCast(Spell *spell);
    bool PlaySound(uint32 emote);
    bool PlayEmote(uint32 emote);
    bool PlayAttackEmote(float chanceDivider);
    void Ping(float x, float y);
    void Poi(float x, float y, std::string icon_name = "This way", Player* player = nullptr, uint32 flags = 99, uint32 icon = 6 /* red flag */, uint32 icon_data = 0);
    Item * FindPoison() const;
    Item * FindConsumable(uint32 displayId) const;
    Item * FindBandage() const;
    Item* FindStoneFor(Item* weapon) const;
    Item* FindOilFor(Item* weapon) const;
    void ImbueItem(Item* item, uint16 targetFlag, ObjectGuid targetGUID);
    void ImbueItem(Item* item, uint8 targetInventorySlot);
    void ImbueItem(Item* item, Unit* target);
    void ImbueItem(Item* item);
    void EnchantItemT(uint32 spellid, uint8 slot, Item* item = nullptr);
    uint32 GetBuffedCount(Player* player, std::string spellname);

    bool GetSpellRange(std::string name, float* maxRange, float* minRange = nullptr);
    uint32 GetSpellCastDuration(Spell* spell);

    virtual bool HasAura(std::string spellName, Unit* player, bool maxStack = false, bool checkIsOwner = false, int maxAmount = -1, bool hasMyAura = false, int minDuration = 0, int auraTypeId = TOTAL_AURAS);
    virtual bool HasAnyAuraOf(Unit* player, ...);
    virtual bool HasMyAura(std::string spellName, Unit* player) { return HasAura(spellName, player, false, false, -1, true); }
    uint8 GetHealthPct(const Unit& target) const;
    uint8 GetHealthPct() const;
    uint8 GetManaPercent(const Unit& target) const;
    uint8 GetManaPercent() const;

    virtual bool IsInterruptableSpellCasting(Unit* player, std::string spell, uint8 effectMask);
    virtual bool HasAuraToDispel(Unit* player, uint32 dispelType, const DispelOverride* override = nullptr);
    bool HasAuraToDispel(Unit* player, uint32 dispelType, const DispelOverride* override, bool* outHasSpreading);
    bool canDispel(SpellInfo const* entry, uint32 dispelType, const DispelOverride* override = nullptr);
    static bool IsNeverDispelSpell(uint32 spellId);
    static bool IsSpreadingAura(SpellInfo const* entry);
    static bool IsHealSpell(SpellInfo const* spell);

    static bool IsMiningNode(const GameObject* go);
    static bool IsHerb(const GameObject* go);

    bool HasSpell(std::string name) const;
    bool HasSpell(uint32 spellid) const;
    bool HasAura(uint32 spellId, Unit* player, bool checkOwner = false);
    Aura* GetAura(uint32 spellId, Unit* player, bool checkOwner = false);
    Aura* GetAura(std::string spellName, Unit* player, bool checkOwner = false);
    std::vector<Aura*> GetAuras(Unit* player, bool allAuras = true, bool positive = false);

    bool HasSpellItems(uint32 spellId, const Item* castItem) const;
    void DurabilityLoss(Item* item, double percent);

    SpellCastResult CheckSpellTargetAlignment(SpellInfo const* spellInfo, Unit* target);

    virtual bool CanCastSpell(std::string name, Unit* target, uint8 effectMask = 0, Item* itemTarget = nullptr, bool ignoreRange = false, bool ignoreInCombat = false, bool ignoreMount = false, SpellCastResult* checkResult = nullptr);
    bool CanCastSpell(uint32 spellid, Unit* target, uint8 effectMask = 0, bool checkHasSpell = true, Item* itemTarget = nullptr, bool ignoreRange = false, bool ignoreInCombat = false, bool ignoreMount = false, SpellCastResult* checkResult = nullptr);
    // The check itself; CanCastSpell(uint32, Unit*, ...) wraps it to note a failed check's reason.
    bool CheckCanCastSpell(uint32 spellid, Unit* target, uint8 effectMask, bool checkHasSpell, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult);
    bool CanCastSpell(uint32 spellid, GameObject* goTarget, uint8 effectMask, bool checkHasSpell = true, bool ignoreRange = false, bool ignoreInCombat = false, bool ignoreMount = false, SpellCastResult* checkResult = nullptr);
    bool CanCastSpell(uint32 spellid, float x, float y, float z, uint8 effectMask, bool checkHasSpell = true, Item* itemTarget = nullptr, bool ignoreRange = false, bool ignoreInCombat = false, bool ignoreMount = false, SpellCastResult* checkResult = nullptr);

    virtual bool CastSpell(std::string name, Unit* target, Item* itemTarget = nullptr, bool waitForSpell = true, uint32* outSpellDuration = nullptr);
    bool CastSpell(uint32 spellId, Unit* target, Item* itemTarget = nullptr, bool waitForSpell = true, uint32* outSpellDuration = nullptr);
    bool CastSpell(uint32 spellId, GameObject* goTarget, Item* itemTarget = nullptr, bool waitForSpell = true, uint32* outSpellDuration = nullptr);
    bool CastSpell(uint32 spellId, float x, float y, float z, Item* itemTarget = nullptr, bool waitForSpell = true, uint32* outSpellDuration = nullptr);
    bool CastPetSpell(uint32 spellId, Unit* target);
    // "Cast" rows for a stance or form the core applied to this bot itself, outside PlayerbotAI::CastSpell: the form a
    // bot already wears when its engine starts (the core applies Battle Stance when the spell is learned and the aura
    // persists through login), and a triggered shapeshift cast the core makes for it (a Cast-When-Learned spell). Both
    // are counted like an accepted cast so spell coverage sees the form the bot runs in; removing a form is not a cast
    // and is never counted. Defined in PlayerbotAISpells.cpp.
    void NoteCurrentShapeShift();
    void NoteCoreShapeShiftCast(SpellInfo const* info);
    uint32 GetEquipGearScore(Player* player, bool withBags, bool withBank);
    uint32 GetEquipStatsValue(Player* player);
    bool HasSkill(SkillType skill);
    bool IsAllowedCommand(std::string text);
    // Issue #294: single choke point for tiered whisper/`.bot command`
    // authorization. Tier keyed by the command's first word (plus two-word
    // prefixes for `ah bid`, `ah cancel`, `set value`); unknown commands
    // default to owner-or-GM so new debug/economy surface fails closed.
    enum class BotCommandAuthTier : uint8 { Tactical = 0, OwnerOrGm = 1, GmOnly = 2 };
    BotCommandAuthTier AuthTierForCommand(std::string const& command) const;
    bool IsBotOwnerOrGm(Player& fromPlayer) const;
    bool CheckBotCommandAuth(Player& fromPlayer, std::string const& command, bool silentDeny);
    float GetRange(std::string type);

    static ReputationRank GetFactionReaction(FactionTemplateEntry const* thisTemplate, FactionTemplateEntry const* otherTemplate);
    // cmangos uses sFactionTemplateStore.LookupEntry(N); Penqle uses GetFactionTemplateEntryCompat(N).
    static bool friendToAlliance(FactionTemplateEntry const* templateEntry) { return GetFactionReaction(templateEntry, GetFactionTemplateEntryCompat(1)) >= REP_NEUTRAL; }
    static bool friendToHorde(FactionTemplateEntry const* templateEntry) { return GetFactionReaction(templateEntry, GetFactionTemplateEntryCompat(2)) >= REP_NEUTRAL; }
    bool IsFriendlyTo(FactionTemplateEntry const* templateEntry) { return GetFactionReaction(bot->GetFactionTemplateEntry(), templateEntry) >= REP_NEUTRAL; }
    bool IsFriendlyTo(uint32 faction) { return GetFactionReaction(bot->GetFactionTemplateEntry(), GetFactionTemplateEntryCompat(faction)) >= REP_NEUTRAL; }
    static bool AddAura(Unit* unit, uint32 spellId);
    ReputationRank getReaction(FactionTemplateEntry const* factionTemplate) { return GetFactionReaction(bot->GetFactionTemplateEntry(), factionTemplate);}

    void InventoryIterateItems(IterateItemsVisitor* visitor, IterateItemsMask mask);
    void InventoryTellItems(Player* player, std::map<uint32, int> items, std::map<uint32, bool> soulbound);
    void InventoryTellItem(Player* player, ItemTemplate const* tpl, int count, bool soulbound);
    std::list<Item*> InventoryParseItems(std::string text, IterateItemsMask mask);
    uint32 InventoryGetItemCount(FindItemVisitor* visitor, IterateItemsMask mask);
    std::string InventoryParseOutfitName(std::string outfit);
    ItemIds InventoryParseOutfitItems(std::string outfit);
    ItemIds InventoryFindOutfitItems(std::string name);

    void AccelerateRespawn(Creature* creature, float accelMod = 0);
    void AccelerateRespawn(ObjectGuid guid, float accelMod = 0) { Creature* creature = GetCreature(guid); if (creature) AccelerateRespawn(creature,accelMod); }

    std::list<Unit*> GetAllHostileUnitsAroundWO(WorldObject* wo, float distanceAround);
    std::list<Unit*> GetAllHostileNPCNonPetUnitsAroundWO(WorldObject* wo, float distanceAround);
 public:
    std::vector<Bag*> GetEquippedAnyBags();
    std::vector<Bag*> GetEquippedQuivers();
    std::vector<Item*> GetInventoryAndEquippedItems();
    std::vector<Item*> GetInventoryItems();
    uint32 GetInventoryItemsCountWithId(uint32 itemId);
    bool HasItemInInventory(uint32 itemId);
    bool HasNotFullStacksInBagsForLootItems(std::vector<LootItem> const& questLootItemList);
    bool HasQuestItemsInLootList(std::vector<LootItem> const& questLootItemList);
    bool HasQuestItemsInWOLootList(WorldObject* wo);
    bool CanLootSomethingFromWO(WorldObject* wo);
private:
    void InventoryIterateItemsInBags(IterateItemsVisitor* visitor);
    void InventoryIterateItemsInEquip(IterateItemsVisitor* visitor);
    void InventoryIterateItemsInBank(IterateItemsVisitor* visitor);
    void InventoryIterateItemsInBuyBack(IterateItemsVisitor* visitor);

private:
    void _fillGearScoreData(Player *player, Item* item, std::vector<uint32>* gearScore, uint32& twoHandScore);

public:
    bool IsTellAllowed(Player* player, PlayerbotSecurityLevel securityLevel = PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL);
	Player* GetBot() { return bot; }
    Player* GetMaster() { return GetLiveMaster(); }

    // accessor for the active engine so
    // cpp can build heartbeat / debug payloads without being
    // a friend class. Read-only.
    Engine* GetCurrentEngine() { return currentEngine; }
    // The engine registered for a state (combat, non-combat, dead, reaction), or
    // null. Read-only access for the run trace (runtime/RunTrace.cpp).
    Engine* GetEngineByState(BotState state) { return static_cast<uint8>(state) < static_cast<uint8>(BotState::BOT_STATE_ALL) ? engines[static_cast<uint8>(state)] : nullptr; }

    // Registers an engine in the per-state array. The factory that builds an
    // engine calls this before it attaches that engine's default strategies:
    // a strategy's OnStrategyAdded reaches its engine through
    // PlayerbotAI::ChangeStrategy, which walks this array, and a change aimed at
    // an engine that is not in it yet is silently dropped. That is how "rpg"
    // ended up without its children ("rpg quest" and the rest, added only by
    // RpgStrategy::OnStrategyAdded), which in turn disabled quest-giver/taker
    // destinations and the quest-travel request rows.
    void SetEngine(BotState state, Engine* engine) { engines[(uint8)state] = engine; }

    // Heartbeat-cadence accumulator used by ::TickHeartbeat.
    // Public so the helper can advance it in-place every UpdateAI tick;
    // there's no behavior risk since it's a pure accumulator (no class
    // invariant tied to its value beyond "nonnegative").
    uint32 scboteHeartbeatAcc = 0;

    // One-shot "needs level/gear sync" flag. Set by OnBotSummoned
    // when the bot logs in; cleared by TickHeartbeat after the sync runs.
    // Reason for the deferral: at OnBotLogin time the bot's master link is
    // not yet established (cmangos sets it later in the .bot create flow),
    // so the sync code can't tell what level to match. We watch from the
    // tick path and run once master becomes available.
    bool scboteLevelSyncPending = false;

    // One-shot "teleport bot to master on first available tick" flag. Set
    // by OnBotSummoned; cleared by TickHeartbeat after the teleport runs.
    // Same deferral rationale as scboteLevelSyncPending: master link is
    // typically not set at OnBotLogin time. Without this, bots summoned
    // via `.bot add` come online at their last logout position — often a
    // different continent than the master, so they can't be invited to
    // group or interacted with normally. .
    bool scboteTeleportPending = false;

    // Last raid-encounter creature ID we applied strategies for. Used by
    // TickEncounter to detect target-change transitions
    // and add/remove the per-boss strategy bundles. 0 means "no encounter
    // strategies applied". A non-zero value that doesn't match the current
    // target's creature_id triggers a strategy reset for the new target.
    uint32 scboteLastEncounterCreatureId = 0;

    // Issue #218: the open-world non-combat strategies the instance guard is
    // holding back from this pool bot, one bit per AiFactory instance-guard
    // strategy (grind, travel, tfish, rpg, rpg craft, wander). Set to what a
    // build on a dungeon/raid map skipped, or to what was actually removed on
    // zoning in. AiFactory::ApplyInstanceGuardOnMapChange gives back only
    // these when the bot leaves for the open world, so a strategy the player
    // turned off stays off. 0 = nothing held.
    uint8 instanceGuardWithheld = 0;

    // GuidKeyCompat key of the last pet BotManager::CheckNewPetSpawn checked
    // (0 = none). Each summon makes a new pet object with a new guid, so a pet
    // is checked once. World thread only: the check runs at the start of every
    // engine pass, before the maps update, so a pet a cast finished creating in
    // the previous maps update has not acted yet.
    uint64 lastSpawnCheckedPetGuid = 0;

    // BotActionLog: track last combat state so we only log STATE snapshots
    // on actual combat-state transitions (combat-enter / combat-exit).
    // Without this we'd spam the log with "still in combat" lines every
    // tick. -1 means "uninitialized" so the first observation always logs.
    int scboteLastCombatLogged = -1;

    // A network transport, rather than an address or socket sentinel, identifies
    // a real client. Headless sessions intentionally have no network transport.
    bool IsRealPlayer()
    {
        return bot && bot->GetSession() && HasNetworkTransportCompat(bot->GetSession());
    }
    bool IsRealPlayer(Unit* unit)
    {
        if (!unit->IsPlayer()) return false;
        Player* pl = (Player*)unit;
        return pl->GetSession() && HasNetworkTransportCompat(pl->GetSession());
    }
    bool IsSelfMaster() { return master ? (master == bot) : false; }
    // Resolve the cached master against the live object accessor. The core
    // updates maps on worker threads, so the cached pointer can be freed
    // between a null check and the deref. Revalidating here clears dangling
    // pointers before any GetSession()/deref.
    Player* GetLiveMaster();
    //Bot has a master that is a player.
    bool HasRealPlayerMaster() { Player* m = GetLiveMaster(); return m && m->GetSession() && HasNetworkTransportCompat(m->GetSession()); }
    //Bot has a master that is actively playing.
    bool HasActivePlayerMaster() { Player* m = GetLiveMaster(); return m && m->GetSession() && HasNetworkTransportCompat(m->GetSession()); }
    //Checks if the bot is summoned as alt of a player
    bool IsAlt() { return HasRealPlayerMaster() && !TortoiseBots::BotManager::Instance().IsRandomBot(bot->GetGUID()); }
    // Module-owned characters keep their saved build and class defaults. This
    // identity is available before the adapter binds the transient master
    // pointer, which is important while PlayerbotAI constructs its engines.
    bool IsOwnedBot() const;
    // Issue #84 (P2): module-owned teleport signal. Bumped on every
    // HandleTeleportAck; engines consume it to drain stale queues even when
    // the ack tick skips AI updates (short same-map teleports included).
    uint64_t GetTransitionGeneration() const { return transitionGeneration; }
    //Get the group leader or the master of the bot.
    Player* GetGroupMaster();

    bool IsGroupLeader() { return bot->GetGroup() && bot->GetGroup()->GetLeaderGUID() == bot->GetGUID(); }
    ai::BotPartyFacts BuildBotPartyFacts();
    bool IsFreeBotLeadingBotParty();
    bool IsInBotLedBotParty();

    //Check if player is safe to use.
    static bool IsSafe(Player* player, WorldObject* obj) {return obj && obj->GetMapId() == player->GetMapId() && obj->GetInstanceId() == player->GetInstanceId() && (!obj->IsPlayer() || !((Player*)obj)->IsBeingTeleported() || !((Player*)obj)->GetSession()->GetPlayer()); }
    bool IsSafe(WorldObject* obj) { return IsSafe(bot, obj); }
    bool IsSafe(Player* player) { return IsSafe(bot, player); }

    //Returns a semi-random (cycling) number that is fixed for each bot.
    uint32 GetFixedBotNumber(BotTypeNumber typeNumber, uint32 maxNum = 100, float cyclePerMin = 1, bool ignoreGuid = false);

    GrouperType GetGrouperType();
    GuilderType GetGuilderType();
    uint32 GetMaxPreferedGuildSize();

    bool HasPlayerNearby(WorldPosition pos, float range);
    bool HasPlayerNearby(float range = sPlayerbotAIConfig.reactDistance);
    bool ChannelHasRealPlayer(std::string channelName);


    ActivePiorityType GetPriorityType();
    std::pair<uint32,uint32> GetPriorityBracket(ActivePiorityType type);
    bool AllowActive(ActivityType activityType);
    bool AllowActivity(ActivityType activityType = ALL_ACTIVITY, bool checkNow = false);

    bool HasCheat(BotCheatMask mask) const;
    BotCheatMask GetCheat() { return cheatMask; }
    void SetCheat(BotCheatMask mask) { cheatMask = mask; }
    bool IsPetAbandoned() const { return m_petAbandoned; }
    void SetPetAbandoned(bool abandoned) { m_petAbandoned = abandoned; }

    // A live group member near this bot is fighting something, or a member's
    // pet/guardian is. Group state only, no grid scan, so it is cheap enough
    // for the per-tick resting wake.
    bool IsGroupMemberNearInCombat();

    // Cache master's GUID alongside the raw pointer so we can revalidate
    // the pointer each tick against ObjectAccessor — if the master Player
    // was destroyed (logout / disconnect) since SetMaster() was called,
    // FindPlayer(masterGuid) returns nullptr (or a different live Player)
    // and we null `master` BEFORE any deref. See RevalidateMasterPointer.
    // 2026-05-05: bot crashed with
    // EXECUTE at 0x0 in UpdateAI's logout-cancel block right after the
    // master (the master) disconnected — `if (master && IsInCombat(master))`
    // dereferenced a freed Player. The `master &&` guard catches null
    // but not dangling.
    void SetMaster(Player* m)
    {
        this->master = m;
        this->masterGuid = m ? m->GetGUID() : ObjectGuid();
    }
    // Clear only the raw pointer after a human logout. Keep masterGuid so the
    // module can rebind the same owned bot when that character reconnects.
    void ClearMasterPointer() { this->master = nullptr; }
    AiObjectContext* GetAiObjectContext() { return aiObjectContext; }
    void SetAiObjectContext(AiObjectContext* aiObjectContext) { this->aiObjectContext = aiObjectContext; }
    ChatHelper* GetChatHelper() { return &chatHelper; }
    bool IsOpposing(Player* player);
    static bool IsOpposing(uint8 race1, uint8 race2);
    PlayerbotSecurity* GetSecurity() { return &security; }

    WorldPosition GetJumpDestination() { return jumpDestination; }
    void SetJumpDestination(const WorldPosition& pos) { jumpDestination = pos; }
    void ResetJumpDestination() { jumpDestination = WorldPosition(); }

    bool IsJumping() { return jumpTime; }
    void SetFallAfterJump() { fallAfterJump = true; }
    void SetJumpTime(uint32 time) { jumpTime = time; }
    uint32 GetJumpTime() const { return jumpTime; }
    // Where a bot running when it jumped was heading: it runs on there from its landing (taken once).
    void SetRunOnAfterJump(WorldPosition const& pos) { runOnAfterJump = pos; }
    bool HasRunOnAfterJump() const { return bool(runOnAfterJump); }
    WorldPosition TakeRunOnAfterJump() { WorldPosition const pos = runOnAfterJump; runOnAfterJump = WorldPosition(); return pos; }
    // A series of random running jumps, like a player's: the jumps still to come after this one's landing.
    void SetJumpChainLeft(uint8 left) { jumpChainLeft = left; }
    uint8 GetJumpChainLeft() const { return jumpChainLeft; }
    // ignoreReturnHold: the body's own state only (facing an attacker is no move).
    bool CanMove(bool ignoreReturnHold = false);
    // The UpdateAI call this is (a scan cache's key): one bot updates at a time on a thread.
    uint32 UpdateTick() const { return aiUpdateTick; }
    // A dungeon run is bringing this bot back (or it was revived far from the run): it stands still
    // (ai::ReturnHoldPolicy, the run leader's mark "return hold until ms").
    bool ReturnHeld();
    void StopMoving();
    // Before a cast on a game object (Opening, Mining, Herb Gathering): a bot
    // still moving - by its movement flags or by a server spline its flags do
    // not show - is stopped and true comes back; the caller casts on a later
    // tick, once it stands still (the cast breaks on the first step).
    bool StopForObjectCast();
    bool IsInRealGuild();
    void SetPlayerFriend(bool isFriend) {isPlayerFriend = isFriend;}
    bool IsPlayerFriend() { return isPlayerFriend; }
    bool HasPlayerRelation();

    // Phase 2 guarded spatial-scan cadence (Issue #175): the Cell grid scan
    // behind "possible targets" is the hottest world-thread cost. Outside
    // combat each bot rescans at most once per second, with a per-bot phase
    // so 1000 bots never scan on the same tick. Whole-bot decisions are never
    // frozen: combat, death, damage, revive/teleport grace, nearby humans and
    // a 1.5s staleness cap all force full rate.
    static constexpr uint32 kReviveTeleportGraceMs = 15000;
    // Revive grace is longer than the teleport grace: a fresh revive at 50% HP
    // standing on its death spot re-dies fast live (revive->death median 129 s,
    // 57 of 257 within 60 s), so the first minute after any revive runs the
    // full-rate scan and lets the bot feel the same pack coming back.
    static constexpr uint32 kReviveGraceMs = 60000;
    // Inside the minute after a revive (corpse, spirit healer or sweep).
    bool InReviveGrace() const { return m_reviveGraceUntilMs && int32(m_reviveGraceUntilMs - WorldTimer::getMSTime()) > 0; }
    bool IsSpatialScanIdle() const;
    bool ShouldReuseSpatialScan();
    void NoteSpatialScan() { m_lastSpatialScanMs = WorldTimer::getMSTime(); }

    bool IsStateActive(BotState state) const;
    time_t GetCombatStartTime() const;

    void OnCombatStarted();
    void OnCombatEnded();
    void OnDeath();
    void OnResurrected();

    struct LastKillerInfo
    {
        std::string name;
        uint32 level = 0;
        bool isEnvironment = false;
        uint32 time = 0;
        uint32 entry = 0;       // creature entry, 0 for players and the environment
        float healthPct = 100.0f; // killer's health at the killing blow (deaths.csv fight-back proxy)
    };
    // Live attacker snapshot for the deaths.csv 'adds' column: sampled from
    // bot->GetAttackers() while fighting (NoteFightAttackers, throttled),
    // read at death time. The old victim-filtered "all targets" loop was
    // structurally always 0 - SetDeathState drains the attacker set and
    // clears victim pointers before OnDeath runs - so the snapshot is what
    // makes multi-attacker deaths measurable. Capped at 8 entries, fresh
    // for 30 s (see SurvivePolicy.h).
    void NoteFightAttackers();
    // Per-tick top-up of the level-tier food/drink stack (owner addendum):
    // the cheat-block sibling of the ammo refill, pool-only.
    void RefillPoolRations();
    // Owner rule (auto-tools kit): cheat-gated item/skill ensure. Mint one
    // stack of the behaviour item the bot needs right now (rogue tools,
    // Hourglass Sand on Bronze, Quintessence in MC); lockpicking rides at
    // max-for-level. All branches no-op without the item cheat.
    bool EnsureCheatItem(uint32 itemId, uint32 count, bool requireCheat = true);
    void EnsureAutoToolsKit();
    // Throttled guild public-note refresh: talent changes refresh at once via
    // TalentSpec::ApplyTalents; skill-ups arrive through this tick path.
    void RefreshPublicNote();
    std::vector<ai::DeathAttackerEntry> deathAttackers_;
    uint32 deathAttackersMs_ = 0; // WorldTimer ms of the last sample, 0 = none
    // Last own cast that started the global cooldown (see
    // SpellGlobalCooldownRemainingMs); duration 0 = none yet.
    uint32 spellGcdStartMs_ = 0;
    uint32 spellGcdDurationMs_ = 0;
    void NoteSpellGlobalCooldown(SpellInfo const* spellInfo);
    uint32 prevKillerEntry_ = 0; // the kind that killed the bot before (lethal-kind rule in OnDeath)
    uint32 prevKillerMs_ = 0;
    // Death-cluster escape (see OnDeath): deaths inside one small area within a
    // window, whatever killed the bot, and where that area is.
    uint32 deathClusterCount_ = 0;
    uint32 deathClusterMs_ = 0;
    uint32 deathClusterMapId_ = 0;
    float deathClusterX_ = 0.0f;
    float deathClusterY_ = 0.0f;
    // Death-spot avoidance (issue #398): the camps the bot keeps dying in, and
    // until when (WorldTimer ms) each stays off limits for grind and quest
    // picks. Set on the second cluster escape inside the avoidance window; an
    // expiry of 0 means the slot is free. Owned bots and bots with a real
    // player master never set it (OnDeath guards them out). A ding clears the
    // list (AutoLearnSpellAction): the band that killed the bot no longer
    // applies at the new level.
    uint32 deathEscapeCount_ = 0;
    uint32 deathLastEscapeMs_ = 0;
    ai::DeathAvoidSpot deathAvoidSpots_[ai::kDeathAvoidSpots] = {};
    void ClearDeathAvoidance() { for (auto& spot : deathAvoidSpots_) spot = ai::DeathAvoidSpot(); }
    // A death-spot query needs only plain data (map + coordinates), so the
    // travel layer can ask without pulling in the policy header.
    bool IsDeathSpotAvoided(uint32 mapId, float x, float y, uint32 nowMs) const;
    // Record a place the order leg keeps dying at even when the cluster
    // escape did not run (an environment death, an owned bot): the same
    // memory grind and gather picks read, so the next approach avoids it.
    void MarkDeathSpotAvoided(uint32 mapId, float x, float y, uint32 nowMs);
    // Hostile-town death loop (see OnDeath): deaths within 120 yd of the guards
    // of a town hostile to the bot, the last one less than half an hour ago.
    // The post-rez rescue (the host's relocation) moves the bot away at
    // kHostileTownLoopDeaths; a relocation clears the count.
    static constexpr uint32 kHostileTownLoopDeaths = 2;
    static constexpr uint32 kHostileTownDeathWindowMs = 30 * 60 * 1000;
    uint32 GetRecentHostileTownDeaths() const
    {
        if (!hostileTownDeathCount_ || WorldTimer::getMSTime() - hostileTownDeathMs_ > kHostileTownDeathWindowMs)
            return 0;
        return hostileTownDeathCount_;
    }
    void ClearHostileTownDeaths() { hostileTownDeathCount_ = 0; }
    uint32 hostileTownDeathCount_ = 0;
    uint32 hostileTownDeathMs_ = 0;
    // Gather spawn points this bot reached and saw empty (GatherSpotPolicy.h),
    // kept for about a respawn so the next mining/herbalism pick walks to
    // another spawn instead of back to this one. Pool bots only fill it (the
    // TravelTarget gather expiry); plain data, no world lookup.
    ai::DeathAvoidSpot emptyGatherSpots_[ai::kEmptyGatherSpots] = {};
    void MarkEmptyGatherSpot(uint32 mapId, float x, float y, uint32 nowMs)
    {
        ai::AddDeathAvoidSpot(emptyGatherSpots_, ai::kEmptyGatherSpots, mapId, x, y, nowMs,
            ai::kEmptyGatherSpotMs, ai::kEmptyGatherSpotRadiusYd);
    }
    bool IsEmptyGatherSpot(uint32 mapId, float x, float y, uint32 nowMs) const
    {
        return ai::IsDeathPositionAvoided(mapId, x, y, nowMs, emptyGatherSpots_, ai::kEmptyGatherSpots);
    }
    // Workshop points a craft-order leg failed to walk to. Same shape as the
    // empty-gather book: the point stays refused for a while so the next
    // order-focus pick walks another forge instead of back to this one.
    ai::UnreachableFocusSpot unreachableFocusSpots_[ai::kUnreachableFocusSpots] = {};
    void MarkUnreachableFocusSpot(uint32 mapId, float x, float y, uint32 nowMs)
    {
        ai::AddUnreachableFocusSpot(unreachableFocusSpots_, ai::kUnreachableFocusSpots, mapId, x, y, nowMs);
    }
    bool IsFocusPointAvoided(uint32 mapId, float x, float y, uint32 nowMs) const
    {
        return ai::IsFocusPointAvoided(mapId, x, y, nowMs, unreachableFocusSpots_, ai::kUnreachableFocusSpots);
    }
    // Errand death park (see OnDeath): the non-grind destination (purpose +
    // entry) the bot last died pursuing, how often in a row, and the
    // destinations parked after two such deaths. Pool bots without a real
    // player master only; in memory, never saved.
    uint32 errandDeathPurpose_ = 0;
    int32 errandDeathEntry_ = 0;
    uint32 errandDeathCount_ = 0;
    uint32 errandDeathMs_ = 0;
    ai::ErrandPark errandParks_[ai::kErrandParkSlots] = {};
    bool IsErrandParked(uint32 purposeId, int32 entry, uint32 nowMs) const
    {
        return ai::IsErrandParked(purposeId, entry, nowMs, errandParks_, ai::kErrandParkSlots);
    }
    // A player (usually another random bot) that killed this bot recently: name +
    // expiry. While set, the victim does not proactively engage that killer
    // (EnemyPlayersValue::IsValid refuses it) so a same-spot trade-kill loop
    // breaks after the first death instead of every ~60 s. Retaliation still
    // works: an actual attacker stays valid via the threat/victim path.
    std::string avoidPlayerKiller_;
    uint32 avoidPlayerKillerMs_ = 0;
    void SetLastKiller(Unit* killer);
    const LastKillerInfo& GetLastKiller() const { return lastKiller_; }
    void ClearLastKiller() { lastKiller_ = LastKillerInfo(); lastDamager_ = LastKillerInfo(); ClearRecentDamagers(); }
    // Last non-self damager, fed by the UNITHOOK_ON_DAMAGE hook: a death the
    // core reports with no killer (a periodic tick whose caster left the map)
    // is credited to it within 30 s. Environmental self-damage clears it, so a
    // fall or lava death is still reported as Environment. Cleared on
    // resurrect with the killer. The same hook also keeps the short self-defence
    // memory below, so a hit is answered even after the attacker scan drops it.
    void NoteDamager(Unit* damager);
    // Self-defence: the live hostile unit that holds this bot as victim, else the
    // one that damaged it within ai::AttackerAnswerWindowMs. No pick gate.
    Unit* SelfDefenceTarget();
    // The most recent live hostile damager inside the answer window, if any.
    Unit* RecentHostileDamager();
    bool WasRecentlyDamagedBy(Unit* unit);
    // Throttled `NoAnswer` bot_events row: a unit hit the bot and the named gate
    // refused the answer. Per bot and attacker at most one row per 10 s.
    void NoteNoAnswer(Unit* attacker, char const* gate);
    // 10-minute avoidance window after a player kill (matches the lethal-kind
    // 15-min/30-min shape, shorter because the killer is one named player).
    void SetAvoidPlayerKiller(std::string const& name) { avoidPlayerKiller_ = name; avoidPlayerKillerMs_ = WorldTimer::getMSTime(); }
    bool ShouldAvoidPlayerKiller(std::string const& name) const;
    void SetOwnerTradedItemIds(std::set<uint32> itemIds) { m_ownerTradedItemIds = std::move(itemIds); }
    std::set<uint32> TakeOwnerTradedItemIds()
    {
        std::set<uint32> out = std::move(m_ownerTradedItemIds);
        m_ownerTradedItemIds.clear();
        return out;
    }
    std::set<uint32> m_ownerTradedItemIds;
    // Open-world PvP kill/death notes from the unit-death hook: the killer
    // ignores the victim for WorldPvpKillIgnoreSeconds. Deaths feed the PvP
    // death counter.
    void NotePvpKill(Player* victim);
    void NotePvpDeath(Player* killer);
    // Open-world PvP seek: the level-gap decision per (bot, target) pair stays
    // stable for about two minutes (WorldPvpPolicy.h), keyed on the target's
    // low guid. Small bounded table: the proximity list it filters is bounded
    // too, and stale entries are dropped when a new one arrives.
    struct WorldPvpGapDecision { uint32 targetGuidLow = 0; uint32 decidedAtSec = 0; bool accept = false; };
    static constexpr uint32 kWorldPvpGapDecisions = 16;
    WorldPvpGapDecision worldPvpGapDecisions_[kWorldPvpGapDecisions] = {};
    bool WorldPvpGapAccepted(uint32 targetGuidLow, uint32 nowSec, bool& known) const;
    void WorldPvpNoteGapDecision(uint32 targetGuidLow, uint32 nowSec, bool accept);
    // Pursuit of a fleeing target: when it started (0 = none) and who. Given
    // up after WorldPvpPursuitSeconds or when the target leaves sight range.
    uint32 worldPvpPursuitGuidLow_ = 0;
    uint32 worldPvpPursuitStartMs_ = 0;
    // Last player killed and when: ignored for WorldPvpKillIgnoreSeconds (0 = none).
    uint32 worldPvpIgnoreGuidLow_ = 0;
    uint32 worldPvpIgnoreStartMs_ = 0;
    // When an autonomous ghost first found its revive point unsafe (0 = not),
    // and the ghost time of that corpse, so a later death starts clean.
    uint32 safeReviveUnsafeSinceMs_ = 0;
    time_t safeReviveCorpseGhostTime_ = 0;
    bool safeReviveNoSafePoint_ = false;
    // The spirit-healer graveyard chosen for the current death when the
    // ordinary pick sits in a hostile camp (SpiritHealerAction): the
    // world_safe_locs id to walk to (0 = keep the ordinary pick), the corpse
    // ghost time the choice belongs to, and whether the healer is skipped for
    // a corpse run instead.
    uint32 reviveGraveSafeLocId_ = 0;
    time_t reviveGraveDecidedGhostTime_ = 0;
    bool reviveGraveCorpseRun_ = false;
    // Yards rejected for this death: the ghost walked there and a live scan
    // found hostiles on the revive point (a pack that respawned during the
    // walk). They are skipped for the rest of this death only, so the list is
    // cleared when the corpse's ghost time changes - NOT by
    // ClearReviveGraveChoice, which the same death calls before re-deciding.
    std::vector<uint32> reviveGraveRejectedIds_;
    time_t reviveGraveRejectedGhostTime_ = 0;
    void ClearReviveGraveChoice()
    {
        reviveGraveSafeLocId_ = 0;
        reviveGraveDecidedGhostTime_ = 0;
        reviveGraveCorpseRun_ = false;
    }
    // Last seek-role roll (world-thread ms, 0 = never) and its next deadline
    // with jitter applied by RandomBotService.
    uint32 worldPvpSeekRollMs_ = 0;
    uint32 worldPvpSeekNextMs_ = 0;

    void SetActionDuration(const Action* action);
    void SetActionDuration(uint32 duration);

    // Human orders act now: drop the bot's own action clock instead of letting
    // a leftover delay (teleport grace, failed cast, blocked tick) stall the
    // command's next step. The pull commands need it - they force one tick
    // inline, but the pull itself continues on the bot's own ticks.
    void ClearActionClock() { ResetAIInternalUpdateDelay(); mealSleepSinceMs = 0; }
    // A meal (food/drink item or cheat meal) just put the AI to sleep for
    // durationMs: UpdateAI ends that sleep early when the bot is not seated on
    // a meal aura after the grace (policy/combat/MealSleepPolicy.h).
    void NoteMealSleep(uint32 durationMs);
    uint32 mealSleepSinceMs = 0;
    uint32 mealSleepUntilMs = 0;
    // Seated on a drink (true) or a food (false) aura.
    bool HasSeatedMeal(bool drink) const;

    const Action* GetLastExecutedAction(BotState state) const;
    // Trigger source of that engine's last successful action; pairs with GetLastExecutedAction (dashboard).
    std::string const& GetLastExecutedTrigger(BotState state) const;

    bool IsImmuneToSpell(uint32 spellId) const;

    bool IsInPve();
    bool IsInPvp();
    bool IsInRaid();

    void SetMoveToTransport(bool flag = true) { isMovingToTransport = flag; }
    bool GetMoveToTransport() { return isMovingToTransport; }

    void SetShouldLogOut(bool val = true) { shouldLogOut = val; }
    bool GetShouldLogOut() { return shouldLogOut; }

    PlayerTalentSpec GetTalentSpec();

        // Role handed out by the dungeon finder (LFT_ROLE_* bits: 1 tank,
        // 2 heal, 4 damage; 0 = none). Overrides the talent-derived combat
        // strategy in AiFactory, and survives ResetStrategies() - which is the
        // whole point, since that runs whenever the master changes, i.e. right
        // when the bot joins the player's group.
        void SetForcedRole(uint8 role)
        {
            if (m_forcedRole == role)
                return;
            m_forcedRole = role;
            ClearCachedItemUsage();
        }
        uint8 GetForcedRole() const { return m_forcedRole; }
        // Item usage is scored against the spec the gear passes read, so a
        // role or spec change must not leave the old verdicts cached for the
        // bags and the loot until they expire.
        void ClearCachedItemUsage()
        {
            if (aiObjectContext)
                aiObjectContext->ClearValues("item usage");
        }
        // Denied crowd-control kinds as CcPermissions bits. 0 allows everything; a side that never sets the mask keeps
        // today's behaviour exactly (the cast check below returns before reading any kind).
        void SetCcDeniedMask(uint32 mask) { m_ccDeniedMask = mask; }
        uint32 GetCcDeniedMask() const { return m_ccDeniedMask; }
        // PET-3: set when the player orders `pet autocast` on a pet taunt
        // (Growl/Torment); the autocast sweep then leaves taunts to them.
        void SetPetTauntAutocastOrdered() { m_petTauntAutocastOrdered = true; }
        bool IsPetTauntAutocastOrdered() const { return m_petTauntAutocastOrdered; }
    void UpdateTalentSpec(PlayerTalentSpec spec = PlayerTalentSpec::TALENT_SPEC_INVALID);

    bool CanEnterArea(const AreaTrigger* area);
    void Unmount();

    void QueuePacket(WorldPacket& pkt);

    float GetLevelFloat() const;

    void SetLastEvent(ai::Event& event) { lastEvent = event; }
    // The newest failed cast check made by CanCastSpell(uint32, Unit*, ...) when the caller asked for no result;
    // the engine clears it before judging an action and reads it for the remote commander's failure reason.
    SpellCastResult GetLastCastCheckFail() const { return lastCastCheckFail; }
    void ClearLastCastCheckFail() { lastCastCheckFail = SPELL_CAST_OK; }
    void NoteCastCheckFail(SpellCastResult result) { lastCastCheckFail = result; }
    ai::Event& GetLastEvent() { return lastEvent; }

#ifdef BUILD_ELUNA
    MaNGOS::unique_weak_ptr<PlayerbotAI> GetWeakPtr() const { return m_weakRef; }
    void SetWeakPtr(MaNGOS::unique_weak_ptr<PlayerbotAI> weakRef) { m_weakRef = std::move(weakRef); }
#endif

private:
    bool UpdateAIReaction(uint32 elapsed, bool minimal, bool isStunned);
    void UpdateFaceTarget(uint32 elapsed, bool minimal);
    void UpdateLeadTrail();
    void UpdateOwnerSteps();
    void UpdatePortalFollow(Player* master, Group* group);
    void UpdatePartyFlight(Player* master, Group* group);
public:
    bool PortalFollowActive() const { return !m_portalFollowGuid.IsEmpty(); }
    void StartPartyFlight();
    bool PartyFlightActive() const;
    // The player's way with his jumps and this bot's walk on it (FollowAction::FollowOwnerSteps drives it).
    OwnerStepsState& GetOwnerSteps() { return ownerSteps; }
    bool OwnerStepsWalking() const { return ownerSteps.walk.active; }
private:
    std::vector<FollowTrailPoint> leadTrail;
    OwnerStepsState ownerSteps;
    std::set<ObjectGuid> recoveringPets;

protected:
	Player* bot;
	Player* master;
	uint8 m_forcedRole = 0;
	uint32 m_ccDeniedMask = 0;
	bool m_petTauntAutocastOrdered = false;
	bool m_petAbandoned = false;
	time_t m_dungeonCatchUpAt = 0;
	// Mage-portal follow: the party portal the master just stepped through
	// (map it stands on), the tick the episode started, the last tick a
	// portal use packet went out or the walk to it was re-issued, and the
	// tick the other followers last stopped being in the way (the caster's
	// delay starts there). Empty guid: no episode.
	ObjectGuid m_portalFollowGuid;
	uint32 m_portalFollowMap = 0;
	uint32 m_portalFollowStartMs = 0;
	uint32 m_portalFollowUsedMs = 0;
	uint32 m_portalFollowScanMs = 0;
	uint32 m_portalFollowMoveMs = 0;
	uint32 m_portalFollowMageClearMs = 0;
	uint32 m_partyFlightStartMs = 0;
	uint32 m_partyFlightMoveMs = 0;
	// GUID-shadow of `master` so we can verify the pointer is still
	// alive each tick without dereferencing it. Set in SetMaster().
	// Used by RevalidateMasterPointer() at the top of UpdateAI.
	ObjectGuid masterGuid;
	uint32 accountId;
    AiObjectContext* aiObjectContext;
    Engine* currentEngine;
    ReactionEngine* reactionEngine;
    Engine* engines[(uint8)BotState::BOT_STATE_ALL];
    BotState currentState;
    ChatHelper chatHelper;
    std::queue<ChatCommandHolder> chatCommands;
    PacketHandlingHelper botOutgoingPacketHandlers;
    PacketHandlingHelper masterIncomingPacketHandlers;
    PacketHandlingHelper masterOutgoingPacketHandlers;
    CompositeChatFilter chatFilter;
    PlayerbotSecurity security;
    std::map<std::string, time_t> whispers;
    std::map<std::string, time_t> errorTells;
    std::pair<ChatMsg, time_t> currentChat;
    static std::set<std::string> unsecuredCommands;
    bool allowActive[MAX_ACTIVITY_TYPE];
    time_t allowActiveCheckTimer[MAX_ACTIVITY_TYPE];
    bool explicitActivityOverride = false;
    bool inCombat = false;
    bool isMoving = false;
    bool isWaiting = false;
    // #1296: the channel WaitForSpellCast put the AI to sleep for (0: no channel wait). The sleep is the channel's full
    // duration; once the channel slot is empty (the target died, the channel was broken or cancelled) the AI wakes.
    uint32 channelWaitSpellId = 0;
    // #1296 point 9 (StaleCombatMobPolicy.h): the creatures in combat with this bot that have no victim, since when
    // (getMSTime), and the countdown to the next look.
    std::unordered_map<ObjectGuid, uint32> staleCombatNoVictimSince;
    uint32 staleCombatCheckMs = 0;
    void UpdateStaleCombatMobs(uint32 elapsed);
    BotCheatMask cheatMask = BotCheatMask::none;
    WorldPosition jumpDestination;
    uint32 jumpTime;
    WorldPosition runOnAfterJump;
    uint8 jumpChainLeft = 0;
    bool fallAfterJump;
    // Last SpeedChange diagnostic row, in milliseconds (RaidBossDiagnostics).
    uint32 speedChangeAckLogMs = 0;
    // Scripted area triggers the bot stands in (issue #984, BotAreaTriggers.h).
    ai::BotAreaTriggerState areaTriggerState;
    uint32 areaTriggerCheckDelay = 0;
    // Counts UpdateAI calls: the per-tick caches (the boss tactics fight scan in BossTacticsActions.cpp) keep a value
    // for one update only.
    uint32 aiUpdateTick = 0;
    // Issue #84 (P2): bumped by HandleTeleportAck, consumed by engines.
    uint64_t transitionGeneration = 0;
    uint32 faceTargetUpdateDelay = 0;
    ai::HealerDiagnostics healerDiagnostics;
    // Phase 2 spatial-scan cadence (ms clock + grace windows).
    uint32 m_lastSpatialScanMs = 0;
    uint32 m_reviveGraceUntilMs = 0;
    uint32 m_teleportGraceUntilMs = 0;
    // Last ms clock InitAmmo ran from the per-tick ammo refill (#401): a
    // failed resync (bags full) retries at most once a minute, never busy-loops.
    uint32 m_lastAmmoResyncMs = 0;
    // Last ms clock the pool ration top-up ran; it walks the bags, so once per
    // 30 s per bot is plenty for a stack that is never eaten down.
    uint32 m_lastRationRefillMs = 0;
    // Last ms clock the auto-tools kit ensure ran; same bag-walking reason.
    uint32 m_lastAutoToolsKitMs = 0;
    // Last ms clock the guild public note was refreshed for skill changes;
    // the note rewrites at most every few minutes per bot.
    uint32 m_lastPublicNoteMs = 0;
    // Last-seen primary skill pair behind the note (PublicNotePolicy.h):
    // the tick recomputes the note only when a shown skill value changed.
    TortoiseBots::PublicNoteInputs m_lastPublicNote;
    bool m_publicNoteSkillsSeeded = false;
    // First tick (ms clock) the core reported alive while the engine was still DEAD;
    // 0 = not currently mismatched. Backs the 5 s alive-but-DEAD self-heal window.
    uint32 m_aliveWhileDeadSinceMs = 0;
    uint32 m_lastMana = 0;
    bool isPlayerFriend = false;
    bool isMovingToTransport = false;
    bool shouldLogOut = false;
    bool m_recordMessages = false;
    bool m_recordIncommingMessages = false;
    // Issue #846: the chat gate last published to PlayerbotAIStorage.
    bool m_chatGatePublished = false;
    bool m_chatGateIgnoreAll = false;
    bool m_chatGateOnlyOrders = false;
    // The successor white-damage stop the last read decided (per bot, so the 85-92 % band holds across ticks).
    ai::SuccessorWhiteLatch successorWhiteCap_;
    // The Cause Insanity reset-window hold the last read decided (per bot, so the 5-point resume band holds).
    ai::ThreatResetLatch threatResetCap_;
    time_t m_chatGatePublishedAt = 0;
    void PublishChatGate();
    std::vector<std::string> m_recordedMessages;
    ai::Event lastEvent;
    SpellCastResult lastCastCheckFail = SPELL_CAST_OK;
    LastKillerInfo lastKiller_;
    LastKillerInfo lastDamager_; // last non-self damager (UNITHOOK_ON_DAMAGE); fallback for a death with no killer
    // Self-defence damage memory (NoteDamager): the last few units that damaged
    // the bot, newest first by ring position. Fixed size - the damage hook runs
    // on every hit and must not allocate. A target is answered while its damage
    // age is within ai::AttackerAnswerWindowMs.
    struct RecentDamager
    {
        ObjectGuid guid;
        uint32 ms = 0;
    };
    static constexpr uint8 kRecentDamagerSlots = 4;
    RecentDamager recentDamagers_[kRecentDamagerSlots];
    uint8 recentDamagerNext_ = 0;
    void ClearRecentDamagers();
    // `NoAnswer` row throttle and the sustained-hit watchdog that writes it.
    ObjectGuid noAnswerLogGuid_;
    uint32 noAnswerLogMs_ = 0;
    ObjectGuid noAnswerSeenGuid_;
    uint32 noAnswerSeenMs_ = 0;
    uint32 lastSelfDefenceProbeMs_ = 0;
    // WorldTimer ms when the core combat flag was first seen with the engine
    // out of combat and nothing fighting the bot; 0 = not timing (see
    // StaleCombatFlagDropDue). DoNextAction ends the flag past the window.
    uint32 staleCombatSinceMs_ = 0;
    uint32 unfightableCombatSinceMs_ = 0;   // UnfightableCombatDropDue (CombatIdlePolicy.h)
    void UpdateSelfDefenceProbe();
    bool deathHandled_ = false; // this death was logged and counted; cleared when the bot is seen alive again
    ai::PullJoinWindow pullWindow_; // see StartPullWindow
    bool runHealOnly_ = false;      // see RunHealOnly
    bool runHoldActive_ = false;    // see RunHoldActive/LiftRunHold
    bool stayStopOnAdd_ = true;     // false while a sight pull's straggler hold writes "stay" (ChangeStrategyWithoutStayStop)
    enum class SightHoldState : uint8 { None, Installed, Owed };
    SightHoldState sightHold_ = SightHoldState::None;   // see SightHoldInstalled
    std::vector<std::string> sightHoldTaken_[2];        // the movement modes the hold took out of the reaction [0] and non-combat [1] engines
    float sightHoldX_ = 0.0f, sightHoldY_ = 0.0f, sightHoldZ_ = 0.0f;   // the hold's own anchor (no position entry: nothing saves it)
    uint32 sightHoldMap_ = 0;
    uint32 sightHoldOwedEpoch_ = 0;                     // sightHoldEdits_ when the hold turned Owed
    uint32 sightHoldEdits_ = 0;                         // movement edits of the non-combat or reaction engine (or all): they take an owed hold's debt
    uint32 movementEpoch_ = 0;                          // one more with every strategy edit that names a movement mode: see MovementEpoch
    bool sightHoldWriting_ = false;                     // the overlay's own engine writes: they are not an edit that yields the hold
    void StripSightHoldStay();
    void RestoreSightHoldModes(bool force = false);   // gives back what the hold took (force: unconditionally, ahead of an edit), then forgets it
    void ForgetSightHold();
    std::string pullReleaseReason_; // PullHoldExpiredTrigger's reason, logged by EndPullWindow
    // Pet stance the pull hold parked passive (PausePartyPullHold): the
    // stance from before the hold, restored by EndPullWindow on this same
    // bot - so a member that leaves the group, logs out or dies mid-hold
    // still gets its own pet back (the tank's pull-end loop only reaches
    // current members). kNoSavedStance = nothing saved. Saved only from a
    // non-passive stance, so a re-hold while passive keeps the original.
    static constexpr int kNoSavedStance = -1;
    int pullHoldPetStance_ = kNoSavedStance;
    // Pet and guardian stances a creature-charmed group member parked passive (UpdateCharmedAllyPetHold): the core's
    // PetAI would otherwise retaliate or keep swinging on the member for the ten seconds of the charm. Guid-keyed,
    // so a pet summoned during the hold is not handed another pet's stance, and only a non-passive stance is saved.
    bool charmHoldActive_ = false;
    ObjectGuid charmHoldPetGuid_;
    int charmHoldPetStance_ = kNoSavedStance;
    std::map<ObjectGuid, int> charmHoldGuardianStances_;
    // After a change to "wait for attack" in the engines of `type` by anyone
    // but the window itself: those copies are no longer the pull's, and the
    // hold is over once the combat engine has none left.
    void SyncPullWindow(BotState type);
public:
    // Park this bot's own pet passive for a pull hold, remembering the stance
    // to put back; restore it when the window ends. Member-owned: runs on the
    // member's own AI, so group-leave, logout and death paths (which all end
    // the window) restore the pet even when the tank's loop can't reach it.
    void ParkPetForPullHold();
    void RestorePullHoldPet();
    // Stand every pet and guardian of this bot down while a creature is charming a member of its group, and clear
    // the combat it may already have against that member; restore the stances once no such member is up. Runs every
    // update, before the engines: the core's PetAI target pick is not ours to refuse (see CharmedAllyParksPet).
    void UpdateCharmedAllyPetHold();
    // Stop ongoing melee, Auto Shot / wand repeats and disallowed casts aimed at a charmed/possessed group member
    // that this bot may no longer hit (below 30%, below 40% for non-sole-attackers, or non-auto-attacks below 40%).
    void UpdateCharmedAllyAttackHold();
    // Whether that hold is up now: while it is, the hold owns the stance, so nothing flips a parked pet back.
    bool IsCharmPetHoldActive() const { return charmHoldActive_; }
protected:

    // Evade probe (diagnostics only): samples the health and evade state of the creature
    // this bot is fighting, and logs the cases where the mob evades or regenerates faster
    // than the bot damages it. Writes bot_events.csv rows "EvadeProbe" / "EvadeProbeCounter";
    // sets no action, value or movement. Defined in BotDiagnostics.cpp, see there.
    botdiag::EvadeProbeState evadeProbe;
    void UpdateEvadeProbe();

    // "Cast" rows (AiPlayerbot.CastEvents): a count per spell for each window. NoteCastEvent runs after the core accepted
    // a cast, TickCastEvents closes a window for a bot that stopped casting. Defined in PlayerbotAISpells.cpp.
    ai::castevent::CastTally m_castTally;
    void NoteCastEvent(SpellInfo const* info, Unit* unitTarget);
    void TickCastEvents();
    void CloseCastEvents();
    uint32 CastEventWindow() const;
    void WriteCastRows(std::vector<ai::castevent::CastRow> const& rows);

    // Per-role GCD gap reaction metrics (AiPlayerbot.ReactionMetrics): tracks time from GCD/cast end to next accepted on-GCD cast.
    ai::reaction::BotGcdState m_reactionGcd;
    void NoteReactionMetricCast(SpellInfo const* info, int32 castOrChannelMs);
    void TickReactionMetrics();

public:
    enum class CampPhase : uint8
    {
        Idle = 0,
        MovingToSpot = 1,
        SettingUp = 2,
        WaitingTentCast = 3,
        MovingToFire = 4,
        WaitingFireCast = 5,
        MovingToSeat = 6,
        Camping = 7
    };

    struct CampSessionState
    {
        CampPhase phase = CampPhase::Idle;
        uint32 spotId = 0;
        uint32 mapId = 0;
        uint32 zoneId = 0;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float orientation = 0.0f;
        std::string spotName;
        uint32 startedMs = 0;
        uint32 moveStartedMs = 0;
        uint32 stayCapMs = 0;
        uint32 nextEmoteMs = 0;
        uint32 lastScanMs = 0;
        uint32 cooldownUntilMs = 0;
        uint32 lastGreetMs = 0;
        uint8 emoteStep = 0;
        bool isJoiner = false;
        float savedRestBonus = 0.0f;
        bool hasSavedRestBonus = false;
    };

    CampSessionState& GetCampState() { return m_campState; }
    CampSessionState const& GetCampState() const { return m_campState; }
    bool IsAutonomousCampEligible();
    void AbandonCamp(char const* reason = "abandoned");

protected:
    CampSessionState m_campState;

public:

    void RecordMessages(bool record, bool incomming = false) { m_recordMessages = record; m_recordIncommingMessages = incomming; if (!record) m_recordedMessages.clear(); }
    bool IsRecordingMessages() const { return m_recordMessages; }
    bool IsRecordingIncommingMessages() const { return m_recordIncommingMessages; }
    std::vector<std::string> GetRecordedMessages() { m_recordMessages = false; m_recordIncommingMessages= false; auto msgs = m_recordedMessages; m_recordedMessages.clear(); return msgs; }
    void ClearRecordedMessages() { m_recordedMessages.clear(); m_recordMessages = false; m_recordIncommingMessages = false;}

#ifdef BUILD_ELUNA
    MaNGOS::unique_weak_ptr<PlayerbotAI> m_weakRef;
#endif
};

template<typename T>
T* PlayerbotAI::GetStrategy(const std::string& name, BotState type)
{
    return  dynamic_cast<T*>(engines[(uint8)type]->GetStrategy(name));
}
