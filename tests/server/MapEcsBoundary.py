"""Keep gameplay map access independent from the retired native map facade."""
from pathlib import Path
import argparse
import re

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--root', type=Path, required=True)
root = parser.parse_args().root
game = root / 'SRC/Server/GameServer'
errors = []
activity_files = {
    'world/arena.cpp', 'world/arena.h', 'world/war_map.cpp', 'world/war_map.h',
    'world/BattleArena.cpp', 'world/BattleArena.h', 'world/OXEvent.cpp', 'world/OXEvent.h',
    'social/wedding.cpp', 'social/wedding.h', 'dungeon/dungeon.cpp', 'dungeon/dungeon.h',
    'quest/questlua_oxevent.cpp',
    'entity/target.cpp', 'entity/target.h', 'quest/questlua_target.cpp',
    'item/TypedWorldUtilities.cpp', 'item/PreparedCampfire.hpp',
}
ecs_controller_files = {
    'dungeon/DungeonUi.cpp', 'mission_pass/MissionPassSystem.cpp',
    'story/CaravanQuestSystem.cpp', 'story/SpyQuestSystem.cpp', 'raid/EclipseRaidSystem.cpp',
}
for path in (*game.rglob('*'), *(root / 'tests/server').rglob('*')):
    if path.suffix not in ('.h', '.hpp', '.cpp', '.inc'):
        continue
    relative = path.relative_to(root).as_posix()
    text = path.read_bytes().decode('utf-8', errors='replace')
    if re.search(r'\bSECTREE_MANAGER\b|sectree_manager\.h', text):
        errors.append(relative + ': retired manager reference')
    if path.is_relative_to(game) and path.name in ('map_location.h', 'map_location.cpp'):
        errors.append(relative + ': retired map route directory implementation returned')
    if re.search(r'\b(?:CMapLocation|g_mapLocations)\b|\bmap_location\.(?:h|cpp)\b', text):
        errors.append(relative + ': retired map route directory reference')
    # Gameplay population operations accept complete ECS map handles. The old
    # index-only facade and per-entity collector copies must not return.
    signatures = re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', '', text, flags=re.S)
    if re.search(r'\b(?:GetMonsterCountInMap|PurgeMonstersInMap|PurgeStonesInMap|FPurgeMonsters|FPurgeStones|FCountMonsters)\b', signatures):
        errors.append(relative + ': retired MapWorld population facade or collector')
    if re.search(r'\bUpdateSectree\b', signatures):
        errors.append(relative + ': retired visibility forwarding adapter')
    if re.search(r'\b(?:GetValidLocation|GetMovablePosition|IsMovablePosition)\b', signatures):
        errors.append(relative + ': retired MapWorld/spatial location facade')
    if re.search(r'\b(?:aArroundCoords|ARROUND_COORD_MAX_NUM|__coord)\b', signatures):
        errors.append(relative + ': retired global location search table/type')
    if re.search(r'\b(?:LoadSettingFile|LoadMapRegion|LoadAttribute|LoadDungeon|SaveAttributeToImage)\b', signatures):
        errors.append(relative + ': retired MapWorld file facade')
    if re.search(r'\bMapWorld\s*::\s*Build\s*\(', signatures):
        errors.append(relative + ': retired MapWorld bootstrap facade')
    if re.search(r'\bCharEvent\s*::\s*(?:Dead|Stun|Recovery)\b', signatures):
        errors.append(relative + ': retired generic character timer slot')
    for enum in re.finditer(r'\benum\s+class\s+CharEvent\b[^{}]*\{([^}]*)\}', signatures, flags=re.S):
        if re.search(r'\b(?:Dead|Stun|Recovery)\b', enum[1]):
            errors.append(relative + ': retired character timer enumerator')
    if re.search(r'\b(?:recovery_event|dead_event|StunEvent|horse_dead_event)\s*\(', signatures):
        errors.append(relative + ': retired generic recovery/death/stun callback')
    if re.search(r'\bLPEVENT\s+(?:dead|stun|recovery)\b|\bSCharDeadEventInfo\b', signatures):
        errors.append(relative + ': retired character timer event ownership')
    for line in text.splitlines():
        if line.lstrip().startswith('//'):
            continue
        if re.search(r'#include.*(?:MapDiagnostics|NativeMapViews|sectree\.h)', line):
            errors.append(relative + ': native diagnostic dependency in gameplay')
        # Ignore log strings; object types and pointer aliases remain forbidden.
        code = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
        if re.search(r'\b(?:SECTREE|SECTREE_MAP|LPSECTREE|LPSECTREE_MAP)\b', code):
            errors.append(relative + ': native map object or alias')
        if re.search(r'\b(?:ESectree|SECTREEID|SECTREE_COORD|sectreeid|sectree_coord|SECTREE_SIZE|SECTREE_HALF_SIZE|CELL_SIZE)\b', code):
            errors.append(relative + ': retired native sector coordinate or size alias')
        if re.search(r'\b(?:GetRandomLocation|PurgeNPCsInMap|current_sectree_version)\b', code):
            errors.append(relative + ': retired unused MapWorld API')
        if re.search(r'\bPositionZ\b', code):
            errors.append(relative + ': retired duplicate position component')
        if re.search(r'\b(?:MapAdapters|MapAllocation|MapFacade|SectorFacade|MapNativeAdapter|BootstrapAdapters)\b', code):
            errors.append(relative + ': retired diagnostic attachment API')
        if re.search(r'\b(?:LPREGEN|LPREGEN_EXCEPTION|REGEN|REGEN_EXCEPTION|regen_event_info|dungeon_regen_event_info|regen_list|regen_exception_list)\b', code):
            errors.append(relative + ': retired pointer-based spawn state')
        if re.search(r'\b(?:CWarMap|CArenaMap|CArena|quest_server_event_info|warp_all_to_village_event|warp_all_to_map_my_empire_event)\b', code):
            errors.append(relative + ': retired map controller or delayed-event adapter')
        if re.search(r'\bCLand\b', code):
            errors.append(relative + ': retired owning guild-land object')
        if re.search(r'\b(?:TargetInfo|GetTargetEvent|target_event)\b', code):
            errors.append(relative + ': retired event-owned quest target API')
        if re.search(r'\b(?:TMap1WaveEventState|s_TanakaWave|s_GoldenFrogWave|Map1MassSpawnEvent_OnMobDead|Map1MassSpawnEvents_Update|Map1Wave_UpdateOne|Map1Wave_SpawnWave)\b', code):
            errors.append(relative + ': retired static VID-owned map wave backend')
        if re.search(r'\b(?:warp_npc_event|FuncCheckWarp|StartWarpNPCEvent|warpNPC|WarpNPC)\b', code):
            errors.append(relative + ': retired generic-event warp NPC polling')
        if re.search(r'\b(?:destroy_when_idle_event|kill_ore_load_event|kill_campfire_event|StartDestroyWhenIdleEvent|StartOreDespawnEvent|DespawnSlot|FindDespawnSlot|OwnsDespawnEvent|ProcessDespawnEvent|StartDespawnEvent|destroyWhenIdle)\b|\bCharEvent::Mining\b|\bLPEVENT\s+mining\b', code):
            errors.append(relative + ': retired generic-event world actor lifetime')
        if relative.endswith('/item/TypedLoot.cpp') and re.search(r'\bLoot\s*\(|\bCurrencyDropVid\s*\(|\bstruct\s+Entry\b', code):
            errors.append(relative + ': retired owning ground-loot table or currency scan')
        if re.search(r'\b(?:ForAttrRegion|ForAttrRegionCell|ForAttrRegionRightAngle|ForAttrRegionFreeAngle|EAttrRegionMode|ATTR_REGION_MODE_SET|ATTR_REGION_MODE_REMOVE|ATTR_REGION_MODE_CHECK)\b', code):
            errors.append(relative + ': retired index-based terrain region API')
        gameplay_relative = path.relative_to(game).as_posix() if path.is_relative_to(game) else ''
        if (gameplay_relative in activity_files or gameplay_relative.startswith('dungeon/')) and re.search(r'\b(?:LPEVENT|EVENTINFO|EVENTFUNC|event_create|event_cancel|event_reset_time)\b|\becs::timers::', code):
            errors.append(relative + ': generic event backend returned to map activities')
        if gameplay_relative in ecs_controller_files and re.search(r'std::(?:map|unordered_map|vector)<[^;]*\b(?:Run|RunState|Recruit|RecruitState)\s*>\s+(?:runs|retired|recruits)\s*[;{=]|std::(?:map|unordered_map)<[^;]+>\s+(?:fixtures|draining|returnRetry)\s*[;{=]', code):
            errors.append(relative + ': owning legacy controller collection returned')
        if (relative.endswith('/world/regen.cpp') or '/ecs/map/Spawn' in relative) and re.search(r'\b(?:LPEVENT|event_create|event_cancel|event_reset_time)\b|\becs::timers::', code):
            errors.append(relative + ': generic event timer returned to ECS spawn scheduling')
        if path.is_relative_to(game) and re.search(r'\b(?:LPEVENT|TEVENTFUNC|EVENTFUNC|EVENTINFO|event_info_data|AllocEventInfo|event_create_ex|event_create|event_cancel|event_process|event_destroy|event_reset_time|event_count|CEventQueue|TQueueElement)\b', code):
            errors.append(relative + ': retired pointer event engine/API returned')
