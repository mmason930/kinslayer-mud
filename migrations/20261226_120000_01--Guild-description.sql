-- Apply before deploying the guild changes: the game reads and writes this column.
-- Existing guilds get an empty description, which their managers can then set.
ALTER TABLE `guild`
  ADD COLUMN `description` VARCHAR(255) NOT NULL DEFAULT '';
