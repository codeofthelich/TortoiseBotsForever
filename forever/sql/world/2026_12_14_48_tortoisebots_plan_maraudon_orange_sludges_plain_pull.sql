-- Maraudon (orange) leg 2 after live run maro-full14-0001 (2026-12-14, level 50): the four Creeping Sludges 12222 of formation
--   20054587 are pulled plain, not from a stand.
-- Step 286 of 868 (leg 2 seq 200, "pull sludges approach", pull 69 of 139) is the furthest a run has come: a stand pull (flag
--   8192) of the four sludges (778.7 -145.5, 771.6 -140.8, 783.5 -140.1, 777.3 -136.8, one wake group) from the stand 772.8
--   -170.7 -56.7, after the full rest on it. The stand is on the ramp crest, so the gather held the pull ("the healer has no line
--   of sight to the tank") and let the stand go at about 49 % tank hp (kStandHoldTankHurtPct, runtime/DungeonRunPolicy.h). The tank
--   then fought 20-60 yd back down the ramp, out of the healer's sight: deaths at 758.4 -190.5 -60.6, 776.8 -233.6 -65.4 and
--   762.9 -186.1 (three wipes, the tank dead three times, two back-off pauses; only the four sludges fought). The level-50 segment
--   runs repeat it: maro-sl5a (tank and priest dead, 801.0 -198.6 -76.9), maro-sl6a (tank and rogue dead, 790.3 -212.8 -64.5),
--   maro-sl7a (passed, the tank down to 48-60 %); the healer (773.3 -174.9) and the ranged (776-781 -165.7) died on the crest to
--   the sludges that peeled off.
-- The sludges are slow (speed 0.8) and stand on the cave floor (z -56) that the next rows (287-289) walk: a plain pull has no
--   stand hold to lift and keeps the fight on the flat floor at the pack, where the party keeps sight of the tank. No step is
--   added or dropped: seq 199 stays the party's waiting point (only its comment changes) and seq 198 stays the full rest.
-- Idempotent: every UPDATE is keyed by (plan, leg, seq, kind) with fixed values, so a second run writes the same rows; never edit
--   this file once applied; add a newer migration.
-- maraudon_orange: map 349, 7 legs, 869 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 777.812, `y` = -140.787, `z` = -56.080, `radius` = 6.800, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '12222', `comment` = 'plain pull from the crest waiting point: the stand pull''s hold lifted at ~49% tank hp and the tank fought down the ramp out of the healer''s sight (maro-sl5a/sl6a/full14 step 286)' WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 200 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 772.800, `y` = -170.667, `z` = -56.661, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'waiting point for the sludge pull (no stand: plain pull)' WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 199 AND `kind` = 'move';
COMMIT;
