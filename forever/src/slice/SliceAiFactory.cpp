// Slice 1 (slice 2 additions: the priest, R3): the AiFactory of the slice build (FOREVER-SLICE1-SPEC section 4), compiled INSTEAD of ai/playerbot/AiFactory.cpp.
//
// ai/playerbot/AiFactory.cpp is 2,200 lines of per-class kits, config strings, hire / commander / world-PvP rules and
// the context augmenters of other modules. The slice has one warrior that follows its master, takes the master's target
// and fights with the under-30 arms kit, so this file defines only the members the slice's sources call (found with
// `grep AiFactory::` over forever/SLICE1.txt: PlayerbotAI.cpp, ChatHelper.cpp):
//
//   createAiObjectContext, createCombatEngine, createNonCombatEngine, createDeadEngine, createReactionEngine,
//   AddDefaultCombatStrategies, AddDefaultNonCombatStrategies, AddDefaultDeadStrategies, AddDefaultReactionStrategies,
//   GetPlayerSpecTab, GetPlayerSpecTabs, GetPlayerRoles(const Player*)
//
// Everything else the header declares stays undefined: a reference to it fails at link time, which is the point (R6).
//
// Defaults, from the spec: combat "arms", "dps assist", "close", "buff"; non-combat "arms", "dps assist", "follow";
// the reaction engine gets only the class strategy and the dead engine only "dead" (slice 4); the talent tab is 0 (arms) whatever the bot's talents.
// Slice 2 (FOREVER-SLICE2-SPEC section 3): a priest gets its own context (PriestAiObjectContext, compiled as it is) and, on tab 0
// (discipline: the slice never reads talents), combat "discipline", "offdps", "dps assist", "ranged", "cure", "buff", "cast time"; non-combat
// "discipline", "dps assist", "follow", "cure", "buff", "food", "loot", "default"; reaction "discipline". The full factory's "flee",
// "cc", "aoe" and "boost" are left out on purpose (the spec's list). The warrior's non-combat set gains "loot" and "default" (the
// money looting and its "loot response" event; live test observation k has both bots open their corpse), its combat set is unchanged. A strategy name the
// context does not know is skipped by the engine, and logged once by the guard (SliceMissingKeyGuard.h).
// Slice 3 (FOREVER-SLICE3-SPEC section 3, lead decisions D1/D2): the warrior has a ROLE, read from the forced role (`.tb role` sets the player-wide
// stored role and the bot's own; PlayerbotAI::ResetStrategies re-runs this file afterwards). tank (AiFactory.cpp:727, :1445, with "pull back"):
// combat "protection", "tank assist", "pull", "pull back", "close", "tank face", "buff", "cc", "aoe", "boost"; non-combat "protection", "tank assist", "follow", "buff",
// "food", "loot", "roll", "default", "boost". "buff" keeps Battle Shout on the party, applies a weapon stone outside combat, and its flag makes the spec's
// "buff protection pve" kit apply (the "protection/tank" + "buff" rule in WarriorActions.h). Any other
// warrior (dps): the arms kit as before plus "threat" (where KeepsPartyThreatBackoff says so) and non-combat "food". The priest gets "threat" the same
// way. An ungrouped pool warrior or rogue, or one with no real player master, also gets the generic "flee" in combat
// (AiPlayerbot.PoolMeleeHoldGround takes it back for the two melee classes), as the full factory grants it outside the
// class kits; the caster kits name "flee" themselves.
// Left out on purpose (spec): "behind", "should pull" (autonomous pulls), "chat".
// Slice 8 (FOREVER-SLICE-MAGE-ROGUE-SPEC sections 2 and 6, lead decisions D1-D5; forever/docs/SLICE8-H-NOTES.md): a mage and a rogue get their own contexts
// (MageAiObjectContext, RogueAiObjectContext, compiled as they are), the talent tab 1 the full factory gives them without talents (AiFactory.cpp:169-185: mage fire,
// rogue combat), a damage role, and these kits. Mage: combat "fire", "dps assist", "ranged", "cc", "buff", "boost" (+ "threat" where KeepsPartyThreatBackoff says so);
// non-combat "fire", "dps assist", "follow", "buff", "food", "default"; reaction "fire". Rogue: combat "combat", "dps assist", "close", "behind", "cc", "buff", "boost" (+ "threat");
// non-combat "combat", "dps assist", "follow", "buff", "food", "default"; reaction "combat". Left out on purpose (the spec's list): the full kits' "cure", "aoe" (both),
// the mage's "flee" and "loot" (the rogue gets the pool "flee" described above), and for the rogue "stealth", "poisons" (D4: stealth is measured by a toggle, poisons need level 20). The rogue KEEPS "cc" (G8 kit decision, M8 live test e): Kick and
// Kick on enemy healer live in RogueCcStrategy; its Sap rows need a real player master (D3: no Sap in this slice) and stay silent in a bot-led run.
// Slice 10 (FOREVER-SLICE10-HYBRIDS-SPEC sections 2 and 7, lead decisions D1-D6; forever/docs/SLICE10-H-NOTES.md): a druid, a paladin and a shaman get their own contexts
// (DruidAiObjectContext, PaladinAiObjectContext, ShamanAiObjectContext, compiled as they are), a talent tab read from the ORDERED role (the slice never reads talents:
// druid tank 1 feral / otherwise 2 restoration; paladin tank 1 protection / otherwise 0 holy; shaman 2 restoration), a healer role when none was ordered, and these kits
// (HybridKitOf below). Bear druid (forced role tank): combat "tank feral", "tank assist", "pull", "pull back", "close", "tank face", "cure", "buff"; non-combat "tank feral", "tank assist",
// "follow", "cure", "buff", "food", "default"; reaction "tank feral". Restoration druid: combat "restoration", "dps assist", "ranged", "cure", "buff", "cast time", "heal interrupt";
// non-combat "restoration", "dps assist", "follow", "cure", "buff", "food", "default"; reaction "restoration". Holy paladin: combat "holy", "dps assist", "ranged", "cure", "buff", "aura",
// "blessing", "cast time", "heal interrupt"; non-combat "holy", "dps assist", "follow", "cure", "buff", "food", "default", "aura", "blessing"; reaction "holy". Protection paladin:
// combat "protection", "tank assist", "pull", "pull back", "close", "tank face", "cure", "aura", "blessing", "buff"; non-combat "protection", "tank assist" + the same tail; reaction
// "protection". Restoration shaman: combat "restoration", "dps assist", "ranged", "cure", "totems", "buff", "cast time", "heal interrupt"; non-combat "restoration", "dps assist", "follow",
// "cure", "totems", "buff", "food", "default"; reaction "restoration". A tank kit (bear, protection) returns before the threat rule, as
// the warrior's does (a tank never backs off the threat it holds; the spec's lists name "threat" in the two tank kits, but KeepsPartyThreatBackoff is false for a tank, so the strategy was
// never added to the warrior's; the kits here follow the warrior's). The three healer kits get "threat" from KeepsPartyThreatBackoff as the priest does. Left out on purpose (the spec's
// list): the full kits' "aoe", "cc", "boost", "flee", "offheal"/"offdps", "stealth", "oom melee", the druid's under-level-10 "leveling" kit, every cat, balance, retribution,
// enhancement and elemental kit, and the Turtle shaman tank kit (a shaman ordered to tank keeps the restoration kit: `.tb role <shaman> tank` is not supported in this slice).
// Slice 11 (FOREVER-SLICE11-PETS-SPEC sections 2 and 10, lead decisions D1-D6; forever/docs/SLICE11-NOTES.md): a hunter and a warlock get their own contexts
// (HunterAiObjectContext, WarlockAiObjectContext, compiled as they are), a damage role, and these kits. Hunter on tab 1 (marksmanship, the tab the full factory's
// `else` gives it; the slice never reads talents): combat "marksmanship", "dps assist", "ranged", "aspect", "sting", "pet", "buff" (+ "threat" where
// KeepsPartyThreatBackoff says so); non-combat "marksmanship", "dps assist", "aspect", "pet", "buff", "follow", "food", "default"; reaction "marksmanship".
// Warlock on tab 0 (affliction): combat "affliction", "dps assist", "ranged", "pet", "curse", "buff" (+ "threat"); non-combat "affliction", "dps assist", "pet",
// "pet auto", "buff", "follow", "food", "default"; reaction "affliction". "pet auto" is the default demon choice (the strongest demon the warlock knows, the Imp at
// level 1); the manual "pet voidwalker" here would be read as a player order and would stand the spec pet rows down. Left out on purpose (the spec's list): the full
// kits' "cc" (Scare Beast, Freezing Trap through Feign Death, Fear), "aoe" (Multi-Shot, Rain of Fire), "boost", the warlock's "flee".
#include "playerbot/playerbot.h"
#include "host/TbUnitHelpers.h"
#include "host/TbBotSay.h"
#include "host/TbResistHelpers.h"
#include "playerbot/AiFactory.h"
#include "playerbot/SurvivePolicy.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/ReactionEngine.h"
#include "playerbot/strategy/warrior/WarriorAiObjectContext.h"
#include "playerbot/strategy/priest/PriestAiObjectContext.h"
#include "playerbot/strategy/mage/MageAiObjectContext.h"
#include "playerbot/strategy/rogue/RogueAiObjectContext.h"
#include "playerbot/strategy/druid/DruidAiObjectContext.h"
#include "playerbot/strategy/paladin/PaladinAiObjectContext.h"
#include "playerbot/strategy/shaman/ShamanAiObjectContext.h"
#include "playerbot/strategy/hunter/HunterAiObjectContext.h"
#include "playerbot/strategy/warlock/WarlockAiObjectContext.h"
#include "../../../runtime/PlayerbotAIStorage.h"
#include "../../../runtime/CommandedGroupQuery.h"
#include "../../../runtime/RemoteCommanderPolicy.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/MovementModePolicy.h"
#include "runtime/HireLifecycle.h"
#include "Group.h"
#include "LFG.h"
#include "DB2Stores.h"
#include "TraitMgr.h"
#include "TraitPacketsCommon.h"
#include "SliceLog.h"
#include <functional>
#include <map>
#include <unordered_map>
#include "SliceHybridPolicy.h"
#include "SliceSpecPolicy.h"
#include "playerbot/JumpPolicy.h"
#include "playerbot/strategy/generic/OffSpecPolicy.h"
#include "playerbot/policy/world/FreeKitPolicy.h"
#include "playerbot/policy/quest/QuestSharePolicy.h"
#include "playerbot/policy/combat/AutoCcPolicy.h"
#include "host/TbAutoCc.h"
#include "host/TbRaidConsumables.h"
#include "host/TbStrategyReapply.h"
#include "SliceMissingKeyGuard.h"

