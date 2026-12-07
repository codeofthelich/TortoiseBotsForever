#!/usr/bin/env python3
"""Wiring test for the guild-order delivery travel leg (round-2 farm orders).

Run:
  python3 forever/tools/test_guild_order_delivery_travel_wiring.py
  python3 forever/tools/test_guild_order_delivery_travel_wiring.py --mutate   # must FAIL

Pieces pinned here:
  * a filled order with no bank or mailbox inside the 300-yard reach keeps a
    delivery row instead of ending no-source (GuildOrderWorkPolicy.h);
  * the host tick starts the delivery leg, clears the farm leg, and only ends
    the order when the leg has no point left;
  * the leg walks to the nearest point on the bot's own continent, the
    nearest guild-vault gameobject when the bot's rank may deposit, a
    mailbox otherwise;
  * the leg is cleared when the row stops delivering and on logout;
  * order hand-overs (delivery, sub-order to parent, enchant and disenchant
    leftovers) mail through MailDraft with no delivery delay, so the stock is
    in the receiver's mailbox at once.
"""
import os
import sys
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MUTATE = False
ORDERS = "forever/src/host/TbHostGuildOrders.cpp"
DELIVER = "forever/src/host/TbHostGuildOrderDeliver.cpp"
GUILD = "forever/src/host/TbHostGuild.cpp"
POLICY = "runtime/GuildOrderWorkPolicy.h"
DELIVERY_POLICY = "runtime/GuildOrderDeliveryPolicy.h"
ENCHANT = "forever/src/host/TbHostGuildOrderEnchant.cpp"
DISENCHANT = "forever/src/host/TbHostGuildOrderDisenchant.cpp"


def read(rel):
    with open(os.path.join(ROOT, rel), "r", encoding="utf-8") as f:
        return f.read()


def orders_text():
    text = read(ORDERS)
    if MUTATE:
        text = text.replace("tbhost::guild_order_deliver::StepTravel(", "SkipDeliveryWalk(")
    return text


def policy_text():
    text = read(POLICY)
    if MUTATE:
        text = text.replace('out.reason = "deliver-away";', 'out.reason = "cannot: travel";')
    return text


def guild_text():
    text = read(GUILD)
    if MUTATE:
        text = text.replace("MAIL_CHECK_MASK_NONE, 0);", "MAIL_CHECK_MASK_NONE);")
    return text


