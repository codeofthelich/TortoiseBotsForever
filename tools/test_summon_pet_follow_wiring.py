"""Wiring pins for the summon pet hand-over.

The rules are pure and tested in tools/test_summon_pet_follow_policy.cpp (a live pet of a bot, nothing already pending, and
a landing the core will resummon at; everything else keeps today's behaviour). These pins prove the live summon code feeds
those facts and hands the pet to the core's own relocation before its TeleportTo, and gives it back when TeleportTo refuses:
the one shared teleport (forever/src/host/TbH4.cpp), which `.bot summon`, the summon service and `.tb tele` all use.
Run: python3 -m unittest tools/test_summon_pet_follow_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
TELEPORT = (ROOT / "forever/src/host/TbH4.cpp").read_text()
POLICY = (ROOT / "ai/playerbot/SummonPetFollowPolicy.h").read_text()


def function(text, signature):
    start = text.index(signature)
    end = text.index("\n}\n", start)
    return text[start:end]


def policy_facts(text):
    """The normalised argument list of the one SummonTeleportMovesPet call in text."""
    found = re.findall(r"ai::SummonTeleportMovesPet\((.*?)\);", text, re.S)
    assert len(found) == 1, found
    return re.sub(r"\s+", " ", found[0])


class SummonPetFollowWiring(unittest.TestCase):
    def test_a_summon_hands_the_bot_pet_to_the_core_before_its_teleport(self):
        teleport = function(TELEPORT, "TeleportResult TeleportBotNextTo(")
        self.assertIn("#include \"playerbot/SummonPetFollowPolicy.h\"", TELEPORT)
        self.assertIn("source->UnsummonPetTemporaryIfAny();", teleport,
            "a summoned bot leaves a live pet behind; it walks through the instance to its owner and pulls mobs")
        # The pet is read before it is handed over, and the decision is the pure policy.
        pet = teleport.index("Pet* const pet = source->GetPet();")
        decide = teleport.index("ai::SummonTeleportMovesPet(")
        unsummon = teleport.index("source->UnsummonPetTemporaryIfAny();")
        call = teleport.index("source->TeleportTo(destination, options")
        self.assertLess(pet, decide)
        self.assertLess(decide, unsummon)
        self.assertLess(unsummon, call)
        # Handed over only while the policy says so.
        self.assertLess(teleport.rindex("if (petFollows)", 0, unsummon), unsummon)
        # The hand-over is the summon's, not every teleport's: `.tb tele` keeps the core's own pet rule.
        self.assertIn("if (movePet)", teleport)
        self.assertIn("bool movePet, bool joinDestParty, bool markPractice)", TELEPORT)
        # TeleportTo refusing gives the pet back before the refusal is reported.
        self.assertIn("source->ResummonPetTemporaryUnSummonedIfAny();", teleport,
            "a refused summon teleport must give the bot its pet back")
        resummon = teleport.index("source->ResummonPetTemporaryUnSummonedIfAny();")
        self.assertLess(call, resummon)
        self.assertLess(resummon, teleport.index("return refuse(", call))
        # The facts: the bot's pet, alive, nothing pending, and a landing the core resummons at.
        facts = policy_facts(teleport)
        self.assertIn("pet != nullptr", facts)
        self.assertIn("pet && pet->IsAlive()", facts)
        self.assertIn("source->GetTemporaryUnsummonedPetNumber() == 0", facts)
        self.assertIn("!source->IsPetNeedBeTemporaryUnsummoned()", facts)

    def test_a_cross_map_teleport_waits_for_a_loading_pet(self):
        teleport = function(TELEPORT, "TeleportResult TeleportBotNextTo(")
        self.assertIn('#include "host/TbPetHelpers.h"', TELEPORT)
        self.assertIn("source->GetMapId() != (landing ? landing->GetMapId() : dest->GetMapId()) && tbhost::pet::PetLoadPending(source)", teleport)
        # Refused before the party join, so the refusal leaves nothing changed.
        self.assertLess(teleport.index("tbhost::pet::PetLoadPending(source)"), teleport.index("GroupWith(source->GetGUID()"))
        self.assertIn('refuse("pet-loading"', teleport)
        # The guid is set before the Pet object exists; a map change now would cancel the load and lose the pet.
        self.assertLess(teleport.index("tbhost::pet::PetLoadPending(source)"),
                        teleport.index("ai::SummonTeleportMovesPet("))

    def test_the_summon_service_asks_for_the_pet_hand_over(self):
        service = (ROOT / "forever/src/host/TbHostSummon.cpp").read_text()
        self.assertIn("h4::TeleportBotNextTo(bot, origin, false, rec, &landing, allowCombat, allowDeadDestination, true,",
            service,
            "`.bot summon` and the invite-accept summon must move the pet too")

    def test_the_policy_keeps_every_refusal(self):
        self.assertIn("if (!hasPet || !petAlive)", POLICY)
        self.assertIn("return noPetPending && coreWillResummon;", POLICY)


if __name__ == "__main__":
    unittest.main()
