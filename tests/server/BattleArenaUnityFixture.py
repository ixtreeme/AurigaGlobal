"""Run MapRuntimeUnityLiveSmoke with a disposable map 190 and quest in its owned package.

Usage: python BattleArenaUnityFixture.py --package PACKAGE --unity-project SNAPSHOT
    --fixture DEDICATED_GAME_CONFIG --output FRESH_PROOF_DIR

Start the prepared package's SQL clone first, with its normal game services stopped.
The Unity config selects BattleWavesRequired and the standard two-client movement
flow. The arena quest starts the production controller on entry. Clients leave its
real monster alive to exercise stone waves, the failure timeout, purge and home warp.
"""
import argparse
import contextlib
import ctypes
import hashlib
import json
import re
import socket
import struct
import subprocess
import sys
from pathlib import Path


def json_bytes(value):
    return (json.dumps(value, indent=2) + '\n').encode()


def walkable_terrain(package):
    # One 128-by-128 page of zero attribute words, repeated in a 4x4 grid.
    lzo = ctypes.CDLL(str(package / 'bin/lzo2.dll'))
    page = ctypes.create_string_buffer(128 * 128 * 4)
    compressed = ctypes.create_string_buffer(len(page) + len(page) // 16 + 67)
    size = ctypes.c_size_t(len(compressed))
    work = ctypes.create_string_buffer(1024 * 1024)
    if lzo.lzo1x_1_compress(page, ctypes.c_size_t(len(page)), compressed, ctypes.byref(size), work):
        raise RuntimeError('Could not encode the fixture terrain')
    return struct.pack('<ii', 4, 4) + (struct.pack('<I', size.value) + compressed.raw[:size.value]) * 16


@contextlib.contextmanager
def overlay(package, fixture, output):
    config_path = package / 'server.json'
    config = json.loads(config_path.read_bytes())
    owner = json.loads((package / 'run/mariadb/owner.json').read_bytes())
    sql_port = owner['port']
    if (Path(owner['package']).resolve() != package or sql_port == 3307 or
            not all(v['host'] == '127.0.0.1' and v['port'] == sql_port for v in config['common']['sql'].values())):
        raise ValueError('BattleArena requires a dedicated loopback package and SQL clone')
    prepared = json.loads((package.parent / 'fixture-prepared.json').read_bytes())
    sql_dir = package / 'run/mariadb/data'
    if (Path(prepared['package']).resolve() != package or not prepared['database_cloned'] or
            Path(prepared['sql_datadir_verified']).resolve() != sql_dir or prepared['sql_port'] != sql_port):
        raise ValueError('Unverified fixture package')
    query = [str(Path(owner['binary_dir']) / 'mariadb.exe'), '--defaults-extra-file=' + str(package / 'run/mariadb/admin.cnf'),
             '--protocol=tcp', '--host=127.0.0.1', f'--port={sql_port}', '--batch', '--skip-column-names']
    actual = subprocess.check_output(query, input=b'SELECT @@datadir;', timeout=20).decode().strip()
    if Path(actual).resolve() != sql_dir:
        raise ValueError('SQL listener does not belong to this package')
    expected = {2062: 0, **{v: 2 for v in (8012, 8013, 8014, 8024, 8025, 8026, 8027)}}
    sql = 'SELECT vnum,type FROM player.mob_proto WHERE vnum IN (' + ','.join(map(str, expected)) + ')'
    rows = subprocess.check_output(query, input=sql.encode(), timeout=20).decode().splitlines()
    if dict(tuple(map(int, row.split())) for row in rows) != expected:
        raise ValueError('Fixture requires monster 2062 and the seven BattleArena stone prototypes')
    token = fixture['Token']
    if (not re.fullmatch('[0-9a-f]{8}', token) or fixture['Host'] != '127.0.0.1' or
            fixture['Accounts'][0]['Name'] != 'Net' + token + '0' or not fixture['BattleWavesRequired']):
        raise ValueError('Dedicated arena actor required')
    games = list(config['game_servers'].values())
    ports = [config['database']['network']['bind_port'], config['login']['port']]
    for game in games:
        ports.extend([game['network']['port'], game['network']['p2p_port']])
    for port in ports:
        with socket.socket() as guard:
            guard.bind(('127.0.0.1', port))
    hosting, = [g for g in games if g['network']['port'] == fixture['GamePort']]
    data = (package / config['game_defaults']['server']['data_path']).resolve()
    if not data.is_relative_to(package):
        raise ValueError('Data root must be inside the fixture package')
    maps = data / 'map'
    index = maps / 'index.json'
    definitions = json.loads(index.read_bytes())
    folder = maps / 'metin2_map_battlearena01'
    quest_rel = 'Quest/login/owned_battle_' + token + '.lua'
    quest = data / 'quest' / quest_rel
    quest_list = data / 'quest/quest_list'
    if (folder.exists() or folder.is_symlink() or quest.exists() or quest.is_symlink() or
            any(row['index'] == 190 for row in definitions['maps']) or
            any(190 in game['map_allow'] for game in games)):
        raise ValueError('Reserved arena paths/map already used')
    # Position-to-map lookup follows catalog order. The original arena lies
    # within map 372's bounding box in this content edition.
    definitions['maps'].insert(0, {'index': 190, 'name': folder.name})
    hosting['map_allow'].append(190)
    hosting['server']['test'] = 1
    quest_source = f'''quest owned_battle_{token} begin
 state start begin
  when login with pc.get_map_index() == 190 and pc.get_name() == "Net{token}0" begin
   timer("owned_battle_start", 3)
  end
  when owned_battle_start.timer with pc.get_map_index() == 190 begin
   ba.start(1)
   syschat("Owned BattleArena started {token}")
  end
 end
end
'''
    empty = json_bytes({'regens': []})
    base = [684800, 243200]
    new_files = {quest: quest_source.encode(), folder / 'server_attr': walkable_terrain(package),
                 folder / 'setting.json': json_bytes({'cell_scale': 200, 'map_size': [1, 1], 'base_position': base}),
                 folder / 'town.json': json_bytes({'spawn': [62, 57]}),
                 folder / 'dungeon.json': json_bytes({'positions': []}),
                 folder / 'regen00.json': json_bytes({'regens': [
                     {'type': 'mob', 'x': 64, 'y': 57, 'vnum': 2062, 'count': 1, 'time': 0}]})}
    for name in ['npc.json', 'stone.json', 'regen.json', 'boss.json']:
        new_files[folder / name] = empty
    edits = {config_path: json_bytes(config), index: json_bytes(definitions),
             quest_list: quest_list.read_bytes().rstrip() + b'\n' + quest_rel.encode() + b'\n'}
    backups = {path: path.read_bytes() for path in edits}
    # No credentials are written to the public proof JSON.
    proof = dict(map_index=190, map_folder=folder.name, quest=quest_rel, host_port=fixture['GamePort'],
                 regen_vnum=2062, terrain='4x4 walkable LZO pages', content='representative fixture',
                 previous_hashes={p.name: hashlib.sha256(b).hexdigest() for p, b in backups.items()})
    created, applied = [], []
    folder.mkdir()
    try:
        for path, content in new_files.items():
            with path.open('xb') as f:
                created.append(path)
                f.write(content)
        for path, content in edits.items():
            applied.append(path)
            path.write_bytes(content)
        yield
    finally:
        for path in reversed(applied):
            path.write_bytes(backups[path])
        for path in reversed(created):
            path.unlink()
        folder.rmdir()
        proof['restored'] = all(p.read_bytes() == b for p, b in backups.items()) and not quest.exists() and not folder.exists()
        (output / 'battle-fixture.json').write_bytes(json_bytes(proof))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ['package', 'unity-project', 'fixture', 'output']:
        parser.add_argument('--' + option, type=Path, required=True)
    args = parser.parse_args()
    package, output = args.package.resolve(), args.output.resolve()
    fixture = json.loads(args.fixture.read_bytes())
    output.mkdir(parents=True, exist_ok=True)
    if list(output.iterdir()) or Path(fixture['OutputRoot']).resolve() != output:
        raise ValueError('Expected fresh matching output directory')
    with overlay(package, fixture, output):
        subprocess.run([sys.executable, str(Path(__file__).with_name('MapRuntimeUnityLiveSmoke.py')),
                        '--package', str(package), '--unity-project', str(args.unity_project),
                        '--fixture', str(args.fixture), '--output', str(output), '--timeout', '900'], check=True)
        result = json.loads((output / 'result.json').read_bytes())
        if not (result['Success'] and result['BattleWaveMob'] and result['BattleWaveStones'] >= 1 and
                result['BattleWaveReturns'] == 1 and result['BattleWaveReturnMs'] >= 500000):
            raise RuntimeError('BattleArena controller did not complete its timed-out wave path')


if __name__ == '__main__':
    main()
