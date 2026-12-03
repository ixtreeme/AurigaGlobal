if(WIN32 AND DEFINED VCPKG_ROOT AND DEFINED VCPKG_TARGET_TRIPLET)
    set(_auriga_entt_dir "${VCPKG_ROOT}/installed/${VCPKG_TARGET_TRIPLET}/share/entt")
    if(EXISTS "${_auriga_entt_dir}/EnTTConfig.cmake")
        set(EnTT_DIR "${_auriga_entt_dir}")
    endif()
endif()

find_package(EnTT CONFIG REQUIRED)

auriga_add_server_executable(GameServer LIBS LUA)
# Historical item-award adapters remain available to migration tests only.
get_target_property(_game_sources GameServer SOURCES)
list(FILTER _game_sources EXCLUDE REGEX "/mission/Mission(ItemAwards|ResourceEffects)\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/services/CharacterTimerService\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/services/TimerService\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/map/(MapRuntime|MapCatalog|MapRoutes|MapLocations|SectorQueries|SectorMembership|SectorTerrain|TerrainRegion|MapLifecycle|MapBootstrap|PrivateMaps|SpawnRuntime|MapActivityRuntime)\\.cpp$")
set_property(TARGET GameServer PROPERTY SOURCES ${_game_sources})
target_link_libraries(GameServer PRIVATE EnTT::EnTT)
target_sources(GameServer PRIVATE ecs/ai/AISearchBatch.cpp ecs/ai/AISearchSnapshot.cpp ecs/ai/AIRuntime.cpp benchmark/AISearchExperiment.cpp)
target_link_libraries(GameServer PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(GameServer PRIVATE psapi)
endif()
# Typed item catalog (item system F4): read and validated at boot when enabled.
target_link_libraries(GameServer PRIVATE AurigaItemCatalogSql AurigaItemPersistenceSql)
target_sources(GameServer PRIVATE world/AtlasActions.cpp item/TypedWorldUtilities.cpp item/TypedDungeonItems.cpp item/TypedCostumeTransfer.cpp)
target_sources(GameServer PRIVATE social/SocialActions.cpp social/TypedChatLinks.cpp social/TypedQuiz.cpp item/TypedStoneExchange.cpp)
target_sources(GameServer PRIVATE social/SocialHistory.cpp social/SocialHistoryCrypto.cpp)
target_sources(GameServer PRIVATE dungeon/DungeonUi.cpp)
target_sources(GameServer PRIVATE dungeon/native/Runtime.cpp dungeon/native/SourceCutover.cpp dungeon/native/Program.cpp dungeon/native/Programs.generated.cpp)
add_executable(NativeDungeonProgramTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/NativeDungeonProgramTests.cpp
    dungeon/native/Program.cpp dungeon/native/Programs.generated.cpp)
add_test(NAME native_dungeon_programs COMMAND NativeDungeonProgramTests)
add_executable(NativeDungeonParityTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/NativeDungeonParityTests.cpp
    dungeon/native/Program.cpp dungeon/native/Programs.generated.cpp quest/quest_source.cpp)
target_link_libraries(NativeDungeonParityTests PRIVATE LUA)
add_test(NAME native_dungeon_parity COMMAND NativeDungeonParityTests)
add_executable(NativeDungeonCutoverTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/NativeDungeonCutoverTests.cpp dungeon/native/SourceCutover.cpp
    dungeon/native/Program.cpp dungeon/native/Programs.generated.cpp)
target_link_libraries(NativeDungeonCutoverTests PRIVATE OpenSSL::Crypto)
add_test(NAME native_dungeon_cutover COMMAND NativeDungeonCutoverTests)

if(MSVC)
    target_compile_options(NativeDungeonProgramTests PRIVATE /utf-8)
    target_compile_options(NativeDungeonCutoverTests PRIVATE /utf-8)
    target_compile_options(NativeDungeonParityTests PRIVATE /utf-8)
endif()

target_sources(GameServer PRIVATE combat/DeathRecap.cpp)
add_executable(LegacyItemBoundaryTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/LegacyItemBoundaryTests.cpp)
target_link_libraries(LegacyItemBoundaryTests PRIVATE EnTT::EnTT)
add_test(NAME legacy_item_boundary COMMAND LegacyItemBoundaryTests)
add_executable(DeathRecapTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/DeathRecapTests.cpp)
target_link_libraries(DeathRecapTests PRIVATE EnTT::EnTT)
add_test(NAME death_recap COMMAND DeathRecapTests)
add_executable(DungeonUiRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/DungeonUiRulesTests.cpp)
add_test(NAME dungeon_ui_rules COMMAND DungeonUiRulesTests)
add_executable(SocialHistoryCryptoTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SocialHistoryCryptoTests.cpp social/SocialHistoryCrypto.cpp)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
target_link_libraries(SocialHistoryCryptoTests PRIVATE OpenSSL::Crypto)
add_test(NAME social_history_crypto COMMAND SocialHistoryCryptoTests)
add_executable(SocialRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SocialRulesTests.cpp)
add_test(NAME social_rules COMMAND SocialRulesTests)
add_executable(AtlasTeleportRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/AtlasTeleportRulesTests.cpp)
add_test(NAME atlas_teleport_rules COMMAND AtlasTeleportRulesTests)
target_sources(GameServer PRIVATE item/TypedItemMissions.cpp mission/ItemDelivery.cpp item/TypedContainerOpening.cpp item/TypedTokenRedemption.cpp item/TypedMoney.cpp item/TypedSocketMaintenance.cpp item/TypedAccessoryClock.cpp item/TypedAttributes.cpp item/TypedPetSkins.cpp item/TypedCompanionClocks.cpp item/TypedCostumes.cpp item/TypedSpecialBonuses.cpp item/TypedSouls.cpp item/TypedSoulClock.cpp item/TypedForge.cpp item/TypedStorage.cpp)

# Optional expansion: no packet/blob layout changes when toggled.
option(ENABLE_WARRIOR_SKILL_EXPANSION "Enable Warrior Skill Expansion V1" ON)
if(ENABLE_WARRIOR_SKILL_EXPANSION)
    target_compile_definitions(GameServer PRIVATE ENABLE_WARRIOR_SKILL_EXPANSION=1)
endif()
add_executable(WarriorSkillRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/WarriorSkillRulesTests.cpp)
add_test(NAME warrior_skill_expansion_rules COMMAND WarriorSkillRulesTests)



add_executable(WoodcuttingRulesTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/WoodcuttingRulesTests.cpp)
add_test(NAME woodcutting_rules COMMAND WoodcuttingRulesTests)

add_executable(ServerConfigTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/ServerConfigTests.cpp
    core/GameConfig.cpp
    ../Database/DatabaseConfig.cpp
    ../LoginServer/login_config.cpp
)
target_link_libraries(ServerConfigTests PRIVATE SERVER S_Core)
add_test(NAME server_config COMMAND ServerConfigTests)

# Independent Mission Engine domain kernel; no live ECS, SQL, Lua or client hooks.
find_path(AURIGA_MISSION_JSON_INCLUDE NAMES nlohmann/json.hpp REQUIRED)
find_package(Threads REQUIRED)
add_library(AurigaMapRuntime STATIC ecs/map/MapRuntime.cpp ecs/map/MapCatalog.cpp ecs/map/MapRoutes.cpp ecs/map/MapLocations.cpp ecs/map/SectorQueries.cpp ecs/map/SectorMembership.cpp ecs/map/SectorTerrain.cpp ecs/map/TerrainRegion.cpp ecs/map/MapLifecycle.cpp ecs/map/MapBootstrap.cpp ecs/map/PrivateMaps.cpp ecs/map/SpawnRuntime.cpp ecs/map/MapActivityRuntime.cpp)
target_link_libraries(AurigaMapRuntime PUBLIC EnTT::EnTT Threads::Threads)
target_link_libraries(GameServer PRIVATE AurigaMapRuntime)
add_library(AurigaTimers STATIC ecs/services/TimerService.cpp)
target_link_libraries(AurigaTimers PRIVATE SERVER EnTT::EnTT S_Core S_Base AurigaMapRuntime)
target_link_libraries(GameServer PRIVATE AurigaTimers)
add_library(AurigaCharacterTimers STATIC ecs/services/CharacterTimerService.cpp)
target_link_libraries(AurigaCharacterTimers PRIVATE SERVER EnTT::EnTT S_Core S_Base AurigaMapRuntime)
target_link_libraries(GameServer PRIVATE AurigaCharacterTimers)
add_executable(CharacterTimerServiceTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/CharacterTimerServiceTests.cpp)
target_link_libraries(CharacterTimerServiceTests PRIVATE SERVER EnTT::EnTT AurigaCharacterTimers)
add_test(NAME character_timer_service COMMAND CharacterTimerServiceTests)
set_tests_properties(character_timer_service PROPERTIES LABELS "server;character;timers" TIMEOUT 60)
add_executable(MapRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapRuntimeTests.cpp)
target_link_libraries(MapRuntimeTests PRIVATE AurigaMapRuntime)
add_test(NAME map_runtime COMMAND MapRuntimeTests)
add_executable(MapLocationTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapLocationTests.cpp)
target_link_libraries(MapLocationTests PRIVATE AurigaMapRuntime)
add_test(NAME map_locations COMMAND MapLocationTests)
set_tests_properties(map_locations PROPERTIES LABELS "server;map;location" TIMEOUT 60)
add_executable(MapFileServiceTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MapFileServiceTests.cpp
    ecs/services/MapMetadataFiles.cpp
    ecs/services/MapTerrainFiles.cpp
    ecs/services/MapWorldFiles.cpp
    core/JsonFile.cpp
    core/lzo_manager.cpp
)
target_link_libraries(MapFileServiceTests PRIVATE SERVER EnTT::EnTT S_Core S_Base AurigaMapRuntime AurigaItemCatalog)
add_test(NAME map_file_service COMMAND MapFileServiceTests)
set_tests_properties(map_file_service PROPERTIES LABELS "server;map;files" TIMEOUT 120)
add_executable(SectorCoordinateTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SectorCoordinateTests.cpp)
add_test(NAME sector_coordinates COMMAND SectorCoordinateTests)
set_tests_properties(sector_coordinates PROPERTIES LABELS "server;map;coordinates" TIMEOUT 60)
add_executable(MapRouteTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapRouteTests.cpp)
target_link_libraries(MapRouteTests PRIVATE AurigaMapRuntime)
add_test(NAME map_routes COMMAND MapRouteTests)
foreach(_route_target IN ITEMS MapRoutingServiceTests MapRoutingGeneralServiceTests)
    add_executable(${_route_target} EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapRoutingServiceTests.cpp ecs/services/MapRoutingService.cpp)
    target_link_libraries(${_route_target} PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime)
    if(WIN32)
        target_link_libraries(${_route_target} PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_compile_options(${_route_target} PRIVATE /Gy)
        target_link_options(${_route_target} PRIVATE /OPT:REF /OPT:NOICF)
    endif()
endforeach()
target_compile_definitions(MapRoutingGeneralServiceTests PRIVATE ENABLE_GENERAL_CH=1)
add_test(NAME map_routing_service COMMAND MapRoutingServiceTests)
add_test(NAME map_routing_general_service COMMAND MapRoutingGeneralServiceTests)
foreach(_route_target IN ITEMS MapRouteAnnouncementTests MapRouteAnnouncementGeneralTests)
    add_executable(${_route_target} EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapRouteAnnouncementTests.cpp ecs/services/MapRoutingService.cpp)
    target_link_libraries(${_route_target} PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime)
    if(WIN32)
        target_link_libraries(${_route_target} PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_compile_options(${_route_target} PRIVATE /Gy)
        target_link_options(${_route_target} PRIVATE /OPT:REF /OPT:NOICF)
    endif()
endforeach()
target_compile_definitions(MapRouteAnnouncementGeneralTests PRIVATE ENABLE_GENERAL_CH=1)
add_test(NAME map_route_announcements COMMAND MapRouteAnnouncementTests)
add_test(NAME map_route_general_announcements COMMAND MapRouteAnnouncementGeneralTests)
set_tests_properties(map_routes map_routing_service map_routing_general_service map_route_announcements map_route_general_announcements PROPERTIES LABELS "server;map;routing" TIMEOUT 60)
add_executable(TerrainRegionTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/TerrainRegionTests.cpp)
target_link_libraries(TerrainRegionTests PRIVATE AurigaMapRuntime)
add_test(NAME terrain_region COMMAND TerrainRegionTests)
set_tests_properties(terrain_region PROPERTIES LABELS "server;map;terrain" TIMEOUT 60)
add_executable(BuildingCollisionServiceTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/BuildingCollisionServiceTests.cpp ecs/services/BuildingCollisionService.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(BuildingCollisionServiceTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime)
if(MSVC)
    target_compile_options(BuildingCollisionServiceTests PRIVATE /Gy)
    target_link_options(BuildingCollisionServiceTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME building_collision_service COMMAND BuildingCollisionServiceTests)
set_tests_properties(building_collision_service PROPERTIES LABELS "server;map;terrain" TIMEOUT 60)
add_executable(MapActivityRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapActivityRuntimeTests.cpp)
target_link_libraries(MapActivityRuntimeTests PRIVATE AurigaMapRuntime)
add_test(NAME map_activity_runtime COMMAND MapActivityRuntimeTests)
set_tests_properties(map_activity_runtime PROPERTIES LABELS "server;map" TIMEOUT 60)
add_executable(MapPopulationServiceTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MapPopulationServiceTests.cpp
    ecs/services/MapPopulationService.cpp
)
target_link_libraries(MapPopulationServiceTests PRIVATE SERVER EnTT::EnTT AurigaMapRuntime AurigaItemCatalog)
add_test(NAME map_population_service COMMAND MapPopulationServiceTests)
set_tests_properties(map_population_service PROPERTIES LABELS "server;map" TIMEOUT 60)
add_executable(MissionDungeonRunTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MissionDungeonRunTests.cpp)
target_link_libraries(MissionDungeonRunTests PRIVATE AurigaMapRuntime)
add_test(NAME mission_dungeon_runs COMMAND MissionDungeonRunTests)
add_executable(LostCastleCloneStateTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/LostCastleCloneStateTests.cpp)
target_link_libraries(LostCastleCloneStateTests PRIVATE AurigaMapRuntime)
add_test(NAME lost_castle_clone_state COMMAND LostCastleCloneStateTests)
add_executable(CaravanStateTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/CaravanStateTests.cpp)
target_link_libraries(CaravanStateTests PRIVATE AurigaMapRuntime)
add_test(NAME caravan_state COMMAND CaravanStateTests)
add_executable(DungeonUiRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/DungeonUiRuntimeTests.cpp)
target_link_libraries(DungeonUiRuntimeTests PRIVATE AurigaMapRuntime)
add_test(NAME dungeon_ui_runtime COMMAND DungeonUiRuntimeTests)
add_executable(SpyQuestStateTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SpyQuestStateTests.cpp)
target_link_libraries(SpyQuestStateTests PRIVATE AurigaMapRuntime)
add_test(NAME spy_quest_state COMMAND SpyQuestStateTests)
add_executable(EclipseRaidStateTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/EclipseRaidStateTests.cpp)
target_link_libraries(EclipseRaidStateTests PRIVATE AurigaMapRuntime)
add_test(NAME eclipse_raid_state COMMAND EclipseRaidStateTests)
add_executable(MapWarpLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapWarpLifecycleTests.cpp ecs/services/MapWarpService.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(MapWarpLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
add_test(NAME map_warp_lifecycle COMMAND MapWarpLifecycleTests)
add_executable(WarpTriggerLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/WarpTriggerLifecycleTests.cpp ecs/services/WarpTriggerService.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(WarpTriggerLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
if(MSVC)
    target_compile_options(WarpTriggerLifecycleTests PRIVATE /Gy)
    target_link_options(WarpTriggerLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME warp_trigger_lifecycle COMMAND WarpTriggerLifecycleTests)
set_tests_properties(warp_trigger_lifecycle PROPERTIES LABELS "server;map" TIMEOUT 60)
add_executable(ActorLifetimeLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ActorLifetimeLifecycleTests.cpp ecs/services/ActorLifetimeService.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(ActorLifetimeLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
if(MSVC)
    target_compile_options(ActorLifetimeLifecycleTests PRIVATE /Gy)
    target_link_options(ActorLifetimeLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME actor_lifetime_lifecycle COMMAND ActorLifetimeLifecycleTests)
set_tests_properties(actor_lifetime_lifecycle PROPERTIES LABELS "server;map" TIMEOUT 60)
add_executable(GroundLootLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/GroundLootLifecycleTests.cpp ecs/services/GroundLootService.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(GroundLootLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
if(MSVC)
    target_compile_options(GroundLootLifecycleTests PRIVATE /Gy)
    target_link_options(GroundLootLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME ground_loot_lifecycle COMMAND GroundLootLifecycleTests)
set_tests_properties(ground_loot_lifecycle PROPERTIES LABELS "server;map;item" TIMEOUT 60)
add_executable(GroundLootIntegrationTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/GroundLootIntegrationTests.cpp item/TypedLoot.cpp ecs/services/GroundLootService.cpp ecs/services/MapActivityService.cpp ecs/services/SpatialService.cpp)
target_link_libraries(GroundLootIntegrationTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base S_SQL AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
if(MSVC)
    target_compile_options(GroundLootIntegrationTests PRIVATE /Gy)
    target_link_options(GroundLootIntegrationTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME ground_loot_integration COMMAND GroundLootIntegrationTests)
set_tests_properties(ground_loot_integration PROPERTIES LABELS "server;map;item" TIMEOUT 60)
add_executable(HeartTimingTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/HeartTimingTests.cpp)
add_test(NAME heart_timing COMMAND HeartTimingTests)
set_tests_properties(heart_timing PROPERTIES LABELS server TIMEOUT 60)
add_executable(WarMapLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/WarMapLifecycleTests.cpp world/war_map.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(WarMapLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
add_test(NAME war_map_lifecycle COMMAND WarMapLifecycleTests)
add_executable(ArenaLifecycleTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ArenaLifecycleTests.cpp world/arena.cpp world/BattleArena.cpp ecs/services/MapActivityService.cpp)
target_link_libraries(ArenaLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaMapRuntime AurigaItemCatalog AurigaItemDomain)
add_test(NAME arena_lifecycle COMMAND ArenaLifecycleTests)
if(MSVC)
    target_compile_options(MapWarpLifecycleTests PRIVATE /Gy)
    target_link_options(MapWarpLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
    target_compile_options(WarMapLifecycleTests PRIVATE /Gy)
    target_compile_options(ArenaLifecycleTests PRIVATE /Gy)
    target_link_options(WarMapLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
    target_link_options(ArenaLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(MapWarpLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
    target_link_libraries(WarMapLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
    target_link_libraries(ArenaLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_executable(SpawnRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SpawnRuntimeTests.cpp)
target_link_libraries(SpawnRuntimeTests PRIVATE AurigaMapRuntime)
add_test(NAME spawn_runtime COMMAND SpawnRuntimeTests)
set_tests_properties(spawn_runtime PROPERTIES LABELS "server;map" TIMEOUT 60)
add_test(NAME spawn_lifecycle_native COMMAND GameServer --test-map-runtime ${CMAKE_BINARY_DIR}/spawn-lifecycle-fixture)
set_tests_properties(spawn_lifecycle_native PROPERTIES ENVIRONMENT "AURIGA_SPAWN_LIFECYCLE_VERIFY=1" LABELS "server;map" TIMEOUT 120)
add_executable(MapCatalogTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapCatalogTests.cpp)
target_link_libraries(MapCatalogTests PRIVATE AurigaMapRuntime)
add_test(NAME map_catalog COMMAND MapCatalogTests)
add_executable(SectorQueryTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SectorQueryTests.cpp)
target_link_libraries(SectorQueryTests PRIVATE AurigaMapRuntime)
add_test(NAME sector_queries COMMAND SectorQueryTests)
add_executable(SectorMembershipTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SectorMembershipTests.cpp)
target_link_libraries(SectorMembershipTests PRIVATE AurigaMapRuntime)
add_test(NAME sector_membership COMMAND SectorMembershipTests)
add_executable(SectorTerrainTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SectorTerrainTests.cpp)
target_link_libraries(SectorTerrainTests PRIVATE AurigaMapRuntime)
add_test(NAME sector_terrain COMMAND SectorTerrainTests)
add_executable(MapBootstrapTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapBootstrapTests.cpp)
target_link_libraries(MapBootstrapTests PRIVATE AurigaMapRuntime)
add_test(NAME map_bootstrap COMMAND MapBootstrapTests)
add_executable(PrivateMapTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/PrivateMapTests.cpp)
target_link_libraries(PrivateMapTests PRIVATE AurigaMapRuntime)
add_test(NAME private_maps COMMAND PrivateMapTests)
set_tests_properties(private_maps PROPERTIES LABELS "server;map" TIMEOUT 60)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME map_ecs_boundary COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/server/MapEcsBoundary.py --root ${CMAKE_SOURCE_DIR})
set_tests_properties(map_ecs_boundary PROPERTIES LABELS "server;map" TIMEOUT 30)
add_test(NAME pure_map_world COMMAND GameServer --test-map-runtime ${CMAKE_BINARY_DIR}/pure-map-world-fixture)
set_tests_properties(pure_map_world PROPERTIES ENVIRONMENT "AURIGA_PURE_MAP_WORLD_VERIFY=1" LABELS "server;map" TIMEOUT 60)
add_test(NAME map_bootstrap_native COMMAND GameServer --test-map-runtime ${CMAKE_BINARY_DIR}/map-bootstrap-native-fixture)
set_tests_properties(map_bootstrap_native PROPERTIES ENVIRONMENT "AURIGA_MAP_BOOTSTRAP_VERIFY=1")
add_test(NAME published_terrain_native COMMAND GameServer --test-map-runtime ${CMAKE_BINARY_DIR}/published-terrain-native-fixture)
set_tests_properties(published_terrain_native PROPERTIES ENVIRONMENT "AURIGA_PUBLISHED_TERRAIN_BENCHMARK=verify")
add_executable(MapAtlasTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapAtlasTests.cpp world/MapAtlasCodec.cpp)
target_link_libraries(MapAtlasTests PRIVATE SERVER S_Core AurigaMapRuntime)
add_test(NAME map_atlas COMMAND MapAtlasTests)
add_executable(SpatialHelperTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SpatialHelperTests.cpp)
target_link_libraries(SpatialHelperTests PRIVATE SERVER S_Core AurigaMapRuntime)
add_test(NAME spatial_helpers COMMAND SpatialHelperTests)
set_tests_properties(spatial_helpers PROPERTIES LABELS "server;map" TIMEOUT 60)

add_test(NAME map_runtime_native COMMAND GameServer --test-map-runtime ${CMAKE_BINARY_DIR}/map-runtime-native-fixture)
set_tests_properties(map_runtime map_runtime_native PROPERTIES LABELS "server;map" TIMEOUT 120)
add_executable(AISearchBatchTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/AISearchBatchTests.cpp ecs/ai/AISearchBatch.cpp)
target_link_libraries(AISearchBatchTests PRIVATE EnTT::EnTT Threads::Threads)
add_test(NAME ai_search_batch COMMAND AISearchBatchTests)
add_executable(AIDueQueueTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/AIDueQueueTests.cpp)
target_link_libraries(AIDueQueueTests PRIVATE EnTT::EnTT)
add_test(NAME ai_due_queue COMMAND AIDueQueueTests)
add_test(NAME ai_search_native COMMAND GameServer --test-ai-search ${CMAKE_BINARY_DIR}/ai-search-native-fixture)
add_test(NAME ai_runtime_native COMMAND GameServer --test-ai-runtime ${CMAKE_BINARY_DIR}/ai-runtime-native-fixture)
set_tests_properties(ai_search_batch ai_search_native PROPERTIES LABELS "server;experimental" TIMEOUT 120)
target_include_directories(GameServer PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
add_executable(MissionCoreTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionCoreTests.cpp
    mission/MissionDefinition.cpp
    mission/MissionValidator.cpp
    mission/MissionConditionEvaluator.cpp
    mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp
    mission/MissionCheckpoint.cpp
)
target_include_directories(MissionCoreTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionCoreTests PRIVATE Threads::Threads)
if(TARGET auriga_sanitizers)
    target_link_libraries(MissionCoreTests PRIVATE auriga_sanitizers)
endif()
add_test(NAME mission_core COMMAND MissionCoreTests)
add_executable(MissionCheck EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/SRC/Tools/MissionCheck.cpp
    mission/MissionDefinition.cpp
    mission/MissionValidator.cpp
)
target_include_directories(MissionCheck PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionCheck PRIVATE Threads::Threads)
if(TARGET auriga_sanitizers)
    target_link_libraries(MissionCheck PRIVATE auriga_sanitizers)
endif()
set(_mission_package_sources
    mission/MissionContentHash.cpp
    mission/MissionDefinition.cpp
    mission/MissionCatalog.cpp
    mission/MissionValidator.cpp
    mission/MissionNativeSchema.cpp
    mission/MissionPackageCodec.cpp
    mission/MissionPackageSource.cpp
    mission/MissionPackageManager.cpp
)
add_executable(MissionCompiler EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/SRC/Tools/MissionCompiler.cpp
    ${_mission_package_sources}
)
add_executable(MissionPackageTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionPackageTests.cpp
    ${_mission_package_sources}
    mission/MissionConditionEvaluator.cpp
    mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp
    mission/MissionCheckpoint.cpp
)
add_executable(MissionStudioRuntimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionStudioRuntimeTests.cpp
    ${_mission_package_sources}
    mission/MissionConditionEvaluator.cpp
    mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp
    mission/MissionCheckpoint.cpp
    mission/MissionCheckpointCodec.cpp
)
add_executable(MissionStudioSystemsTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionStudioSystemsTests.cpp
    ${_mission_package_sources}
    mission/MissionConditionEvaluator.cpp
    mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp
    mission/MissionCheckpoint.cpp
    mission/MissionCheckpointCodec.cpp
)
add_executable(MissionStudioDungeonTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionStudioDungeonTests.cpp
    ${_mission_package_sources}
    mission/MissionConditionEvaluator.cpp mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp mission/MissionCheckpoint.cpp mission/MissionCheckpointCodec.cpp
    mission/MissionDungeonBinding.cpp
    mission/MissionDungeonController.cpp
)
target_link_libraries(MissionStudioDungeonTests PRIVATE EnTT::EnTT)
foreach(_mission_package_target MissionCompiler MissionPackageTests MissionStudioRuntimeTests MissionStudioSystemsTests MissionStudioDungeonTests)
    target_include_directories(${_mission_package_target} PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
    target_link_libraries(${_mission_package_target} PRIVATE Threads::Threads OpenSSL::Crypto)
    if(TARGET auriga_sanitizers)
        target_link_libraries(${_mission_package_target} PRIVATE auriga_sanitizers)
    endif()
endforeach()
add_test(NAME mission_package COMMAND MissionPackageTests
    ${CMAKE_SOURCE_DIR}/config/mission_engine_package.example.json)

set(_mission_persistence_sources
    ${_mission_package_sources}
    mission/MissionConditionEvaluator.cpp
    mission/MissionEventRouter.cpp
    mission/MissionRuntime.cpp
    mission/MissionCheckpoint.cpp
    mission/MissionCheckpointCodec.cpp
    mission/MissionActions.cpp
    mission/MissionRewardBinding.cpp
)
# The typed Mission coordinator and SQL integration use the same kernel/store.
target_sources(GameServer PRIVATE mission/TypedMissionItems.cpp mission/MissionProgression.cpp mission/TypedMissionWire.cpp mission/TypedMissionRuntime.cpp mission/MissionPersistence.cpp mission/MissionDungeon.cpp)
target_sources(GameServer PRIVATE mission/MissionDungeonBinding.cpp)
target_sources(GameServer PRIVATE mission/MissionDungeonController.cpp)
target_sources(ItemPersistenceSqlTests PRIVATE ${_mission_persistence_sources} mission/MissionPersistence.cpp mission/TypedMissionItems.cpp mission/MissionProgression.cpp mission/TypedMissionWire.cpp)
target_include_directories(ItemPersistenceSqlTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(ItemPersistenceSqlTests PRIVATE Threads::Threads)
add_executable(MissionCheckpointTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionCheckpointTests.cpp
    ${_mission_persistence_sources}
)
target_include_directories(MissionCheckpointTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionCheckpointTests PRIVATE Threads::Threads OpenSSL::Crypto)
if(TARGET auriga_sanitizers)
    target_link_libraries(MissionCheckpointTests PRIVATE auriga_sanitizers)
endif()
add_test(NAME mission_checkpoint COMMAND MissionCheckpointTests)

add_executable(ItemMissionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/ItemMissionTests.cpp
    ${_mission_persistence_sources}
    mission/ItemDelivery.cpp)
target_include_directories(ItemMissionTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(ItemMissionTests PRIVATE AurigaItemCatalog Threads::Threads OpenSSL::Crypto)
target_compile_features(ItemMissionTests PRIVATE cxx_std_23)
add_test(NAME item_missions COMMAND ItemMissionTests)
set_tests_properties(item_missions PROPERTIES LABELS server TIMEOUT 60)
if(MSVC)
    set_target_properties(ItemMissionTests PROPERTIES VS_GLOBAL_ImportDirectoryBuildProps false VS_GLOBAL_ImportDirectoryBuildTargets false)
endif()

add_executable(MissionRewardsTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionRewardsTests.cpp
    ${_mission_persistence_sources}
)
target_include_directories(MissionRewardsTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionRewardsTests PRIVATE Threads::Threads OpenSSL::Crypto)
if(TARGET auriga_sanitizers)
    target_link_libraries(MissionRewardsTests PRIVATE auriga_sanitizers)
endif()
add_test(NAME mission_rewards COMMAND MissionRewardsTests
    ${CMAKE_SOURCE_DIR}/tests/server/fixtures/mission_package_v1.aurmission
    ${CMAKE_SOURCE_DIR}/config/mission_engine_reward_package.example.json)

add_executable(MissionPersistenceTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionPersistenceTests.cpp
    ${_mission_persistence_sources}
    mission/MissionPersistence.cpp
)

target_include_directories(MissionPersistenceTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionPersistenceTests PRIVATE SERVER S_SQL S_Core Threads::Threads OpenSSL::Crypto)
if(WIN32)
    target_link_libraries(MissionPersistenceTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    foreach(_mission_tool MissionCoreTests MissionCheck MissionCompiler MissionPackageTests MissionCheckpointTests MissionPersistenceTests MissionRewardsTests)
        add_custom_command(TARGET ${_mission_tool} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:${_mission_tool}>"
        )
    endforeach()
endif()
add_test(NAME mission_definition_example COMMAND MissionCheck
    ${CMAKE_SOURCE_DIR}/config/mission_engine_core.example.json)

add_executable(LoggingShutdownTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoggingShutdownTests.cpp
)
target_link_libraries(LoggingShutdownTests PRIVATE SERVER S_Core)
add_test(NAME logging_shutdown COMMAND LoggingShutdownTests)

add_executable(ServerPackageCheck EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/SRC/Tools/ServerPackageCheck.cpp
    core/JsonFile.cpp
    quest/quest_data.cpp
    quest/quest_source.cpp
    quest/quest_snapshot.cpp
)
target_link_libraries(ServerPackageCheck PRIVATE SERVER LUA S_Core)

add_executable(MotionTimingTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MotionTimingTests.cpp
    entity/motion.cpp
)
target_link_libraries(MotionTimingTests PRIVATE SERVER EnTT::EnTT LUA S_Core)
if(WIN32)
    target_link_libraries(MotionTimingTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(MSVC)
    target_compile_options(MotionTimingTests PRIVATE /Gy)
    target_link_options(MotionTimingTests PRIVATE /OPT:REF /OPT:NOICF)
else()
    target_compile_options(MotionTimingTests PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(MotionTimingTests PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME motion_timing COMMAND MotionTimingTests)

if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET ServerPackageCheck POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}"
            "$<TARGET_FILE_DIR:ServerPackageCheck>"
    )
    add_custom_command(TARGET MotionTimingTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}"
            "$<TARGET_FILE_DIR:MotionTimingTests>"
    )
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME legacy_item_retirement COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_SOURCE_DIR}/tests/server/LegacyItemRetirementTests.py)
    add_test(NAME mission_database_tools COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_SOURCE_DIR}/tests/server/MissionDatabaseToolsTests.py)
    add_test(NAME mission_package_tools COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_SOURCE_DIR}/tests/server/MissionPackageToolsTests.py
        --compiler $<TARGET_FILE:MissionCompiler>
        --source ${CMAKE_SOURCE_DIR}/config/mission_engine_package.example.json)
    add_test(NAME mission_studio_authoring COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_SOURCE_DIR}/tests/server/MissionStudioAuthoringTests.py
        --compiler $<TARGET_FILE:MissionCompiler>
        --runtime $<TARGET_FILE:MissionStudioRuntimeTests>
        --systems-runtime $<TARGET_FILE:MissionStudioSystemsTests>
        --dungeon-runtime $<TARGET_FILE:MissionStudioDungeonTests>)
    add_test(NAME server_config_tools COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerConfigToolsTests.py)
    add_test(NAME server_package_tools COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerPackageToolsTests.py --checker $<TARGET_FILE:ServerPackageCheck>)
    add_test(NAME quest_source_migration COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/QuestSourceMigrationTests.py --checker $<TARGET_FILE:ServerPackageCheck>)
    add_test(NAME server_manager_tools COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerManagerTests.py)
    add_test(NAME server_manager_ssh COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerManagerSshTests.py)
    add_test(NAME server_manager_password COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerManagerPasswordTests.py)
    add_test(NAME server_backup_tools COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerBackupTests.py)
    add_test(NAME server_manager_backups COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ServerManagerBackupTests.py)
endif()

# Headless regression checks compile the production attribute and switchbot
# sources with service test doubles; no server/DB startup is needed.
if(NOT MSVC)
        endif()

# The switchbot job lifecycle: player-id index, warp freeze, timer, P2P
# hand-off and teardown, over the production source.

add_executable(OXEventTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/OXEventTests.cpp
    world/OXEvent.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(OXEventTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog)
target_link_libraries(OXEventTests PRIVATE AurigaMapRuntime)
target_sources(OXEventTests PRIVATE ecs/services/MapActivityService.cpp)
if(MSVC)
    target_compile_options(OXEventTests PRIVATE /Gy)
    target_link_options(OXEventTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME ox_event COMMAND OXEventTests)

add_executable(QuestRuntimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/QuestRuntimeTests.cpp
    quest/questmanager.cpp
    quest/quest_data.cpp
    quest/quest_source.cpp
    quest/quest_snapshot.cpp
    quest/quest_runtime.cpp
    quest/quest_hotreload.cpp
    quest/quest_reload_control.cpp
    quest/quest_execution.cpp
    quest/questevent.cpp
    quest/questpc.cpp
    quest/questlua_npc.cpp
    quest/questlua_event_flag.cpp
    quest/trigger.cpp
    ecs/VIDRegistry.cpp
    ecs/systems/QuestSystem.cpp
    ecs/services/TimerService.cpp
    core/utils.cpp
)
target_link_libraries(QuestRuntimeTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Poly AurigaItemDomain)
target_sources(QuestRuntimeTests PRIVATE ecs/services/MapActivityService.cpp)
if(MSVC)
    target_compile_options(QuestRuntimeTests PRIVATE /Gy)
    target_link_options(QuestRuntimeTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(QuestRuntimeTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME quest_runtime COMMAND QuestRuntimeTests)

add_executable(QuestTargetLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/QuestTargetLifecycleTests.cpp
    entity/target.cpp
    quest/quest_runtime.cpp
    ecs/services/MapActivityService.cpp
)
target_link_libraries(QuestTargetLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaMapRuntime AurigaItemCatalog)
if(MSVC)
    target_compile_options(QuestTargetLifecycleTests PRIVATE /Gy)
    target_link_options(QuestTargetLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(QuestTargetLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME quest_target_lifecycle COMMAND QuestTargetLifecycleTests)
set_tests_properties(quest_target_lifecycle PROPERTIES LABELS server TIMEOUT 60)
if(Python3_Interpreter_FOUND)
    add_test(NAME quest_hotreload COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/QuestHotreloadTests.py
        --core $<TARGET_FILE:QuestRuntimeTests> --checker $<TARGET_FILE:ServerPackageCheck>)
endif()

add_executable(LuaSourceTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LuaSourceTests.cpp
    ${CMAKE_SOURCE_DIR}/tests/server/NPCSourceTests.cpp
    ${CMAKE_SOURCE_DIR}/tests/server/DungeonQuestTests.cpp
    quest/quest_source.cpp
    quest/questnpc.cpp
    quest/quest_runtime.cpp
    quest/quest_snapshot.cpp
)
target_link_libraries(LuaSourceTests PRIVATE LUA SERVER EnTT::EnTT S_Core AurigaItemCatalog)
if(MSVC)
    target_compile_options(LuaSourceTests PRIVATE /Gy)
    target_link_options(LuaSourceTests PRIVATE /OPT:REF /OPT:NOICF)
else()
    target_compile_options(LuaSourceTests PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(LuaSourceTests PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME lua_sources COMMAND LuaSourceTests)

add_executable(QuestDataTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/QuestDataTests.cpp
    quest/quest_data.cpp
)
target_link_libraries(QuestDataTests PRIVATE SERVER)
add_test(NAME quest_data COMMAND QuestDataTests)

add_executable(HorseRuntimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/HorseRuntimeTests.cpp
    pet/horse_rider.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(HorseRuntimeTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
add_test(NAME horse_runtime COMMAND HorseRuntimeTests)

add_executable(EquipmentChecksTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/EquipmentChecksTests.cpp)
target_link_libraries(EquipmentChecksTests PRIVATE AurigaItemCatalog)
add_test(NAME typed_equipment_checks COMMAND EquipmentChecksTests)

add_executable(WeddingLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/WeddingLifecycleTests.cpp
    social/wedding.cpp
)
target_link_libraries(WeddingLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemDomain)
target_sources(WeddingLifecycleTests PRIVATE ecs/services/MapActivityService.cpp)
add_test(NAME wedding_lifecycle COMMAND WeddingLifecycleTests)

# The guild member rows over the production guild.cpp: the player-id
# index, add/load/remove, the member packets and the row lifetime.
add_executable(GuildMemberLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/GuildMemberLifecycleTests.cpp
    guild/guild.cpp
    ecs/PIDRegistry.cpp
)
target_link_libraries(GuildMemberLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog)
if(WIN32)
    target_link_libraries(GuildMemberLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME guild_member_lifecycle COMMAND GuildMemberLifecycleTests)

# The LoginServer's Database link (login_db_link.cpp) against a scripted
# Database on a loopback socket: the interserver auth handshake accepted,
# and refused in each way it can be.
add_executable(LoginDbLinkTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoginDbLinkTests.cpp
    ../LoginServer/login_db_link.cpp
)
target_link_libraries(LoginDbLinkTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(LoginDbLinkTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME login_db_link COMMAND LoginDbLinkTests)

# The login server's account authentication from the raw LOGIN3 bytes, over a
# recording session and account database.
add_executable(LoginAuthTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoginAuthTests.cpp
    ../LoginServer/login_auth.cpp
    ../LoginServer/login_hwid.cpp
    ../LoginServer/login_limiter.cpp
)
target_link_libraries(LoginAuthTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(LoginAuthTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME login_auth COMMAND LoginAuthTests)

add_executable(LoginLimiterTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoginLimiterTests.cpp
    ../LoginServer/login_limiter.cpp
)
target_link_libraries(LoginLimiterTests PRIVATE SERVER)
add_test(NAME login_limiter COMMAND LoginLimiterTests)

add_executable(CharacterSelectionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/CharacterSelectionTests.cpp
    network/character_selection.cpp
)
target_link_libraries(CharacterSelectionTests PRIVATE SERVER EnTT::EnTT)
add_test(NAME character_selection COMMAND CharacterSelectionTests)

add_executable(PlayerLoadTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerLoadTests.cpp
    ../Database/player_load.cpp
)
target_link_libraries(PlayerLoadTests PRIVATE SERVER)
add_test(NAME player_load COMMAND PlayerLoadTests)

add_executable(PlayerSessionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerSessionTests.cpp
    ../Database/player_load.cpp
)
target_link_libraries(PlayerSessionTests PRIVATE SERVER S_Core S_SQL)
if(WIN32)
    target_link_libraries(PlayerSessionTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(TARGET auriga_sanitizers)
    target_link_libraries(PlayerSessionTests PRIVATE auriga_sanitizers)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET PlayerSessionTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:PlayerSessionTests>")
endif()
add_test(NAME player_session COMMAND PlayerSessionTests)

add_executable(PlayerCacheDrainTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerCacheDrainTests.cpp
    ../Database/player_cache_drain.cpp
    ../Database/Cache.cpp
    ../Database/player_save.cpp
)
target_link_libraries(PlayerCacheDrainTests PRIVATE SERVER S_Core S_SQL)
if(WIN32)
    target_link_libraries(PlayerCacheDrainTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(TARGET auriga_sanitizers)
    target_link_libraries(PlayerCacheDrainTests PRIVATE auriga_sanitizers)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET PlayerCacheDrainTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:PlayerCacheDrainTests>")
endif()
add_test(NAME player_cache_drain COMMAND PlayerCacheDrainTests)

add_executable(PlayerCacheProtocolTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerCacheProtocolTests.cpp)
target_link_libraries(PlayerCacheProtocolTests PRIVATE SERVER S_Core)
if(TARGET auriga_sanitizers)
    target_link_libraries(PlayerCacheProtocolTests PRIVATE auriga_sanitizers)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET PlayerCacheProtocolTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:PlayerCacheProtocolTests>")
endif()
add_test(NAME player_cache_protocol COMMAND PlayerCacheProtocolTests)

add_executable(PlayerCacheSnapshotTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerCacheSnapshotTests.cpp)
target_link_libraries(PlayerCacheSnapshotTests PRIVATE SERVER S_Core)
if(TARGET auriga_sanitizers)
    target_link_libraries(PlayerCacheSnapshotTests PRIVATE auriga_sanitizers)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET PlayerCacheSnapshotTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:PlayerCacheSnapshotTests>")
endif()
add_test(NAME player_cache_snapshot COMMAND PlayerCacheSnapshotTests)

add_executable(ResourceAdmissionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/ResourceAdmissionTests.cpp)
target_link_libraries(ResourceAdmissionTests PRIVATE SERVER S_Core EnTT::EnTT Threads::Threads)
if(TARGET auriga_sanitizers)
    target_link_libraries(ResourceAdmissionTests PRIVATE auriga_sanitizers)
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET ResourceAdmissionTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:ResourceAdmissionTests>")
endif()
add_test(NAME resource_admission COMMAND ResourceAdmissionTests)


add_executable(LoginByKeyTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoginByKeyTests.cpp
    ../Database/login_validation.cpp
)
target_link_libraries(LoginByKeyTests PRIVATE SERVER S_Core)
add_test(NAME login_by_key COMMAND LoginByKeyTests)

add_executable(PlayerCreateTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PlayerCreateTests.cpp
    ../Database/player_create.cpp
)
target_link_libraries(PlayerCreateTests PRIVATE SERVER S_SQL S_Core)
if(WIN32)
    target_link_libraries(PlayerCreateTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME player_create COMMAND PlayerCreateTests)

add_executable(DatabaseTimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/DatabaseTimeTests.cpp
    ../Database/ClientManagerEventFlag.cpp
    ../Database/player_save.cpp
    ../Database/Marriage.cpp
    ../Database/PrivManager.cpp
)
target_link_libraries(DatabaseTimeTests PRIVATE SERVER S_SQL S_Core)
if(MSVC)
    target_compile_options(DatabaseTimeTests PRIVATE /Gy)
    target_link_options(DatabaseTimeTests PRIVATE /OPT:REF /OPT:NOICF)
else()
    target_compile_options(DatabaseTimeTests PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(DatabaseTimeTests PRIVATE -Wl,--gc-sections)
endif()
if(WIN32)
    target_link_libraries(DatabaseTimeTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME database_time COMMAND DatabaseTimeTests)

add_executable(PrivilegeTimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PrivilegeTimeTests.cpp
    social/priv_manager.cpp
)
target_link_libraries(PrivilegeTimeTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemDomain)
add_test(NAME privilege_time COMMAND PrivilegeTimeTests)

add_executable(PacketStringTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PacketStringTests.cpp
    network/packet_validation.cpp
    network/packet_info.cpp
)
target_link_libraries(PacketStringTests PRIVATE SERVER S_Core EnTT::EnTT)
add_test(NAME packet_strings COMMAND PacketStringTests)

# A login session on a loopback socket over TLS: the handshake and LOGIN3,
# with packets split across reads.
add_executable(LoginSessionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/LoginSessionTests.cpp
    ../LoginServer/login_session.cpp
    ../LoginServer/login_auth.cpp
    ../LoginServer/login_hwid.cpp
    ../LoginServer/login_limiter.cpp
)
target_link_libraries(LoginSessionTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(LoginSessionTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME login_session COMMAND LoginSessionTests)

# PeerSession over TLS on a loopback socket: a trusted client, a plaintext
# client, an outdated TLS client and a peer that never handshakes.
add_executable(TlsSessionTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/TlsSessionTests.cpp
)
target_link_libraries(TlsSessionTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(TlsSessionTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME tls_session COMMAND TlsSessionTests)

# Queued TCP/TLS writes must progress while the game completion pump is idle.
add_executable(PeerSessionWriteTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PeerSessionWriteTests.cpp
)
target_link_libraries(PeerSessionWriteTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(PeerSessionWriteTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME peer_session_writes COMMAND PeerSessionWriteTests)

# The server-to-server MAC, pinned to the value the previous implementation
# produced, plus nonces and timestamps.
add_executable(PeerAuthTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PeerAuthTests.cpp
)
target_link_libraries(PeerAuthTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(PeerAuthTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME peer_auth COMMAND PeerAuthTests)

# Core byte buffers under the asio session patterns: an output buffer that is
# rarely drained to empty, a reader left with partial packets, growth.
add_executable(BufferTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/BufferTests.cpp
)
target_link_libraries(BufferTests PRIVATE SERVER S_Core)
if(WIN32)
    target_link_libraries(BufferTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME core_buffer COMMAND BufferTests)

# common/singleton.h: registration at the derived address, no copies, and a
# hard stop - also with NDEBUG - on a second instance or a use with none alive.
add_executable(SingletonTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/SingletonTests.cpp
)
target_link_libraries(SingletonTests PRIVATE SERVER)
add_test(NAME singleton COMMAND SingletonTests)

# The daily reward's DB chains over a scripted database that runs the queries
# in order, like the async worker: claims sent at once, one machine with two
# characters, a claim taken by another channel, the gift window reload.
add_executable(DailyRewardTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/DailyRewardTests.cpp
    command/daily_reward.cpp
)
target_link_libraries(DailyRewardTests PRIVATE SERVER EnTT::EnTT AurigaItemCatalog)
target_include_directories(DailyRewardTests PRIVATE "${CMAKE_SOURCE_DIR}/SRC/ItemDomain")
if(WIN32)
    target_link_libraries(DailyRewardTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME daily_reward COMMAND DailyRewardTests)

# The SQL layer's prepared result path (StorePreparedResult) over a scripted
# double of the MySQL statement API: whole cells, NULLs, truncated values.
add_executable(AsyncSqlPreparedTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlPreparedTests.cpp
)
target_link_libraries(AsyncSqlPreparedTests PRIVATE SERVER S_SQL)
if(WIN32)
    target_link_libraries(AsyncSqlPreparedTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME async_sql_prepared COMMAND AsyncSqlPreparedTests)

# item schema without auto-increment, full boxes and a cold process after crash.

# Opt-in real database tests. The runner creates its own datadir and loopback
# port; it never connects to an existing MariaDB service.
add_executable(AsyncSqlMariaDbTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlMariaDbTests.cpp
)
target_link_libraries(AsyncSqlMariaDbTests PRIVATE SERVER S_SQL S_Core)
if(WIN32)
    target_link_libraries(AsyncSqlMariaDbTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
set(AURIGA_TEST_MARIADB_BIN_DIR "" CACHE PATH "Isolated MariaDB test distribution bin directory (Windows)")
if(WIN32 AND AURIGA_TEST_MARIADB_BIN_DIR)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME async_sql_mariadb_isolated
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlMariaDbTests.py
            --server-bin-dir ${AURIGA_TEST_MARIADB_BIN_DIR}
            --test-executable $<TARGET_FILE:AsyncSqlMariaDbTests>
            --work-dir ${CMAKE_BINARY_DIR}/mission-sql-isolated
    )
    add_test(NAME player_session_mariadb
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlMariaDbTests.py
            --server-bin-dir ${AURIGA_TEST_MARIADB_BIN_DIR}
            --test-executable $<TARGET_FILE:PlayerSessionTests>
            --work-dir ${CMAKE_BINARY_DIR}/player-session-isolated
            --drop-commit-count 0
    )
    set_tests_properties(player_session_mariadb PROPERTIES TIMEOUT 180 LABELS "server;integration")
    add_test(NAME player_cache_drain_mariadb
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlMariaDbTests.py
            --server-bin-dir ${AURIGA_TEST_MARIADB_BIN_DIR}
            --test-executable $<TARGET_FILE:PlayerCacheDrainTests>
            --work-dir ${CMAKE_BINARY_DIR}/player-cache-drain-isolated
            --test-argument ${CMAKE_SOURCE_DIR}/db/schema.sql
            --drop-commit-count 0
    )
    set_tests_properties(player_cache_drain_mariadb PROPERTIES TIMEOUT 180 LABELS "server;integration")
    add_test(NAME mission_persistence_mariadb
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/server/AsyncSqlMariaDbTests.py
            --server-bin-dir ${AURIGA_TEST_MARIADB_BIN_DIR}
            --test-executable $<TARGET_FILE:MissionPersistenceTests>
            --work-dir ${CMAKE_BINARY_DIR}/mission-persistence-isolated
            --test-argument ${CMAKE_SOURCE_DIR}/db/migrations/2026-10-25_mission_engine_persistence.sql
            --test-argument ${CMAKE_SOURCE_DIR}/db/migrations/2026-10-25_mission_engine_actions.sql
            --test-argument ${CMAKE_SOURCE_DIR}/db/schema.sql
            --drop-commit-count 2
            --followup-argument=--cold-check
            --crash-server-before-followup
    )
endif()

add_executable(MarriageLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MarriageLifecycleTests.cpp
    social/marriage.cpp
    ecs/PIDRegistry.cpp
)
target_link_libraries(MarriageLifecycleTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemDomain)
add_test(NAME marriage_lifecycle COMMAND MarriageLifecycleTests)

add_executable(PartyLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PartyLifecycleTests.cpp
    social/party.cpp
)
target_link_libraries(PartyLifecycleTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
target_include_directories(PartyLifecycleTests PRIVATE "${CMAKE_SOURCE_DIR}/SRC/ItemDomain")
add_test(NAME party_lifecycle COMMAND PartyLifecycleTests)

add_executable(DungeonLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/DungeonLifecycleTests.cpp
    dungeon/dungeon.cpp
    dungeon/PyramidDungeonRazor93.cpp
    dungeon/OrcsDungeon.cpp
    dungeon/TritonTempleDungeon.cpp
    dungeon/ValentineDungeon.cpp
    dungeon/EasterDungeon.cpp
    dungeon/NightmareDungeonRazor93.cpp
    dungeon/RuneDungeon.cpp
    dungeon/Halloween2022Dungeon.cpp
    dungeon/VikingDungeon.cpp
)
target_link_libraries(DungeonLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog AurigaItemDomain)
target_sources(DungeonLifecycleTests PRIVATE ecs/services/MapActivityService.cpp ecs/services/DungeonActivityService.cpp)
add_test(NAME dungeon_lifecycle COMMAND DungeonLifecycleTests)


add_executable(MountLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MountLifecycleTests.cpp
    pet/PetSystem.cpp
)
target_link_libraries(MountLifecycleTests PRIVATE SERVER EnTT::EnTT AurigaItemCatalog)
add_test(NAME mount_lifecycle COMMAND MountLifecycleTests)

add_executable(SocialRelationTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/SocialRelationTests.cpp
    ecs/systems/SocialSystem.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(SocialRelationTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
if(MSVC)
    target_compile_options(SocialRelationTests PRIVATE /Gy)
    target_link_options(SocialRelationTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(SocialRelationTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME social_relation COMMAND SocialRelationTests)



add_executable(QuickslotTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/QuickslotTests.cpp
    ecs/systems/PlayerItemActions.cpp
)
target_link_libraries(QuickslotTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog)
add_test(NAME quickslots COMMAND QuickslotTests)

add_executable(SpatialLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/SpatialLifecycleTests.cpp
    entity/movement_input.cpp
    ecs/services/MapWorldHooks.cpp
    ecs/CBuildingRegistry.cpp
    ecs/services/SpatialService.cpp
    ecs/systems/VisibilitySystem.cpp
    ecs/systems/MovementSystem.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(SpatialLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Base AurigaItemCatalog)
if(WIN32)
    target_link_libraries(SpatialLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(MSVC)
    target_compile_options(SpatialLifecycleTests PRIVATE /Gy)
    target_link_options(SpatialLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
else()
    target_compile_options(SpatialLifecycleTests PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(SpatialLifecycleTests PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME spatial_lifecycle COMMAND SpatialLifecycleTests)
add_test(NAME sector_attribute_sharing COMMAND SpatialLifecycleTests --attribute-sharing)
add_test(NAME sector_membership_native COMMAND SpatialLifecycleTests --verify-membership)
add_test(NAME sector_terrain_native COMMAND SpatialLifecycleTests --verify-terrain)
add_test(NAME dense_map_native COMMAND SpatialLifecycleTests --verify-dense-map)
add_test(NAME visibility_load_native COMMAND SpatialLifecycleTests --verify-visibility-load)

add_executable(BuildingLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/BuildingLifecycleTests.cpp
    world/building.cpp
    ecs/CBuildingRegistry.cpp
    ecs/services/BuildingCollisionService.cpp
    ecs/services/MapActivityService.cpp
)
target_link_libraries(BuildingLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemDomain AurigaMapRuntime)
if(MSVC)
    target_compile_options(BuildingLifecycleTests PRIVATE /Gy)
    target_link_options(BuildingLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME building_lifecycle COMMAND BuildingLifecycleTests)

add_executable(EntityNetworkDispatchTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/EntityNetworkDispatchTests.cpp
    entity/entity.cpp
    ecs/services/EntityNetworkDispatch.cpp
    ecs/systems/NetworkSyncSystem.cpp
)
target_link_libraries(EntityNetworkDispatchTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemPersistenceSql)
if(MSVC)
    target_compile_options(EntityNetworkDispatchTests PRIVATE /Gy)
    target_link_options(EntityNetworkDispatchTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME entity_network_dispatch COMMAND EntityNetworkDispatchTests)

add_executable(PointCalculationTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PointCalculationTests.cpp
    ecs/systems/BonusPrecisionSystem.cpp
    ecs/systems/PointSystem.cpp
    ecs/systems/StatSystem.cpp
)
target_link_libraries(PointCalculationTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
add_test(NAME point_calculation COMMAND PointCalculationTests)

add_executable(CombatStateTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/CombatStateTests.cpp
    ${CMAKE_SOURCE_DIR}/tests/server/NoActiveTypedCombat.cpp
    ecs/systems/CombatSystem.cpp
    combat/battle.cpp
)
target_compile_definitions(CombatStateTests PRIVATE ENABLE_ANTICHEAT ENABLE_CHECK_BATTLE)
# Typed item and equipment helpers use the pure catalog/domain library.
target_link_libraries(CombatStateTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
if(WIN32)
    target_link_libraries(CombatStateTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME combat_state COMMAND CombatStateTests)

add_executable(AIStateTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/AIStateTests.cpp
    ecs/systems/AISystem.cpp
    ecs/Registry.cpp
)
target_link_libraries(AIStateTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
if(WIN32)
    target_link_libraries(AIStateTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME ai_state COMMAND AIStateTests)

add_executable(AffectLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/AffectLifecycleTests.cpp
    ecs/systems/AffectSystem.cpp
    pet/horsename_manager.cpp
)
target_link_libraries(AffectLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog)
if(WIN32)
    target_link_libraries(AffectLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME affect_lifecycle COMMAND AffectLifecycleTests)

add_executable(EventLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/EventLifecycleTests.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(EventLifecycleTests PRIVATE SERVER EnTT::EnTT AurigaItemCatalog)
add_test(NAME event_lifecycle COMMAND EventLifecycleTests)

add_executable(CharacterManagerTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/CharacterManagerTests.cpp
    entity/char_manager.cpp
    ecs/services/MapWaveService.cpp
    ecs/services/ActorLifetimeService.cpp
    ecs/services/MapActivityService.cpp
    ecs/VIDRegistry.cpp
    ecs/PIDRegistry.cpp
    ecs/services/TimerService.cpp
)
target_link_libraries(CharacterManagerTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
if(WIN32)
    target_link_libraries(CharacterManagerTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME character_manager COMMAND CharacterManagerTests)

add_executable(MapWaveLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MapWaveLifecycleTests.cpp
    ecs/services/MapWaveService.cpp
)
target_link_libraries(MapWaveLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaMapRuntime AurigaItemCatalog)
if(MSVC)
    target_compile_options(MapWaveLifecycleTests PRIVATE /Gy)
    target_link_options(MapWaveLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
add_test(NAME map_wave_lifecycle COMMAND MapWaveLifecycleTests)
set_tests_properties(map_wave_lifecycle PROPERTIES LABELS server TIMEOUT 60)


add_executable(GmCommandTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/GmCommandTests.cpp
    command/cmd_gm.cpp
    combat/skill_power.cpp
    ecs/systems/SkillSystem.cpp
    ecs/PIDRegistry.cpp
    core/utils.cpp
)
target_link_libraries(GmCommandTests PRIVATE SERVER EnTT::EnTT LUA S_Core S_Poly AurigaItemCatalog)
if(MSVC)
    # Keep actual command bodies while dropping unrelated server entry points.
    target_compile_options(GmCommandTests PRIVATE /Gy)
    target_link_options(GmCommandTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(GmCommandTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME gm_commands COMMAND GmCommandTests)

add_executable(PvpDisconnectLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/PvpDisconnectLifecycleTests.cpp
)
target_link_libraries(PvpDisconnectLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaItemCatalog)
if(MSVC)
    target_compile_options(PvpDisconnectLifecycleTests PRIVATE /Gy)
    target_link_options(PvpDisconnectLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(PvpDisconnectLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME pvp_disconnect_lifecycle COMMAND PvpDisconnectLifecycleTests)
set_tests_properties(pvp_disconnect_lifecycle PROPERTIES LABELS server TIMEOUT 60)

add_executable(WarriorMobilityLifecycleTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/WarriorMobilityLifecycleTests.cpp
)
target_link_libraries(WarriorMobilityLifecycleTests PRIVATE SERVER EnTT::EnTT LUA S_Core AurigaMapRuntime AurigaItemCatalog)
if(MSVC)
    target_compile_options(WarriorMobilityLifecycleTests PRIVATE /Gy)
    target_link_options(WarriorMobilityLifecycleTests PRIVATE /OPT:REF /OPT:NOICF)
endif()
if(WIN32)
    target_link_libraries(WarriorMobilityLifecycleTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
add_test(NAME warrior_mobility_lifecycle COMMAND WarriorMobilityLifecycleTests)
set_tests_properties(warrior_mobility_lifecycle PROPERTIES LABELS server TIMEOUT 60)


# These suites replace the SQL connection/worker, but SQLMsg destruction still
# uses the production drain cancellation helper. Do not link a live SQL worker.
foreach(_sql_seam_test CombatStateTests DailyRewardTests DungeonLifecycleTests  GuildMemberLifecycleTests
           LoginAuthTests LoginSessionTests
        MotionTimingTests MountLifecycleTests OXEventTests QuickslotTests )
    target_sources(${_sql_seam_test} PRIVATE ../SQL/QueueDrain.cpp)
    target_link_libraries(${_sql_seam_test} PRIVATE Threads::Threads)
endforeach()

# The isolated ECS fixtures have no active raid world. Its production hooks
# still need an explicit test boundary after the BGFX raid integration.
foreach(_no_raid_test SpatialLifecycleTests PointCalculationTests CombatStateTests AffectLifecycleTests GmCommandTests)
    target_sources(${_no_raid_test} PRIVATE ${CMAKE_SOURCE_DIR}/tests/server/NoActiveRaid.cpp)
endforeach()

# Exercise the same generation-aware diagnostic implementation as GameServer.
# The isolated event suite has no diagnostic dependency.
foreach(_ecs_test  MountLifecycleTests   QuickslotTests PointCalculationTests CombatStateTests AffectLifecycleTests CharacterManagerTests GmCommandTests )
    target_sources(${_ecs_test} PRIVATE ecs/EcsDiagnostics.cpp)
endforeach()

if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    foreach(_asan_target LuaSourceTests GameServer MapLocationTests MapFileServiceTests ServerConfigTests DatabaseTimeTests PrivilegeTimeTests OXEventTests QuestRuntimeTests QuestDataTests HorseRuntimeTests  MountLifecycleTests    QuickslotTests SpatialLifecycleTests BuildingLifecycleTests  EntityNetworkDispatchTests PointCalculationTests CombatStateTests AffectLifecycleTests EventLifecycleTests CharacterManagerTests GmCommandTests PvpDisconnectLifecycleTests WarriorMobilityLifecycleTests SocialRelationTests AsyncSqlPreparedTests AsyncSqlMariaDbTests)
        add_custom_command(TARGET ${_asan_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${AURIGA_ASAN_RUNTIME_DLL}"
                "$<TARGET_FILE_DIR:${_asan_target}>"
            COMMENT "Copying MSVC AddressSanitizer runtime"
        )
    endforeach()
endif()

# LPENTITY.4-fixup.3: runtime drift detector. Debug only.
# Compares legacy CHARACTER fields to ECS components inside
# EntityNetworkDispatch::BuildCharacterInsert. Removed in LPENTITY.6.
# It was on for RelWithDebInfo as well, which is the configuration the live
# server runs: DriftSweep walks every character entity every five seconds and
# recomputes its viewer set from nearby sectors, and the same flag adds a parity
# check inside BuildCharacterInsert, on the path every insert packet takes.
target_compile_definitions(GameServer PRIVATE
    $<$<CONFIG:Debug>:AURIGA_LPENTITY_FIXUP_AUDIT>
)

# Build every registered server test explicitly, including EXCLUDE_FROM_ALL
add_executable(HerbalismRulesTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/HerbalismRulesTests.cpp)
add_test(NAME herbalism_rules COMMAND HerbalismRulesTests)

add_executable(RetiredContentTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/RetiredContentTests.cpp)
target_link_libraries(RetiredContentTests PRIVATE SERVER)
add_test(NAME retired_content COMMAND RetiredContentTests)
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET RetiredContentTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AURIGA_ASAN_RUNTIME_DLL}"
            "$<TARGET_FILE_DIR:RetiredContentTests>")
endif()

add_executable(MissionPassRulesTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/MissionPassRulesTests.cpp)
find_path(AURIGA_MISSION_PASS_JSON_INCLUDE NAMES nlohmann/json.hpp REQUIRED)
target_include_directories(MissionPassRulesTests PRIVATE ${AURIGA_MISSION_PASS_JSON_INCLUDE})
add_test(NAME mission_pass_rules COMMAND MissionPassRulesTests
    ${CMAKE_SOURCE_DIR}/config/mission_pass.json.example)

# Build every registered server test explicitly, including EXCLUDE_FROM_ALL
# executables. CTest is enabled at the root, also for a fresh checkout.
add_executable(SpyQuestRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/SpyQuestRulesTests.cpp)
target_link_libraries(SpyQuestRulesTests PRIVATE AurigaMapRuntime)
add_test(NAME spy_quest_rules COMMAND SpyQuestRulesTests)
add_executable(CaravanRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/CaravanRulesTests.cpp)
add_test(NAME caravan_rules COMMAND CaravanRulesTests)
add_executable(EclipseRaidRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/EclipseRaidRulesTests.cpp)
add_test(NAME eclipse_raid_rules COMMAND EclipseRaidRulesTests)
add_executable(ICCMarrowgarTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCMarrowgarTests.cpp)
add_test(NAME icc_marrowgar_domain COMMAND ICCMarrowgarTests)
add_executable(ICCFestergutTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCFestergutTests.cpp)
add_test(NAME icc_festergut_domain COMMAND ICCFestergutTests)
add_executable(ICCSpellCatalogTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCSpellCatalogTests.cpp)
add_test(NAME icc_spell_catalog COMMAND ICCSpellCatalogTests)
add_executable(ICCMarrowgarSpellsTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCMarrowgarSpellsTests.cpp)
add_test(NAME icc_marrowgar_spells COMMAND ICCMarrowgarSpellsTests)
add_executable(ICCAuraLedgerTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCAuraLedgerTests.cpp)
add_test(NAME icc_aura_ledger COMMAND ICCAuraLedgerTests)
add_executable(ICCMarrowgarRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCMarrowgarRuntimeTests.cpp)
add_test(NAME icc_marrowgar_runtime COMMAND ICCMarrowgarRuntimeTests)
add_executable(ICCFestergutRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCFestergutRuntimeTests.cpp)
add_test(NAME icc_festergut_runtime COMMAND ICCFestergutRuntimeTests)
add_executable(ICCCreatureCatalogTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCCreatureCatalogTests.cpp)
add_test(NAME icc_creature_catalog COMMAND ICCCreatureCatalogTests)
add_executable(ICCRotfaceTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCRotfaceTests.cpp)
add_test(NAME icc_rotface_domain COMMAND ICCRotfaceTests)
add_executable(ICCRotfaceRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCRotfaceRuntimeTests.cpp)
add_test(NAME icc_rotface_runtime COMMAND ICCRotfaceRuntimeTests)
add_executable(MapRoutingRulesTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/MapRoutingRulesTests.cpp)
add_test(NAME map_routing_rules COMMAND MapRoutingRulesTests)
# Boot-time typed item catalog (item system F4, IC-034) against an owned MariaDB.
add_executable(TypedItemGrantTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/TypedItemGrantTests.cpp
    item/TypedItemGrants.cpp
)
target_link_libraries(TypedItemGrantTests PRIVATE SERVER EnTT::EnTT LUA AurigaItemCatalog)
if(MSVC)
    target_compile_options(TypedItemGrantTests PRIVATE /Gy)
    target_link_options(TypedItemGrantTests PRIVATE /OPT:REF /OPT:NOICF)
else()
    target_compile_options(TypedItemGrantTests PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(TypedItemGrantTests PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME typed_item_grants COMMAND TypedItemGrantTests)
set_tests_properties(typed_item_grants PROPERTIES LABELS server TIMEOUT 60)

add_executable(ItemCatalogRuntimeTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/ItemCatalogRuntimeTests.cpp
    item/ItemCatalogRuntime.cpp
    item/ItemStore.cpp
)
target_link_libraries(ItemCatalogRuntimeTests PRIVATE SERVER S_Core S_SQL AurigaItemCatalogSql AurigaItemPersistenceSql)
if(WIN32)
    target_link_libraries(ItemCatalogRuntimeTests PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
endif()
if(WIN32 AND AURIGA_TEST_MARIADB_BIN_DIR AND TARGET CatalogEditorTool)
    add_test(NAME item_catalog_runtime_mariadb
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/server/ItemCatalogRuntimeTests.py
            --mariadb-bin ${AURIGA_TEST_MARIADB_BIN_DIR}
            --test-executable $<TARGET_FILE:ItemCatalogRuntimeTests>
            --catalog-tool $<TARGET_FILE:CatalogEditorTool>
            --work-dir ${CMAKE_BINARY_DIR}/item-catalog-runtime-isolated
    )
endif()

get_property(_server_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
list(FILTER _server_test_targets INCLUDE REGEX "Tests$")
# Header-side spatial helpers use published ECS generations in server fixtures.
# Unused static objects are not linked.
foreach(_map_runtime_fixture IN LISTS _server_test_targets)
    target_link_libraries(${_map_runtime_fixture} PRIVATE AurigaMapRuntime)
endforeach()
add_custom_target(ServerTests DEPENDS ${_server_test_targets})
add_dependencies(ServerTests MissionStudioRuntimeTests MissionStudioSystemsTests MissionStudioDungeonTests)
add_dependencies(ServerTests ContainerOpeningTests)
add_dependencies(ServerTests TokenRedemptionTests SocketMaintenanceTests SocketInsertionTests)
add_dependencies(ServerTests ServerPackageCheck MissionCheck MissionCompiler ItemKeyTests ItemCatalogTests RefinementProfileTests BonusProfileTests AccessorySocketTests ConsumableTests AutomaticRecoveryTests TimedEffectTests ToggleEffectTests SkillBookTests RefinementRecipeTests MobDropTests QuestItemTests SocketStoneTests CostumeTests GatheringItemTests PolymorphItemTests SoulItemTests CompanionItemTests GrowthPetTests PetCareTests PetLifecycleTests SocketServiceTests InstanceAttributeTests PersistentItemTests TypedInventoryWireTests TypedGroundTests ItemPersistenceSqlTests ItemBenchTool ContainerTests CurrencyTokenTests CatalogSnapshotTests CatalogSqlReaderTests CatalogEditorTool)
get_property(_server_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${_server_tests} PROPERTIES LABELS server TIMEOUT 60)
# Compare every native dungeon handler against Lua across all scenario variants.
set_tests_properties(native_dungeon_parity PROPERTIES TIMEOUT 300)
if(TEST item_catalog_runtime_mariadb)
    set_tests_properties(item_catalog_runtime_mariadb PROPERTIES TIMEOUT 180 LABELS "server;integration")
endif()
if(TEST async_sql_mariadb_isolated)
    set_tests_properties(async_sql_mariadb_isolated PROPERTIES TIMEOUT 180 LABELS "server;integration")
    set_tests_properties(player_session_mariadb player_cache_drain_mariadb PROPERTIES TIMEOUT 180 LABELS "server;integration")
    set_tests_properties(mission_persistence_mariadb PROPERTIES TIMEOUT 180 LABELS "server;integration")
endif()

add_executable(ICCDeathwhisperTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCDeathwhisperTests.cpp)
add_test(NAME icc_deathwhisper_domain COMMAND ICCDeathwhisperTests)
add_executable(ICCDeathwhisperRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCDeathwhisperRuntimeTests.cpp)
add_test(NAME icc_deathwhisper_runtime COMMAND ICCDeathwhisperRuntimeTests)

add_executable(ICCGunshipTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCGunshipTests.cpp)
add_test(NAME icc_gunship_domain COMMAND ICCGunshipTests)
add_executable(ICCGunshipRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCGunshipRuntimeTests.cpp)
add_test(NAME icc_gunship_runtime COMMAND ICCGunshipRuntimeTests)
add_dependencies(ServerTests ICCDeathwhisperTests ICCDeathwhisperRuntimeTests ICCGunshipTests ICCGunshipRuntimeTests)
set_tests_properties(icc_deathwhisper_domain icc_deathwhisper_runtime icc_gunship_domain icc_gunship_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCSaurfangTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCSaurfangTests.cpp)
add_test(NAME icc_saurfang_domain COMMAND ICCSaurfangTests)
add_executable(ICCSaurfangRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCSaurfangRuntimeTests.cpp)
add_test(NAME icc_saurfang_runtime COMMAND ICCSaurfangRuntimeTests)
add_dependencies(ServerTests ICCSaurfangTests ICCSaurfangRuntimeTests)
set_tests_properties(icc_saurfang_domain icc_saurfang_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCPutricideTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCPutricideTests.cpp)
add_test(NAME icc_putricide_domain COMMAND ICCPutricideTests)
add_executable(ICCPutricideRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCPutricideRuntimeTests.cpp)
add_test(NAME icc_putricide_runtime COMMAND ICCPutricideRuntimeTests)
add_dependencies(ServerTests ICCPutricideTests ICCPutricideRuntimeTests)
set_tests_properties(icc_putricide_domain icc_putricide_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCBloodCouncilTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCBloodCouncilTests.cpp)
add_test(NAME icc_blood_council_domain COMMAND ICCBloodCouncilTests)
add_executable(ICCBloodCouncilRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCBloodCouncilRuntimeTests.cpp)
add_test(NAME icc_blood_council_runtime COMMAND ICCBloodCouncilRuntimeTests)
add_dependencies(ServerTests ICCBloodCouncilTests ICCBloodCouncilRuntimeTests)
set_tests_properties(icc_blood_council_domain icc_blood_council_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCBloodQueenTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCBloodQueenTests.cpp)
add_test(NAME icc_blood_queen_domain COMMAND ICCBloodQueenTests)
add_executable(ICCBloodQueenRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCBloodQueenRuntimeTests.cpp)
add_test(NAME icc_blood_queen_runtime COMMAND ICCBloodQueenRuntimeTests)
add_dependencies(ServerTests ICCBloodQueenTests ICCBloodQueenRuntimeTests)
set_tests_properties(icc_blood_queen_domain icc_blood_queen_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCValithriaTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCValithriaTests.cpp)
add_test(NAME icc_valithria_domain COMMAND ICCValithriaTests)
add_executable(ICCValithriaRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCValithriaRuntimeTests.cpp)
add_test(NAME icc_valithria_runtime COMMAND ICCValithriaRuntimeTests)
add_dependencies(ServerTests ICCValithriaTests ICCValithriaRuntimeTests)
set_tests_properties(icc_valithria_domain icc_valithria_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCSindragosaTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCSindragosaTests.cpp)
add_test(NAME icc_sindragosa_domain COMMAND ICCSindragosaTests)
add_executable(ICCSindragosaRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCSindragosaRuntimeTests.cpp)
add_test(NAME icc_sindragosa_runtime COMMAND ICCSindragosaRuntimeTests)
add_dependencies(ServerTests ICCSindragosaTests ICCSindragosaRuntimeTests)
set_tests_properties(icc_sindragosa_domain icc_sindragosa_runtime PROPERTIES LABELS server TIMEOUT 60)

add_executable(ICCLichKingTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCLichKingTests.cpp)
add_test(NAME icc_lich_king_domain COMMAND ICCLichKingTests)
add_executable(ICCLichKingRuntimeTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/ICCLichKingRuntimeTests.cpp)
add_test(NAME icc_lich_king_runtime COMMAND ICCLichKingRuntimeTests)
add_dependencies(ServerTests ICCLichKingTests ICCLichKingRuntimeTests)
set_tests_properties(icc_lich_king_domain icc_lich_king_runtime PROPERTIES LABELS server TIMEOUT 60)

# Exact decimal primitive; no dependency on the game runtime or database.
add_executable(BonusValueTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/BonusValueTests.cpp)
add_test(NAME bonus_value_precision COMMAND BonusValueTests)
set_tests_properties(bonus_value_precision PROPERTIES LABELS server TIMEOUT 60)
add_dependencies(ServerTests BonusValueTests)

add_executable(BonusPrecisionIntegrationTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/BonusPrecisionIntegrationTests.cpp
    ecs/systems/BonusPrecisionSystem.cpp)
target_link_libraries(BonusPrecisionIntegrationTests PRIVATE SERVER EnTT::EnTT AurigaItemCatalog)
add_test(NAME bonus_precision_integration COMMAND BonusPrecisionIntegrationTests)
set_tests_properties(bonus_precision_integration PROPERTIES LABELS server TIMEOUT 60)
add_dependencies(ServerTests BonusPrecisionIntegrationTests)


add_executable(PetInventoryBonusTests EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/server/PetInventoryBonusTests.cpp)
add_test(NAME account_collection_bonuses COMMAND PetInventoryBonusTests)
set_tests_properties(account_collection_bonuses PROPERTIES LABELS server TIMEOUT 60)
add_dependencies(ServerTests PetInventoryBonusTests)

add_dependencies(ServerTests WarriorSkillRulesTests SpawnRuntimeTests MapActivityRuntimeTests WarMapLifecycleTests ArenaLifecycleTests MapWarpLifecycleTests MissionDungeonRunTests LostCastleCloneStateTests CaravanStateTests DungeonUiRuntimeTests SpyQuestStateTests EclipseRaidStateTests)

# Compiles the real feature source without the enable definition.
add_executable(WarriorSkillMacroOffTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/WarriorSkillMacroOffTests.cpp
    warrior/WarriorSkillSystem.cpp)
target_link_libraries(WarriorSkillMacroOffTests PRIVATE SERVER EnTT::EnTT)
add_test(NAME warrior_skill_expansion_macro_off COMMAND WarriorSkillMacroOffTests)
add_dependencies(ServerTests WarriorSkillMacroOffTests)

# Compile every modified runtime path with the feature macro absent.
add_library(WarriorSkillMacroOffCompile OBJECT EXCLUDE_FROM_ALL
    warrior/WarriorSkillSystem.cpp
    combat/combat_input.cpp
    command/cmd.cpp
    ecs/systems/AffectSystem.cpp
    ecs/systems/SkillSystem.cpp
    quest/questlua_pc.cpp)
target_link_libraries(WarriorSkillMacroOffCompile PRIVATE SERVER EnTT::EnTT LUA S_Core)
add_dependencies(ServerTests WarriorSkillMacroOffCompile)

if(Python3_Interpreter_FOUND)
    add_test(NAME item_foundation_boundary COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/server/ItemFoundationBoundaryTests.py")
endif()

add_executable(GuildBuildingMaterialsTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/GuildBuildingMaterialsTests.cpp)
target_link_libraries(GuildBuildingMaterialsTests PRIVATE SERVER)
target_include_directories(GuildBuildingMaterialsTests PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
add_test(NAME native_guild_building_materials COMMAND GuildBuildingMaterialsTests)

add_executable(WikiCatalogPolicyTests EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/tests/server/WikiCatalogPolicyTests.cpp)
add_test(NAME native_wiki_catalog_policy COMMAND WikiCatalogPolicyTests)
add_dependencies(ServerTests WikiCatalogPolicyTests WikiItemDetailsTests)

# Native fixtures that compile actual character runtime paths need the same
# scheduler implementation; isolated external-service doubles remain explicit.
get_property(_character_timer_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_timer_target IN LISTS _character_timer_targets)
    get_target_property(_timer_type ${_timer_target} TYPE)
    if(_timer_type STREQUAL "EXECUTABLE")
        get_target_property(_timer_sources ${_timer_target} SOURCES)
        if("${_timer_sources}" MATCHES "(CombatSystem|MovementSystem|PlayerRuntimeSystem|MountSystem|CharacterManagerTests|MountLifecycleTests)\\.cpp")
            target_link_libraries(${_timer_target} PRIVATE AurigaCharacterTimers)
        endif()
    endif()
endforeach()
add_dependencies(ServerTests CharacterTimerServiceTests)
add_dependencies(ServerTests PvpDisconnectLifecycleTests)
add_dependencies(ServerTests WarriorMobilityLifecycleTests)
add_dependencies(ServerTests MapPopulationServiceTests)
add_dependencies(ServerTests MapLocationTests)
add_dependencies(ServerTests MapFileServiceTests)

# Native fixtures that used the retired event implementation now exercise the
# production ECS timer service. Fixtures with explicit external scheduler doubles
# keep those controlled definitions and do not link this implementation twice.
get_property(_ecs_timer_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_timer_target IN LISTS _ecs_timer_targets)
    get_target_property(_timer_type ${_timer_target} TYPE)
    if(_timer_type STREQUAL "EXECUTABLE")
        get_target_property(_timer_sources ${_timer_target} SOURCES)
        if("${_timer_sources}" MATCHES "ecs/services/TimerService\\.cpp")
            list(FILTER _timer_sources EXCLUDE REGEX "ecs/services/TimerService\\.cpp$")
            set_property(TARGET ${_timer_target} PROPERTY SOURCES ${_timer_sources})
            target_link_libraries(${_timer_target} PRIVATE AurigaTimers)
        endif()
    endif()
endforeach()
