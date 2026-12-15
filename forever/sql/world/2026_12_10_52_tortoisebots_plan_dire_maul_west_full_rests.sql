-- Dire Maul West (dire_maul_west), leg 0, after the dmw-fall-1942 live run (2026-12-10, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1, 480 rows; stopped at step 87: 1 wipe, 11 deaths). Both losses came right after a hard fight with no full rest
-- in between; neither is a route or reach problem.
-- What the run met:
--   * Step 79 (pull group 18) ended at party min 43 %; step 80 (pull group 19: 14398, 11470, 11469, 2 x 11476) rested 8 s, pulled
--     at once and wiped (Sorcerer 11470 x2, Seether 11469) on the x 70 corridor. After the wipe's revive and a full rest the same
--     pull passed at party min 20 %.
--   * Step 80's second try ended at 20 %, 21 s later step 87 (pull group 29, the stand pull from seq 86) lost four of the party
--     to Eldreth Spirit 11472 within 45 s.
-- The fix: a rest row to the full lines (flags 1048576, kPlanFlagRestFull) before each pull.
--   * Seq 80 is new: the seq 78 point on the lower floor, 56.6 yd flat from the nearest group 19 unit. Group 19's row and its five
--     unit rows move to seq 81 and the seq 81 approach move (65.785 507.038, 7.9 yd before the seq 82 point) is dropped, so no
--     step is added or removed.
--   * Seq 85, the row before the seq 86 stand, is a rest at its own point (79.628 451.385); seq 86 and the seq 87 stand pull stay.
-- Idempotent: keyed by (plan, leg, seq). The move at seq 81 gives up its key first (it is a `move` only on the first run: parked at
-- seq 999 for the DELETE), the pull's UPDATE is guarded by `kind` = 'pull', a second run finds no unit row at seq 80, and the rest
-- INSERT is IGNORE, so a second run writes the same rows. Never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 480 steps, 84 pull groups, 264 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `seq` = 999
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 81 AND `kind` = 'move';
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 999;
UPDATE `ai_dungeon_step_unit` SET `seq` = 81
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 80;
UPDATE `ai_dungeon_step` SET `seq` = 81, `comment` = 'pull group 19; after a full rest (dmw-fall-1942)'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 80 AND `kind` = 'pull';
INSERT IGNORE INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('dire_maul_west', 0, 80, 'rest', 0, 22.067, 453.333, -23.057, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull group 19 (dmw-fall-1942)');
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `flags` = 1048576,
    `comment` = 'rest to the full lines before pull group 29 (dmw-fall-1942)'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 85 AND `kind` = 'move';
COMMIT;