// Slice 10: the role policy (SliceHybridPolicy.h) names the core's classes by number so it stays core-free; these are the ids it means.
static_assert(unsigned(TortoiseBots::slice::hybrid::ClassWarrior) == unsigned(CLASS_WARRIOR), "SliceHybridPolicy.h: warrior id");
static_assert(unsigned(TortoiseBots::slice::hybrid::ClassPaladin) == unsigned(CLASS_PALADIN), "SliceHybridPolicy.h: paladin id");
static_assert(unsigned(TortoiseBots::slice::hybrid::ClassShaman) == unsigned(CLASS_SHAMAN), "SliceHybridPolicy.h: shaman id");
static_assert(unsigned(TortoiseBots::slice::hybrid::ClassDruid) == unsigned(CLASS_DRUID), "SliceHybridPolicy.h: druid id");
static_assert(uint8(TortoiseBots::slice::hybrid::RoleTank) == uint8(BOT_ROLE_TANK), "SliceHybridPolicy.h: tank role");
static_assert(uint8(TortoiseBots::slice::hybrid::RoleHealer) == uint8(BOT_ROLE_HEALER), "SliceHybridPolicy.h: healer role");
static_assert(uint8(TortoiseBots::slice::hybrid::RoleDps) == uint8(BOT_ROLE_DPS), "SliceHybridPolicy.h: dps role");
static_assert(unsigned(ai::ClassPaladin) == unsigned(CLASS_PALADIN), "OffSpecPolicy.h: paladin id");
static_assert(unsigned(ai::ClassPriest) == unsigned(CLASS_PRIEST), "OffSpecPolicy.h: priest id");
static_assert(unsigned(ai::ClassShaman) == unsigned(CLASS_SHAMAN), "OffSpecPolicy.h: shaman id");
static_assert(unsigned(ai::ClassDruid) == unsigned(CLASS_DRUID), "OffSpecPolicy.h: druid id");

namespace TortoiseBots
{
namespace autocc
{
void ApplyAutoCcDefault(Player* player, PlayerbotAI* ai)
{
    if (!player || !ai || !ai->GetAiObjectContext())
        return;
    Engine* const combatEngine = ai->GetEngineByState(BotState::BOT_STATE_COMBAT);
    if (!combatEngine)
        return;
    Group* const group = player->GetGroup();
    bool const raidContext = (player->GetMap() && player->GetMap()->IsRaid()) ||
        (group && group->isRaidGroup());
    bool const defaultEnabled = ai::autocc::AutoCcDefaultEnabled(ai->HasRealPlayerMaster(), group != nullptr, raidContext,
        TortoiseBots::BotCommands::IsInRunningDungeonRun(player), player->InBattleground());
    bool const hasAutoCc = combatEngine->HasStrategy("auto cc");
    bool const hasAutoCcOff = combatEngine->HasStrategy("auto cc off");
    switch (ai::autocc::DecideAutoCcDefault(defaultEnabled, hasAutoCc, hasAutoCcOff))
    {
        case ai::autocc::AutoCcDefaultDecision::Add:
            combatEngine->addStrategy("auto cc");
            break;
        case ai::autocc::AutoCcDefaultDecision::Remove:
            combatEngine->removeStrategy("auto cc");
            break;
        default:
            break;
    }
}
}
}

AiObjectContext* AiFactory::createAiObjectContext(Player* player, PlayerbotAI* ai)
{
    // The slice registers the warrior's, the priest's, the mage's, the rogue's, the druid's, the paladin's and the shaman's class strategies (SliceAiObjectContext.cpp + the
    // class context compiled as it is); another class would run on the warrior's kit, so say so once.
    if (player && player->GetClass() == CLASS_PRIEST)
        return new slice::GuardedContext<PriestAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_MAGE)
        return new slice::GuardedContext<MageAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_ROGUE)
        return new slice::GuardedContext<RogueAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_DRUID)
        return new slice::GuardedContext<DruidAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_PALADIN)
        return new slice::GuardedContext<PaladinAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_SHAMAN)
        return new slice::GuardedContext<ShamanAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_HUNTER)
        return new slice::GuardedContext<HunterAiObjectContext>(ai);
    if (player && player->GetClass() == CLASS_WARLOCK)
        return new slice::GuardedContext<WarlockAiObjectContext>(ai);

    static bool warned = false;
    if (player && player->GetClass() != CLASS_WARRIOR && !warned)
    {
        warned = true;
        slice::LogWarn("slice: " + player->GetName() + " is not a warrior, priest, mage, rogue, druid, paladin, shaman, hunter or warlock; the slice build gives every other bot the warrior context");
    }
    return new slice::GuardedContext<WarriorAiObjectContext>(ai);
}



namespace
{
std::unordered_map<int32, int> const& NodeTabMapForClass(uint8 classId)
{
    static std::map<uint8, std::unordered_map<int32, int>> cache;
    auto it = cache.find(classId);
    if (it != cache.end())
        return it->second;

    std::vector<TortoiseBots::slice::spec::TraitNodeLayout> layout;
    if (ChrSpecializationEntry const* spec = sDB2Manager.GetChrSpecializationByIndex(classId, 0))
    {
        WorldPackets::Traits::TraitConfig config;
        config.Type = TraitConfigType::Combat;
        config.ChrSpecializationID = spec->ID;
        for (TraitMgr::NodeEntryInfo const& e : TraitMgr::GetNodeEntriesForConfig(config))
        {
            if (TraitNodeEntry const* node = sTraitNodeStore.LookupEntry(e.TraitNodeID))
                layout.push_back({ e.TraitNodeID, node->PosX, node->PosY });
        }
    }
    return cache.emplace(classId, TortoiseBots::slice::spec::BuildNodeTabMap(layout)).first->second;
}
}

