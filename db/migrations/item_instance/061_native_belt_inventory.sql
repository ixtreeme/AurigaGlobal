-- Character belt collection (kind 12). Apply before deploying the new game server.
-- Runtime owner provisioning creates the empty 10x16 storage on login.
USE player;

SET @belt_storage_checks = (
 SELECT GROUP_CONCAT(CONCAT('DROP CONSTRAINT `',REPLACE(CONSTRAINT_NAME,'`','``'),'`') SEPARATOR ',')
 FROM information_schema.CHECK_CONSTRAINTS
 WHERE CONSTRAINT_SCHEMA='player' AND TABLE_NAME='item_storage' AND CONSTRAINT_NAME<>'storage_kind'
 AND LOWER(REPLACE(REPLACE(REPLACE(REPLACE(REPLACE(CHECK_CLAUSE,'`',''),' ',''),'(',''),')',''),'item_storage.','')) IN
 ('storage_kindbetween1and11','storage_kindbetween1and12',
  'storage_kindin1,2,6,10,11andowner_kind=1orstorage_kindin3,4andowner_kind=2orstorage_kind=5andowner_kind=3orstorage_kindin7,8,9',
  'storage_kindin1,2,6,10,11,12andowner_kind=1orstorage_kindin3,4andowner_kind=2orstorage_kind=5andowner_kind=3orstorage_kindin7,8,9')
);
SET @belt_storage_ddl = CONCAT(
 'ALTER TABLE player.item_storage MODIFY COLUMN storage_kind TINYINT UNSIGNED NOT NULL CHECK (storage_kind BETWEEN 1 AND 12),',
 IF(@belt_storage_checks IS NULL,'',CONCAT(@belt_storage_checks,',')),
 'ADD CONSTRAINT ck_item_storage_ownership CHECK ((storage_kind IN (1,2,6,10,11,12) AND owner_kind=1) OR (storage_kind IN (3,4) AND owner_kind=2) OR (storage_kind=5 AND owner_kind=3) OR storage_kind IN (7,8,9))'
);
PREPARE belt_storage_upgrade FROM @belt_storage_ddl;
EXECUTE belt_storage_upgrade;
DEALLOCATE PREPARE belt_storage_upgrade;
