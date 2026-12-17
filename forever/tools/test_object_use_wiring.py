#!/usr/bin/env python3
"""Wiring pins for issue #14: the ritual fill (round 1) and its chat words (round 2, `use`, `ritual`, `soulstone`).

The core calls cannot run without a server, so these pin the shape of the live side; the decisions themselves are tested
standalone by forever/tools/test_object_use_policy.cpp. Each assertion fails on the code before the change:
  1 the services are `host/TbHost*.cpp`, which CMake compiles only with TORTOISEBOTS_SLICE1 (the option-OFF build has no file)
  2 the packet hook, the world tick, the logout forget and the chat claim all call the service under the slice guard
  3 the decisions come from host/TbObjectUsePure.h (MissingUsers, PickFillers, JudgeHold, ParseObjectWord, ParseVerbWord,
    JudgeRitual, JudgeSoulstone) and the header is core-free
  4 the engine hold is taken BEFORE the use packet is sent, and it is released on every path
  5 the use goes through the typed packet (run::tasks::SendGameObjectUse), never GameObject::Use
  6 the pick and every hold answer to the bot's owner (its master or its commander), never to a bare group member
  7 a bot in combat is released, and every hold is bounded by its owner, the object, the range and HoldSeconds
  8 a bot's own use never starts a fill (the hook drops bots, the drain drops them again)
  9 no database query and no core file is touched
 10 the four config keys are in the template, the services read theirs, and `.tb feature` lists them
 11 the off switch records no click and drops what was already queued (nothing is replayed on the next switch-on)
 12 a target nobody holds keeps its `used` record while the object still fills (once per object per bot)
 13 the chat claim runs in Resolve before the inbox push (and in `.tb hear`), and a bare party `use` stays the engine's
 14 `ritual` and `soulstone` are owner-only and fill the group/self and map-entry facts before their judges
 15 `soulstone` uses PickSoulstoneItem and the core's CastItemUseSpell; a named-use hold ends on an explicit order
 16 the chat words are off by default (`TortoiseBots.ObjectUse.Commands = 0` in code, template and every page)

OBJECT_USE_MUTATE=1 runs the mutations against mutated text and expects each check to fail.
"""
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "forever/src"
SERVICE_PATH = SRC / "host/TbHostRitualFill.cpp"
HEADER_PATH = SRC / "host/TbHostRitualFill.h"
USE_PATH = SRC / "host/TbHostObjectUse.cpp"
USE_HEADER_PATH = SRC / "host/TbHostObjectUse.h"
PURE_PATH = SRC / "host/TbObjectUsePure.h"
SCRIPTS_PATH = SRC / "TbScripts.cpp"
MGR_PATH = SRC / "TbBotMgr.cpp"
ORDERS_PATH = SRC / "host/TbOrders.cpp"
CHAT_PATH = SRC / "host/chat/TbChatIn.cpp"
ADDON_PATH = SRC / "host/TbAddonInfo.cpp"
CONF_PATH = ROOT / "forever/conf/tortoisebots.conf.dist"
CMAKE_PATH = ROOT / "CMakeLists.txt"
WHISPERS_DOC = ROOT / "docs/play/commands/whispers.md"
FEATURES_DOC = ROOT / "docs/play/features.md"
CONFIG_DOC = ROOT / "docs/server/configuration.md"
COMMANDS_DOC = ROOT / "forever/docs/TB-COMMANDS.md"
GUARD = "#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1"


def read(path, overrides=None, key=None):
    if overrides and key in overrides:
        return overrides[key]
    return pathlib.Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def guarded(text, call, span=800):
    """`call` sits under the slice guard: the guard line shortly before it and its #endif shortly after."""
    at = text.find(call)
    if at < 0:
        return False
    before = text.rfind(GUARD, 0, at)
    if before < 0 or at - before > span:
        return False
    if text.rfind("#endif", before, at) > before:      # an #endif between the guard and the call
        return False
    after = text.find("#endif", at)
    return 0 <= after - at <= span


def sources(overrides=None):
    return {
        "service": read(SERVICE_PATH, overrides, "service"),
        "header": read(HEADER_PATH, overrides, "header"),
        "use": read(USE_PATH, overrides, "use"),
        "use_header": read(USE_HEADER_PATH, overrides, "use_header"),
        "pure": read(PURE_PATH, overrides, "pure"),
        "scripts": read(SCRIPTS_PATH, overrides, "scripts"),
        "mgr": read(MGR_PATH, overrides, "mgr"),
        "orders": read(ORDERS_PATH, overrides, "orders"),
        "chat": read(CHAT_PATH, overrides, "chat"),
        "addon": read(ADDON_PATH, overrides, "addon"),
        "conf": read(CONF_PATH, overrides, "conf"),
        "cmake": read(CMAKE_PATH, overrides, "cmake"),
        "whispers_doc": read(WHISPERS_DOC, overrides, "whispers_doc"),
        "features_doc": read(FEATURES_DOC, overrides, "features_doc"),
        "config_doc": read(CONFIG_DOC, overrides, "config_doc"),
        "commands_doc": read(COMMANDS_DOC, overrides, "commands_doc"),
    }