std::map<uint32, int32> AiFactory::GetPlayerSpecTabs(const Player* player)
{
    std::map<uint32, int32> tabs;
    for (uint32 i = 0; i < uint32(3); i++)
        tabs[i] = 0;
    if (!player)
        return tabs;

    int32 const activeConfigId = *player->m_activePlayerData->ActiveCombatTraitConfigID;
    if (!activeConfigId)
        return tabs;
    UF::TraitConfig const* config = player->GetTraitConfig(activeConfigId);
    if (!config)
        return tabs;

    std::unordered_map<int32, int> const& nodeTab = NodeTabMapForClass(player->GetClass());
    for (UF::TraitEntry const& entry : config->Entries)
    {
        if (entry.Rank <= 0)
            continue;
        auto it = nodeTab.find(entry.TraitNodeID);
        if (it != nodeTab.end() && it->second >= 0 && it->second < 3)
            tabs[uint32(it->second)] += entry.Rank;
    }
    return tabs;
}

namespace
{
// The role the bot was ordered to play (`.tb role`): the bot's own forced role, else the player-wide stored one (PlayerbotAI::IsTank reads the
// stored one first, PlayerbotAI.cpp:4339). 0 = none. PlayerbotAI::SetForcedRole stores 1 = tank, 2 = healer, anything else = damage.
uint8 OrderedRole(Player const* player, PlayerbotAI* const facade)
{
    if (!player)
        return 0;
    uint8 const stored = PlayerbotAIStorage::Instance().GetPlayerForcedRole(player->GetGUID());
    if (stored != static_cast<uint8>(BOT_ROLE_NONE))
        return stored;
    uint8 const own = facade ? facade->GetForcedRole() : 0;       // 1 = tank, 2 = healer, anything else = damage (PlayerbotAI.cpp:4263)
    return own == 0 ? 0 : (own == 1 ? static_cast<uint8>(BOT_ROLE_TANK) : (own == 2 ? static_cast<uint8>(BOT_ROLE_HEALER) : static_cast<uint8>(BOT_ROLE_DPS)));
}

uint8 OrderedRoleNoFacade(Player const* player)
{
    if (!player)
        return static_cast<uint8>(BOT_ROLE_NONE);
    uint8 ordered = PlayerbotAIStorage::Instance().GetPlayerForcedRole(player->GetGUID());
    if (ordered == static_cast<uint8>(BOT_ROLE_NONE))
        if (PlayerbotAI* botAi = PlayerbotAIStorage::Instance().GetAI(player->GetGUID()))
            ordered = botAi->GetForcedRole() == 1 ? static_cast<uint8>(BOT_ROLE_TANK) :
                      botAi->GetForcedRole() == 2 ? static_cast<uint8>(BOT_ROLE_HEALER) :
                      botAi->GetForcedRole() ? static_cast<uint8>(BOT_ROLE_DPS) : static_cast<uint8>(BOT_ROLE_NONE);
    return ordered;
}

bool HasTankSignal(Player const* player)
{
    if (!player)
        return false;
    switch (player->GetClass())
    {
        case CLASS_DRUID:
            return player->GetShapeshiftForm() == FORM_BEAR_FORM || player->GetShapeshiftForm() == FORM_DIRE_BEAR_FORM;
        case CLASS_PALADIN:
            return player->HasAura(25780);
        case CLASS_WARRIOR:
        {
            if (player->GetShapeshiftForm() == FORM_DEFENSIVE_STANCE)
                return true;
            // From the level Defensive Stance is learned the stance is the tank read; a shield alone is the starter's
            // (a shield an ordered tank role left behind must not hold the warrior a tank after the role is cleared).
            if (!TortoiseBots::slice::hybrid::WarriorShieldIsTankSignal(player->GetLevel()))
                return false;
            Item const* offhand = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
            ItemTemplate const* tpl = offhand ? offhand->GetTemplate() : nullptr;
            return tpl && tpl->GetClass() == ITEM_CLASS_ARMOR && tpl->GetSubClass() == ITEM_SUBCLASS_ARMOR_SHIELD;
        }
        default:
            return false;
    }
}

bool ClassCanHeal(uint8 classId)
{
    return classId == CLASS_PRIEST || classId == CLASS_SHAMAN || classId == CLASS_PALADIN || classId == CLASS_DRUID;
}

TortoiseBots::slice::hybrid::GroupMemberRoleInfo BuildMemberRoleInfo(Player const* player, uint8 forcedRole, Group const* group)
{
    TortoiseBots::slice::hybrid::GroupMemberRoleInfo info;
    info.guid = GuidKeyCompat(player->GetGUID());
    info.classId = unsigned(player->GetClass());
    info.forcedRole = forcedRole;
    if (group)
    {
        uint8 const lfg = group->GetLfgRoles(player->GetGUID());
        info.lfgTank = (lfg & lfg::PLAYER_ROLE_TANK) != 0;
        info.lfgHealer = (lfg & lfg::PLAYER_ROLE_HEALER) != 0;
        info.lfgDps = (lfg & lfg::PLAYER_ROLE_DAMAGE) != 0;
    }
    info.tankSignal = HasTankSignal(player);
    info.canHeal = ClassCanHeal(player->GetClass());
    info.defaultRole = TortoiseBots::slice::spec::DefaultSpecRole(unsigned(player->GetClass()), player->GetLevel(), AiFactory::GetPlayerSpecTab(player));
    // #1029 follow-up #5: the substitute tank's "talented tank" is the SPENT TALENTS alone. GetPlayerSpecTab reads a stored forced tab first,
    // so a protection pin on a retribution paladin passed the key-off check; the forced tab -1 asks PickSpecTab for the talents only.
    std::map<uint32, int32> const tabs = AiFactory::GetPlayerSpecTabs(player);
    info.talentTank = TortoiseBots::slice::spec::DefaultSpecRole(unsigned(player->GetClass()), player->GetLevel(),
        TortoiseBots::slice::spec::PickSpecTab(unsigned(player->GetClass()), player->GetLevel(), -1, tabs.at(0), tabs.at(1), tabs.at(2))) ==
        TortoiseBots::slice::hybrid::RoleTank;
    return info;
}

uint8 EffectiveRole(Player const* player, PlayerbotAI* const facade)
{
    if (!player)
        return static_cast<uint8>(BOT_ROLE_NONE);
    uint8 const ordered = facade ? OrderedRole(player, facade) : OrderedRoleNoFacade(player);
    if (ordered != static_cast<uint8>(BOT_ROLE_NONE))
        return ordered;

    Group* group = const_cast<Player*>(player)->GetGroup();
    TortoiseBots::slice::hybrid::GroupMemberRoleInfo const self = BuildMemberRoleInfo(player, ordered, group);
    std::vector<TortoiseBots::slice::hybrid::GroupMemberRoleInfo> members;
    if (group)
    {
        for (Player* member : LiveGroupMembers(group))
        {
            uint8 const mForced = member == player ? ordered : OrderedRoleNoFacade(member);
            members.push_back(BuildMemberRoleInfo(member, mForced, group));
        }
    }
    else
    {
        members.push_back(self);
    }
    return TortoiseBots::slice::hybrid::ResolveGroupRole(self, members, sPlayerbotAIConfig.substituteTank);
}

// A feral druid fights in Bear Form until it knows Cat Form (trained at 20): the cat kit has no action a druid
// without the form can take, so a level 10-19 feral druid chose nothing and stood in caster form trading
// punches (live 2026-12-05: 657 deaths against 1445 kills, two deaths in a row to an even-level Thistle Bear).
bool DruidFightsAsBear(Player const* player, PlayerbotAI* const facade)
{
    return EffectiveRole(player, facade) == static_cast<uint8>(BOT_ROLE_TANK) || !player->HasSpell(768);
}

int KitSpecTab(Player const* player, PlayerbotAI* const facade)
{
    if (!player)
        return 0;
    int8 const forced = PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(player->GetGUID());
    std::map<uint32, int32> const tabs = AiFactory::GetPlayerSpecTabs(player);
    uint8 const role = EffectiveRole(player, facade);
    // Only the bot's own role (its lasting role: a `.tb role` / `.bot role` order or a hire's) may disarm a forced tank spec. A role a
    // run, the dungeon finder or a group fill sets is held for a while (SetBotRole) and leaves the lasting role as it is, so a protection
    // tank demoted for one run keeps its protection kit: its talents and gear are the tank's (issue #1029). The gear resolver
    // (GetKitSpecTab) applies the same rule.
    uint8 const lasting = PlayerbotAIStorage::Instance().GetPlayerLastingRole(player->GetGUID());
    return TortoiseBots::slice::spec::ResolveKitSpecTab(
        unsigned(player->GetClass()),
        player->GetLevel(),
        forced,
        role,
        tabs.at(0),
        tabs.at(1),
        tabs.at(2),
        TortoiseBots::slice::hybrid::RoleIsOwnOrder(role, lasting));
}
}

