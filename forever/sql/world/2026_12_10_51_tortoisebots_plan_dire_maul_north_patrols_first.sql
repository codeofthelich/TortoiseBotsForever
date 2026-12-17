-- dire_maul_north: map 429, 5 legs, 166 steps, 69 pull groups, 240 unit rows (no step added or dropped)
--
-- The live run dmn-fall-1942 (2026-12-10, level 58) had Guard Mol'dar down with no pause but two wipes at step 11. Both
-- Mastiff loops pass 15.0 and 15.5 yd from the floor stand 337.0 10.93 -19.4 and through pull group 16 itself, so one patrol
-- walked into the stand and the other into the group 16 fight (the tank at 43 % after 8 s; three deaths to a Mastiff, two to a
-- Mage-Lord); a group 16 Brute left alive after the wipe return then stood 8.6 yd from the group 18 stand at step 20.
--
-- The fix: leg 0 seq 14 (pull group 3) and seq 17 (pull group 10) take seq 11 and 14 with their unit rows, and pull group 16
-- (seq 11) takes seq 17, so both patrols are shot from the same floor stand before pull group 16 and the pack dies clean
-- before the group 18 stand. Seq 10, 12, 13, 15 and 16 (the stands and rests at 337.0 10.93 -19.4) stay.
--
-- Idempotent: keyed by (plan, leg, seq); the point guards keep a second run from matching a rotated row. Seq 912 parks the
-- patrol a replay still holds at seq 11 (a state before the loop-floor swap), so the file applies in either order.
-- Never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `seq` = 911
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `kind` = 'pull' AND `entries` = '11441,11444';
UPDATE `ai_dungeon_step` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `kind` = 'pull' AND `entries` = '13036'
AND ABS(`x` - 351.73) < 0.01 AND ABS(`y` - 16.324) < 0.01;
UPDATE `ai_dungeon_step` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 17 AND `kind` = 'pull' AND `entries` = '13036'
AND ABS(`x` - 351.73) < 0.01 AND ABS(`y` - 16.324) < 0.01;
UPDATE `ai_dungeon_step` SET `seq` = 11,
`comment` = 'pull group 3 (Mastiff patrol); stand pull from seq 10, patrols first (dmn-fall-1942)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 14 AND `kind` = 'pull' AND `entries` = '13036'
AND ABS(`x` - 352.021) < 0.01 AND ABS(`y` - 19.014) < 0.01;
UPDATE `ai_dungeon_step` SET `seq` = 14,
`comment` = 'pull group 10 (Mastiff patrol); stand pull from seq 13, patrols first (dmn-fall-1942)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 912;
UPDATE `ai_dungeon_step` SET `seq` = 17,
`comment` = 'pull group 16; stand pull from seq 16, after both Mastiff patrols (dmn-fall-1942)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 911;
UPDATE `ai_dungeon_step_unit` SET `seq` = 911
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 11441;
UPDATE `ai_dungeon_step_unit` SET `seq` = 911
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 11444;
UPDATE `ai_dungeon_step_unit` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 13036
AND ABS(`x` - 371.896) < 0.01 AND ABS(`y` - (-38.105)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 13036
AND ABS(`x` - 371.063) < 0.01 AND ABS(`y` - (-40.397)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 13036
AND ABS(`x` - 374.062) < 0.01 AND ABS(`y` - (-39.045)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11 AND `entry` = 13036
AND ABS(`x` - 366.174) < 0.01 AND ABS(`y` - (-33.363)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 912
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 17 AND `entry` = 13036;
UPDATE `ai_dungeon_step_unit` SET `seq` = 11
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 14 AND `entry` = 13036
AND ABS(`x` - 412.386) < 0.01 AND ABS(`y` - (-46.19)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 11
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 14 AND `entry` = 13036
AND ABS(`x` - 417.902) < 0.01 AND ABS(`y` - (-49.202)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 11
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 14 AND `entry` = 13036
AND ABS(`x` - 413.741) < 0.01 AND ABS(`y` - (-41.023)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 11
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 14 AND `entry` = 13036
AND ABS(`x` - 418.952) < 0.01 AND ABS(`y` - (-43.809)) < 0.01;
UPDATE `ai_dungeon_step_unit` SET `seq` = 14
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 912;
UPDATE `ai_dungeon_step_unit` SET `seq` = 17
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 911;
COMMIT;