# ---- the checks, each a function of the source texts so the mutations reuse them ----

def check_slice_only(src):
    assert SERVICE_PATH.name.startswith("TbHost"), "the service must be a host/TbHost*.cpp"
    assert SERVICE_PATH.parent.name == "host"
    assert 'EXCLUDE REGEX "/forever/src/(slice/[^/]*|host/TbHost[^/]*)\\\\.cpp$"' in src["cmake"], \
        "CMake must keep host/TbHost*.cpp out of the default build"
    assert "${CMAKE_CURRENT_SOURCE_DIR}/forever/src/host/TbHost*.cpp" in src["cmake"], \
        "CMake must add host/TbHost*.cpp in the SLICE1 branch"
    # The TbScripts include is inside the slice block; nothing outside it names the service.
    scripts = src["scripts"]
    include_at = scripts.find('#include "host/TbHostRitualFill.h"')
    assert include_at > 0
    ifdef = scripts.rfind("#ifdef TORTOISEBOTS_SLICE1", 0, include_at)
    assert ifdef > 0 and scripts.rfind("#endif", ifdef, include_at) < ifdef, "the include must sit under #ifdef TORTOISEBOTS_SLICE1"


def check_hooks(src):
    scripts = src["scripts"]
    assert "void OnPacketReceive(WorldSession* session, WorldPacket& packet) override" in scripts
    assert guarded(scripts, "tbhost::ritualfill::OnPacket(session, packet);"), "the packet hook must be slice-guarded"
    assert (scripts.find("TortoiseBots::place::OnPacket(session, packet);")
            < scripts.find("tbhost::ritualfill::OnPacket")), "the fill hooks the same OnPacketReceive, after the place hook"
    assert guarded(scripts, "tbhost::ritualfill::NoteLogout(player);"), "the logout forget must be slice-guarded"
    assert guarded(src["mgr"], "tbhost::ritualfill::Tick(diff);"), "the tick must be slice-guarded"
    tick_at = src["mgr"].find("tbhost::ritualfill::Tick(diff);")
    assert src["mgr"].find("TortoiseBots::chatin::DrainArrivals();") < tick_at, "the tick runs after the chat drain"
    assert "void BotMgr::Update(uint32 diff)" in src["mgr"]


def check_decisions(src):
    service = strip_comments(src["service"])
    for call in ("objuse::MissingUsers(", "objuse::PickFillers(", "objuse::JudgeHold("):
        assert call in service, call
    assert '#include "host/TbObjectUsePure.h"' in service
    pure = src["pure"]
    for forbidden in ("Player.h", "Group.h", "ObjectGuid.h", "GameObject.h", "playerbot/", "Define.h"):
        assert forbidden not in strip_comments(pure), f"the pure header must stay core-free ({forbidden})"


def check_hold_before_use(src):
    service = strip_comments(src["service"])
    hold_at = service.find("RitualHolds().Hold(")
    use_at = service.find("run::tasks::SendGameObjectUse(")
    assert hold_at > 0, "the engine hold must be taken"
    assert use_at > hold_at, "the hold must be taken before the use packet (a held bot's engine is idle)"
    assert "RitualHolds().Release(" in service, "every release must let the engine go"
    assert service.count("ReleaseHold(") >= 3, "release paths: judge, missing bot, logout"


def check_no_core_use(src):
    service = strip_comments(src["service"])
    assert "SendGameObjectUse(" in service
    for forbidden in ("->Use(", "HandleGameObjectUseOpcode", "UseItemAction"):
        assert forbidden not in service, f"the use is the typed packet only ({forbidden})"


def check_auth(src):
    # Ownership, not group membership: the bot's master or the commander its binding names (chat/TbChatIn.cpp's first two
    # answers, and the rule `ritual`/`soulstone` already use). One definition, shared by the fill and every word.
    service = strip_comments(src["service"])
    use = strip_comments(src["use"])
    header = strip_comments(src["header"])
    assert "bool OwnedBy(Player* bot, Player* player);" in header, "the owner rule is declared once"
    assert service.count("bool OwnedBy(Player* bot, Player* player)") == 1, "one ownership check, not a second copy"
    assert "BotMgr::Instance().MasterOf(bot->GetGUID()) == player->GetGUID()" in service, "its master owns it"
    assert "cmd::IsCommandedBy(player, bot)" in service, "the commander its binding names owns it"
    assert "candidate.authorized = OwnedBy(member, initiator);" in service, \
        "the automatic fill takes only the starter's own bots, never another player's"
    assert "Player* initiator = caster;" in service and "MasterOf(caster->GetGUID())" in service, \
        "a bot caster's ritual fills with its master's own bots"
    assert "initiator->GetGroup()" in service, "only the initiator's own group is filled"
    assert "BotMgr::Instance().IsBot(" in service
    # `use`: an owner-only refusal before any object is touched.
    handle_use = use[use.find("bool HandleUse("):use.find("bool HandleRitual(")]
    assert handle_use, "HandleUse is gone"
    assert "ritualfill::OwnedBy(bot, sender)" in handle_use, "`use` is owner-only"
    assert "StillAuthorized" not in handle_use, "a non-owner group member is refused, not obeyed"
    assert '"not-yours"' in handle_use, "the refusal is the module's standard one"