int AiFactory::GetPlayerSpecTab(const Player* player)
{
    if (!player)
        return 0;
    int8 const forced = PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(player->GetGUID());
    std::map<uint32, int32> const tabs = GetPlayerSpecTabs(player);
    return TortoiseBots::slice::spec::PickSpecTab(
        unsigned(player->GetClass()),
        player->GetLevel(),
        forced,
        tabs.at(0),
        tabs.at(1),
        tabs.at(2));
}

bool AiFactory::BuildsBearKit(const Player* player, PlayerbotAI* const facade)
{
    return player && player->GetClass() == CLASS_DRUID && player->GetLevel() >= 10 && KitSpecTab(player, facade) == 1 &&
        DruidFightsAsBear(player, facade);
}

int AiFactory::GetKitSpecTab(const Player* player, PlayerbotAI* const facade)
{
    if (!player)
        return 0;
    int8 const forced = PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(player->GetGUID());
    std::map<uint32, int32> const tabs = GetPlayerSpecTabs(player);
    // Use explicit forced/ordered role only, not group-inferred tank signals (such as a starter shield on a low-level warrior).
    // A facade that belongs to another player must not lend its role (the loot roll reads every member's AI in turn).
    uint8 const ordered = facade && facade->GetBot() == player ? OrderedRole(player, facade) : OrderedRoleNoFacade(player);
    // The ordered role here also holds a temporary one (a run, the dungeon finder, a group fill), so the same rule as KitSpecTab: only the
    // bot's own lasting role disarms a forced tank tree, and the gear side then picks the spec the combat kit plays (issue #1029).
    uint8 const lasting = PlayerbotAIStorage::Instance().GetPlayerLastingRole(player->GetGUID());
    return TortoiseBots::slice::spec::ResolveKitSpecTab(
        unsigned(player->GetClass()),
        player->GetLevel(),
        forced,
        ordered,
        tabs.at(0),
        tabs.at(1),
        tabs.at(2),
        TortoiseBots::slice::hybrid::RoleIsOwnOrder(ordered, lasting));
}

int AiFactory::GetCombatKitSpecTab(const Player* player, PlayerbotAI* const facade)
{
    // The combat kit's own resolution (KitSpecTab: the group-inferred role counts). A facade that belongs to another player must not lend
    // its role (the loot roll reads every member's AI in turn), as in GetKitSpecTab.
    return KitSpecTab(player, facade && player && facade->GetBot() == player ? facade : nullptr);
}

// The full factory's text (AiFactory.cpp:633-642), compiled here because AiFactory.cpp is not in the slice: non-tank bots of a party with a real
// player master or of a commanded party back off the tank's threat. The full factory also calls BotCommands::NoteCommanderThreat (the commander's
// "this strategy came from the binding" mark, undone when the commander unbinds); the slice has no unbind, so the mark is not kept (NEEDS FROM
// host: none; SLICE3-P-NOTES.md section 6).
bool AiFactory::KeepsPartyThreatBackoff(Player* player, PlayerbotAI* const facade)
{
    if (!player || !facade || player->InBattleground())
        return false;
    bool const isTank = PlayerbotAI::IsTank(player);
    if (facade->HasRealPlayerMaster())
        return !isTank;
    bool const commanded = TortoiseBots::BotCommands::IsInCommandedGroup(player);
    bool const keeps = TortoiseBots::RemoteCommander::KeepsCommandedThreatBackoff(commanded, isTank);
    // N8: one line per bot per CHANGE of the answer (the kit is rebuilt on every `.tb role`, `.tb master` and `free`), not one per rebuild.
    static std::map<ObjectGuid, int> logged;
    int const state = (commanded ? 1 : 0) | (isTank ? 2 : 0);
    auto itr = logged.find(player->GetGUID());
    if (itr == logged.end() || itr->second != state)
    {
        logged[player->GetGUID()] = state;
        ai::slice::LogInfo(std::string("slice: threat back-off for ") + player->GetName() + ": commanded=" + (commanded ? "yes" : "no") + " tank=" + (isTank ? "yes" : "no"));
    }
    return keeps;
}

BotRoles AiFactory::GetPlayerRoles(const Player* player)
{
    if (!player)
        return BOT_ROLE_NONE;
    return static_cast<BotRoles>(EffectiveRole(player, nullptr));
}

