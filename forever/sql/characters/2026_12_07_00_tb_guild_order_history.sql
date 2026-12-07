-- TortoiseBots on ForeverCore: finished guild-order rows stay visible.
--
-- The table used to key one row per bot, so giving a bot its next order
-- replaced the finished row in place and the addon and dashboard lost the
-- finished sub-order or enchant order. The row key is now the order identity:
-- `(bot_guid, created_at)`. A new order inserts a second row; the store keeps
-- the older terminal row as history for a day and deletes it by this exact
-- key afterwards.
--
-- Existing rows are already unique on `bot_guid`, so the wider key cannot
-- collide. Idempotent: the ALTER runs only while the primary key is still
-- just `bot_guid`.

SET @tb_order_pk_bot := (SELECT COUNT(*) FROM information_schema.STATISTICS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tortoise_bots_guild_order'
    AND INDEX_NAME = 'PRIMARY' AND COLUMN_NAME = 'bot_guid');

SET @tb_order_pk_created := (SELECT COUNT(*) FROM information_schema.STATISTICS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tortoise_bots_guild_order'
    AND INDEX_NAME = 'PRIMARY' AND COLUMN_NAME = 'created_at');

SET @tb_order_pk_cols := (SELECT COUNT(*) FROM information_schema.STATISTICS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tortoise_bots_guild_order'
    AND INDEX_NAME = 'PRIMARY');

SET @s := IF(@tb_order_pk_bot = 1 AND @tb_order_pk_created = 0 AND @tb_order_pk_cols = 1,
  'ALTER TABLE `tortoise_bots_guild_order` DROP PRIMARY KEY, ADD PRIMARY KEY (`bot_guid`, `created_at`)',
  'DO 0');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;