def check_hold_facts(src):
    # Every hold is judged on the same facts: its own combat/death/map, the object's presence/readiness, its owner and the
    # range it began with. Named holds have no private release path (the policy test walks each exit).
    service = strip_comments(src["service"])
    pure = strip_comments(src["pure"])
    for line in ("facts.inCombat = bot->IsInCombat();", "facts.dead = !bot->IsAlive();",
                 "facts.objectPresent = go && go->isSpawned();",
                 "facts.objectReady = go && go->GetGoState() == GO_STATE_READY;",
                 "facts.outOfRange = go && !bot->IsBeingTeleported() && bot->GetDistance(go) > hold.rangeYd;",
                 "facts.ownerPresent = initiator != nullptr;",
                 "facts.ownerAuthorized = OwnedBy(bot, initiator);",
                 "facts.ownerHere = OwnerHere(bot, initiator, hold.mapId);",
                 "facts.ownerWasHere = hold.ownerHere;",
                 "facts.holdElapsed = now - hold.bornMs >= HoldMs();"):
        assert line in service, line
    assert "hold.rangeYd = rangeYd;" in service, "a hold remembers the range it began with"
    assert "hold.ownerHere = OwnerHere(bot, initiator, hold.mapId);" in service, "a hold remembers whether its owner stood with it"
    assert "group->IsMember(owner->GetGUID())" in service and "owner->GetMapId() != mapId" in service, \
        "the owner leaves by leaving the group or the map"
    assert "if (facts.named)" not in pure, "a named hold takes the same exits, not an earlier return"
    assert 'if (!facts.ownerPresent)' in pure and 'if (!facts.ownerAuthorized)' in pure
    assert 'facts.ownerWasHere && !facts.ownerHere' in pure
    assert 'if (!facts.objectPresent)' in pure and 'if (!facts.objectReady)' in pure and 'if (facts.outOfRange)' in pure
    assert 'if (facts.holdElapsed)' in pure, "HoldSeconds is the hard ceiling of every hold"


def check_bot_use_ignored(src):
    service = strip_comments(src["service"])
    assert "PlayerbotAIStorage::Instance().GetBotGuid(player, botGuid)" in service, "the hook drops a bot's own use"
    assert "BotMgr::Instance().IsBot(" in service, "the tick re-checks the sender"


def check_no_sql(src):
    for text in (src["service"], src["header"], src["use"], src["use_header"]):
        stripped = strip_comments(text)
        for forbidden in ("Database", "Query", "SELECT "):
            assert forbidden not in stripped, f"no direct database query ({forbidden})"


def check_disabled_no_record(src):
    # Off: the hook records nothing, and the tick drops what was queued before the switch went off (never replayed on).
    service = strip_comments(src["service"])
    hook_at = service.find("void OnPacket(WorldSession* session, WorldPacket& packet)")
    assert hook_at >= 0
    hook = service[hook_at:]
    gate_at = hook.find("if (!Enabled())")
    record_at = hook.find("Clicks().Record(")
    assert gate_at >= 0 and 0 < record_at and gate_at < record_at, \
        "the packet hook must return before recording when the fill is off"
    tick = service[service.find("void Tick("):]
    lock_at = tick.find("std::lock_guard<std::mutex> guard(ClickLock());")
    clear_at = tick.find("Clicks().SetEnabled(enabled);")
    disabled_at = tick.find('ReleaseAutomatic("disabled");')
    assert 0 <= lock_at < clear_at < disabled_at, "the off path drops queued clicks under the lock"


def check_target_memory(src):
    # A released bot's "already used" record lives on the target while the object fills: a bot is never held twice for one object.
    service = strip_comments(src["service"])
    assert "lastSeenMs" in service, "a target remembers when it was last seen"
    prune = service[service.find("void PruneTargets("):]
    assert prune and "it = Targets().erase(it);" in prune
    remember_at = prune.find("objuse::RemembersTarget(")
    assert remember_at >= 0, "a target nobody holds is kept while its object still fills"
    assert service.count("Targets()[") >= 2, "both the click drain and the channel scan reuse the target"