// BG2 (spec D9): inside a battleground the engines get the PvP kit on top of the class kit. Both kit functions below return from inside
// their class switches, so the additions run from a scope guard when the function ends, after the class kit has been added, whichever
// return it takes. The class kits themselves are not touched.
namespace
{
class AtScopeExit
{
public:
    explicit AtScopeExit(std::function<void()> action) : m_action(std::move(action)) {}
    ~AtScopeExit() { m_action(); }
    AtScopeExit(AtScopeExit const&) = delete;
    AtScopeExit& operator=(AtScopeExit const&) = delete;

private:
    std::function<void()> m_action;
};

// "pvp" lets the bot take an enemy player as a target (its "enemy player near" trigger), "duel" never belongs in a battleground. A
// free bot drops the chase-away strategies of the open world; a bound bot (a human master) keeps its escort movement.
void ApplyBattlegroundCombatKit(Player* player, PlayerbotAI* const facade, Engine* combatEngine)
{
    if (!player || !combatEngine || !player->InBattleground())
        return;
    combatEngine->addStrategy("pvp");
    combatEngine->removeStrategy("duel");
    combatEngine->removeStrategy("flee");
    combatEngine->removeStrategy("cast time");
    combatEngine->removeStrategy("threat");
    if (!(facade && facade->HasRealPlayerMaster()))
        combatEngine->removeStrategy("follow");
}

// A feral cat prowls out of combat, before it picks the fight: an attack order enters the combat engine and starts
// the fight, so a Prowl row only in that engine loses the race to the mob's aggro. Out of combat the kit needs only
// the "stealth" marker: a free druid's non-combat spec strategy is the class's healer placeholder (FreeKitPolicy.h),
// not "dps feral". The bear kit gets nothing.
void ApplyDruidCatProwlKit(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine)
{
    if (!player || !nonCombatEngine || player->GetClass() != CLASS_DRUID)
        return;
    if (KitSpecTab(player, facade) != 1 || EffectiveRole(player, facade) == static_cast<uint8>(BOT_ROLE_TANK))
        return;
    nonCombatEngine->addStrategies("stealth", "stealth dps feral pve", NULL);
}

// "battleground" is the strategy PlayerbotAI::UpdateAIGroupMaster looks for in the non-combat engine of a bot inside a match (it resets the
// strategies on every tick without it). A free bot has no grind in a battleground.
void ApplyBattlegroundNonCombatKit(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine)
{
    if (!player || !nonCombatEngine || !player->InBattleground())
        return;
    nonCombatEngine->addStrategies("pvp", "battleground", NULL);
    if (!(facade && facade->HasRealPlayerMaster()))
    {
        nonCombatEngine->removeStrategy("grind");
        nonCombatEngine->removeStrategy("follow");
        nonCombatEngine->removeStrategy("wander");
    }
}

// The automatic hops of the class kit. The combat side is `chase jump` behind JumpChase for every bot, plus the
// `rpg jump` melee roll (only a free bot or an AI-driven player, a melee kit, and the master/battleground gate);
// the non-combat side is the `rpg jump` roll and `follow jump` outside a battleground behind JumpFollow. Both
// strategies only hold triggers or a marker: JumpAction and FollowActions still refuse automatic hops in dungeons
// and raids (JumpPolicy.h).
void ApplyJumpCombatKit(Player* player, PlayerbotAI* const facade, Engine* combatEngine)
{
    if (!player || !facade || !combatEngine)
        return;
    if (sPlayerbotAIConfig.jumpChase)
        combatEngine->addStrategy("chase jump");
    if (!(facade->IsRealPlayer() || sRandomBotFacade.IsFreeBot(player)) || !combatEngine->HasStrategy("close"))
        return;
    if (ai::JumpKitAllowed(facade->HasRealPlayerMaster(), player->InBattleground(),
                           sPlayerbotAIConfig.jumpWithPlayer, sPlayerbotAIConfig.jumpInBg) &&
        ai::JumpChancePasses(sPlayerbotAIConfig.jumpMeleeInCombatChance, frand(0.0f, 1.0f)))
        combatEngine->addStrategy("rpg jump");
}

void ApplyJumpNonCombatKit(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine)
{
    if (!player || !facade || !nonCombatEngine)
        return;
    if (ai::JumpKitAllowed(facade->HasRealPlayerMaster(), player->InBattleground(),
                           sPlayerbotAIConfig.jumpWithPlayer, sPlayerbotAIConfig.jumpInBg) &&
        ai::JumpChancePasses(sPlayerbotAIConfig.jumpNoCombatChance, frand(0.0f, 1.0f)))
        nonCombatEngine->addStrategy("rpg jump");
    if (!player->InBattleground() && sPlayerbotAIConfig.jumpFollow)
        nonCombatEngine->addStrategy("follow jump");
}

// #20 round 2: the resistance-gear rows, given only while the host's key is on (the swap refuses a key that is off, but
// these rows walk a bot's bags, so a realm that never turned the feature on does not get them). The kit is built at
// login and on every role/master change, which is when a bot picks the rows up.
void ApplyResistGearNonCombatKit(Player* player, Engine* nonCombatEngine)
{
    if (!player || !nonCombatEngine || !ResistGearEnabledCompat())
        return;
    nonCombatEngine->addStrategy("resist gear");
}

// The off-spec kit TB gives a hybrid beside its spec kit (AiPlayerbot.EnableOffSpecStrategies, on by default): a healer
// nukes when the group is stable (`offdps`), a damage spec throws an emergency heal (`offheal`). The spec-to-strategy
// rule is pure in OffSpecPolicy.h; this reads the kit tab and the tank role off the same sources the class kit did.
void AddDefaultOffSpecStrategy(Player* player, PlayerbotAI* const facade, Engine* combatEngine, int tab)
{
    bool const tank = EffectiveRole(player, facade) == static_cast<uint8>(BOT_ROLE_TANK);
    if (char const* const strategy = ai::DefaultOffSpecStrategy(player->GetClass(), tab, tank, sPlayerbotAIConfig.enableOffSpecStrategies))
        combatEngine->addStrategy(strategy);
}

// The four configured strategy lists (AiPlayerbot.CombatStrategies and its siblings) and the pool's four
// (RandomBot*Strategies), applied after the class and spec kit as TB does (AiFactory.cpp:1001, :1619, :1972, :2179).
// A free pool bot takes the pool list; every other bot takes the generic one. A bot whose kit a forced role or a
// real player's party built keeps it: the pool list is not applied, the same rule the timed rotation uses
// (runtime/StrategyReapplyPolicy.h).
bool UsesPoolStrategyList(Player* player, PlayerbotAI* const facade)
{
    if (!player || !sRandomBotFacade.IsFreeBot(player))
        return false;
    return !TortoiseBots::StrategyReapplyHoldsKit(TortoiseBots::StrategyReapplyInputsFor(player, facade));
}

void ChangeStrategyList(Engine* engine, std::string const& list)
{
    if (engine && !list.empty())
        engine->ChangeStrategy(list);
}

// "tank assist" and "dps assist" are siblings (Engine::addStrategy drops one for the other), so a list carrying
// "+dps assist" must not leave a tank picking targets like dps. "threat" is the party back-off: the shipped pool
// list carries "-threat", and a player's `.bot behavior <bot> threat off` must survive a re-apply, so only a
// back-off the bot already holds goes back.
void ChangeCombatStrategyList(Player* player, PlayerbotAI* const facade, Engine* engine, std::string const& list)
{
    if (!engine)
        return;
    bool const tankAssist = engine->HasStrategy("tank assist");
    bool const threat = engine->HasStrategy("threat") && AiFactory::KeepsPartyThreatBackoff(player, facade);
    ChangeStrategyList(engine, list);
    if (tankAssist && !engine->HasStrategy("tank assist") && engine->HasStrategy("dps assist"))
        engine->addStrategy("tank assist");
    if (threat && !engine->HasStrategy("threat"))
        engine->addStrategy("threat");
}

void ApplyConfiguredCombatStrategies(Player* player, PlayerbotAI* const facade, Engine* combatEngine)
{
    bool const pool = UsesPoolStrategyList(player, facade);
    ChangeCombatStrategyList(player, facade, combatEngine,
        pool ? sPlayerbotAIConfig.randomBotCombatStrategies : sPlayerbotAIConfig.combatStrategies);
}

void ApplyConfiguredNonCombatStrategies(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine)
{
    bool const pool = UsesPoolStrategyList(player, facade);
    ChangeStrategyList(nonCombatEngine,
        pool ? sPlayerbotAIConfig.randomBotNonCombatStrategies : sPlayerbotAIConfig.nonCombatStrategies);
}

void ApplyConfiguredDeadStrategies(Player* player, PlayerbotAI* const facade, Engine* deadEngine)
{
    bool const pool = UsesPoolStrategyList(player, facade);
    ChangeStrategyList(deadEngine, pool ? sPlayerbotAIConfig.randomBotDeadStrategies : sPlayerbotAIConfig.deadStrategies);
}

void ApplyConfiguredReactionStrategies(Player* player, PlayerbotAI* const facade, Engine* reactionEngine)
{
    bool const pool = UsesPoolStrategyList(player, facade);
    ChangeStrategyList(reactionEngine, pool ? sPlayerbotAIConfig.randomBotReactStrategies : sPlayerbotAIConfig.reactStrategies);
}
} // namespace

