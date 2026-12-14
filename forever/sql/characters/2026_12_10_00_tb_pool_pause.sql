-- TortoiseBots on ForeverCore: the purge pause of the managed pool.
--
-- `.tb pool purge confirm` retires the pool: every ready pool character is deleted, the accounts and every character
-- that is not a pool row stay. The pause is stored before the first deletion; the startup reset, the startup refill and
-- the scheduler's auto-start read it, so a retired pool stays retired across restarts until an admin runs
-- `.tb pool start`, which clears the flag.
--
-- Existing rows take the 0 default: a pool that was never purged is not paused.
--
-- The module creates this table with the column when TortoiseBots.Pool.Reset is on or a purge is confirmed, so a server
-- whose user may not change tables needs this file applied by hand (after 2026_11_23_03_tb_pool_state.sql, which makes
-- the table):
--   docker exec -i forever-db mysql -utrinity -p"$(cat ~/forever-run/.db_pass)" characters < forever/sql/characters/2026_12_10_00_tb_pool_pause.sql
--
-- Idempotent: the column is added once, asked from information_schema first (a repeated ALTER would fail),
-- and the ALTER is skipped when the table does not exist yet.

SET @tb_have_pool_state := (SELECT COUNT(*) FROM information_schema.TABLES
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tb_pool_state');

SET @tb_have_pool_paused := (SELECT COUNT(*) FROM information_schema.COLUMNS
  WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tb_pool_state'
    AND COLUMN_NAME = 'pool_paused');

SET @s := IF(@tb_have_pool_state > 0 AND @tb_have_pool_paused = 0,
  'ALTER TABLE `tb_pool_state` ADD COLUMN `pool_paused` tinyint(1) NOT NULL DEFAULT 0',
  'DO 0');
PREPARE stmt FROM @s;
EXECUTE stmt;
DEALLOCATE PREPARE stmt;
