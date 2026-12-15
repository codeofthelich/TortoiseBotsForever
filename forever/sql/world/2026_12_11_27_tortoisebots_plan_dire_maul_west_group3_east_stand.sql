-- Dire Maul West (dire_maul_west), leg 0, after the dmw-r4-2241 live run (2026-12-10, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1, 480 rows, 2 wipes and 2 pauses, both at the start of leg 0).
-- What the run met:
--   * Step 27 (pull group 3) took two Arcane Aberrations 11480 of the next treant pack and the fight drifted 10-26 yd west of
--     the old stand at 56 247 into the pylon guardians 39-40 yd from it; the backline stood between the pack and the pylons.
--   * The same drift is in every earlier run (dmw-full-1813, dmw-2-1715); 2026_12_10_11 moved the stand there, not far enough.
-- The fix: seq 26 is 34 yd east at 90.0 243.67 (-5.49), on the line between the old stand and leg 0 seq 140 (104.905 242.215),
-- so it is on the courtyard floor the plan already walks: 23.9, 29.3 and 30.7 yd from group 3's three units, 72.3-96.1 yd from
-- every 11480/11483. Seq 27 keeps its point, radius, param 30, flags 8192 and unit rows; its comment names the new stand.
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 480 steps, 84 pull groups, 264 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 90.000, `y` = 243.670, `z` = -5.490,
    `comment` = 'pull group 3 stand (east of the pack, 70 yd from the pylon guardians; dmw-r4-2241)'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 26 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 3; stand pull from seq 26 (east stand, dmw-r4-2241)'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 27 AND `kind` = 'pull';
COMMIT;