for name in ('sectree.h', 'sectree.cpp', 'sectree_map.cpp', 'sectree_manager.h', 'sectree_manager.cpp', 'MapNativeAdapter.hpp', 'MapNativeAdapter.cpp'):
    if (game / 'world' / name).exists():
        errors.append('world/' + name + ': native implementation returned to production')
for name in ('event.h', 'event.cpp', 'event_queue.h', 'event_queue.cpp'):
    if (game / 'world' / name).exists():
        errors.append('world/' + name + ': retired pointer event engine returned')
if (game / 'core/stable_priority_queue.h').exists():
    errors.append('core/stable_priority_queue.h: retired sorted-vector event queue returned')
if (game / 'ecs/map/MapAllocation.hpp').exists():
    errors.append('ecs/map/MapAllocation.hpp: retired diagnostic lease returned')
game_cmake = (game / 'CMakeLists.txt').read_text()
if 'MapDiagnostics/' in game_cmake:
    errors.append('CMakeLists.txt: retired diagnostic implementation linked')
if re.search(r'\bmap_location\.(?:h|cpp)\b', game_cmake):
    errors.append('CMakeLists.txt: retired map route directory implementation linked')
if (root / 'tests/server/NativeMapViews.hpp').exists():
    errors.append('tests/server/NativeMapViews.hpp: retired native map views returned')
