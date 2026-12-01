"""Keep gameplay map access independent from the retired native map facade."""
from pathlib import Path
import argparse
import re

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--root', type=Path, required=True)
root = parser.parse_args().root
game = root / 'SRC/Server/GameServer'
errors = []
for path in game.rglob('*'):
    if path.suffix not in ('.h', '.hpp', '.cpp'):
        continue
    relative = path.relative_to(game).as_posix()
    text = path.read_bytes().decode('utf-8', errors='replace')
    if re.search(r'\bSECTREE_MANAGER\b|sectree_manager\.h', text):
        errors.append(relative + ': retired manager reference')
    if relative == 'benchmark/AISearchExperiment.cpp':
        continue  # explicit offline native comparison, never a gameplay caller
    for line in text.splitlines():
        if line.lstrip().startswith('//'):
            continue
        if re.search(r'#include.*(?:MapDiagnostics|NativeMapViews|sectree\.h)', line):
            errors.append(relative + ': native diagnostic dependency in gameplay')
        # Ignore log strings; object types and pointer aliases remain forbidden.
        code = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
        if re.search(r'\b(?:SECTREE|SECTREE_MAP|LPSECTREE|LPSECTREE_MAP)\b', code):
            errors.append(relative + ': native map object or alias')
for name in ('sectree.h', 'sectree.cpp', 'sectree_map.cpp', 'sectree_manager.h', 'sectree_manager.cpp', 'MapNativeAdapter.hpp', 'MapNativeAdapter.cpp'):
    if (game / 'world' / name).exists():
        errors.append('world/' + name + ': native implementation returned to production')
if errors:
    raise SystemExit('\n'.join(errors))
print('MAP_ECS_BOUNDARY_PASSED gameplay_native_map_dependencies=0')