def check_config(src):
    conf = src["conf"]
    for key, value in (("TortoiseBots.RitualFill.Enable", "0"), ("TortoiseBots.RitualFill.Range", "30"),
                       ("TortoiseBots.RitualFill.HoldSeconds", "120"), ("TortoiseBots.ObjectUse.Commands", "0")):
        assert f"{key} = {value}" in conf, f"{key} = {value} in the template"
    service = strip_comments(src["service"])
    assert 'sConfigMgr->GetBoolDefault("TortoiseBots.RitualFill.Enable", false, true)' in service, \
        "the automatic fill is off in the code fallback"
    block = re.search(r"#\s+TortoiseBots\.RitualFill\.Enable\n(.*?)\n\n", conf, re.S)
    assert block and re.search(r"Default:\s+0\b", block.group(1)), "the template states the fill's off default"
    assert 'sConfigMgr->GetIntDefault("TortoiseBots.RitualFill.Range"' in service
    assert 'sConfigMgr->GetIntDefault("TortoiseBots.RitualFill.HoldSeconds", 120' in service
    addon = src["addon"]
    for feature in ("ritual-fill", "ritual-fill-range", "ritual-fill-hold", "object-use"):
        assert f'"{feature}"' in addon, feature
    assert re.search(r'\{\s*"ritual-fill",\s*"TortoiseBots\.RitualFill\.Enable",\s*true,\s*0,', addon), \
        "TbAddonInfo.cpp lists the fill off by default"
    assert "`TortoiseBots.RitualFill.Enable = 0`" in src["features_doc"], "features.md row reads off"
    assert "`TortoiseBots.RitualFill.Enable` | `0`" in src["config_doc"], "configuration.md default is 0"
    assert "`TortoiseBots.RitualFill.Enable` | `0`" in src["whispers_doc"], "whispers.md default is 0"
    assert "`TortoiseBots.RitualFill.Enable` | `1`" not in src["whispers_doc"] + src["config_doc"], \
        "a page still claims the fill is on by default"


def check_no_engine_key(src):
    # The fill is host-driven: no strategy, action, trigger or value was added, and no slice list changed.
    for name in ("SLICE-W4.txt",):
        assert "TbHostRitualFill" not in (ROOT / "forever" / name).read_text()
        assert "TbHostObjectUse" not in (ROOT / "forever" / name).read_text()
    assert "AiObjectContext" not in strip_comments(src["service"])
    use = strip_comments(src["use"])
    for forbidden in ("creators[", "RegisterStrategy", "RegisterTrigger", "RegisterAction"):
        assert forbidden not in use, f"the chat words add no engine key ({forbidden})"


# ---- round 2: the chat words ----

def check_order_release(src):
    # An explicit order from the OWNER ends the bot's hold, and the line still reaches the engine. It sits before the
    # commands switch: the fill's own holds exist with the words off, and an order must free those too.
    use = strip_comments(src["use"])
    service = strip_comments(src["service"])
    pure = src["pure"]
    header = strip_comments(src["header"])
    orders = strip_comments(src["orders"])
    chat = use[use.find("bool HandleChat("):]
    order_at = chat.find("VerbWord::Kind::Order")
    enabled_at = chat.find("if (!Enabled())")
    assert 0 <= order_at < enabled_at, "an order frees a hold under either setting"
    branch = chat[order_at:enabled_at]
    assert "ou::OrderReleasesHold(true, ritualfill::OwnedBy(bot, sender))" in branch, \
        "the release is the owner's, not any group member's"
    assert "ritualfill::ReleaseForOrder(bot)" in branch
    assert "return false;" in branch, "the order still reaches the engine"
    assert "else if (IsOrderVerb(first))" in pure and "IsOrderVerb(first)" in pure, \
        "a bare party follow/stay/attack is read as an order"
    body = service[service.find("bool ReleaseForOrder("):]
    assert "target->second.used.insert(bot->GetGUID());" in body, \
        "the fill must not pick the bot again for the object it was ordered away from"
    assert 'ReleaseHold(it, "ordered");' in body
    for text in (use, service, header, orders):
        assert "ReleaseNamed" not in text, "one release path, a named hold is not special"
    assert "tbhost::ritualfill::ReleaseForOrder(bot)" in orders


