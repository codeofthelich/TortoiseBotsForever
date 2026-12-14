-- dire_maul_north: map 429, 5 legs, 187 steps, 73 pull groups, 235 unit rows
--
-- The live run dmn-krom2-0147 (2026-12-14, level 60, from global step 171) died twice at step 176 (leg 3), boss Captain
-- Kromcrush 14325 at 627.59 481.72: no rest row stood before it, so the party came straight from group 9's wipe-return.
-- Below 50 % hp classic_boss_kromcrush calls two Gordok Reavers 11450 (CallReavers, TEMPSUMMON, 5 min): at 495.395
-- 482.309 when he stands within 75 yd of that point, else at 633.437 482.309, 6 yd from his own spawn inside the fight;
-- each Reaver attacks a random party member. He also casts Mortal Cleave 22859 (15-20 s) and Intimidating Shout 19134.
-- The first two tries: tank Dkwar killed by a Reaver at 606.7 473.5, then Dkpri, Dkmag, Dkrog, Dkhun by Kromcrush
-- (wipe 1: Kromcrush 55 %, a Reaver 89 %); try 2 rested to full, yet Dkpri died first and Dkhun to a Reaver (wipe 2).
-- Try 3 pulled the healer 52.3 yd from the tank; the tank died to Kromcrush. 18 deaths, 2 wipes, 2 pauses.
-- map 429 has no ai_boss_tactic row at all, so the DPS stayed on Kromcrush while two elite Reavers beat the healer and
-- the tank, whose heals Mortal Cleave cuts; the boss tactics rows are in 2026_12_14_46.
--
-- The fix: a full rest row (flags 1048576) before the boss, on stand B 537.61 483.58, 90.0 yd 3D from his spawn, the
-- point the party already stands on after group 9; the boss row moves to seq 22 unchanged.
--
-- Idempotent: deletes leg 3 seq >= 21 (units first) and writes the same rows; never edit this file once applied; add a
-- newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 21;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 21;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 3, 21, 'rest', 0, 537.61, 483.58, 29.73, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before Captain Kromcrush (he calls two elite Reavers below 50 %), on the seq 19 stand B, 90.0 yd from him (dmn-krom2-0147 step 176)', 0),
('dire_maul_north', 3, 22, 'boss', 14325, 627.59, 481.721, 29.463, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 3, 22, 0, 14325, 627.59, 481.721, 29.463, 'boss', '');
COMMIT;
