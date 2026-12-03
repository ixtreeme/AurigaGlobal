quest leveldown_66_to_65 begin
    state start begin
        when "catalog.10.level_reset_66_to_65_c0f8a197800f".typed_use begin
            -- Typed equipment slots: shoes, bracelet, necklace and earrings.
            local equipped = pc.typed_has_equipped(5, 6, 7, 8)
            if equipped == nil then
                say("A leltár most nem elérhető. / Inventory is busy.")
                return
            end
            if equipped then
                say("Vedd le a cipőt, karkötőt, nyakláncot és fülbevalót!")
                say("Take off your shoes, bracelet, necklace, and earrings!")
                return
            end
            if pc.get_map_index() ~= 41 then
                say("Ezt a tárgyat csak Map1-en használhatod. / Use this item on Map1.")
                return
            end
            if pc.get_level() ~= 66 then
                say("Ezt a tárgyat 66-os szinten használhatod. / Requires level 66.")
                return
            end
            if not pc.typed_item_redeem({}, 0) then
                say("A tárgy most nem használható. / Item unavailable.")
                return
            end
            pc.set_level(65)
            say("A szinted visszaállt 65-re. / Your level is 65.")
        end
    end
end
