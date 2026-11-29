#include "../../SRC/Server/common/item/WikiCatalogPolicy.hpp"
#include <iostream>

int main()
{
    using auriga::item::IsWikiPublishedCode;
    for (const auto code : {"costume.c28_82e60e22_1_1", "regalia.c29_9cb0916a_costume",
             "companion.c27b_89b3a8b5_1_1", "container.c26c_pet_egg", "weapon.local_probe_sword",
             "container.local_passive_combat", "costume_probe.12345678_armorlocal",
             "weapon.new_item_1", "qa.weapon", "test.item", "fixture.costume", ""})
        if (IsWikiPublishedCode(code)) { std::cerr << "Published diagnostic code: " << code; return 1; }
    for (const auto code : {"catalog.4.salsa_dress_0f47bbc287f3", "catalog.4.local_costume_1234",
             "costume.winter_body", "weapon.my_sword", "tool.field.axe", "companion.tera.cat",
             "costume.c28winter", "weapon.new_item_summer", "armor.locality", "chest.beran_setaou"})
        if (!IsWikiPublishedCode(code)) { std::cerr << "Hidden game content: " << code; return 1; }
    std::cout << "WIKI_CATALOG_POLICY=SUCCESS diagnostic namespaces excluded, native content preserved\n";
}