class TestDeliveryTravelWiring(unittest.TestCase):
    def test_filled_order_walks_to_a_delivery_point(self):
        policy = policy_text()
        branch = policy[policy.index("if (out.have >= in.want)"):policy.index("if (in.bagsFull && in.inBags > 0)")]
        self.assertIn("out.action = OrderStepAction::DeliverBags;", branch)
        self.assertIn('out.reason = "deliver-away";', branch)
        self.assertNotIn("CannotTravel", branch)
        self.assertIn('if (in.canDeliverBank)', branch)
        self.assertIn('if (in.canDeliverMail)', branch)

    def test_host_runs_the_leg_and_ends_only_without_a_point(self):
        orders = orders_text()
        self.assertIn('#include "host/TbHostGuildOrderDeliver.h"', orders)
        self.assertIn("tbhost::guild_order_deliver::StepTravel(", orders)
        self.assertIn("tbhost::guild_order_deliver::ClearTrip(bot);", orders)
        self.assertIn("tbhost::guild_order_deliver::ForgetTrip(botGuidLow);", orders)
        # A leg that cannot walk hands the carried stock over from where the
        # bot stands instead of ending the order no-source.
        self.assertIn("dec.action = OrderStepAction::DeliverMail;", orders)
        self.assertIn('dec.reason = "deliver-away";', orders)
        # A sourcing errand left over from the farm leg must not pause the
        # engine that walks and fights during the delivery.
        self.assertIn("tbhost::prof::CancelOrderErrand(bot);", orders)
        self.assertNotIn("Nothing on this continent can take the hand-over.", orders)
        # The farm trip must not stay while the delivery walk owns the bot.
        self.assertIn("tbhost::guild_order_farm::ClearTrip(bot);", orders)

    def test_delivery_mails_from_where_the_bot_stands(self):
        orders = read(ORDERS)
        # No mailbox at all is not a refusal: the hand-over still goes out.
        self.assertIn("if (mailbox && !bot->GetGameObjectIfCanInteractWith(mailbox->GetGUID(), GAMEOBJECT_TYPE_MAILBOX))", orders)
        self.assertNotIn('if (!mailbox)\n            return fail("cannot: travel");', orders)
        self.assertIn("tbhost::guild::SendMailNow(", orders)

    def test_leg_picks_same_continent_points_and_banker_rights(self):
        leg = read(DELIVER)
        self.assertIn("sTravelMgr.GetDestinations(", leg)
        self.assertIn("ai::TravelDestinationPurpose::Mail", leg)
        # A ForeverCore guild bank is a vault gameobject, not a Turtle banker
        # NPC: the leg asks the destination map for the vault purpose.
        self.assertIn("ai::TravelDestinationPurpose::GuildVault", leg)
        self.assertNotIn("GuildBankerGossip", leg)
        self.assertNotIn("62008", leg)
        # A banked reagent needs a withdrawal-capable tab, and the interim
        # hand-off asks the walk's own vault/mail distances.
        self.assertIn("HasWithdrawableBankTab", leg)
        self.assertIn("NearestHandOffDistances", leg)
        self.assertIn("TravelMode", leg)
        self.assertIn("HasUsableBankTab(", leg)
        self.assertIn("HasUsableGuildBank(", leg)
        self.assertIn("point->GetMapId() != bot->GetMapId()", leg)
        self.assertIn("IsEnemyHomeZoneFor(bot->GetTeam())", leg)
        self.assertIn("ai::Value<ai::TravelTarget*>* value = context->GetValue<ai::TravelTarget*>(\"travel target\")", leg)
        self.assertIn("target->SetTarget(", leg)
        # One point per destination entry, nearest first; the walk is bounded.
        self.assertIn("limit", leg)
        self.assertIn("found.resize(limit)", leg)

    def test_leg_finds_mailboxes_on_the_bots_own_map(self):
        leg = read(DELIVER)
        # The boot destination index carries only maps 0/1. A guild order
        # bot on an open-world custom map must still get a mailbox candidate;
        # otherwise StepTravel(MailboxOnly) refuses with an empty list while
        # the map has mailboxes.
        # The same holds for a guild vault.
        self.assertIn("void CollectCurrentMapObjects(Player* bot, uint32_t goType, bool banker", leg)
        self.assertIn("CollectCurrentMapObjects(bot, GAMEOBJECT_TYPE_MAILBOX, false, limit, found);", leg)
        self.assertIn("CollectCurrentMapObjects(bot, GAMEOBJECT_TYPE_GUILD_BANK, true, limit, found);", leg)
        self.assertIn("if (data.mapId != mapId)", leg)
        self.assertIn("info->type != goType", leg)
        self.assertIn("bot->GetMapId() <= 1", leg)
        self.assertIn("map->IsDungeon() || map->IsBattlegroundOrArena()", leg)
        self.assertIn("bool HasMailboxOnCurrentMap(Player* bot)", leg)
        self.assertIn("bool MapHasMailboxSpawn(uint32_t mapId)", leg)
        # The portal exit stays a fallback: it is only marked when the
        # current map owns no mailbox at all, not merely none within 300 yd.
        orders = read(ORDERS)
        self.assertIn("HasMailboxOnCurrentMap(bot)", orders)
        self.assertIn("mapIsolated, mapHasMailbox,", orders)

    def test_leg_picks_the_nearest_safe_point_over_a_capital(self):
        leg = read(DELIVER)
        # A point beside the other faction's town guards is no more usable
        # than one in its home territory: walking in may kill the bot.
        self.assertIn("point->IsGuardedHostileTownFor(bot, kGuardedTownScanYd, false)", leg)
        self.assertIn("if (point->IsEnemyHomeZoneFor(bot->GetTeam()))", leg)
        self.assertIn("continue;", leg[leg.index("if (point->IsEnemyHomeZoneFor(bot->GetTeam()))"):])
        # Nearest wins for mailboxes and bankers alike: no capital filter, so
        # a safe mailbox in the field beats a far capital one.
        self.assertNotIn("capital", leg)
        self.assertNotIn("AreaFlags::LinkedChat", leg)
        self.assertIn("a.sqDistance < b.sqDistance", leg)

    def test_order_mail_arrives_at_once(self):
        guild = guild_text()
        self.assertIn("bool SendMailNow(", guild)
        self.assertIn("MailDraft draft(subject, body);", guild)
        self.assertIn("MailReceiver(ObjectAccessor::FindConnectedPlayer(receiverGuid)", guild)
        self.assertIn("MAIL_CHECK_MASK_NONE, 0);", guild)
        # The player-mail seam keeps the core handler (postage/delay are its own).
        self.assertIn("HandleSendMail(packet)", guild)
        for service in (ORDERS, ENCHANT, DISENCHANT):
            text = read(service)
            self.assertIn("tbhost::guild::SendMailNow(", text, service)
            self.assertNotIn("tbhost::guild::SendMail(", text, service)

    def test_carry_and_step_report_what_the_bot_holds(self):
        orders = orders_text()
        self.assertIn("uint32_t MailItemCount(Player* bot, uint32_t itemId)", orders)
        self.assertIn("rec.reportedCarry = ReportedCarryThisPass(", orders)
        self.assertIn("rec.supplyStep = SupplyStep::Farm;", orders)


    def test_order_bot_is_never_throttled_asleep(self):
        # The activity throttle asked an officer-note value the slice never registers, so a far order bot slept.
        activity = read("ai/playerbot/PlayerbotAIActivity.cpp")
        self.assertIn("ai::GuildOrderKeepsBotActive(bot)", activity)
        self.assertNotIn('AI_VALUE(GuildOrder, "guild order")', activity)
        values = read("forever/src/slice/SliceGuildOrderValues.cpp")
        self.assertIn("bool GuildOrderKeepsBotActive(Player* bot)", values)
        self.assertIn("!TortoiseBots::GuildOrders::IsFinished(row->state)", values)

    def test_farm_waits_out_resurrection_sickness(self):
        orders = read("forever/src/host/TbHostGuildOrders.cpp")
        body = orders[orders.index("bool StepFarmItem("):]
        gate = body.index("SPELL_ID_PASSIVE_RESURRECTION_SICKNESS")
        self.assertLess(gate, body.index("StartGatherNearest("))
        self.assertLess(gate, body.index("guild_order_farm::StepTravel("))
        self.assertIn('outReason = "recovering"', body)

    def test_far_delivery_flies_and_the_walk_is_rearmed(self):
        leg = read(DELIVER)
        # A far point is a flight trip like the farm leg's, and an unsafe or
        # high walk forces the plan instead of walking the corridor.
        self.assertIn("ai::DecideFlightPlanForTarget(ai, bot, target, wantsFlight);", leg)
        # The delivery phase pins the engine trip to itself, so a leisure
        # pick cannot take the travel target mid-walk.
        self.assertIn('conditions.emplace_back("has guild order delivery");', leg)
        self.assertIn("target->SetConditions(conditions);", leg)
        # The phase value caches; a stale answer would cool the trip down.
        self.assertIn("delivering->Reset();", leg)
        # A point the bot cannot fly to is left out while a reachable one
        # exists, so a field delivery does not walk into an enemy camp.
        self.assertIn("kDeliveryFlyTripYd", leg)
        # A mailbox's own flight master is often unvisited: the rule is the
        # nearest KNOWN node, reachable through the taxi graph's multi-hop
        # route (a direct edge is not required).
        self.assertIn("tbhost::taxi::NearestKnownNode(bot, point.mapId, point.x, point.y, point.z)", leg)
        self.assertIn("tbhost::taxi::NodeRoute(bot, botTaxiNode, node).size() >= 2", leg)
        self.assertIn("FlyableTo(bot, botTaxiNode, point)", leg)
        self.assertNotIn("FlyableTo(bot, botTaxiNode, point, team)", leg)
        self.assertIn("if (std::any_of(pool.begin(), pool.end(), reachable))", leg)
        # The leg re-arms its own point when its clock ran out or the engine
        # parked it in cooldown; only the engine's failed-move drop spends it.
        self.assertIn("target->GetStatus() != ai::TravelStatus::TRAVEL_STATUS_COOLDOWN", leg)
        self.assertIn("DeliveryTripStep(samePoint, targetActive, nullDestination)", leg)
        self.assertIn("dynamic_cast<ai::NullTravelDestination*>(held)", leg)
        self.assertIn("DeliveryTripAction::ReArm", leg)

    def test_cancel_kept_delivery_is_reported(self):
        addon = read("forever/src/host/TbAddonOrders.cpp")
        header = read("forever/src/host/TbHostGuildOrders.h")
        orders = read(ORDERS)
        self.assertIn("bool CancelOrder(uint32_t botGuidLow, bool* outDeliveryKept", header)
        self.assertIn("bool CancelOrder(uint32_t botGuidLow, bool* outDeliveryKept)", orders)
        self.assertIn('bool const deliveryKept = action == "delivering";', orders)
        self.assertIn("*outDeliveryKept = deliveryKept;", orders)
        self.assertIn("bool deliveryKept = false;", addon)
        self.assertIn("CancelOrder(botGuidLow, &deliveryKept)", addon)
        self.assertIn("if (!deliveryKept)", addon)
        self.assertIn("will still be delivered", addon)

    def test_delivery_walk_refuses_the_high_road_and_spends_the_point(self):
        leg = read(DELIVER)
        # The delivery leg sets its own travel target, so it must run the same
        # order route gate as the farm leg: the shared gate's +5 margin let a
        # level-58 bot walk level-60 Winterspring for 22 minutes in w12.
        self.assertIn("ai::SharedOrderRouteIsSurvivable(", leg)
        # Strict mode: a box inside the bot's own high-level start zone gets
        # no walk-out exemption, so the 1,200-yd walk is judged and refused
        # (instant mail) when no flight can shorten it.
        self.assertIn("blocker, -1, false);", leg)
        self.assertIn("ai::TravelRouteAreaTooHighForOrder(", leg)
        self.assertIn("OrderTravelWantsFlight(\n        routeSafe, startsAboveLevel, trip.rerouteFlight)", leg)
        self.assertIn("OrderTravelRefused(routeSafe, planned)", leg)
        self.assertIn("[W9] delivery-route-blocked", leg)
        self.assertIn("[W9] delivery-route-flight", leg)
        # A refused point is spent and the next candidate tried; only the last
        # one answers cannot: travel, which the host hands over by instant mail.
        block = leg[leg.index("if (placed == SetTargetOutcome::RouteRefused)"):]
        block = block[:block.index("break;")]
        self.assertIn("trip.destination.reset();", block)
        self.assertIn("++trip.index;", block)
        self.assertIn("continue;", block)

    def test_a_stalled_delivery_walk_hands_over_from_where_it_stands(self):
        leg = read(DELIVER)
        # The clock is no-progress, not wall time: a tick that closes the gap
        # restarts it, so a walk fighting across a zone keeps going; a bot
        # that stops getting closer times out and the host mails the stock
        # from where it stands (the DeliverMail fallback asserted above).
        self.assertIn("DeliveryWalkProgressed(trip.bestDistanceYd", leg)
        self.assertIn("DeliveryWalkStalled(noProgressSec)", leg)
        self.assertIn("(GameTime::GetGameTimeMS() - trip.armedAtMs) / 1000", leg)
        self.assertIn("trip.armedAtMs = GameTime::GetGameTimeMS();", leg)
        stall = leg[leg.index("DeliveryWalkStalled(noProgressSec)"):]
        stall = stall[:stall.index("// A point the bot already reached")]
        self.assertIn('outReason = "cannot: travel";', stall)
        self.assertIn("DropTarget(bot, trip);", stall)

    def test_delivery_prefers_its_own_zone_and_plans_the_endpoint(self):
        leg = read(DELIVER)
        # A straight line to a mailbox in the next zone crosses a mountain:
        # the bot tries a point in its own zone first, but the other zones
        # stay after it as the fallback when that point is refused.
        self.assertIn("uint32_t const botZone = ZoneOf(ai::WorldPosition(bot));", leg)
        self.assertIn("point.zoneId == botZone", leg)
        self.assertIn("std::stable_partition(planned.begin(), planned.end(),", leg)
        # The bank is the planned hand-off; a much nearer mailbox wins.
        self.assertIn("TortoiseBots::GuildOrders::DeliveryPrefersMail(bankUsable, bankYd, mailYd)", leg)
        self.assertIn("keptBankers.front().sqDistance", leg)
        self.assertIn("keptMail.front().sqDistance", leg)
        # A continent change (spirit healer, teleport) rebuilds the plan.
        self.assertIn("trip.candidates[trip.index].mapId != bot->GetMapId()", leg)
        self.assertIn("BuildCandidates(bot, guildId, mode, trip.candidates);", leg)

    def test_delivery_is_a_courier_trip(self):
        # AttackAnythingAction starts no new fight while the bot delivers:
        # otherwise every pack on the road stopped the walk and the 8-minute
        # fallback mailed the stock (r6 Grimshade/Thor).
        attack = read("ai/playerbot/strategy/actions/ChooseTargetActions.cpp")
        body = attack[attack.index("bool AttackAnythingAction::isUseful()"):]
        body = body[:body.index("bool ai::AttackAnythingAction::isPossible()")]
        revenge = body.index("if (isRevenge)")
        courier = body.index('AI_VALUE(bool, "has guild order delivery")')
        self.assertLess(revenge, courier)
        self.assertIn('return refuse("delivery");', body[courier:courier + 120])

    def test_state_shows_the_delivery_walk(self):
        leg_header = read("forever/src/host/TbHostGuildOrderDeliver.h")
        state = read("forever/src/host/TbPartyState.cpp")
        self.assertIn("struct DeliveryWalkState", leg_header)
        self.assertIn("bool WalkState(Player* bot, DeliveryWalkState& out);", leg_header)
        self.assertIn("guild_order_deliver::WalkState(bot, walk)", state)
        self.assertIn('rec.S("dlv", walk.banker ? "bank" : "mail");', state)
        self.assertIn('rec.N("dlvd", int64(walk.distanceYd + 0.5f));', state)
        self.assertIn('rec.N("dlvt", int64(walk.noProgressSec));', state)

    def test_bank_deposit_uses_forevercore_tab_numbers(self):
        policy = read(DELIVERY_POLICY)
        # ForeverCore stores into a 0-based tab and allows eight; trying tabs
        # 1..5 never deposited into a guild's first (only) tab.
        self.assertIn("inline constexpr uint8_t kDeliveryFirstTab = 0;", policy)
        self.assertIn("inline constexpr uint8_t kDeliveryTabCount = 8;", policy)

    def test_vault_gameobjects_become_travel_destinations(self):
        core = read("forever/src/host/travel/TbTravelCore.cpp")
        self.assertIn("info.type == GAMEOBJECT_TYPE_GUILD_BANK);", core)
        self.assertIn("travel_errand::GuildVault == uint32(TravelDestinationPurpose::GuildVault)", core)
        mgr = read("ai/playerbot/TravelMgr.cpp")
        self.assertIn("case TravelDestinationPurpose::GuildVault:", mgr)
        self.assertIn("for (uint32 purposeFlagNr = 6; purposeFlagNr < 21; purposeFlagNr++)", mgr)
        values = read("ai/playerbot/strategy/values/TravelValues.h")
        self.assertIn("GuildVault = 1 << 20,", values)
        self.assertIn('{TravelDestinationPurpose::GuildVault, "GuildVault"},', values)

    def test_cancel_while_delivering_hands_over_at_once(self):
        orders = read(ORDERS)
        detach = orders[orders.index("void DetachForFinalDelivery(OrderRecord& row)"):]
        detach = detach[:detach.index("\n}\n")]
        self.assertIn("row.deliverNow = true;", detach)
        tick = orders[orders.index("void TickBotOrder(Player* bot)"):]
        self.assertIn("bool const handOverNow = rec.state == OrderState::Delivering && rec.deliverNow;", tick)
        self.assertIn("else if (handOverNow)", tick)
        hand = tick[tick.index("else if (handOverNow)"):tick.index("else", tick.index("else if (handOverNow)") + 10)]
        self.assertIn("dec.action = OrderStepAction::DeliverMail;", hand)
        self.assertNotIn("DeliverBags", hand)
        # The hand-over itself skips the vault and the mailbox walk: instant
        # mail needs neither.
        self.assertIn("bool const handOverAtOnce = row && row->deliverNow;", orders)
        self.assertIn("if (!mailOnly && !preferMail && bankUsable && !handOverAtOnce)", orders)
        self.assertIn("GameObject* mailbox = handOverAtOnce ? nullptr : tbhost::town::FindNearestMailbox(bot);", orders)

    def test_destination_dropped_before_it_is_freed(self):
        # The travel target keeps a raw pointer to the leg's destination; every
        # reset must drop the target first (worldserver crash otherwise).
        import re
        for path in (DELIVER, DELIVER.replace("Deliver.cpp", "Farm.cpp")):
            text = read(path)
            for m in re.finditer(r"trip\.destination\.reset\(\);", text):
                before = text[max(0, m.start() - 400):m.start()]
                self.assertIn("DropTarget(bot, trip);", before, path)

if __name__ == "__main__":
    MUTATE = "--mutate" in sys.argv
    unittest.main(argv=[sys.argv[0]], verbosity=2)
