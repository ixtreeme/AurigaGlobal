if(WIN32 AND DEFINED VCPKG_ROOT AND DEFINED VCPKG_TARGET_TRIPLET)
    set(_auriga_entt_dir "${VCPKG_ROOT}/installed/${VCPKG_TARGET_TRIPLET}/share/entt")
    if(EXISTS "${_auriga_entt_dir}/EnTTConfig.cmake")
        set(EnTT_DIR "${_auriga_entt_dir}")
    endif()
endif()

find_package(EnTT CONFIG REQUIRED)
auriga_add_server_executable(GameServer LIBS LUA)
get_target_property(_game_sources GameServer SOURCES)
list(FILTER _game_sources EXCLUDE REGEX "/mission/Mission(ItemAwards|ResourceEffects)\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/services/CharacterTimerService\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/services/TimerService\\.cpp$")
list(FILTER _game_sources EXCLUDE REGEX "/ecs/map/(MapRuntime|MapCatalog|MapRoutes|MapLocations|SectorQueries|SectorMembership|SectorTerrain|TerrainRegion|MapLifecycle|MapBootstrap|PrivateMaps|SpawnRuntime|MapActivityRuntime)\\.cpp$")
set_property(TARGET GameServer PROPERTY SOURCES ${_game_sources})
target_link_libraries(GameServer PRIVATE EnTT::EnTT)
target_sources(GameServer PRIVATE item/GmItemSpawner.cpp)
target_sources(GameServer PRIVATE
    ecs/ai/AISearchBatch.cpp
    ecs/ai/AISearchSnapshot.cpp
    ecs/ai/AIRuntime.cpp
)
target_link_libraries(GameServer PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(GameServer PRIVATE psapi)
endif()
target_link_libraries(GameServer PRIVATE AurigaItemCatalogSql AurigaItemPersistenceSql)
target_sources(GameServer PRIVATE
    world/AtlasActions.cpp
    item/TypedWorldUtilities.cpp
    item/TypedDungeonItems.cpp
    item/TypedCostumeTransfer.cpp
)
target_sources(GameServer PRIVATE
    social/SocialActions.cpp
    social/TypedChatLinks.cpp
    social/TypedQuiz.cpp
    item/TypedStoneExchange.cpp
)
target_sources(GameServer PRIVATE social/SocialHistory.cpp social/SocialHistoryCrypto.cpp)
target_sources(GameServer PRIVATE dungeon/DungeonUi.cpp)
target_sources(GameServer PRIVATE
    dungeon/native/Runtime.cpp
    dungeon/native/SourceCutover.cpp
    dungeon/native/Program.cpp
    dungeon/native/Programs.generated.cpp
)
target_sources(GameServer PRIVATE combat/DeathRecap.cpp)

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
target_sources(GameServer PRIVATE
    item/TypedItemMissions.cpp
    mission/ItemDelivery.cpp
    item/TypedContainerOpening.cpp
    item/TypedTokenRedemption.cpp
    item/TypedMoney.cpp
    item/TypedSocketMaintenance.cpp
    item/TypedAccessoryClock.cpp
    item/TypedAttributes.cpp
    item/TypedPetSkins.cpp
    item/TypedCompanionClocks.cpp
    item/TypedCostumes.cpp
    item/TypedSpecialBonuses.cpp
    item/TypedSouls.cpp
    item/TypedSoulClock.cpp
    item/TypedForge.cpp
    item/TypedStorage.cpp
)

option(ENABLE_WARRIOR_SKILL_EXPANSION "Enable Warrior Skill Expansion V1" ON)
if(ENABLE_WARRIOR_SKILL_EXPANSION)
    target_compile_definitions(GameServer PRIVATE ENABLE_WARRIOR_SKILL_EXPANSION=1)
endif()

find_path(AURIGA_MISSION_JSON_INCLUDE NAMES nlohmann/json.hpp REQUIRED)

find_package(Threads REQUIRED)

add_library(AurigaMapRuntime
    STATIC
    ecs/map/MapRuntime.cpp
    ecs/map/MapCatalog.cpp
    ecs/map/MapRoutes.cpp
    ecs/map/MapLocations.cpp
    ecs/map/SectorQueries.cpp
    ecs/map/SectorMembership.cpp
    ecs/map/SectorTerrain.cpp
    ecs/map/TerrainRegion.cpp
    ecs/map/MapLifecycle.cpp
    ecs/map/MapBootstrap.cpp
    ecs/map/PrivateMaps.cpp
    ecs/map/SpawnRuntime.cpp
    ecs/map/MapActivityRuntime.cpp
)
target_link_libraries(AurigaMapRuntime PUBLIC EnTT::EnTT Threads::Threads)
target_link_libraries(GameServer PRIVATE AurigaMapRuntime)

add_library(AurigaTimers STATIC ecs/services/TimerService.cpp)
target_link_libraries(AurigaTimers PRIVATE SERVER EnTT::EnTT S_Core S_Base AurigaMapRuntime)
target_link_libraries(GameServer PRIVATE AurigaTimers)

add_library(AurigaCharacterTimers STATIC ecs/services/CharacterTimerService.cpp)
target_link_libraries(AurigaCharacterTimers PRIVATE SERVER EnTT::EnTT S_Core S_Base AurigaMapRuntime)
target_link_libraries(GameServer PRIVATE AurigaCharacterTimers)
target_include_directories(GameServer PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})

add_executable(MissionCheck
    EXCLUDE_FROM_ALL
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

add_executable(MissionCompiler
    EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/SRC/Tools/MissionCompiler.cpp
    ${_mission_package_sources}
)
target_include_directories(MissionCompiler PRIVATE ${AURIGA_MISSION_JSON_INCLUDE})
target_link_libraries(MissionCompiler PRIVATE Threads::Threads OpenSSL::Crypto)
if(TARGET auriga_sanitizers)
    target_link_libraries(MissionCompiler PRIVATE auriga_sanitizers)
endif()
target_sources(GameServer PRIVATE
    mission/TypedMissionItems.cpp
    mission/MissionProgression.cpp
    mission/TypedMissionWire.cpp
    mission/TypedMissionRuntime.cpp
    mission/MissionPersistence.cpp
    mission/MissionDungeon.cpp
)
target_sources(GameServer PRIVATE mission/MissionDungeonBinding.cpp)
target_sources(GameServer PRIVATE mission/MissionDungeonController.cpp)
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    foreach(_mission_tool MissionCheck MissionCompiler)
        add_custom_command(TARGET ${_mission_tool} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:${_mission_tool}>")
    endforeach()
endif()

add_executable(ServerPackageCheck
    EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/SRC/Tools/ServerPackageCheck.cpp
    core/JsonFile.cpp
    quest/quest_data.cpp
    quest/quest_source.cpp
    quest/quest_snapshot.cpp
)
target_link_libraries(ServerPackageCheck PRIVATE SERVER LUA S_Core)
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
    add_custom_command(TARGET ServerPackageCheck POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:ServerPackageCheck>")
endif()
if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
        add_custom_command(TARGET GameServer POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:GameServer>" COMMENT "Copying MSVC AddressSanitizer runtime")

endif()
target_compile_definitions(GameServer PRIVATE $<$<CONFIG:Debug>:AURIGA_LPENTITY_FIXUP_AUDIT>)
