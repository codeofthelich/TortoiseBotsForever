-- Dire Maul West (dire_maul_west) leg 2 after the dmw-full1-1051 full run (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1
-- LosPull=1; plan done 611/611 in 141 min): the leg-2 detour to "pull group 14" walked the party down the east stairs and west
-- across the live lower hall (z -4.3). At global step 340 = (2,110), on the walk 91.0 522.667 -> 21.333 554.667, Eldreth Spirits
-- 11472 killed the mage, the priest, the rogue and the hunter (80.2 541.2 / 67.0 549.5 / 81.5 538.8 / 59.1 561.3) and Magister
-- Kalendris 11487 (spawn 41.478 577.871) killed the tank twice (45.7 567.7, 40.3 577.3): one wipe, one back-off pause, one help.
-- The hall's Spirit packs (groups 3, 4, 12) and Kalendris are only pulled in leg 3 ((3,17)-(3,19), (3,60), (3,61)).
-- The detour has no target: group 14 = (2,112) lists the Eldreth Spectres 20300214/15/13 of the lower-hall ring, and the whole
-- six-Spectre ring dies in leg 1 since 2026_12_13_15 (stand pulls (1,15)-(1,27)); the run read it as "not-cleared: no member of
-- the step matched a spawn" (dmw-full1-1051 step 342). (2,104) and (2,122) are the same point (124.8 539.2 29.83, the gallery's
-- east end), so the stair descent, the hall walk, the dead pull and the way back, (2,105)-(2,121), go: the party now turns at
-- the gallery's east end and walks west to group 16 as before.
-- Deleted: leg 2 seq 105-121 (17 step rows: 16 moves and the pull (2,112)), the 3 unit rows of (2,112). Kept with a new comment
-- only: (2,101) and (2,104). Leg 2 keeps a seq gap 105-121 (as stratholme_live leg 0 has no seq 159); no other (leg, seq) moves.
-- Global steps: old 0-334 unchanged; old 352 and later are now 17 lower (old 352 = new 335, Kalendris (3,61) old 460 = new 443).
-- Idempotent: DELETE of fixed rows and two UPDATEs of fixed rows; never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 594 steps, 112 pull groups, 297 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 105 AND 121;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 105 AND 121;
UPDATE `ai_dungeon_step` SET `comment` = 'east gallery walk east, so group 16 is walked in from the east (the old group 14 detour through the live lower hall is gone, dmw-full1-1051 step 340)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 101;
UPDATE `ai_dungeon_step` SET `comment` = 'east gallery east end: turn here and walk back west on the south line (no stair descent: group 14''s ring Spectres die in leg 1)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 104;
COMMIT;