def check_named_holds_outlive_the_fill_switch(src):
    # M2: the fill's off switch releases the fill's own holds and targets; a hold a chat word started keeps going.
    service = strip_comments(src["service"])
    sweep = service[service.find("void ReleaseAutomatic("):]
    assert "objuse::ReleasedWhenFillOff(it->second.named)" in sweep, \
        "the off sweep releases the fill's holds only (the pure decision is tested standalone)"
    assert "inline bool ReleasedWhenFillOff(bool named)" in src["pure"] and "return !named;" in src["pure"]
    tick = service[service.find("void Tick("):]
    disabled_at = tick.find('ReleaseAutomatic("disabled");')
    assert disabled_at >= 0
    after = tick[disabled_at:]
    assert "StepHolds();" in after, "a named hold is stepped with the fill off"
    assert "HoldWantedRituals();" in after, "a `ritual` asked with the fill off is served with it off"
    assert "bool FillEnabled()" in service and "void WantRitualFill(" in service
    use = strip_comments(src["use"])
    ritual = use[use.find("bool HandleRitual("):use.find("bool HandleSoulstone(")]
    assert "if (!ritualfill::FillEnabled())" in ritual and "ritualfill::WantRitualFill(bot, sender)" in ritual, \
        "`ritual` picks its own clickers when the fill is off"
    assert "HoldNamed(" in service[service.find("void HoldWantedRituals("):], \
        "the picked bots are named holds, not the fill's"
    # The other combination: the fill on with the words off. Each switch gates only its own half.
    tick = service[service.find("void Tick("):]
    assert "bool const enabled = Enabled();" in tick and "TickOnce();" in tick, \
        "the fill runs from its own switch, whatever the words' switch says"
    chat = use[use.find("bool HandleChat("):]
    tail = chat[chat.find("if (!Enabled())"):]
    assert "HandleRitual(" in tail and "HandleSoulstone(" in tail and "HandleUse(" in tail, \
        "the words sit behind TortoiseBots.ObjectUse.Commands, so the fill works with them off"


def check_run_refusal(src):
    # A bot in a running dungeon run is the run's: `use`, `ritual` and `soulstone` answer `in-run` and hold nothing.
    use = strip_comments(src["use"])
    service = strip_comments(src["service"])
    pure = strip_comments(src["pure"])
    assert '#include "host/run/TbRunHooks.h"' in use, "the run's own query is used, not a new one"
    handle_use = use[use.find("bool HandleUse("):use.find("bool HandleRitual(")]
    assert "run::BotInRunningRun(bot)" in handle_use and '"in-run"' in handle_use
    ritual = use[use.find("bool HandleRitual("):use.find("bool HandleSoulstone(")]
    assert "facts.inRun = TortoiseBots::run::BotInRunningRun(bot);" in ritual
    soulstone = use[use.find("bool HandleSoulstone("):use.find("bool HandleChat(")]
    assert "facts.inRun = TortoiseBots::run::BotInRunningRun(bot);" in soulstone
    assert pure.count('if (facts.inRun)') == 2 and pure.count('"in-run"') == 2
    assert "candidate.inRun = TortoiseBots::run::BotInRunningRun(member);" in service, \
        "the fill keeps its own run exclusion"


def check_hold_range(src):
    # A hold's range is its distance: a named hold takes kObjectUseYd through one function, so a zero there releases the bot
    # on its first step (the policy test proves the value, this proves the live call).
    service = strip_comments(src["service"])
    pure = src["pure"]
    assert "HoldRangeYd(true, TortoiseBots::objuse::kObjectUseYd)" in service, "HoldNamed assigns the named range"
    assert "inline float HoldRangeYd" in pure and "return named ? kObjectUseYd : fillRange;" in pure
    assign = service[service.find("bool HoldNamed("):service.find("bool FillEnabled(")]
    assert "objuse::HoldRangeYd(" in assign and "NowMs());" in assign


def check_click_queue_bound(src):
    # Every real player's use went into an unbounded queue; now it is capped (oldest dropped) and only a clicker who can be
    # joined by a bot is recorded.
    pure = src["pure"]
    service = strip_comments(src["service"])
    assert "inline constexpr std::size_t kClickQueueCap" in pure
    assert "if (items.size() >= cap)" in pure and "items.erase(items.begin());" in pure
    assert "std::size_t cap = kClickQueueCap;" in pure
    assert "bool PlayerHasBots(" in service
    drain = service[service.find("void DrainClicks("):service.find("void ScanOwnedRituals(")]
    assert "!PlayerHasBots(player)" in drain, "a clicker with no bots in reach is dropped"
    assert "BotGuids()" in service and "MasterOf(guid) == player->GetGUID()" in service, \
        "a bot owner counts even when it is not grouped with its bots"
    assert "group->GetMembers()" in service

def check_chat_slice_only(src):
    assert USE_PATH.exists() and USE_PATH.name.startswith("TbHost") and USE_PATH.parent.name == "host"
    chat = src["chat"]
    assert guarded(chat, '#include "host/TbHostObjectUse.h"'), "the chat hook includes the service under the slice guard"
    for call in ("tbhost::objuse::HandleChat(receiver, sender, false, line.text)",
                 "tbhost::objuse::HandleChat(member, sender, true, line.text)",
                 "tbhost::objuse::HandleChat(bot, sender, kind != KindWhisper, text)"):
        assert guarded(chat, call, span=2000), f"the claim must be slice-guarded: {call}"


