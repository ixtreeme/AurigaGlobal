#pragma once
#include <array>
#include <string_view>
namespace auriga::dungeon::native {
struct Entrance
{
	int map, npc, x, y, minLevel, maxLevel, cooldown;
	const char* quest;
	const char* ticketName;
	std::array<std::string_view, 6> cleanup{};
	int limiterMap = 0;
};

// Coordinates, level limits and cooldowns from the existing entrance quests.
constexpr Entrance Entrances[] = {
	{216, 20367, 4434, 12698, 85, 100, 1800, "catacombe", "Zsugorított fej",
		{"catalog.3.grimace_totem_70167e34baa5"}},
	{208, 30121, 8435, 10668, 60, 100, 1800, "dragonlair_zone", "Csavart kulcs"},
	{217, 30130, 879, 6147, 120, 140, 900, "dungeon_spider", "Pók-kulcs"},
	{210, 20412, 7824, 15021, 92, 112, 2400, "enchanted_forest", "Tündérek köve"},
	{352, 20395, 6047, 1926, 42, 65, 2400, "nemere_zone", "Belépési engedély",
		{"catalog.10.frost_key_acf1fafd561d", "catalog.10.north_star_2f46eb5f23d3"}},
	{351, 20394, 8109, 6867, 102, 140, 2400, "razador_zone", "Belépési engedély"},
	{27, 9236, 9420, 1277, 45, 65, 900, "slime_dungeon", "Egy Darab menhir iszap"},
	{209, 20408, 8836, 14498, 92, 112, 1800, "temple_ochao", "Ochao jegy"},
	{18, 9225, 15943, 1187, 92, 112, 900, "owl_zone_razor93", "Bagoly belépő",
		{"catalog.10.owl_gemstone_fc661e004674", "catalog.10.infinity_key_f8335a813d82",
		 "catalog.3.bong_in_key_5405fa58ffd9", "catalog.10.silver_key_3c893d53572a"}, 566},
	{25, 9423, 23206, 30778, 30, 140, 0, "christmas_zone2", "Karácsonyi kazamata belépő (nehéz)",
		{"catalog.10.magical_snowflake_1d120744a830", "catalog.10.snow_spell_f737b6d42417",
		 "catalog.10.tree_uncoverer_42b826c90009", "catalog.10.christmas_decoration_28debbd9e5af"}},
	{26, 9293, 545, 22680, 40, 140, 0, "christmas_zone1", "Karácsonyi kazamata belépő (közepes)",
		{"catalog.10.mysterious_potion_fca00915550c", "catalog.10.wonderland_key_1fa029282087",
		 "catalog.10.stolen_gift_cf17b7030083", "catalog.10.frozen_snowflake_a19c0952de17",
		 "catalog.10.christmas_parchament_92f76dba160a", "catalog.10.christmas_sock_ae1d7306e8a6"}},
	{212, 20419, 3200, 15290, 120, 140, 2400, "meleylair_zone", "Meley belépő",
		{"catalog.10.dragonfire_ring_3859d8ae6073"}, -1},
	{66, 20348, 3774, 27040, 40, 140, 0, "deviltower_zone", nullptr,
		{"catalog.3.key_stone_badd05f88eeb", "catalog.10.zin_sa_gui_tower_map_cbbc4093c677",
		 "catalog.3.bong_in_key_5405fa58ffd9", "catalog.3.zin_bong_in_key_f29d442e6a2e"}},
	{67, 20013, 5037, 630, 140, 140, 3600, "underwater_zone", nullptr,
		{"catalog.3.key_stone_b7ab7bf48f31", "catalog.10.zin_sa_gui_tower_map_cbbc4093c677",
		 "catalog.3.bong_in_key_5405fa58ffd9", "catalog.3.zin_bong_in_key_f29d442e6a2e"}},
	{367, 20009, 6118, 447, 30, 50, 0, "monkey_tower_razor93", nullptr,
		{"catalog.3.spear_838a41a65ce1", "catalog.10.infinity_key_f8335a813d82",
		 "catalog.3.bong_in_key_5405fa58ffd9", "catalog.10.silver_key_3c893d53572a"}, 567},
};
}
