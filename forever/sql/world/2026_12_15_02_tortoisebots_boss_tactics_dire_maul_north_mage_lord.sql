-- Dire Maul (north) map 429 trash: the Gordok Mage-Lord 11444. Its SmartAI (11444, VMaNGOS spell list 114440) casts
-- Polymorph 13323 on a random member off the top of its threat list every 16-20 s (target 6) and Flamestrike 16102 on a
-- random member every 19-25 s. In dmn-joins1-0040 global 94 the healer's every heal was refused NOT_IN_CONTROL (result 86)
-- for 18 s while it wandered 18 yd off the fight, and the tank died in that window; the tank lost control 7 s and the mage
-- 15 s in the same fight. Neither Gordok entry casts a fear; the Brute's Backhand 6253 is a short stun at low health only.
-- Both casts get an interrupt row (read with AiPlayerbot.DungeonRunInterruptOrder; without it the plain interrupt pass
-- already ranks a polymorph cast first) and the polymorph a cleanse row (AiPlayerbot.DungeonRunAuraTactics, severity 3).
-- No kill_first row: it sends the melee up to 40 yd after a Mage-Lord, and one casting from the y 296-298 edge stands
-- 12-14 yd from the two ring laps, the drift that brought the ring Brutes into that wipe.
--
-- Idempotent: deletes the map 429 / entry 11444 rows and writes them again; never edit this file once applied.

START TRANSACTION;
DELETE FROM `ai_boss_tactic` WHERE `map` = 429 AND `boss_entry` = 11444;
INSERT INTO `ai_boss_tactic` (`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `comment`) VALUES
(429, 11444, 'interrupt', 0, 13323, 0, 0, 'Gordok Mage-Lord: Polymorph 13323 on a random member off the top of its threat list (SmartAI 11444); the healer lost control 18 s in dmn-joins1-0040'),
(429, 11444, 'interrupt', 0, 16102, 0, 0, 'Gordok Mage-Lord: Flamestrike 16102 on a random member (SmartAI 11444)'),
(429, 11444, 'dispel_priority', 0, 13323, 1, 0, 'Gordok Mage-Lord: Polymorph 13323 (dispel, severity 3)');
COMMIT;