def check_claim_before_inbox(src):
    chat = src["chat"]
    whisper = chat.find("tbhost::objuse::HandleChat(receiver, sender, false, line.text)")
    assert 0 < whisper < chat.find("Consider(receiver, sender, line.kind"), "a whisper is claimed before the inbox push"
    party = chat.find("tbhost::objuse::HandleChat(member, sender, true, line.text)")
    assert 0 < party < chat.find("Consider(member, sender, line.kind"), "a party/raid line is claimed before the inbox push"
    hear = chat.find("tbhost::objuse::HandleChat(bot, sender, kind != KindWhisper, text)")
    assert 0 < hear < chat.find("Consider(bot, sender, kind, LANG_UNIVERSAL"), "`.tb hear` runs the same claim"


def check_chat_decisions(src):
    use = strip_comments(src["use"])
    assert '#include "host/TbObjectUsePure.h"' in use
    for call in ("ou::ParseVerbWord(", "ou::ParseObjectWord(", "ou::NameMatches(", "ou::JudgeRitual(",
                 "ou::JudgeSoulstone(", "ou::kObjectUseYd"):
        assert call in use, call
    assert "ou::OrderReleasesHold(" in use, "the order release is a decision of the pure header"


def check_bare_party_use(src):
    use = strip_comments(src["use"])
    assert "ou::ParseObjectWord(party, text, bot->GetName())" in use, "the party word is matched for this bot only"
    assert "if (!word.claimed)" in use, "an unclaimed word is left to the engine (bare party `use` is its item use)"


def check_ritual_owner(src):
    use = strip_comments(src["use"])
    for needle in ("ou::JudgeRitual(", "facts.authorized", "facts.targetInGroup", "facts.targetIsSelf",
                   "facts.sameMapWithin40", "facts.canEnter", "Map::PlayerCannotEnter("):
        assert needle in use, needle
    assert "facts.authorized = ritualfill::OwnedBy(bot, sender)" in use, "ritual is master or commander only"
    assert "CastSpell(target, spellId" in use, "the core cast is used"
    assert '"summoning "' in use and '" more needed"' in use


def check_soulstone(src):
    use = strip_comments(src["use"])
    assert "facts.authorized = ritualfill::OwnedBy(bot, sender)" in use, "soulstone is master or commander only"
    assert "PickSoulstoneItem(" in use
    assert "CastItemUseSpell(" in use
    assert '"soulstone on "' in use


def check_named_use(src):
    use = strip_comments(src["use"])
    service = strip_comments(src["service"])
    header = strip_comments(src["header"])
    for call in ("ritualfill::HoldNamed(", "ritualfill::HasRoomForUser(", "ritualfill::ReleaseForOrder("):
        assert call in use, call
    assert "has all its users" in use and '"no \'"' in use and " yards of me" in use and "ou::kObjectUseYd" in use
    assert "bool HoldNamed(" in header and "bool HasRoomForUser(" in header and "bool ReleaseForOrder(" in header
    assert "hold.named = true;" in service or "second.named = true;" in service
    orders = strip_comments(src["orders"])
    assert "tbhost::ritualfill::ReleaseForOrder(bot)" in orders, "an accepted player order ends the bot's hold"
    queued_at = orders.find("if (queued && !spec.fromRun && !spec.placeMaintenance && ai::OrderWakesBot(spec.verb))")
    assert 0 < queued_at, "the .bot release needs a queued player order"


def check_default_off(src):
    # A new player-control surface ships off: the code fallback, the template, the add-on row and every page that states
    # the default must agree (the rule the guild-invite and add-on-hint features follow).
    use = strip_comments(src["use"])
    assert 'sConfigMgr->GetBoolDefault("TortoiseBots.ObjectUse.Commands", false, true)' in use, \
        "the chat words are off in the code fallback"
    conf = src["conf"]
    assert re.search(r"^TortoiseBots\.ObjectUse\.Commands = 0$", conf, re.M), "the template ships it off"
    block = re.search(r"#\s+TortoiseBots\.ObjectUse\.Commands\n(.*?)\n\n", conf, re.S)
    assert block and re.search(r"Default:\s+0\b", block.group(1)), \
        "the template states the off default (Default: 0)"
    addon = strip_comments(src["addon"])
    assert re.search(r'\{\s*"object-use",\s*"TortoiseBots\.ObjectUse\.Commands",\s*true,\s*0,', addon), \
        "TbAddonInfo.cpp lists object-use off by default"

    whispers = src["whispers_doc"]
    assert "off by default" in whispers.lower(), "whispers.md states the off default"
    assert "is at its default `1`" not in whispers, "whispers.md still claims the words are on"
    assert "`TortoiseBots.ObjectUse.Commands = 1`" in whispers, "whispers.md names the switch-on value"
    assert "TortoiseBots.ObjectUse.Commands = 0" in src["features_doc"], "features.md row reads off"
    assert "`TortoiseBots.ObjectUse.Commands` | `0`" in src["config_doc"], "configuration.md default is 0"
    assert "`TortoiseBots.ObjectUse.Commands` is `1` (the template's default)" not in src["commands_doc"], \
        "TB-COMMANDS.md still claims the words are on"
    assert "`TortoiseBots.ObjectUse.Commands = 0`" in src["commands_doc"], "TB-COMMANDS.md states the off default"


