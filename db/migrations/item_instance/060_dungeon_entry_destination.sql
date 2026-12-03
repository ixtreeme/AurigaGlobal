-- The reservation operation identifies a single private run even if a map index
-- is later recycled. Rows from older servers stay unbound until login recovery.
ALTER TABLE player.item_dungeon_entry
    ADD COLUMN destination_map INT UNSIGNED NULL,
    ADD COLUMN return_pending TINYINT UNSIGNED NOT NULL DEFAULT 0,
    ADD KEY ix_dungeon_entry_return(owner_id, return_pending, destination_map),
    ADD CONSTRAINT ck_dungeon_entry_return CHECK (
        return_pending=0 OR (return_pending=1 AND destination_map IS NOT NULL AND resolution IS NOT NULL AND resolution=2)
    ),
    ADD CONSTRAINT ck_dungeon_entry_destination
        CHECK (destination_map IS NULL OR destination_map BETWEEN 10000 AND 99999999);
