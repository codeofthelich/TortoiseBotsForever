#pragma once
#include "playerbot/GroupMembers.h"
#include "playerbot/PlayerbotAI.h"
#include "GenericActions.h"

#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/Action.h"
#include "runtime/BotActivityLease.h"
#include "runtime/BotManager.h"
#include "runtime/RunReleaseHold.h"
#include "Group.h"
#include "MovementActions.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include "ReviveFromCorpseAction.h"
#include "MiscPackets.h"
#include "SpellPackets.h"
#include "MovementPackets.h"
#include "SpellMgr.h"
#include "InstanceScript.h"
#include "Corpse.h"
#include "Globals/ObjectMgr.h"
#include "Map.h"
#include "host/TbH3.h"
#include "host/TbGraveyardGuard.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/travel/GraveyardTeleportPolicy.h"
#include "playerbot/policy/travel/LongStuckRescuePolicy.h"
#include "playerbot/policy/rpg/GroupHygienePolicy.h"
#include "playerbot/policy/death/DeathReleasePausePolicy.h"

namespace ai
{
    class ReleaseSpiritAction : public ChatCommandAction
    {
    public:
        ReleaseSpiritAction(PlayerbotAI* ai, std::string name = "release") : ChatCommandAction(ai, name) {}

    public:
        virtual bool Execute(Event& event) override
        {
            Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
            if (sServerFacade.IsAlive(bot))
                return false;

            if (bot->GetCorpse() && bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
            {
                ai->TellPlayerNoFacing(requester, "I am already a spirit", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                return false;
            }

            // A stale corpse on the bot's own map makes BuildPlayerRepop refuse; wake the body as bones first.
            WakeStaleCorpseBones();

            WorldPacket& p = event.GetPacket();
            if (!p.empty() && p.GetOpcode() == CMSG_REPOP_REQUEST)
                ai->TellPlayerNoFacing(requester, "Releasing...", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            else
                ai->TellPlayerNoFacing(requester, "Meet me at the graveyard", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);

            sLog.outDetail("Bot #%llu %s:%d <%s> released", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));

            // The core's own release handler: false when it did nothing (not dead, already a ghost, a teleport under way), so the
            // action never reports a release that did not happen.
            if (!RepopRequest())
                return false;

            return true;
        }

    protected:
        // The core's release handler (WorldSession::HandleRepopRequest); true when the bot is a ghost or alive afterwards.
        bool RepopRequest()
        {
            WorldSession* const session = bot->GetSession();
            if (!session)
                return false;
            // The core handler's own first answers; a second release while the first teleport runs, or a
            // prevent-resurrection aura, must not be turned into a homebind jump either.
            if (bot->IsBeingTeleported() || bot->HasAuraType(SPELL_AURA_PREVENT_RESURRECTION))
                return false;
            // A release inside a multi-door dungeon revives at the door nearest the body
            // (CorpseEntrancePolicy.h; Scarlet Monastery and Uldaman only). A fresh death has
            // no Corpse object yet (BuildPlayerRepop creates it during HandleRepopRequest), so
            // fall back to the dead bot's own position when WakeStaleCorpseBones had no stale
            // corpse to read. The core's repop reads the instance script's entrance, which is
            // shared with every player in the instance, so swap in the pick for this release
            // and clear it again: the same-map teleport has already copied its destination.
            uint32 door = repopDoor_
                ? repopDoor_
                : PickRepopEntrance(bot, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            // A fresh instance has no entrance until a lock saves one (Map.cpp only restores it), and the host sets one only for a
            // commanded crew: a player-led party (a Group Finder fill) would revive at the zone's graveyard outside. Revive this
            // release at the map's own entrance trigger instead (#1272), for this release only.
            if (!door)
                door = FallbackEntrance();
            InstanceScript* const script = door ? bot->GetInstanceScript() : nullptr;
            if (script)
                script->SetTemporaryEntranceLocation(door);
            // The core's repop asks the zone's closest graveyard when the map has no battlefield or instance entrance, and that
            // lookup asserts the zone's AreaTable row: below the map with no zone it is row 0 and takes the worldserver down.
            bool released = false;
            if (!tbhost::pet::PetLoadPending(bot) && RepopZoneSafe(bot))
            {
                WorldPackets::Misc::RepopRequest packet{ WorldPacket(CMSG_REPOP_REQUEST) };
                session->HandleRepopRequest(packet);
                released = bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
                if (script)
                    RelocateDungeonRevive(script->GetEntranceLocation());
            }
            else
                released = RepopAtHomebind(bot);
            if (script)
                script->SetTemporaryEntranceLocation(0);
            repopDoor_ = 0;
            return released;
        }

        // #1296: a dungeon release revives the bot at once (RepopAtGraveyard teleports with TELE_REVIVE_AT_TELEPORT), but live
        // the bot stayed on its body, inside the pack that had killed it, and died again every few seconds (BFD, 2026-12-18). When
        // the bot is alive, no teleport is under way and it is still away from the entrance, send it there with a plain teleport
        // (the path `.tb tele` takes, which lands). The log line says which case it was.
        void RelocateDungeonRevive(uint32 entranceId)
        {
            Map const* const map = bot->FindMap();
            if (!entranceId || !map || !map->IsDungeon() || !bot->IsAlive())
                return;
            WorldSafeLocsEntry const* const loc = sObjectMgr->GetWorldSafeLoc(entranceId);
            if (!loc || loc->Loc.GetMapId() != bot->GetMapId())
                return;
            float const distBefore = bot->GetDistance(loc->Loc);
            uint32 const stateBefore = static_cast<uint32>(bot->GetTeleportState());
            // The revive's own same-map teleport waits for the client's answer: give it now, as the bot session would on its tick.
            if (bot->GetTeleportState() == TeleportState::WaitingForTeleportAck)
            {
                WorldPackets::Movement::MoveTeleportAck ack{ WorldPacket(CMSG_MOVE_TELEPORT_ACK) };
                ack.MoverGUID = bot->GetGUID();
                bot->GetSession()->HandleMoveTeleportAck(ack);
            }
            float const dist = bot->GetDistance(loc->Loc);
            bool const relocate = dist >= 15.0f && !bot->IsBeingTeleported();
            sLog.outString("[1296] dungeon-revive bot=%s entrance=%u dist=%.1f->%.1f tele-state=%u->%u relocate=%s", bot->GetName().c_str(),
                entranceId, distBefore, dist, stateBefore, static_cast<uint32>(bot->GetTeleportState()), relocate ? "yes" : "no");
            if (relocate)
                bot->TeleportTo(loc->Loc);
        }

        // A dead, non-ghost player with a corpse on its own map cannot release (BuildPlayerRepop refuses it): wake it as bones.
        // The door pick runs first: SpawnCorpseBones clears the corpse and its location, so the body's position is only
        // readable here.
        void WakeStaleCorpseBones()
        {
            if (!bot || bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST) || !bot->HasCorpse())
                return;
            if (bot->GetCorpseLocation().GetMapId() != bot->GetMapId())
                return;
            if (Corpse* const corpse = bot->GetCorpse())
                repopDoor_ = PickRepopEntrance(bot, corpse->GetMapId(), corpse->GetPositionX(), corpse->GetPositionY(), corpse->GetPositionZ());
            bot->SpawnCorpseBones();
        }

        // The map's first entrance trigger (areatrigger_teleport into this map), when the instance script has no entrance of its own:
        // 0 when the instance has one, has no script, or no trigger leads in.
        uint32 FallbackEntrance() const
        {
            return MapEntranceFallbackDoor(bot);
        }

        // Does a release inside this bot's dungeon come back at the dungeon's entrance (its own, or the map's entrance trigger)?
        bool InstanceEntranceKnown() const
        {
            Map const* const map = bot->FindMap();
            if (!map || !map->IsDungeon())
                return true;
            InstanceScript const* const script = bot->GetInstanceScript();
            return script && (sObjectMgr->GetWorldSafeLoc(script->GetEntranceLocation()) != nullptr || FallbackEntrance() != 0);
        }

        // The door this release revives at (world_safe_locs id, 0 = the instance's own entrance), picked before the corpse is woken.
        uint32 repopDoor_ = 0;
    };

    class AutoReleaseSpiritAction : public ReleaseSpiritAction
    {
    public:
        // Any living group member on the bot's map whose class can resurrect?
        bool DungeonCrewHasLivingResurrecter() const
        {
            Group* group = bot->GetGroup();
            if (!group)
                return false;
            for (Player* member : LiveGroupMembers(group))
            {
                if (member == bot || !member->IsAlive() || member->GetMapId() != bot->GetMapId())
                    continue;
                switch (member->GetClass())
                {
                    case CLASS_PRIEST: case CLASS_PALADIN: case CLASS_SHAMAN: case CLASS_DRUID:
                        if (TortoiseBots::h3::MemberKnowsOocResurrection(member))   // the host asks the member's spell book
                            return true;
                        break;
                    default:
                        break;
                }
            }
            return false;
        }

        // Any living group member on the bot's map still fighting?
        bool DungeonCrewInCombat() const
        {
            Group* group = bot->GetGroup();
            if (!group)
                return false;
            for (Player* member : LiveGroupMembers(group))
            {
                if (member != bot && member->IsAlive() && member->GetMapId() == bot->GetMapId() && member->IsInCombat())
                    return true;
            }
            return false;
        }

        // Why this dead bot is not releasing, for the host's `relhold` state key: "no-entrance" (inside a dungeon whose instance script has no
        // entrance set, ForeverCore only), "rezzer" (a living priest/paladin/shaman/druid is on the map), "combat" (a living member fights),
        // "wipe" (the dungeon-crew rule says release: nobody is left to resurrect), "none" (not held by the dungeon rule). Reads the same
        // predicates isUseful() reads; a host that wants the key finds this action with GetAction("auto release") and calls it.
        char const* ReleaseHoldReason() const
        {
            if (!sServerFacade.UnitIsDead(bot) || bot->GetCorpse())
                return "none";
            if (!InstanceEntranceKnown())
                return "no-entrance";
            if (TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter()) == TortoiseBots::BotActivity::Dungeon &&
                bot->GetMap() && bot->GetMap()->Instanceable())
            {
                if (DungeonCrewHasLivingResurrecter())
                    return "rezzer";
                if (DungeonCrewInCombat())
                    return "combat";
                return "wipe";
            }
            return "none";
        }

        AutoReleaseSpiritAction(PlayerbotAI* ai, std::string name = "auto release") : ReleaseSpiritAction(ai, name) {}

        virtual bool Execute(Event& event) override
        {
            TortoiseBots::ResetDeathReleasePause(deathPause_);
            sLog.outDetail("Bot #%llu %s:%d <%s> auto released", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
            // Diagnosis: a dungeon crew member that releases costs its party a corpse run
            // from the instance entrance. Name what the predicates read when it happened.
            if (bot->FindMap() && bot->FindMap()->IsDungeon())
                sLog.outDetail("[AUTO-RELEASE] %s map=%u lease=%s group=%d livingRezzer=%d crewInCombat=%d",
                    (bot->GetName().c_str()), bot->GetMapId(),
                    TortoiseBots::BotActivityName(TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter())),
                    bot->GetGroup() ? 1 : 0, DungeonCrewHasLivingResurrecter() ? 1 : 0, DungeonCrewInCombat() ? 1 : 0);

            // See ReleaseSpiritAction::Execute: false when the core did not release (nothing is logged as a release then).
            WakeStaleCorpseBones();
            if (!RepopRequest())
                return false;

            sPlayerbotAIConfig.logEvent(ai, "AutoReleaseSpiritAction");

            return true;
        }

        virtual bool isUseful() override
        {
            if (!sServerFacade.UnitIsDead(bot))
            {
                TortoiseBots::ResetDeathReleasePause(deathPause_);
                return false;
            }

            if (bot->GetCorpse())
            {
                TortoiseBots::ResetDeathReleasePause(deathPause_);
                // A dead body with a stale corpse on its own map can release after the bones (BuildPlayerRepop refuses otherwise).
                return !bot->IsAlive() && !bot->HasPlayerFlag(PLAYER_FLAGS_GHOST) && bot->HasCorpse() &&
                    bot->GetCorpseLocation().GetMapId() == bot->GetMapId();
            }


            if (bot->InBattleground())
                return !bot->GetCorpse() || !bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);

            if (bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
            {
                TortoiseBots::ResetDeathReleasePause(deathPause_);
                return false;
            }
            // A player released inside a dungeon is revived at the instance script's entrance and, with none set, at the nearest
            // graveyard OUTSIDE (Player::RepopAtGraveyard); until the host has set the entrance the bot waits at its body.
            if (!InstanceEntranceKnown())
                return false;
            // A dungeon crew (another module holds the Dungeon activity lease) waits for
            // its own resurrection while a living group member of a resurrecting class is
            // on its map; only a wipe releases. Stock bots without a player master release
            // at once, which put crew members at the graveyard outside the instance.
            // A hired bot bound to an active dungeon run waits at its body until the run's
            // regroup (or the player) releases it; once the run is over the stock rules
            // below decide again (runtime/RunReleaseHold.h).
            TortoiseBots::RunReleaseHold::AutoRelease const verdict = TortoiseBots::RunReleaseHold::Decide(
                TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter()),
                TortoiseBots::RunReleaseHold::HeldByRun(bot), DungeonCrewHasLivingResurrecter(), DungeonCrewInCombat(),
                bot->GetMap() && bot->GetMap()->Instanceable());
            if (verdict == TortoiseBots::RunReleaseHold::AutoRelease::Wait)
                return false;
            if (verdict == TortoiseBots::RunReleaseHold::AutoRelease::Release)
                return true;

            if (!bot->GetGroup())
                return !ShouldHoldFreeDeathRelease();

            if (!ai->GetGroupMaster())
                return !ShouldHoldFreeDeathRelease();

            if (ai->GetGroupMaster() == bot)
                return !ShouldHoldFreeDeathRelease();

            if (!ai->HasActivePlayerMaster())
                return !ShouldHoldFreeDeathRelease();

            if (ai->HasActivePlayerMaster() && ai->GetGroupMaster()->GetMapId() == bot->GetMapId() && (bot->GetMap()->IsRaid() || bot->GetMap()->IsDungeon()))
                return TortoiseBots::RunReleaseHold::PlayerMasterInstanceRelease(DungeonCrewHasLivingResurrecter(), DungeonCrewInCombat()) ==
                    TortoiseBots::RunReleaseHold::AutoRelease::Release;

            if(sServerFacade.UnitIsDead(ai->GetGroupMaster()))
                return true;

            if (sServerFacade.IsDistanceGreaterThan(AI_VALUE2(float, "distance", "master target"), sPlayerbotAIConfig.sightDistance))
                return true;

            return false;
        }

