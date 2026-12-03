quest cooldown_reset begin
    state start begin
        when "catalog.10.dungeon_cd_reset_0f8f1b52bcef".typed_use begin
            if pc.in_dungeon() then
                say("A főellenfél legyőzése után a várakozási idő újraindul.")
            end
            say_title("Kazamata várakozási ideje")
            local dungeons = {
                { key = "owl_zone_razor93",               name = "Bagoly Dungeon" },
                { key = "dungeonorchi",                   name = "Ork Dungeon" },
                { key = "slime_dungeon",                  name = "Slime Dungeon" },
                { key = "dungeon_spider",                 name = "Pok Dungeon" },
                { key = "catacombe",                      name = "Katakomba" },
                { key = "dragonlair_zone",                name = "Sarkany Lair" },
                { key = "meleylair_zone",                 name = "Meley Lair" },
                { key = "razador_zone",                   name = "Razador Run" },
                { key = "nemere_zone",                    name = "Nemere Run" },
                { key = "temple_ochao",                   name = "Ochao Templom" },
                { key = "enchanted_forest",               name = "Varazs Erdo" },
                { key = "nightmare_zone_razor93_prepare", name = "Nightmare Zone" },
                { key = "dungeonpyramid_razor93",         name = "Pyramid Run" },
                { key = "tritontemple_razor93",           name = "Triton Temple" },
                { key = "valentine_dungeon",              name = "valentine_dungeon" },
                { key = "halloween2022",              name = "Bloody Cathedral" },
                { key = "vikingdungeon_zone",              name = "Viking Dungeon" },
            }
            local active = {}
            local menu = {}
            for _, dungeon in ipairs(dungeons) do
                local remaining = pc.getf(dungeon.key, "cooldown") - get_global_time()
                if remaining > 0 then
                    local hours = math.floor(remaining / 3600)
                    local minutes = math.floor((remaining % 3600) / 60)
                    active[#active + 1] = dungeon
                    menu[#menu + 1] = string.format("%s – %d óra %d perc", dungeon.name, hours, minutes)
                end
            end
            if #active == 0 then
                say("Egyik kazamatának sincs aktív várakozási ideje.")
                return
            end
            menu[#menu + 1] = "Mégsem"
            say("Válaszd ki a kazamatát.")
            local selected = active[select_table(menu)]
            if not selected then return end
            if pc.getf(selected.key, "cooldown") <= get_global_time() then
                say("A várakozási idő közben lejárt.")
                return
            end
            if not pc.typed_item_redeem({}, 0) then
                say("A tárgy most nem használható.")
                return
            end
            pc.setf(selected.key, "cooldown", 0)
            pc.setf(selected.key, "disconnect", 0)
            pc.setf(selected.key, "idx", 0)
            pc.setf(selected.key, "ch", 0)
            say(string.format("A(z) %s várakozási ideje törölve.", selected.name))
        end
    end
end
