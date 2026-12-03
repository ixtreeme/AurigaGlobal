"""Install native dungeon data only when every active source is reviewed."""
import hashlib
import json
from pathlib import Path
from .legacy import PackageError


def install_native_dungeons(data):
    from DungeonMigration.export_runtime import export
    root = Path(__file__).resolve().parents[3]
    source = root / 'SRC/Server/Resources/quest/Quest/dungeon'
    programs = root / 'SRC/Server/GameServer/dungeon/native/Programs.generated.cpp'
    document = export(Path(data), source, programs)
    active = []
    for row in (Path(data) / 'quest/quest_list').read_text(encoding='utf-8-sig').splitlines():
        value = row.strip()
        if not value or value.startswith('#'):
            continue
        relative = Path(value)
        if relative.parent.as_posix().lower() != 'quest/dungeon':
            continue
        if relative.name not in document['sources']:
            raise PackageError('An active dungeon has no reviewed C++ controller: ' + value)
        path = Path(data) / 'quest' / relative
        actual = hashlib.sha256(path.read_text(encoding='utf-8-sig').replace('\r\n', '\n').encode('utf-8')).hexdigest()
        if actual != document['sources'][relative.name]:
            raise PackageError('Custom dungeon needs a reviewed C++ conversion; source preserved: ' + value)
        active.append(value)
    destination = Path(data) / 'native_dungeons.json'
    destination.write_text(json.dumps(document, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    return {'schema': 1, 'active_native_sources': active, 'config': 'data/native_dungeons.json'}