    private:
        bool ShouldHoldFreeDeathRelease() const
        {
            return !ai->HasActivePlayerMaster() &&
                TortoiseBots::ShouldHoldDeathRelease(deathPause_, WorldTimer::getMSTime(),
                    sPlayerbotAIConfig.deathReleasePauseMinSec, sPlayerbotAIConfig.deathReleasePauseMaxSec,
                    urand(0, 9999));
        }

        mutable TortoiseBots::DeathReleasePauseState deathPause_;
    };

    // "corpse run" chat command: set the "corpse run" flag so FindCorpseAction ignores the
    // wait-for-master gate and the bot runs to its own corpse (e.g. when the master has no
    // way to resurrect it). The flag is cleared automatically when the bot resurrects.
    class CorpseRunAction : public ChatCommandAction
    {
    public:
        CorpseRunAction(PlayerbotAI* ai, std::string name = "corpse run") : ChatCommandAction(ai, name) {}

        virtual bool Execute(Event& event) override
        {
            Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

            if (sServerFacade.IsAlive(bot) || !bot->GetCorpse())
            {
                ai->TellPlayerNoFacing(requester, "I am not dead", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                return false;
            }

            SET_AI_VALUE(bool, "corpse run", true);
            sLog.outString("[BOT CORPSE] %s: corpse run command received - overriding wait-for-master, running to corpse", (bot->GetName().c_str()));
            ai->TellPlayerNoFacing(requester, "Running to my corpse", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            return true;
        }
    };

    class RepopAction : public SpiritHealerAction
    {
    public:
        RepopAction(PlayerbotAI* ai, std::string name = "repop") : SpiritHealerAction(ai, name) {}

    public:
        virtual bool Execute(Event& event) override
        {
            Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

            sLog.outDetail("Repop bot #%llu %s:%d <%s>", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));

            SET_AI_VALUE(uint32, "death count", 0);

            if (bot->isDead())
            {
                bot->ResurrectPlayer(1.0f, false);
                bot->SpawnCorpseBones();
                bot->SaveToDB();
            }


            if (ai::RepopLeavesGroup(ai->HasRealPlayerMaster(),
                    TortoiseBots::BotActivityLeaseManager::Instance().GetActivity(bot->GetGUID().GetCounter()) ==
                        TortoiseBots::BotActivity::Dungeon,
                    ai->IsInBotLedBotParty()))
            {
                if (Group* group = bot->GetGroup())
                {
                    sLog.outDetail("Repop: Removing bot #%llu %s:%d <%s> from group", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
                    group->RemoveMember(bot->GetGUID(), GROUP_REMOVEMETHOD_DEFAULT);
                }
            }

            SET_AI_VALUE(Unit*, "old target", nullptr);
            SET_AI_VALUE(Unit*, "current target", nullptr);
            SET_AI_VALUE(Unit*, "pull target", nullptr);
            RESET_AI_VALUE(bool, "combat::self target");
            RESET_AI_VALUE(WorldPosition, "current position");

            bot->SetSelection(ObjectGuid());
            ai->TellPlayer(requester, BOT_TEXT("hello"), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);

            TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
            sTravelMgr.SetNullTravelTarget(travelTarget);
            travelTarget->SetStatus(TravelStatus::TRAVEL_STATUS_EXPIRED);
            travelTarget->SetExpireIn(1000);

            // Goblin and High Elf bots are spawned in Durotar/Elwynn instead of their real
            // (custom, player-only, bot-excluded) starting zone, with their homebind set to match.
            // GetPlayerInfo() below returns the real racial DBC spawn point instead, which would send
            // the bot right back to the excluded zone on death, so route these two races through homebind.
            // A random bot without a player master comes back at the nearest graveyard, like a
            // player at the spirit healer. The racial spawn point below sent every repopped bot
            // back to its starting zone (85 repops in 43 minutes on a live realm).
            if (sPlayerbotAIConfig.repopAtGraveyard && !ai->HasRealPlayerMaster())
            {
                // The core lookup is zone-linked, not proximity-bounded: with no
                // same-map same-faction graveyard for the bot's zone (bot in
                // enemy territory) it returns an arbitrary linked graveyard on
                // another map (entryFar) - a horde bot stuck in Teldrassil woke
                // up in Booty Bay. Only follow the pick when it shares the
                // bot's map and is reasonably near (GraveyardTeleportPolicy.h);
                // otherwise fall through to the spawn/homebind path below.
                WorldSafeLocsEntry const* grave = ClosestGraveyardCompat(bot);
                if (grave)
                {
                    WorldPosition gravePos(grave);
                    uint32 const graveMapId = gravePos.getMapId();
                    float const graveDist = WorldPosition(bot).fDist(gravePos);
                    // A bot already standing on its graveyard (revived there,
                    // then nopath-trapped) would teleport onto itself and loop;
                    // send it to spawn/homebind below instead.
                    if (graveDist > 30.0f && IsUsableGraveyardTarget(true, graveMapId == bot->GetMapId(), graveDist))
                    {
                        sLog.outDetail("Repop: Teleporting bot #%llu %s:%d <%s> to the nearest graveyard", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
                        bot->TeleportTo(graveMapId, gravePos.getX(), gravePos.getY(), gravePos.getZ(), bot->GetOrientation());
                        sPlayerbotAIConfig.logEvent(ai, "RepopAction", "graveyard");
                        return true;
                    }
                    sLog.outDetail("Repop: nearest graveyard for bot #%llu %s:%d <%s> is off-map/far (map %u), using spawn/homebind instead",
                        (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()), graveMapId);
                }
            }

            PlayerInfo const* defaultPlayerInfo = sObjectMgr->GetPlayerInfo(bot->GetRace(), bot->GetClass());
            if (defaultPlayerInfo)
            {
                sLog.outDetail("Repop: Teleporting bot #%llu %s:%d <%s> to spawn", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
                //teleport bot to spawn
                WorldPosition const spawnPos(defaultPlayerInfo);
                bot->TeleportTo(spawnPos.getMapId(), spawnPos.getX(), spawnPos.getY(), spawnPos.getZ(), spawnPos.getO());
            }
            else
            {
                sLog.outDetail("Repop: Teleporting bot #%llu %s:%d <%s> to homebind", (unsigned long long)bot->GetGUID().GetCounter(), bot->GetTeam() == ALLIANCE ? "A" : "H", bot->GetLevel(), (bot->GetName().c_str()));
                //teleport bot to homebind
                bot->TeleportTo(bot->m_homebind);
            }

            sPlayerbotAIConfig.logEvent(ai, "RepopAction");

            return true;
        }

        virtual bool isUseful() override
        {
            if (bot->InBattleground())
                return false;

            // A repop of a LIVING bot is the unstuck chain's forced relocation, and its targets are
            // world maps. A bot inside a dungeon or raid is kept there by its party's run
            // (LongStuckRescuePolicy.h). A dead bot keeps the repop: an instance whose entrance is
            // unknown has no other way out (the release and the dead backstop both wait).
            if (bot->IsAlive() && !StuckRescueMayRelocate(bot->GetMap() && bot->GetMap()->Instanceable()))
                return false;

            if (ai->HasActivePlayerMaster())
                return false;

            return true;
        }
    };

    class SelfResurrectAction : public ChatCommandAction
    {
    public:
        SelfResurrectAction(PlayerbotAI* ai, std::string name = "self resurrect") : ChatCommandAction(ai, name) {}

    public:
        bool Execute(Event& event) override
        {
            WorldSession* const session = bot ? bot->GetSession() : nullptr;
            if (!session)
                return false;
            // The list is the core's own priority order; the core either resurrects the player or consumes the spell.
            for (int32 spellId : bot->m_activePlayerData->SelfResSpells)
            {
                if (!sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
                    continue;
                WorldPackets::Spells::SelfRes packet{ WorldPacket(CMSG_SELF_RES) };
                packet.SpellID = spellId;
                session->HandleSelfResOpcode(packet);
                bool const used = bot->IsAlive() || bot->m_activePlayerData->SelfResSpells.FindIndex(spellId) < 0;
                // A whispered word answers; the dead-engine row runs with no owner and stays quiet.
                if (event.GetOwner())
                    ai->TellPlayer(event.GetOwner(), used ? "Resurrected myself" : "I cannot resurrect myself");
                return used;
            }
            if (event.GetOwner())
                ai->TellPlayer(event.GetOwner(), "I have no way to resurrect myself");
            return false;
        }

        bool isPossible() override
        {
            if (!ai->IsStateActive(BotState::BOT_STATE_DEAD) || !bot || !bot->GetSession() ||
                bot->m_activePlayerData->SelfResSpells.empty())
                return false;
            if (bot->HasAuraType(SPELL_AURA_PREVENT_RESURRECTION))
                return false;
            for (int32 spellId : bot->m_activePlayerData->SelfResSpells)
                if (sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE))
                    return true;
            return false;
        }
    };
}
