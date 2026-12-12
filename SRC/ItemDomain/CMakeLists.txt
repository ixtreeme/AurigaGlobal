cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(AurigaItemDomain LANGUAGES CXX)
endif()
get_filename_component(_item_repository "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_library(AurigaItemDomain STATIC EXCLUDE_FROM_ALL ItemWireCodec.cpp)
target_compile_features(AurigaItemDomain PUBLIC cxx_std_23)
set_target_properties(AurigaItemDomain PROPERTIES CXX_EXTENSIONS OFF FOLDER "ItemCombat")
target_include_directories(AurigaItemDomain PUBLIC "${_item_repository}/SRC/Server/common")
set(_category_generator "${_item_repository}/SRC/Tools/ItemCatalogBuilder/generate_item_categories.py")
set(_category_registry "${_item_repository}/config/item_combat/category_registry.json")
set(_category_header "${_item_repository}/SRC/Server/common/item/ItemCategory.hpp")
set(_category_seed "${_item_repository}/db/migrations/item_combat/002_category_seed.sql")
add_custom_target(ItemCategoryRegistryCheck COMMAND "${Python3_EXECUTABLE}" -B "${_category_generator}" --registry "${_category_registry}" --output "${_category_header}" --sql-output "${_category_seed}" --check VERBATIM)
add_dependencies(AurigaItemDomain ItemCategoryRegistryCheck)
add_custom_target(ItemBonusRegistryCheck COMMAND "${Python3_EXECUTABLE}" -B "${_item_repository}/SRC/Tools/ItemCatalogBuilder/generate_bonus_registry.py" --check VERBATIM)
if(NOT TARGET OpenSSL::Crypto)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
endif()

find_package(Threads REQUIRED)

add_library(AurigaItemCatalog
    STATIC
    EXCLUDE_FROM_ALL
    ItemCatalog.cpp
    MobDrops.cpp
    RefinementProfiles.cpp
    RefinementRecipes.cpp
    BonusProfiles.cpp
    AccessorySockets.cpp
    Consumables.cpp
    AutomaticRecovery.cpp
    TimedEffects.cpp
    ToggleEffects.cpp
    SkillBooks.cpp
    BookAids.cpp
    QuestItems.cpp
    SocketStones.cpp
    Costumes.cpp
    GatheringItems.cpp
    PolymorphItems.cpp
    SoulItems.cpp
    CompanionItems.cpp
    GrowthPets.cpp
    PetCare.cpp
    PetLifecycle.cpp
    PetStateCodec.cpp
    SocketServices.cpp
    InstanceAttributes.cpp
    PersistentItems.cpp
    GmItemGrant.cpp
    TypedInventoryWire.cpp
    TypedGround.cpp
    Containers.cpp
    CurrencyTokens.cpp
    CatalogHash.cpp
    CatalogSnapshot.cpp
    CatalogTables.cpp
)
target_sources(AurigaItemCatalog PRIVATE
    PetStudyWire.cpp
    PetServices.cpp
    PetSupplyState.cpp
    PetAppearance.cpp
    CostumePersistence.cpp
    SpecialBonuses.cpp
    SpecialBonusRuntime.cpp
    SoulRuntime.cpp
    AmmoRuntime.cpp
    ForgeAids.cpp
    ForgeRuntime.cpp
    StorageRuntime.cpp
    StorageWire.cpp
    BuiltinUtilityRuntime.cpp
    InventorySort.cpp
)
target_sources(AurigaItemCatalog PRIVATE AbsorptionSashes.cpp AbsorptionSashRuntime.cpp AbsorptionSashWire.cpp)
target_include_directories(AurigaItemCatalog PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_sources(AurigaItemCatalog PRIVATE
    NativeMoney.cpp
    EnergyCrystals.cpp
    RecallItems.cpp
    WorldUtilityRuntime.cpp
    GatheringRulesJson.cpp
    FishingChallenge.cpp
    ResourceGathering.cpp
    ToolRuntime.cpp
    ToolRuntimeWire.cpp
    FishProcessing.cpp
    PolymorphRuntime.cpp
    PolymorphRuntimeWire.cpp
    EffectRuntime.cpp
    EffectRuntimeWire.cpp
    BookLearning.cpp
    BookRuntime.cpp
    BookRuntimeWire.cpp
    AutomaticRuntime.cpp
    RecoveryRuntime.cpp
    RecoverySchedule.cpp
    OwnedGround.cpp
    NpcShops.cpp
    PlayerTrades.cpp
    Crafting.cpp
    EquipmentStats.cpp
    ItemMissions.cpp
    MarriageItems.cpp
    ContainerOpening.cpp
    TokenRedemption.cpp
    SocketMaintenance.cpp
    SocketInsertion.cpp
    AccessoryRuntime.cpp
    AttributeRuntime.cpp
    TypedItemDetails.cpp
)
target_sources(AurigaItemCatalog PRIVATE IdentityScrolls.cpp)
target_sources(AurigaItemCatalog PRIVATE NativeAwards.cpp)
target_sources(AurigaItemCatalog PRIVATE NativeMoneyWire.cpp PrivateShops.cpp PrivateShopWire.cpp DungeonEntry.cpp)
target_sources(AurigaItemCatalog PRIVATE DungeonItems.cpp)
target_sources(AurigaItemCatalog PRIVATE NpcShopConfig.cpp CraftConfig.cpp)
target_sources(AurigaItemCatalog PRIVATE CostumeTransfer.cpp)
target_sources(AurigaItemCatalog PRIVATE CostumeTransferWire.cpp)
add_dependencies(AurigaItemCatalog ItemBonusRegistryCheck)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(AurigaItemCatalog PUBLIC AurigaItemDomain PRIVATE OpenSSL::Crypto nlohmann_json::nlohmann_json)
target_compile_features(AurigaItemCatalog PUBLIC cxx_std_23)
set_target_properties(AurigaItemCatalog PROPERTIES CXX_EXTENSIONS OFF FOLDER "ItemCombat")
if(TARGET auriga_sanitizers)
    target_link_libraries(AurigaItemDomain PRIVATE auriga_sanitizers)
    target_link_libraries(AurigaItemCatalog PRIVATE auriga_sanitizers)
endif()
if(MSVC)
    foreach(_item_target AurigaItemDomain AurigaItemCatalog ItemCategoryRegistryCheck ItemBonusRegistryCheck)
        set_target_properties(${_item_target} PROPERTIES VS_GLOBAL_ImportDirectoryBuildProps false VS_GLOBAL_ImportDirectoryBuildTargets false)
    endforeach()
endif()

if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_library(AurigaItemCatalogSql STATIC EXCLUDE_FROM_ALL CatalogSqlReader.cpp LiveMobDropsSql.cpp)
    target_link_libraries(AurigaItemCatalogSql PUBLIC AurigaItemCatalog S_SQL PRIVATE S_Core)
    target_compile_features(AurigaItemCatalogSql PUBLIC cxx_std_23)
    add_executable(CatalogEditorTool EXCLUDE_FROM_ALL CatalogEditorTool.cpp)
    target_link_libraries(CatalogEditorTool PRIVATE AurigaItemCatalogSql)
    if(WIN32)
        target_link_libraries(CatalogEditorTool PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
    endif()
    if(TARGET auriga_sanitizers)
        target_link_libraries(AurigaItemCatalogSql PRIVATE auriga_sanitizers)
        target_link_libraries(CatalogEditorTool PRIVATE auriga_sanitizers)
    endif()
    if(ENABLE_ASAN AND EXISTS "${AURIGA_ASAN_RUNTIME_DLL}")
        add_custom_command(TARGET CatalogEditorTool POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${AURIGA_ASAN_RUNTIME_DLL}" "$<TARGET_FILE_DIR:CatalogEditorTool>" VERBATIM)
    endif()
endif()

if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_library(AurigaItemPersistenceSql
        STATIC
        EXCLUDE_FROM_ALL
        ItemPersistenceSql.cpp
        CurrencyAwardsSql.cpp
        NativeAwardsSql.cpp
        PrivateShopsSql.cpp
        DungeonEntrySql.cpp
    )
    target_link_libraries(AurigaItemPersistenceSql PUBLIC AurigaItemCatalog S_SQL PRIVATE S_Core)
    target_compile_features(AurigaItemPersistenceSql PUBLIC cxx_std_23)
    if(TARGET auriga_sanitizers)
        target_link_libraries(AurigaItemPersistenceSql PRIVATE auriga_sanitizers)
    endif()
    add_executable(ItemBenchTool EXCLUDE_FROM_ALL ItemBenchTool.cpp)
    add_executable(LegacyEquipmentImportTool EXCLUDE_FROM_ALL LegacyEquipmentImportTool.cpp)
    target_link_libraries(LegacyEquipmentImportTool PRIVATE AurigaItemPersistenceSql AurigaItemCatalogSql)
    if(MSVC)
        target_compile_options(LegacyEquipmentImportTool PRIVATE /utf-8)
    endif()
    if(WIN32)
        target_link_libraries(LegacyEquipmentImportTool PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
    endif()
    target_link_libraries(ItemBenchTool PRIVATE AurigaItemPersistenceSql AurigaItemCatalogSql)
    if(MSVC)
        target_compile_options(ItemBenchTool PRIVATE /utf-8)
    endif()
    if(WIN32)
        target_link_libraries(ItemBenchTool PRIVATE ws2_32 bcrypt secur32 crypt32 shlwapi)
    endif()
endif()
