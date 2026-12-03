-- Historical results lack an authoritative solo/group classification.
ALTER TABLE player.dungeon_ui_member
 ADD COLUMN IF NOT EXISTS mission_mode TINYINT UNSIGNED NOT NULL DEFAULT 0 CHECK(mission_mode IN (0,1,2)),
 ADD COLUMN IF NOT EXISTS mission_delivered TINYINT UNSIGNED NOT NULL DEFAULT 0 CHECK(mission_delivered IN (0,1)),
 ADD INDEX IF NOT EXISTS mission_pending (pid,mission_delivered,mission_mode,run_id);
