-- <Mercenary Hire> recruiters cannot be attacked. Bots of the other faction picked them as grind targets
-- (level 30, about 1200 health) and killed them, e.g. Recruiter Lucinda at the Sepulcher inn; a dead recruiter
-- cannot be talked to until it respawns. UNIT_FLAG_IMMUNE_TO_PC (0x100) keeps players and bots off them,
-- UNIT_FLAG_IMMUNE_TO_NPC (0x200) keeps creatures off them; gossip is unaffected.
-- Recruiters only: 1000000-1000054 (2026_11_25_01_tortoisebots_hire_recruiters.sql), not the 1000070-1000071
-- kill-credit entries. Idempotent: the bits are OR-ed in.
UPDATE `creature_template` SET `unit_flags` = `unit_flags` | 0x300 WHERE `entry` BETWEEN 1000000 AND 1000054;
