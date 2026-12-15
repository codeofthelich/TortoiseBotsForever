-- Dungeon plans: a `quest` row's vendor and post-turn-in object columns (`ai_dungeon_step`).
--
-- A `quest` row is a quest hand-in the run leader does itself: it walks the bot that can still take the quest to the row's
-- NPC (`entry`), accepts the quest (`item`) and turns it in `param` times, buying the vendor's item first when the row names
-- one. The four columns below carry the optional vendor and the object the turn-ins open:
--   `vendor`       the vendor creature entry to buy from (0: nothing to buy)
--   `vendor_item`  the item to buy (0: nothing to buy)
--   `vendor_count` total items the row needs across its repeats (0: nothing to buy), shared over the turn-ins
--   `object_state` the state `door` must read after the last turn-in (0-2, the wait_object states); only with `door`
-- A row without a vendor leaves all three vendor columns 0. `door` is the gossip row's column (2026_11_23_01).
--
-- ForeverCore applies this folder only, in file-name order, and reruns a changed file: this name sorts before every plan
-- file that uses the columns. Idempotent: each column is added through information_schema + PREPARE (MySQL 8 and MariaDB).
-- Never edit this file once applied; add a newer migration.

SET @s := (SELECT IF(COUNT(*) = 0,
  'ALTER TABLE `ai_dungeon_step` ADD COLUMN `vendor` int unsigned NOT NULL DEFAULT 0 AFTER `door`',
  'DO 0')
  FROM information_schema.COLUMNS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'ai_dungeon_step' AND COLUMN_NAME = 'vendor');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;

SET @s := (SELECT IF(COUNT(*) = 0,
  'ALTER TABLE `ai_dungeon_step` ADD COLUMN `vendor_item` int unsigned NOT NULL DEFAULT 0 AFTER `vendor`',
  'DO 0')
  FROM information_schema.COLUMNS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'ai_dungeon_step' AND COLUMN_NAME = 'vendor_item');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;

SET @s := (SELECT IF(COUNT(*) = 0,
  'ALTER TABLE `ai_dungeon_step` ADD COLUMN `vendor_count` smallint unsigned NOT NULL DEFAULT 0 AFTER `vendor_item`',
  'DO 0')
  FROM information_schema.COLUMNS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'ai_dungeon_step' AND COLUMN_NAME = 'vendor_count');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;

SET @s := (SELECT IF(COUNT(*) = 0,
  'ALTER TABLE `ai_dungeon_step` ADD COLUMN `object_state` tinyint unsigned NOT NULL DEFAULT 0 AFTER `vendor_count`',
  'DO 0')
  FROM information_schema.COLUMNS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'ai_dungeon_step' AND COLUMN_NAME = 'object_state');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;
