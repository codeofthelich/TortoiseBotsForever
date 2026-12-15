-- Dire Maul West (dire_maul_west), leg 0, lower hall: group 29's rest out of the wandering Eldreth ghosts' reach and its stand
-- with only one ghost in shot (dmw-r9a-1942, 2026-12-11).
-- Group 29 is four Eldreth ghosts, all random wanderers (movetype 1): Phantasm 11475 20300086 (95.7 472.5), Spirits 11472
-- 20300087 (103.3 475.4) and 20300088 (104.2 462.9), Apparition 11471 20300089 (115.8 465.8). The spawn lists carry no wander
-- radius, so every distance here is subject to the wander.
-- Round 1: the priest died at 80.8 451.6 to a Spirit 11472 at t=37, before the party reached the stand. That is the old rest
-- point 79.628 451.385, 26.6 yd from 20300086 and 27.2 yd from 20300088: a wandering ghost came to the resting party, and the
-- stand pull then opened into a fight already on (all five died, 0 kills). Rounds 2-3, after the resume, pulled from the old
-- stand 84.985 449.762 (23.3 yd from 20300088, 25.2 yd from 20300086) and drew all four again, healer first, 0 kills.
-- The rest moves to 72.0 450.0: 32.7 yd from the nearest ghost (20300086), 34.7 yd from 20300088, every living lane 81.9 yd or
-- more, on the floor the party stood on (the run's members stood and died between x 75-99, y 442-456, z -3.5).
-- The stand moves to 87.0 441.0: Spirit 20300088 is the only living hostile within 30 yd (27.9 yd, a unit of the row's own pack
-- and 11.9-12.8 yd from its pack mates), 20300086 32.7 yd, group 28's Phantasm 20300091 32.1 yd and 20300090 37.2 yd, 20300087
-- and 20300089 38.1 yd, every living lane 90.9 yd or more. The stand pull therefore opens on one ghost; the other pack members
-- stand 8-13 yd from the old stand and came with it.
-- Seq 104 (the pull row) and every other row and unit row are unchanged; the counts stay the same.
-- Idempotent: both UPDATEs are keyed by (plan, leg, seq, kind, the old point), so a second run matches no row. Never edit this
-- file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 519 steps, 97 pull groups, 280 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 72.000, `y` = 450.000, `comment` = 'rest to the full lines before pull group 29: 32.7 yd from the nearest Eldreth ghost (at 79.6 451.4 a wandering Spirit 11472 killed the resting priest, dmw-r9a-1942)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 102 AND `kind` = 'rest' AND `x` = 79.628 AND `y` = 451.385 AND `z` = -3.518;
UPDATE `ai_dungeon_step` SET `x` = 87.000, `y` = 441.000, `comment` = 'pull group 29 stand: only Spirit 20300088 in shot (27.9 yd); the other ghosts 32.7 yd or more, group 28 32.1 yd or more (from 84.985 449.762 the stand pull drew all four, dmw-r9a-1942)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 103 AND `kind` = 'move' AND `x` = 84.985 AND `y` = 449.762 AND `z` = -3.518;
COMMIT;