void AiFactory::AddDefaultCombatStrategies(Player* player, PlayerbotAI* const facade, Engine* combatEngine)
{
    AtScopeExit const battlegroundKit([&] { ApplyBattlegroundCombatKit(player, facade, combatEngine); });
    // A scope guard so the tank kits' early returns still pick up the jump rows, as the full factory's shared tail does.
    AtScopeExit const jumpKit([&] { ApplyJumpCombatKit(player, facade, combatEngine); });
    AtScopeExit const configuredKit([&] { ApplyConfiguredCombatStrategies(player, facade, combatEngine); });
    // Default auto CC for a bot owned by a real player in a party (open world
    // and 5-man dungeons); raids, battlegrounds and a guided run keep their
    // own crowd-control rules. The snapshot replay and master/group changes
    // call the same rule, so an explicit off (the "auto cc off" marker) wins.
    AtScopeExit const autoCcKit([&] { TortoiseBots::autocc::ApplyAutoCcDefault(player, facade); });
    if (!player)
        return;
    // TBF #335: the generic say rows are a player's opt-in (TortoiseBots.Chat.Say, off by default); the action checks
    // the same key again, so a strategy edit (or the hunter ammo rows) cannot turn the lines on while the key is off.
    if (tbhost::botsay::Enabled())
        combatEngine->addStrategy("say");
    combatEngine->addStrategy("dungeon");
    combatEngine->addStrategy("racials");
    // The answer to a text emote aimed at the bot works in combat too (the emote strategy's combat half is only the two
    // receive rows; the ambient emote, talk and suggestion rows stay non-combat).
    combatEngine->addStrategy("emote");
    // TB gives every bot `pvp` (AiFactory.cpp:664-671). Outside a battleground its `enemy player near` row only sees
    // players already attacking the bot unless it holds the world-PvP seek role (EnemyPlayersValue.cpp).
    combatEngine->addStrategy("pvp");
    // A duel is fought in the combat state, so the combat engine needs the duel strategy too: TB adds it to the
    // combat kit of every bot outside a battleground (AiFactory.cpp:664-671).
    if (!player->InBattleground())
        combatEngine->addStrategy("duel");
    // A pool warrior or rogue breaks off a losing fight: ungrouped, or with no real player master,
    // it answers to itself or its own bot party. AiPlayerbot.PoolMeleeHoldGround (off) keeps the
    // rage/energy classes fighting instead; the caster kits name "flee" themselves.
    bool const meleeClass = player->GetClass() == CLASS_WARRIOR || player->GetClass() == CLASS_ROGUE;
    if (meleeClass && ai::ShouldGrantPoolMeleeFlee(!player->GetGroup(), facade->HasRealPlayerMaster(),
            sPlayerbotAIConfig.poolMeleeHoldGround))
        combatEngine->addStrategy("flee");
    int const tab = KitSpecTab(player, facade);

    switch (player->GetClass())
    {
        case CLASS_PRIEST:
        {
            if (tab == 2)
            {
                combatEngine->addStrategies("shadow", "dps assist", "ranged", "flee", "cure", "buff", "cast time", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else
            {
                combatEngine->addStrategies(tab == 1 ? "holy" : "discipline", "dps assist", "ranged", "flee", "cure", "buff", "cast time", "heal interrupt", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            break;
        }
        case CLASS_DRUID:
        {
            if (player->GetLevel() < 10)
            {
                combatEngine->addStrategies("leveling", "dps assist", "cure", "cc", "aoe", "boost", NULL);
                break;
            }
            if (tab == 1)
            {
                if (DruidFightsAsBear(player, facade))
                {
                    combatEngine->addStrategies("tank feral", "tank assist", "pull", "pull back", "close", "tank face", "cure", "buff", "cc", "aoe", "boost", NULL);
                    return;
                }
                // Prowl opener: "stealth dps feral pve" is one of the class update action's derived kits
                // (DruidActions.h), and it is armed here directly as well. The update action runs off the "in pve"
                // trigger, which is checked once per 5 s (GenericTriggers.h): a cat that reached its mob in that
                // window had no Prowl row at all and simply walked into the fight. The "stealth" placeholder stays
                // because that update action requires it to keep the derived kit.
                combatEngine->addStrategies("dps feral", "dps assist", "close", "behind", "stealth", "stealth dps feral pve", "cure", "buff", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else if (tab == 0)
            {
                combatEngine->addStrategies("balance", "dps assist", "ranged", "flee", "oom melee", "cure", "buff", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else
            {
                combatEngine->addStrategies("restoration", "dps assist", "ranged", "flee", "cure", "buff", "cast time", "heal interrupt", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            break;
        }
        case CLASS_PALADIN:
        {
            if (tab == 1)
            {
                combatEngine->addStrategies("protection", "tank assist", "pull", "pull back", "close", "tank face", "cure", "aura", "blessing", "buff protection pve", "cc", "aoe", "boost", NULL);
                return;
            }
            if (tab == 2)
            {
                combatEngine->addStrategies("retribution", "dps assist", "close", "behind", "cure", "buff", "aura", "blessing", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else
            {
                combatEngine->addStrategies("holy", "dps assist", "ranged", "flee", "cure", "buff", "aura", "blessing", "cast time", "heal interrupt", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            break;
        }
        case CLASS_SHAMAN:
        {
            if (tab == 0)
            {
                combatEngine->addStrategies("elemental", "dps assist", "ranged", "flee", "cure", "totems", "buff", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else if (tab == 1)
            {
                combatEngine->addStrategies("enhancement", "dps assist", "close", "behind", "cure", "totems", "buff", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            else
            {
                combatEngine->addStrategies("restoration", "dps assist", "ranged", "flee", "cure", "totems", "buff", "cast time", "heal interrupt", "cc", "aoe", "boost", NULL);
                AddDefaultOffSpecStrategy(player, facade, combatEngine, tab);
            }
            break;
        }
        case CLASS_MAGE:
            combatEngine->addStrategies(tab == 0 ? "arcane" : (tab == 2 ? "frost" : "fire"), "dps assist", "ranged", "flee", "cc", "buff", "boost", "aoe", "cure", NULL);
            break;
        case CLASS_ROGUE:
            combatEngine->addStrategies(tab == 0 ? "assassination" : (tab == 2 ? "subtlety" : "combat"), "dps assist", "close", "behind", "cc", "buff", "boost", "aoe", "stealth", "poisons", NULL);
            break;
        case CLASS_HUNTER:
            combatEngine->addStrategies(tab == 0 ? "beast mastery" : (tab == 2 ? "survival" : "marksmanship"), "dps assist", "ranged", "flee", "aspect", "sting", "pet", "buff", "cc", "aoe", "boost", NULL);
            break;
        case CLASS_WARLOCK:
            combatEngine->addStrategies(tab == 1 ? "demonology" : (tab == 2 ? "destruction" : "affliction"), "dps assist", "ranged", "flee", "pet", "curse", "buff", "cc", "aoe", "boost", NULL);
            break;
        case CLASS_WARRIOR:
        default:
        {
            if (tab == 2)
            {
                combatEngine->addStrategies("protection", "tank assist", "pull", "pull back", "close", "tank face", "buff", "cc", "aoe", "boost", NULL);
                return;
            }
            combatEngine->addStrategies(tab == 1 ? "fury" : "arms", "dps assist", "close", "behind", "buff", "cc", "aoe", "boost", NULL);
            break;
        }
    }

    // Applied after the class kit, as AiFactory.cpp:1009 does.
    if (KeepsPartyThreatBackoff(player, facade) && !combatEngine->HasStrategy("threat"))
        combatEngine->addStrategy("threat");
}

// W1 (spec D4): a free bot's non-combat kit is its class kit (AddClassNonCombatKit below) plus the world kit from the pure
// policy (policy/world/FreeKitPolicy.h; forever/tools/test_free_kit_policy.cpp). No follow, no wander, no rpg, quests or vendors;
// the group and guild social strategies are in the kit, and travel is the one world move a free bot makes.
static_assert(TortoiseBots::world::ClassWarrior == CLASS_WARRIOR, "FreeKitPolicy.h: warrior id");
static_assert(TortoiseBots::world::ClassPaladin == CLASS_PALADIN, "FreeKitPolicy.h: paladin id");
static_assert(TortoiseBots::world::ClassHunter == CLASS_HUNTER, "FreeKitPolicy.h: hunter id");
static_assert(TortoiseBots::world::ClassRogue == CLASS_ROGUE, "FreeKitPolicy.h: rogue id");
static_assert(TortoiseBots::world::ClassPriest == CLASS_PRIEST, "FreeKitPolicy.h: priest id");
static_assert(TortoiseBots::world::ClassShaman == CLASS_SHAMAN, "FreeKitPolicy.h: shaman id");
static_assert(TortoiseBots::world::ClassMage == CLASS_MAGE, "FreeKitPolicy.h: mage id");
static_assert(TortoiseBots::world::ClassWarlock == CLASS_WARLOCK, "FreeKitPolicy.h: warlock id");
static_assert(TortoiseBots::world::ClassDruid == CLASS_DRUID, "FreeKitPolicy.h: druid id");

// The class's own non-combat kit on its talent tab: the spec strategy and the class extras (pet, pet auto, aspect,
// poisons, stealth, aura, blessing, totems), shared by every bot. A free pool bot used to get a fixed per-class spec
// and none of the extras, so a warlock never summoned a demon again after its first death (live 2026-12-05: no warlock
// of the 93 in the pool held "pet" out of combat, 5 of 7 sampled fought without one) and a hunter never revived its pet.
void AddClassNonCombatKit(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine, int tab, char const* followMode)
{
    // A free bot follows nobody: its slot in each list repeats "default", which the kit already holds.
    char const* const followStrategy = followMode ? followMode : "default";
    switch (player->GetClass())
    {
        case CLASS_PRIEST:
            nonCombatEngine->addStrategies(tab == 2 ? "shadow" : (tab == 1 ? "holy" : "discipline"), "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "boost", NULL);
            return;
        case CLASS_DRUID:
        {
            if (player->GetLevel() < 10)
            {
                nonCombatEngine->addStrategies("leveling", "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "boost", NULL);
                return;
            }
            if (tab == 1)
            {
                bool const tank = DruidFightsAsBear(player, facade);
                nonCombatEngine->addStrategies(tank ? "tank feral" : "dps feral", tank ? "tank assist" : "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "boost", "aoe", "cc", NULL);
                ApplyDruidCatProwlKit(player, facade, nonCombatEngine);
                return;
            }
            nonCombatEngine->addStrategies(tab == 0 ? "balance" : "restoration", "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "boost", "aoe", "cc", NULL);
            return;
        }
        case CLASS_PALADIN:
        {
            if (tab == 1)
                nonCombatEngine->addStrategies("protection", "tank assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "aura", "blessing", "buff protection pve", "boost", NULL);
            else
                nonCombatEngine->addStrategies(tab == 2 ? "retribution" : "holy", "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "aura", "blessing", "boost", NULL);
            return;
        }
        case CLASS_SHAMAN:
            nonCombatEngine->addStrategies(tab == 0 ? "elemental" : (tab == 1 ? "enhancement" : "restoration"), "dps assist", followStrategy, "cure", "totems", "buff", "food", "loot", "roll", "default", "boost", "aoe", NULL);
            return;
        case CLASS_MAGE:
            nonCombatEngine->addStrategies(tab == 0 ? "arcane" : (tab == 2 ? "frost" : "fire"), "dps assist", followStrategy, "cure", "buff", "food", "loot", "roll", "default", "boost", NULL);
            return;
        case CLASS_ROGUE:
            nonCombatEngine->addStrategies(tab == 0 ? "assassination" : (tab == 2 ? "subtlety" : "combat"), "dps assist", followStrategy, "buff", "food", "loot", "roll", "default", "boost", "stealth", "poisons", NULL);
            return;
        case CLASS_HUNTER:
            nonCombatEngine->addStrategies(tab == 0 ? "beast mastery" : (tab == 2 ? "survival" : "marksmanship"), "dps assist", "aspect", "pet", "buff", followStrategy, "food", "loot", "roll", "default", "boost", "cc", "aoe", NULL);
            return;
        case CLASS_WARLOCK:
            nonCombatEngine->addStrategies(tab == 1 ? "demonology" : (tab == 2 ? "destruction" : "affliction"), "dps assist", "pet", "pet auto", "buff", followStrategy, "food", "loot", "roll", "default", "boost", NULL);
            return;
        case CLASS_WARRIOR:
        default:
        {
            if (tab == 2)
                nonCombatEngine->addStrategies("protection", "tank assist", followStrategy, "buff", "food", "loot", "roll", "default", "boost", NULL);
            else
                nonCombatEngine->addStrategies(tab == 1 ? "fury" : "arms", "dps assist", followStrategy, "food", "loot", "roll", "default", "boost", NULL);
            return;
        }
    }
}

void AiFactory::AddDefaultNonCombatStrategies(Player* player, PlayerbotAI* const facade, Engine* nonCombatEngine)
{
    AtScopeExit const battlegroundKit([&] { ApplyBattlegroundNonCombatKit(player, facade, nonCombatEngine); });
    // The jump rows sit in the full factory's shared tail; a scope guard gives them the same reach past the free-bot
    // branch's return and every class kit.
    AtScopeExit const jumpKit([&] { ApplyJumpNonCombatKit(player, facade, nonCombatEngine); });
    nonCombatEngine->addStrategy("dungeon");
    // #22 round 2: the raid-consumables row, only when an operator turned the key on (TortoiseBots.RaidConsumables 1 or 2).
    // A scope guard, so it lands after whichever class kit the switches below return with. The trigger gates everything else
    // (mode, map, group with a real player, alive, out of combat, due category, once per 3 s), so adding the strategy to every
    // bot costs one cheap check per three seconds and does nothing while the key is 0.
    AtScopeExit const raidConsumablesKit([&] {
        if (nonCombatEngine && TortoiseBots::raidcons::Enabled())
            nonCombatEngine->addStrategy("raid consumables");
    });
    AtScopeExit const resistGearKit([&] { ApplyResistGearNonCombatKit(player, nonCombatEngine); });
    AtScopeExit const configuredKit([&] { ApplyConfiguredNonCombatStrategies(player, facade, nonCombatEngine); });
    // Configured world buffs: with no AiPlayerbot.WorldBuff line the strategy's
    // trigger sees an empty list, so the only cost is one check every five seconds.
    AtScopeExit const worldBuffKit([&] {
        if (nonCombatEngine)
            nonCombatEngine->addStrategy("wbuff");
    });
    if (nonCombatEngine)
    {
        nonCombatEngine->addStrategy("maintenance");
        nonCombatEngine->addStrategy("racials");
        // The mount toggle: without it CheckMountStateAction::isUseful refuses every
        // unmounted bot, so a bot that owns a mount would never ride it.
        nonCombatEngine->addStrategy("mount");
        // Steps a bot off a real player it overlaps; the trigger reads nothing else and stays quiet otherwise.
        nonCombatEngine->addStrategy("collision");
        // TB gives every bot outside a battleground the duel strategy (AiFactory.cpp:1489-1495): its rows answer the
        // challenge and take the duel's own opponent as the target, for a free bot and a hired one alike.
        if (player && !player->InBattleground())
            nonCombatEngine->addStrategy("duel");
    }
    // The core refuses every later share to a bot as busy until it answers the pending one.
    if (player && nonCombatEngine && ai::KitAnswersQuestShares(sRandomBotFacade.IsFreeBot(player), facade->HasRealPlayerMaster()))
        nonCombatEngine->addStrategy("answer quest share");
    // A free bot plays the world on its own: grind targets, food, loot, rolls, the class spec and the engine's default handler.
    if (player && sRandomBotFacade.IsFreeBot(player) && !facade->HasRealPlayerMaster())
    {
        AddClassNonCombatKit(player, facade, nonCombatEngine, KitSpecTab(player, facade), nullptr);
        for (char const* const* kit = TortoiseBots::world::FreeWorldKit(); *kit; ++kit)
            nonCombatEngine->addStrategy(*kit);
        // Questing is the owner's config: with AiPlayerbot.AutoDoQuests off a free bot only grinds and travels, exactly
        // as the full build gates its rpg strategy. `rpg craft` carries the town role-play rows (a random buff cast and
        // a craft at a bench); the full build's default random-bot list carries "+rpg craft" too.
        if (sPlayerbotAIConfig.autoDoQuests)
        {
            nonCombatEngine->addStrategy("rpg");
            nonCombatEngine->addStrategy("rpg craft");
        }
        ApplyDruidCatProwlKit(player, facade, nonCombatEngine);
        return;
    }
    if (!player)
        return;
    // Commanded bots greet a real player; a free bot gets the strategy from its own kit, and GreetAction gates pool-like
    // bots behind AiPlayerbot.RandomBotGreet.
    nonCombatEngine->addStrategy("emote");
    // The full factory gives every bot outside a battleground the node sweep too (AiFactory.cpp:1492-1497), on top of the
    // class kit's own "loot" rows: a herb or ore node the party passes goes on the loot list. TortoiseBots.World.Professions
    // gates the row, not the kit.
    nonCombatEngine->addStrategy("gather");
    int const tab = KitSpecTab(player, facade);
    // A real player's companion and a hire stay close; every other bot drifts
    // around its master while the owner leaves the key on, and a battleground
    // keeps plain follow (its guard then strips it from a bot nobody plays).
    char const* const followStrategy =
        ai::DefaultFollowIsWander(facade->HasRealPlayerMaster(),
                                  TortoiseBots::HireLifecycle::Instance().IsHired(player->GetGUID()),
                                  player->InBattleground(),
                                  sPlayerbotAIConfig.useWanderAsDefaultFollowStrategy)
            ? "wander" : "follow";

    AddClassNonCombatKit(player, facade, nonCombatEngine, tab, followStrategy);
}

void AiFactory::AddDefaultDeadStrategies(Player* player, PlayerbotAI* const facade, Engine* deadEngine)
{
    AtScopeExit const configuredKit([&] { ApplyConfiguredDeadStrategies(player, facade, deadEngine); });
    // Slice 4 (FOREVER-SLICE4-SPEC section 2): the dead engine runs "dead" only (the full factory adds "dead stay default follow group",
    // AiFactory.cpp:1776; the stay, follow and group parts are the corpse run, which is out of the slice). "dead" fires `auto release`
    // (the dungeon-crew rule: runtime/RunReleaseHold.h); `accept resurrect` is called by the host when the core's resurrection request arrives
    // (the `resurrect request` trigger is not registered: spec section 2); every other trigger of DeadStrategy.cpp names a key the slice
    // does not register on purpose (repop, self resurrect, spirit healer, find corpse, revive from corpse, corpse near, falling far, move
    // long stuck, resurrect request, bg reset objective force, the `val` triggers): the engine skips them, each is logged once as
    // `slice: missing ...`, and each is a thing the bot then does LESS (forever/docs/SLICE4-P-NOTES.md section 4).
    deadEngine->addStrategy("dead");
}

void AiFactory::AddDefaultReactionStrategies(Player* player, PlayerbotAI* const facade, ReactionEngine* reactionEngine)
{
    AtScopeExit const configuredKit([&] { ApplyConfiguredReactionStrategies(player, facade, reactionEngine); });
    // The class strategy's reaction triggers are the
    // ones that move the bot between the engines ("combat start" -> "set combat state", "combat end" -> "set non combat state",
    // "death" -> "set dead state": ClassStrategy::InitReactionTriggers), exactly as the full factory adds it (AiFactory.cpp:2085,
    // a warrior on the arms tab). Without it the bot entered the combat engine (AttackAction calls OnCombatStarted itself) and
    // never left it (R8 observation d).
    // The tank's spec strategy, as AiFactory.cpp:2085 (a warrior on the protection tab).
    // Slice 8: the mage's "fire" and the rogue's "combat" (AiFactory.cpp:2015-2060, tab 1).
    // Slice 10: the bear's "tank feral", the restoration druid's and shaman's "restoration", the paladin's "holy" or "protection" (AiFactory.cpp:1990-2125).
    // Slice 11: the hunter's "marksmanship" and the warlock's "affliction" (AiFactory.cpp:2034-2060 and :2138-2152, tab 1 and tab 0).
    // S1-R2: the chat strategy runs beside the class kit on every class (the full factory's reaction set, AiFactory.cpp:1988, with "react",
    // "avoid aoe" and "potions"). Its triggers are the commands a player whispers or says in party chat
    // (ChatCommandHandlerStrategy.cpp, chat/PlayerbotAI::HandleCommands); the command the host queued reaches it at the next reaction pass.
    reactionEngine->addStrategy("chat");
    reactionEngine->addStrategies("react", "avoid aoe", "potions", NULL);
    if (!player)
        return;
    int const tab = KitSpecTab(player, facade);
    char const* spec = "arms";
    switch (player->GetClass())
    {
        case CLASS_PRIEST:  spec = tab == 2 ? "shadow" : (tab == 1 ? "holy" : "discipline"); break;
        case CLASS_MAGE:    spec = tab == 0 ? "arcane" : (tab == 2 ? "frost" : "fire"); break;
        case CLASS_ROGUE:   spec = tab == 0 ? "assassination" : (tab == 2 ? "subtlety" : "combat"); break;
        case CLASS_HUNTER:  spec = tab == 0 ? "beast mastery" : (tab == 2 ? "survival" : "marksmanship"); break;
        case CLASS_WARLOCK: spec = tab == 1 ? "demonology" : (tab == 2 ? "destruction" : "affliction"); break;
        case CLASS_PALADIN: spec = tab == 1 ? "protection" : (tab == 2 ? "retribution" : "holy"); break;
        case CLASS_SHAMAN:  spec = tab == 0 ? "elemental" : (tab == 1 ? "enhancement" : "restoration"); break;
        case CLASS_DRUID:
            if (player->GetLevel() < 10)
                spec = "leveling";
            else if (tab == 1)
                spec = DruidFightsAsBear(player, facade) ? "tank feral" : "dps feral";
            else
                spec = tab == 0 ? "balance" : "restoration";
            break;
        case CLASS_WARRIOR:
        default:
            spec = tab == 2 ? "protection" : (tab == 1 ? "fury" : "arms");
            break;
    }
    reactionEngine->addStrategy(spec);
}

void AiFactory::ReapplyPoolStrategies(Player* player, PlayerbotAI* const facade)
{
    if (!player || !facade)
        return;
    ChangeCombatStrategyList(player, facade, facade->GetEngineByState(BotState::BOT_STATE_COMBAT),
        sPlayerbotAIConfig.randomBotCombatStrategies);
    ChangeStrategyList(facade->GetEngineByState(BotState::BOT_STATE_NON_COMBAT), sPlayerbotAIConfig.randomBotNonCombatStrategies);
    ChangeStrategyList(facade->GetEngineByState(BotState::BOT_STATE_DEAD), sPlayerbotAIConfig.randomBotDeadStrategies);
    ChangeStrategyList(facade->GetEngineByState(BotState::BOT_STATE_REACTION), sPlayerbotAIConfig.randomBotReactStrategies);
}

Engine* AiFactory::createCombatEngine(Player* player, PlayerbotAI* const facade, AiObjectContext* AiObjectContext)
{
    Engine* engine = new Engine(facade, AiObjectContext, BotState::BOT_STATE_COMBAT);
    facade->SetEngine(BotState::BOT_STATE_COMBAT, engine);
    AddDefaultCombatStrategies(player, facade, engine);
    return engine;
}

Engine* AiFactory::createNonCombatEngine(Player* player, PlayerbotAI* const facade, AiObjectContext* AiObjectContext)
{
    Engine* nonCombatEngine = new Engine(facade, AiObjectContext, BotState::BOT_STATE_NON_COMBAT);
    facade->SetEngine(BotState::BOT_STATE_NON_COMBAT, nonCombatEngine);
    AddDefaultNonCombatStrategies(player, facade, nonCombatEngine);
    return nonCombatEngine;
}

Engine* AiFactory::createDeadEngine(Player* player, PlayerbotAI* const facade, AiObjectContext* AiObjectContext)
{
    Engine* deadEngine = new Engine(facade, AiObjectContext, BotState::BOT_STATE_DEAD);
    facade->SetEngine(BotState::BOT_STATE_DEAD, deadEngine);
    AddDefaultDeadStrategies(player, facade, deadEngine);
    return deadEngine;
}

ReactionEngine* AiFactory::createReactionEngine(Player* player, PlayerbotAI* const facade, AiObjectContext* AiObjectContext)
{
    ReactionEngine* reactionEngine = new ReactionEngine(facade, AiObjectContext, BotState::BOT_STATE_REACTION);
    facade->SetEngine(BotState::BOT_STATE_REACTION, reactionEngine);
    AddDefaultReactionStrategies(player, facade, reactionEngine);
    return reactionEngine;
}
