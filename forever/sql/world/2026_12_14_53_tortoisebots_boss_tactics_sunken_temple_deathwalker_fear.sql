-- Sunken Temple (map 109) trash tactic: the Atal'ai Deathwalker 5271 casts Fear 12096 (SmartAI 5271 id 2: 1500 ms cast,
-- 20 yd, 8000 ms; client spell data). A feared tank ran off its stand into Jammal'an in st-full2-1752 and into group 7 in
-- st-r10a-0317, so the five-man tactics (BossTacticsFiveManPolicy.h FiveManMap case 109, kind 'interrupt') interrupt the
-- cast; ScanBossTactics (SliceBossTactics.cpp) matches rows by the entry of any engaged unit, so a trash row works, as the
-- VanCleef and Kromcrush interrupt rows do.
-- Idempotent: deletes the map 109 / 5271 rows and writes them again; never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_boss_tactic` WHERE `map` = 109 AND `boss_entry` = 5271;
INSERT INTO `ai_boss_tactic`
(`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `comment`) VALUES
(109, 5271, 'interrupt', 0, 12096, 0, 0, 'Atal''ai Deathwalker: Fear 12096 (1.5 s cast, 20 yd, 8 s; SmartAI 5271) ran the tank off its stand into Jammal''an (st-full2-1752) and group 7 (st-r10a-0317)');
COMMIT;
