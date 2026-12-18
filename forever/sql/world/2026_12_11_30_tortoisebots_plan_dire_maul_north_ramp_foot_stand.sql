-- dire_maul_north: map 429, 5 legs, 166 steps, 69 pull groups, 240 unit rows (no step added or dropped)
--
-- The live run dmn-r7-0039 (2026-12-11, level 58) reached Guard Mol'dar but lost all five at step 11: the first Mastiff patrol
-- walked into the floor stand 337.0 10.93 -19.4 (15 yd from both loops) before the stand pull shot it, the fight spread east, and
-- a Brute and a Mage-Lord of pull group 16 (25.7 yd from that stand, inside a fleeing unit's 30 yd call for help) joined before
-- the second patrol was shot on top. The ledge 326.5 9.5 -13.1 is no answer (12 yd above the loop floor: no shot, no way back up).
--
-- The fix: leg 0 seq 10 and seq 13 (the stands of the two patrol pulls) and seq 12 (the rest between them) move to the seq 31
-- point 333.333 -3.2 -17.585, the foot of the south-west ramp: 38.0 yd (3D) from pull group 16, 19.3 and 19.9 yd flat from the two
-- loops (a patrol that walks in meets the party there, far from group 16). Seq 15/16 (rest and stand for pull group 16, after both
-- patrols) stay on 337.0 10.93 -19.4.
--
-- Idempotent: keyed by (plan, leg, seq, kind, the old point); never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 333.333, `y` = -3.200, `z` = -17.585,
`comment` = 'pull stand for the first Mastiff patrol: the seq 31 ramp foot, 38 yd from pull group 16 (dmn-r7-0039)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 10 AND `kind` = 'move'
AND ABS(`x` - 337.0) < 0.01 AND ABS(`y` - 10.93) < 0.01;
UPDATE `ai_dungeon_step` SET `x` = 333.333, `y` = -3.200, `z` = -17.585
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 12 AND `kind` = 'rest'
AND ABS(`x` - 337.0) < 0.01 AND ABS(`y` - 10.93) < 0.01;
UPDATE `ai_dungeon_step` SET `x` = 333.333, `y` = -3.200, `z` = -17.585,
`comment` = 'pull stand for the second Mastiff patrol: the seq 31 ramp foot, 38 yd from pull group 16 (dmn-r7-0039)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 13 AND `kind` = 'move'
AND ABS(`x` - 337.0) < 0.01 AND ABS(`y` - 10.93) < 0.01;
COMMIT;
