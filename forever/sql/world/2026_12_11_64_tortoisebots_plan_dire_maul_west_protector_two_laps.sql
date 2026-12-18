-- Dire Maul West (dire_maul_west), leg 0, after the dmw-r6a-0538 live run (2026-12-11, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1): seq 4 (the outer ring's Protector) paused after its one-lap wait (306 s), because its pass came while the
-- party still fought seq 1's Protector (the ring's four walk one edge apart) and another patrol held the row; a pass through
-- the stand's shot is about 11 s of the ring's 248 s lap, so a one-lap wait can end with no pass at all.
-- The run now waits two laps of a patroller whose wait ends in a pause (a row's timeout_s still caps it), so the outer ring's
-- four rows (seq 1, 4, 7, 10: two laps 605 s) get the plan limit 600 s and the inner ring's four (seq 13, 16, 19, 22: 538 s)
-- 540 s. No other column changes. Pairs with the run part on fix/stand-pull-two-laps.
-- Idempotent: keyed by (plan, leg, seq, kind, entries) with literal values; never edit this file once applied; add a newer
-- migration.

-- dire_maul_west: map 429, 6 legs, 497 steps, 89 pull groups, 272 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `timeout_s` = 600 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 1 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 600 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 4 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 600 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 7 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 600 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 10 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 540 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 13 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 540 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 16 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 540 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 19 AND `kind` = 'pull' AND `entries` = '11459';
UPDATE `ai_dungeon_step` SET `timeout_s` = 540 WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 22 AND `kind` = 'pull' AND `entries` = '11459';
COMMIT;