spatial_components = (game / 'ecs/components/spatial_components.hpp').read_text(encoding='utf-8')
spatial_components = re.sub(r'//[^\n]*|/\*.*?\*/', '', spatial_components, flags=re.S)
if not re.search(r'\bstruct\s+SectorPlacement\s*\{\s*map::SectorHandle\s+owner\s*\{\s*\}\s*;\s*\}\s*;', spatial_components):
    errors.append('ecs/components/spatial_components.hpp: sector placement must contain only the complete owner handle')
heartbeat = (game / 'core/main.cpp').read_text(encoding='utf-8')
heartbeat = re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', '', heartbeat, flags=re.S)
if not re.search(r'\becs::character_timers::Update\s*\(\s*pulse\s*\)', heartbeat):
    errors.append('core/main.cpp: character timer ECS heartbeat dispatch missing')
if not re.search(r'\becs::character_timers::Clear\s*\(', heartbeat):
    errors.append('core/main.cpp: character timer ECS shutdown cleanup missing')
world_header = (game / 'ecs/services/MapWorld.hpp').read_text(encoding='utf-8')
if re.search(r'\bBuild\s*\(', world_header):
    errors.append('ecs/services/MapWorld.hpp: retired map-file bootstrap API returned')
world_source = (game / 'ecs/services/MapWorld.cpp').read_text(encoding='utf-8')
if re.search(r'#include[^\n]*(?:JsonFile|FileHandle|lzo_manager|targa)|\b(?:fread|fwrite|CTargaImage|LZOManager)\b', world_source):
    errors.append('ecs/services/MapWorld.cpp: file/codec dependency returned to ECS composition')
if errors:
    raise SystemExit('\n'.join(errors))
print('POINTER_EVENT_ENGINE_RETIRED legacy_pointer_event_uses=0 old_queue_files=0')
print('MAP_ECS_BOUNDARY_PASSED gameplay_native_map_dependencies=0 legacy_map_controllers=0 legacy_land_objects=0 legacy_quest_target_events=0 legacy_static_map_waves=0 legacy_warp_npc_events=0 legacy_actor_lifetime_events=0 legacy_ground_loot_tables=0 legacy_terrain_region_api=0 legacy_map_route_directory=0 legacy_sector_aliases=0 unused_map_world_api=0 legacy_spatial_duplicates=0 legacy_character_life_events=0 legacy_population_facade=0 legacy_sectree_refresh_adapter=0 legacy_location_facade=0 legacy_location_offset_table=0 legacy_map_file_facade=0 map_world_file_dependencies=0')
