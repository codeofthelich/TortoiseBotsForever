"""Wiring pins for the missing-reagent answer (`.bot cast` and buff upkeep).

A cast the bags cannot pay for used to fail without a word. The whisper `cast`
now answers with the reagent it lacks, and a buff the bot can never pay for tells
its master the same out of combat, throttled per bot, spell and reagent. The
decision, the wording and the throttle are plain policy in
ai/playerbot/policy/item/MissingReagentPolicy.h, proved by the standalone g++
test tools/test_missing_reagent_policy.cpp, which this file compiles and runs.
The pins below keep both call sites on that policy, keep the out-of-combat and
waiver gates around the buff tell, and keep the manual line that describes them.

Run:
  python3 -m unittest forever/tools/test_missing_reagent_wiring.py
"""
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GENERIC = (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text()
CUSTOM = (ROOT / "ai/playerbot/strategy/actions/CastCustomSpellAction.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/policy/item/MissingReagentPolicy.h").read_text()
CPP_TEST = (ROOT / "tools/test_missing_reagent_policy.cpp").read_text()
DOCS = (ROOT / "docs/play/commands/whispers.md").read_text()
CPP_SOURCE = ROOT / "tools/test_missing_reagent_policy.cpp"


def block(text, start_marker, end_marker):
    start = text.index(start_marker)
    return text[start:text.index(end_marker, start)]


def buff_tell_block(generic):
    return block(generic, "// A buff the bot can never pay for",
                 "    if (!CastSpellAction::Execute(event))")


def whisper_tell_block(custom):
    return block(custom, "    // The first reagent the bot's bags cannot pay for",
                 "// The `cast` the two `.bot service` paths")


def check_policy(policy, cpp_test):
    if "inline ReagentNeed FirstMissing(" not in policy:
        raise AssertionError("the policy header must keep FirstMissing")
    if "inline std::string DescribeNeed(" not in policy:
        raise AssertionError("the policy header must keep DescribeNeed")
    if "class TellThrottle" not in policy:
        raise AssertionError("the throttle belongs to the policy header, not a call site")
    if "static constexpr std::time_t REPEAT_SECONDS = 600;" not in policy:
        raise AssertionError("a tell may repeat only after ten minutes")
    if "std::map<Key, std::time_t> _told;" not in policy:
        raise AssertionError("the throttle must remember one line per key")
    for proof in ("TestFirstShortWins", "TestDescribe", "TestTellThrottle",
                  "TellThrottle::REPEAT_SECONDS"):
        if proof not in cpp_test:
            raise AssertionError("the standalone test must prove %s" % proof)


def check_buff_tell(generic):
    body = buff_tell_block(generic)
    if "&& !bot->IsInCombat()" not in body:
        raise AssertionError("a mid-fight buff must stay silent")
    if "!bot->CanNoReagentCast(buffInfo)" not in body:
        raise AssertionError("a waived reagent cost (preparation, Reagent Economy) must cast as usual")
    if "bot->GetItemCount(itemId)" not in body or "FirstMissing(needs, count)" not in body:
        raise AssertionError("the buff tell must ask the shared policy which reagent is short")
    if "IsMissing(missing)" not in body:
        raise AssertionError("a payable buff must take its normal cast path")
    if ("SharedTellThrottle().Due(bot->GetGUID().GetCounter(), GetSpellID(), missing.itemId,"
            not in body):
        raise AssertionError("the throttle key must name the bot, the spell and the missing reagent")
    if "DescribeNeed(missing, ChatHelper::formatItem(proto).c_str())" not in body:
        raise AssertionError("the tell must render the shared wording with the reagent's count")
    if "ReagentTell" in generic or "MissingReagentTellDue" in generic:
        raise AssertionError("the call site must not keep its own throttle map")


def check_whisper_tell(custom):
    if '#include "playerbot/policy/item/MissingReagentPolicy.h"' not in custom:
        raise AssertionError("the whisper cast must include the missing-reagent policy")
    body = whisper_tell_block(custom)
    if "if (bot->CanNoReagentCast(info))" not in body:
        raise AssertionError("a waived reagent cost must not read as a missing reagent")
    if "return FirstMissing(needs, count);" not in body:
        raise AssertionError("the whisper cast must ask the shared policy")
    if "!ai || !requester || !IsMissing(missing)" not in body:
        raise AssertionError("only a missing reagent may speak; every other refusal stays silent")
    if "DescribeNeed(missing, ChatHelper::formatItem(proto).c_str())" not in body:
        raise AssertionError("the whisper must name the reagent and the count it needs")
    if "first missing" not in body and "first reagent" not in body:
        raise AssertionError("only the first short reagent is named")


def check_docs(docs):
    if "the bot whispers which reagent it lacks" not in docs:
        raise AssertionError("the whisper page must say a failed cast names its missing reagent")
    if "any other refusal stays silent" not in docs:
        raise AssertionError("the whisper page must say every other refusal stays silent")


class MissingReagentWiringTest(unittest.TestCase):
    def test_policy_compiles_and_runs(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "test_missing_reagent_policy"
            subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
                            str(CPP_SOURCE), "-o", str(exe)],
                           check=True, capture_output=True, text=True)
            subprocess.run([str(exe)], check=True, capture_output=True, text=True)

    def test_wiring_intact(self):
        check_policy(POLICY, CPP_TEST)
        check_buff_tell(GENERIC)
        check_whisper_tell(CUSTOM)
        check_docs(DOCS)

    def test_mutations_fail(self):
        with self.assertRaises(AssertionError):
            check_policy(POLICY.replace("class TellThrottle", "class TellCache"), CPP_TEST)
        with self.assertRaises(AssertionError):
            check_policy(POLICY.replace(
                "static constexpr std::time_t REPEAT_SECONDS = 600;",
                "static constexpr std::time_t REPEAT_SECONDS = 5;"), CPP_TEST)
        with self.assertRaises(AssertionError):
            check_policy(POLICY, CPP_TEST.replace("TestTellThrottle", "TestNothing"))
        with self.assertRaises(AssertionError):
            check_buff_tell(GENERIC.replace("&& !bot->IsInCombat()", ""))
        with self.assertRaises(AssertionError):
            check_buff_tell(GENERIC.replace("!bot->CanNoReagentCast(buffInfo)", "true"))
        with self.assertRaises(AssertionError):
            check_buff_tell(GENERIC.replace(
                "SharedTellThrottle().Due(bot->GetGUID().GetCounter(), GetSpellID(), missing.itemId,",
                "SharedTellThrottle().Due(bot->GetGUID().GetCounter(), GetSpellID(), uint32(0),"))
        with self.assertRaises(AssertionError):
            check_buff_tell(GENERIC.replace("IsMissing(missing)", "true"))
        with self.assertRaises(AssertionError):
            check_whisper_tell(CUSTOM.replace('#include "playerbot/policy/item/MissingReagentPolicy.h"', ""))
        with self.assertRaises(AssertionError):
            check_whisper_tell(CUSTOM.replace("if (bot->CanNoReagentCast(info))", "if (false)"))
        with self.assertRaises(AssertionError):
            check_whisper_tell(CUSTOM.replace("!ai || !requester || !IsMissing(missing)",
                                              "!ai || !requester"))
        with self.assertRaises(AssertionError):
            check_docs(DOCS.replace("the bot whispers which reagent it lacks", "the bot stays silent"))


if __name__ == "__main__":
    unittest.main()
