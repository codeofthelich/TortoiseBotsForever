-- Dire Maul (north) map 429 boss Captain Kromcrush 14325 had no ai_boss_tactic row at all: the DPS stayed on him while
-- the elite adds he calls beat the party. classic_boss_kromcrush calls two Gordok Reavers 11450 below 50 % hp
-- (CallReavers): at 633.437 482.309, 6 yd from his spawn inside the fight, when he stands over 75 yd from 495.395
-- 482.309; each Reaver attacks a random party member. He also casts Mortal Cleave 22859, a front cleave (SmartAI 14325).
-- The five-man tactics policy already runs on 429 (BossTacticsFiveManPolicy.h FiveManMap: 429; kinds interrupt,
-- kill_first, behind, avoid_cast, dispel_priority), and the VanCleef row (36, 639, 'kill_first', 636) is the precedent.
-- Intimidating Shout 19134 is not an interruptible cast, so it gets no interrupt row; the cleave is a front cone, so
-- non-tanks leave that side (no avoid_cast row).
--
-- Idempotent: deletes the map 429 / boss 14325 rows and writes them again; never edit this file once applied.

START TRANSACTION;
DELETE FROM `ai_boss_tactic` WHERE `map` = 429 AND `boss_entry` = 14325;
INSERT INTO `ai_boss_tactic` (`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `comment`) VALUES
(429, 14325, 'kill_first', 11450, 0, 1, 0, 'Captain Kromcrush: the two Gordok Reavers 11450 he calls below 50 percent (CallReavers, classic_boss_kromcrush) die first'),
(429, 14325, 'behind', 0, 22859, 0, 10, 'Captain Kromcrush: Mortal Cleave 22859 front cleave (SmartAI 14325)');
COMMIT;
