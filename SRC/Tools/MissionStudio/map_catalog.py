"""Read the same local map geometry and town spawn as the native server."""
from copy import deepcopy
from dataclasses import dataclass
from hashlib import sha256
import os
from pathlib import Path
import shutil
import sys

from mission_source import read_json


def map_directory(path):
    root = Path(path).expanduser().resolve()
    for candidate in (root, root / "map", root / "data/map"):
        if (candidate / "index.json").is_file():
            return candidate
    raise ValueError("A szerver data/map mappáját válaszd; hiányzik a térképek index.json fájlja.")


def discover_maps():
    explicit = os.environ.get("AURIGA_MISSION_MAPS")
    if explicit:
        return Path(explicit)
    anchors = (Path(sys.executable).parent, Path(__file__).parent, Path.cwd())
    for anchor in anchors:
        for parent in (anchor, *list(anchor.parents)[:3]):
            for relative in ("data/map", "map", "maps"):
                candidate = parent / relative
                if (candidate / "index.json").is_file():
                    return candidate
    return None


@dataclass(frozen=True)
class MapInfo:
    index: int
    name: str
    entry_x: int
    entry_y: int
    width: int  # Native world units, 100 units per local tile.
    height: int
    town_hash: str
    setting_hash: str

    @property
    def binding(self):
        return {"map": self.index, "entry_x": self.entry_x, "entry_y": self.entry_y}

    def point(self, x, y, caption):
        if any(type(v) is not int or not 0 <= v <= 9999 for v in (x, y)) or x * 100 >= self.width or y * 100 >= self.height:
            raise ValueError(f"{self.name}: {caption} ({x}/{y}) a térképen kívül van.")

    def validate_binding(self, binding):
        if (binding["entry_x"], binding["entry_y"]) != (self.entry_x, self.entry_y):
            raise ValueError(f"{self.name}: a town.json belépési pontja megváltozott. Nyisd meg a kazamatamodult a pont újraolvasásához.")
        self.point(binding["entry_x"], binding["entry_y"], "Belépési pont")
        for spawn in binding["spawns"]:
            # The production world adapter uses this exact formation.
            for i in range(spawn["count"]):
                self.point(spawn["x"] + i % 4 * 2, spawn["y"] + i // 4 * 2, "Ellenfél megjelenési pontja")


class MapCatalog:
    def __init__(self, root):
        self.root = map_directory(root)
        document = read_json(self.root / "index.json")
        rows = document.get("maps") if isinstance(document, dict) else None
        if not isinstance(rows, list) or not rows or len(rows) > 9999:
            raise ValueError("Hibás vagy üres térképindex: index.json.")
        self.names = {}
        for row in rows:
            if not isinstance(row, dict):
                raise ValueError("Hibás térképbejegyzés az index.json fájlban.")
            index, name = row.get("index"), row.get("name")
            if type(index) is not int or not 1 <= index <= 9999 or index in self.names:
                raise ValueError("Hibás vagy ismétlődő térképazonosító az index.json fájlban.")
            if not isinstance(name, str) or not name or not (self.root / name).resolve().is_relative_to(self.root) or Path(name).name != name or name in (".", ".."):
                raise ValueError("Érvénytelen térképmappanév az index.json fájlban.")
            self.names[index] = name

    def get(self, index):
        if index not in self.names:
            raise ValueError("Válassz térképet a listából.")
        name = self.names[index]
        folder = self.root / name
        try:
            settings = read_json(folder / "setting.json")
            town = read_json(folder / "town.json")
            size, scale, base, spawn = settings.get("map_size"), settings.get("cell_scale"), settings.get("base_position"), town.get("spawn")
            if any(not isinstance(v, list) or len(v) < 2 for v in (size, base, spawn)):
                raise ValueError("Hiányzik a map_size, base_position vagy a town.json spawn mezője.")
            if type(scale) is not int or scale <= 0 or any(type(v) is not int or v <= 0 for v in size[:2]) or any(type(v) is not int or v < 0 for v in base[:2]):
                raise ValueError("Érvénytelen térképméret vagy alaphelyzet a setting.json fájlban.")
            width, height = (v * 128 * scale for v in size[:2])
            if any(v > 2**31 - 1 for v in (base[0] + width, base[1] + height)):
                raise ValueError("A térkép túllépi a szerver koordinátatartományát.")
            info = MapInfo(index, name, spawn[0], spawn[1], width, height,
                           sha256((folder / "town.json").read_bytes()).hexdigest(),
                           sha256((folder / "setting.json").read_bytes()).hexdigest())
            info.point(info.entry_x, info.entry_y, "A town.json belépési pontja")
            return info
        except (OSError, ValueError, TypeError, AttributeError) as error:
            raise ValueError(f"{name}: a térképfájlok nem használhatók. {error}") from error


def apply_map(module, info):
    """Move a module's formation with its entry, preserving local placement."""
    from quest_modules import configured_flow, value_at
    result = deepcopy(module)
    previous = result.get("dungeon", result["definition"]["dungeon"])
    flow = configured_flow(result)
    for parameter in result["definition"]["parameters"]:
        coordinate = parameter["path"][-1]
        if coordinate in ("spawn_x", "spawn_y"):
            axis = "entry_x" if coordinate == "spawn_x" else "entry_y"
            result.setdefault("values", {})[parameter["id"]] = value_at(flow, parameter["path"]) + info.binding[axis] - previous[axis]
    result["dungeon"] = info.binding
    result["map_source"] = {"kind": "town.spawn", "name": info.name, "town_sha256": info.town_hash, "setting_sha256": info.setting_hash}
    return result


def validate_maps(board, catalog):
    from quest_dungeons import runtime_binding
    for card in board.get("cards", {}).values():
        if "flow" in card:
            binding = runtime_binding(card["flow"])
            if binding:
                catalog.get(binding["map"]).validate_binding(binding)


def validate_module_map(module, info):
    from quest_dungeons import runtime_binding
    from quest_flow import empty_flow
    flow = empty_flow()
    flow["nodes"]["dungeon"] = module
    flow["wires"] = {"start": {"next": "dungeon"}, "dungeon": {"next": "end"}}
    info.validate_binding(runtime_binding(flow))


def export_map_files(source, target):
    catalog = MapCatalog(source)
    target = Path(target)
    target.mkdir(parents=True)
    shutil.copy2(catalog.root / "index.json", target / "index.json")
    for name in set(catalog.names.values()):
        for filename in ("setting.json", "town.json"):
            path = catalog.root / name / filename
            if path.is_file():
                folder = target / name
                folder.mkdir(exist_ok=True)
                shutil.copy2(path, folder / filename)
    return target