class Wiring(unittest.TestCase):
    def test_slice_only(self):
        check_slice_only(sources())

    def test_hooks(self):
        check_hooks(sources())

    def test_decisions(self):
        check_decisions(sources())

    def test_hold_before_use(self):
        check_hold_before_use(sources())

    def test_no_core_use(self):
        check_no_core_use(sources())

    def test_auth(self):
        check_auth(sources())

    def test_combat_release(self):
        check_hold_facts(sources())

    def test_bot_use_ignored(self):
        check_bot_use_ignored(sources())

    def test_no_sql(self):
        check_no_sql(sources())

    def test_disabled_no_record(self):
        check_disabled_no_record(sources())

    def test_target_memory(self):
        check_target_memory(sources())

    def test_config(self):
        check_config(sources())

    def test_no_engine_key(self):
        check_no_engine_key(sources())

    def test_chat_slice_only(self):
        check_chat_slice_only(sources())

    def test_claim_before_inbox(self):
        check_claim_before_inbox(sources())

    def test_chat_decisions(self):
        check_chat_decisions(sources())

    def test_bare_party_use(self):
        check_bare_party_use(sources())

    def test_ritual_owner(self):
        check_ritual_owner(sources())

    def test_soulstone(self):
        check_soulstone(sources())

    def test_named_use(self):
        check_named_use(sources())

    def test_default_off(self):
        check_default_off(sources())

    def test_order_release(self):
        check_order_release(sources())

    def test_named_holds_outlive_the_fill_switch(self):
        check_named_holds_outlive_the_fill_switch(sources())

    def test_run_refusal(self):
        check_run_refusal(sources())

    def test_hold_range(self):
        check_hold_range(sources())

    def test_click_queue_bound(self):
        check_click_queue_bound(sources())


