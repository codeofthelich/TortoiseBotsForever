-- dire_maul_north: map 429, 5 legs, 186 steps, 73 pull groups, 235 unit rows
--
-- The live run dmn-hw1-1153 (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1, from global 71) lost the ledge-edge Brutes'
-- stand pulls: global 94 (leg 1 seq 27, the Brute 20134821 shot from T 393.333 320.0 9.905) opened with the tank 0.5 yd from
-- T, the add on the party released the tank at 8 s, the Brute's Uppercut (18072) threw it four times (z 11.2, 8.3 yd off the
-- stand), the hold was lifted at 47 % hp and the fight went down onto the ledge: the NEXT edge Brute's formation (0x1f =
-- 20201615, seq 31's row) and a ring Brute formation joined, and two Brute guids killed five members. dmn-r14a-1018 (level
-- 58) wiped on the same row (then seq 26): five Brute formations and two Mage-Lords joined, 18 deaths.
--
-- T is the only point that sees the y 296-298 edge (S2b has no sight of it) and stands 21.9 / 23.8 / 23.1 yd from the three
-- edge laps 801348210 / 802016150 / 802016170 (S2b 26.0 / 27.9 / 27.3), a level 57-58 Brute wakes at 17-19 yd, and the stand
-- leash lets members stand 6 yd off T toward the ledge: the rows must shoot from T and fight at S2b, the rest row right
-- before T (seq 25, 29, 33). The 67108864 bit (kPlanFlagStandPullFightBack) moves the fight, not the shot.
--
-- Only the flags of leg 1 seq 27, 31 and 35 change; no seq, step or unit row is added or removed.
--
-- Idempotent: the UPDATE writes the same flags again; never edit this file once applied, add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `flags` = 83894272
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (27, 31, 35) AND `kind` = 'pull';
COMMIT;