class Policy(unittest.TestCase):
    """The decisions themselves: the standalone C++ test behind the same gate."""

    def test_policy_cases_run(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("no g++ on PATH")
        with tempfile.TemporaryDirectory() as tmp:
            binary = pathlib.Path(tmp) / "test_object_use_policy"
            built = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-I", str(ROOT),
                                    str(ROOT / "forever/tools/test_object_use_policy.cpp"), "-o", str(binary)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("0 failed", ran.stdout)


@unittest.skipUnless(os.environ.get("OBJECT_USE_MUTATE") == "1", "mutations are run on purpose: OBJECT_USE_MUTATE=1")
class Mutations(unittest.TestCase):
    """Each check must fail on a broken tree: the mutation is the smallest change that removes the guarantee."""

    def assertFails(self, fn):
        with self.assertRaises(AssertionError):
            fn(self.src)

    def mutate(self, key, old, new):
        assert old in self.src[key], old
        self.src[key] = self.src[key].replace(old, new, 1)

    def setUp(self):
        self.src = sources()

    def test_hold_after_use(self):
        self.mutate("service", "    TortoiseBots::RemoteCommander::RitualHolds().Hold(GuidKeyCompat(bot->GetGUID()));\n", "")
        self.assertFails(check_hold_before_use)

    def test_hold_release_dropped(self):
        self.mutate("service", "TortoiseBots::RemoteCommander::RitualHolds().Release(", "/* released */ (")
        self.assertFails(check_hold_before_use)

    def test_release_on_combat_dropped(self):
        self.mutate("service", "facts.inCombat = bot->IsInCombat();\n", "")
        self.assertFails(check_hold_facts)

    def test_named_hold_unbounded(self):
        self.mutate("pure", "    if (facts.releasedByCommand)\n", "    if (facts.named)\n        return { false, \"held\" };\n    if (facts.releasedByCommand)\n")
        self.assertFails(check_hold_facts)

    def test_hold_timeout_dropped(self):
        self.mutate("pure", "    if (facts.holdElapsed)\n", "")
        self.assertFails(check_hold_facts)

    def test_auth_skipped(self):
        self.mutate("service", "    return TortoiseBots::BotMgr::Instance().MasterOf(bot->GetGUID()) == player->GetGUID()\n"
                               "        || TortoiseBots::cmd::IsCommandedBy(player, bot);",
                    "    return TortoiseBots::chatin::StillAuthorized(bot, player);")
        self.assertFails(check_auth)

    def test_fill_takes_any_group_member(self):
        self.mutate("service", "candidate.authorized = OwnedBy(member, initiator);",
                    "candidate.authorized = true;")
        self.assertFails(check_auth)

    def test_use_takes_any_group_member(self):
        self.mutate("use", "    if (!ritualfill::OwnedBy(bot, sender))\n",
                    "    if (!TortoiseBots::chatin::StillAuthorized(bot, sender))\n")
        self.assertFails(check_auth)

    def test_use_refusal_dropped(self):
        self.mutate("use", '        Tell(bot, sender, "not-yours");            // a group member is not the bot\'s owner\n', "")
        self.assertFails(check_auth)

    def test_slice_guard_dropped(self):
        self.mutate("scripts", GUARD + "\n        // #14: a real player's use of a multi-user object; the packet is only read here "
                    "(host/TbHostRitualFill.h).\n        tbhost::ritualfill::OnPacket(session, packet);\n",
                    "        tbhost::ritualfill::OnPacket(session, packet);\n")
        self.assertFails(check_hooks)

    def test_core_use_dropped_in(self):
        self.mutate("service", "TortoiseBots::run::tasks::SendGameObjectUse(bot, go)", "go->Use(bot)")
        self.assertFails(check_no_core_use)

    def test_disabled_records_clicks(self):
        self.mutate("service", "    if (!Enabled())\n        return;", "")
        self.assertFails(check_disabled_no_record)

    def test_disabled_queue_not_cleared(self):
        self.mutate("service", "Clicks().SetEnabled(enabled);", "")
        self.assertFails(check_disabled_no_record)

    def test_target_dropped_on_release(self):
        self.mutate("service",
                    "        if (TortoiseBots::objuse::RemembersTarget(go && go->isSpawned(), go && go->GetGoState() == GO_STATE_READY,\n"
                    "            seenAgoMs, TortoiseBots::objuse::kTargetMemoryMs))\n"
                    "        {\n            ++it;\n            continue;\n        }\n",
                    "")
        self.assertFails(check_target_memory)

    def test_claims_bare_party_use(self):
        self.mutate("use", "    if (!word.claimed)\n        return false;",
                    "    if (false)\n        return false;")
        self.assertFails(check_bare_party_use)

    def test_ritual_owner_check_dropped(self):
        self.mutate("use", "    facts.targetInGroup = target != nullptr && target != bot && bot->GetGroup() && bot->GetGroup()->IsMember(target->GetGUID());\n", "")
        self.mutate("use", "    facts.targetIsSelf = target != nullptr && target == bot;\n", "")
        self.assertFails(check_ritual_owner)

    def test_code_fallback_on(self):
        self.mutate("use", '"TortoiseBots.ObjectUse.Commands", false', '"TortoiseBots.ObjectUse.Commands", true')
        self.assertFails(check_default_off)

    def test_template_switched_on(self):
        self.mutate("conf", "TortoiseBots.ObjectUse.Commands = 0", "TortoiseBots.ObjectUse.Commands = 1")
        self.assertFails(check_default_off)

    def test_fill_code_fallback_on(self):
        self.mutate("service", '"TortoiseBots.RitualFill.Enable", false', '"TortoiseBots.RitualFill.Enable", true')
        self.assertFails(check_config)

    def test_fill_template_switched_on(self):
        self.mutate("conf", "TortoiseBots.RitualFill.Enable = 0", "TortoiseBots.RitualFill.Enable = 1")
        self.assertFails(check_config)

    def test_order_release_dropped(self):
        self.mutate("use", "        if (ou::OrderReleasesHold(true, ritualfill::OwnedBy(bot, sender)))\n"
                           "            ritualfill::ReleaseForOrder(bot);\n", "")
        self.assertFails(check_order_release)

    def test_order_release_takes_any_member(self):
        self.mutate("use", "ou::OrderReleasesHold(true, ritualfill::OwnedBy(bot, sender))",
                    "ou::OrderReleasesHold(true, true)")
        self.assertFails(check_order_release)

    def test_party_bare_order_ignored(self):
        self.mutate("pure", "    else if (IsOrderVerb(first))\n        classify(first, afterFirst);\n", "")
        self.assertFails(check_order_release)

    def test_order_release_lets_the_fill_rehold(self):
        self.mutate("service", "        target->second.used.insert(bot->GetGUID());\n", "")
        self.assertFails(check_order_release)

    def test_fill_sweep_takes_named_holds(self):
        self.mutate("pure", "    return !named;", "    return true;")
        self.assertFails(check_named_holds_outlive_the_fill_switch)

    def test_use_run_refusal_dropped(self):
        self.mutate("use", "    if (TortoiseBots::run::BotInRunningRun(bot))\n    {\n"
                           '        Tell(bot, sender, "in-run");               // the run drives this bot\'s next move, a hold would freeze it\n'
                           "        return true;\n    }\n", "")
        self.assertFails(check_run_refusal)

    def test_named_range_zero(self):
        self.mutate("pure", "return named ? kObjectUseYd : fillRange;", "return named ? 0.0f : fillRange;")
        self.assertFails(check_hold_range)

    def test_click_cap_dropped(self):
        self.mutate("pure", "        if (items.size() >= cap)\n            items.erase(items.begin());", "")
        self.assertFails(check_click_queue_bound)

    def test_click_filter_dropped(self):
        self.mutate("service", " || !PlayerHasBots(player)", "")
        self.assertFails(check_click_queue_bound)


if __name__ == "__main__":
    unittest.main()
