"""Exercise map ECS through Unity TLS clients on an isolated local package.

Requires a separately cloned SQL database and a marked Unity source snapshot.
Only starts/stops the child processes it creates; never replaces live binaries.
Credentials stay in the caller's private configuration file and out of argv.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import socket
import ssl
import subprocess
import time


def prepare_map_file_export(package, config, fixture, output):
    if not fixture.get('MapFileExportRequired'):
        return None
    assert re.fullmatch('[0-9a-f]{8}', fixture['Token'])
    filename = 'codex-map-files-' + fixture['Token'] + '.tga'
    assert fixture['MapFileExportName'] == filename and Path(filename).name == filename
    assert fixture['Host'] == '127.0.0.1' and fixture['PrivateTemplateIndex'] == 41
    for i, account in enumerate(fixture['Accounts']):
        assert account['Login'] == 'codexnet' + fixture['Token'] + str(i)
        assert account['Name'] == 'Net' + fixture['Token'] + str(i)
    data = (package / config['game_defaults']['server']['data_path']).resolve()
    assert data.is_relative_to(package)
    definitions = json.loads((data / 'map/index.json').read_text())['maps']
    maps = [row for row in definitions if int(row['index']) == 41]
    assert len(maps) == 1
    settings_path = (data / 'map' / maps[0]['name'] / 'setting.json').resolve()
    assert settings_path.is_relative_to(data / 'map')
    settings = json.loads(settings_path.read_text())
    scale, cells = settings['cell_scale'], settings['map_size']
    assert type(scale) is int and scale > 0 and len(cells) >= 2
    assert all(type(value) is int and value > 0 for value in cells[:2])
    width = (scale * 128 * cells[0] // 128 // 200) * 512
    height = (scale * 128 * cells[1] // 128 // 200) * 512
    assert (width, height) == (2560, 2560), 'Owned export must remain the bounded map41 image'
    candidates = []
    for name, section in config['game_servers'].items():
        directory = (package / section['working_directory']).resolve()
        assert directory.is_relative_to(package / 'run')
        path = directory / filename
        assert not path.exists() and not path.is_symlink(), 'Refusing to overwrite an existing export: ' + str(path)
        candidates.append((name, path))
    archive = output / filename
    assert not archive.exists() and not archive.is_symlink(), 'Refusing to overwrite an existing export archive'
    return dict(filename=filename, map_index=41, width=width, height=height,
                expected_bytes=18 + width * height * 4, candidates=candidates, archive=archive)


def collect_map_file_export(spec, children):
    produced = [(name, path) for name, path in spec['candidates'] if path.exists()]
    assert len(produced) == 1, 'Expected one uniquely named export in the owned game-server working directories'
    name, source = produced[0]
    stopped = {directory for _, process, directory, _ in children if process.poll() is not None}
    assert source.parent in stopped and source.is_file() and not source.is_symlink(), 'Export owner must be stopped before collection'
    digest, size, header = hashlib.sha256(), 0, b''
    # Exclusive creation preserves any existing artifact, including a file
    # created after the preflight. Leave the source if archiving fails.
    with source.open('rb') as original, spec['archive'].open('xb') as archive:
        while chunk := original.read(1024 * 1024):
            if not header:
                header = chunk[:18]
            size += len(chunk)
            digest.update(chunk)
            archive.write(chunk)
    expected_header = (b'\x00\x00\x02' + b'\x00' * 9 + spec['width'].to_bytes(2, 'little') +
                       spec['height'].to_bytes(2, 'little') + b'\x20\x20')
    result = dict(child=name, filename=spec['filename'], map_index=spec['map_index'],
                  width=spec['width'], height=spec['height'], bytes=size, sha256=digest.hexdigest(),
                  header_hex=header.hex(), archive=str(spec['archive']),
                  verified=header == expected_header and size == spec['expected_bytes'])
    source.unlink()
    result['source_removed_after_child_stop'] = not source.exists()
    return result


def seed_clone_accounts(package, prepared, config, fixture, output):
    """Restore only the dedicated fixture accounts, in the verified SQL clone."""
    owner = json.loads((package / 'run/mariadb/owner.json').read_text())
    assert owner['port'] == prepared['sql_port']
    assert Path(owner['package']).resolve() == package
    client = [str(Path(owner['binary_dir']) / 'mariadb.exe'),
              '--defaults-extra-file=' + str(package / 'run/mariadb/admin.cnf'),
              '--protocol=tcp', '--host=127.0.0.1', '--port=' + str(owner['port']),
              '--batch', '--raw', '--skip-column-names']

    def query(sql):
        value = subprocess.run(client, input=sql.encode(), capture_output=True,
                               creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        if value.returncode:
            (output / 'seed-error.private.log').write_bytes(value.stderr)
            raise RuntimeError('Owned clone SQL seed failed; inspect seed-error.private.log')
        return value.stdout.decode().strip()

    assert Path(query('SELECT @@datadir;')).resolve() == (package / 'run/mariadb/data').resolve()
    assert re.fullmatch('[0-9a-f]{8}', fixture['Token'])
    heights = fixture.get('SpatialStartZ') if fixture.get('SpatialStateRequired') else None
    if fixture.get('SpatialStateRequired'):
        assert heights is not None and len(heights) == 2 and all(type(z) is int and -32768 <= z <= 32767 for z in heights)
    initial_hp = fixture.get('CharacterTimerInitialHP', 10000) if fixture.get('CharacterTimersRequired') else 10000
    assert type(initial_hp) is int and 0 < initial_hp <= 10000
    data = package / config['game_defaults']['server']['data_path']
    definitions = json.loads((data / 'map/index.json').read_text())['maps']
    matches = [int(x['index']) for x in definitions if x['name'] == fixture['StartMap']]
    assert len(matches) == 1, 'Resolve the fixture map by its catalog name, never a hard-coded index'
    start_map = matches[0]
    proof = dict(scope='dedicated accounts in verified isolated SQL clone only', start_map=start_map, accounts=[])
    seeded_owners = []
    for i, account in enumerate(fixture['Accounts']):
        assert account['Login'] == 'codexnet' + fixture['Token'] + str(i)
        assert account['Name'] == 'Net' + fixture['Token'] + str(i)
        assert re.fullmatch('[a-zA-Z0-9]+', account['Password'])
        pid = int(account['Pid'])
        account_id = query("SELECT account_id FROM player.player WHERE id=" + str(pid) + " AND name='" + account['Name'] + "'")
        assert account_id.isdigit()
        assert query('SELECT login FROM account.account WHERE id=' + account_id) == account['Login']
        query("UPDATE account.account SET status='OK',password=PASSWORD('" + account['Password'] + "') WHERE id=" + account_id)
        query('UPDATE player.player SET map_index=' + str(start_map) + ',x=' + str(int(fixture['StartX']) * 100) +
              ',y=' + str(int(fixture['StartY']) * 100) + (',z=' + str(heights[i]) if heights is not None else '') +
              ',hp=' + str(initial_hp) + ' WHERE id=' + str(pid) + ' AND account_id=' + account_id)
        proof['accounts'].append(dict(pid=pid, login=account['Login']))
        seeded_owners.append((pid, account_id))
    if fixture.get('LocationValidationRequired'):
        seed_map = fixture['LocationSeedMapIndex']
        assert type(seed_map) is int and 10000 <= seed_map <= 2147483647
        assert 0 < start_map < 10000 and fixture['PrivateTemplateIndex'] == start_map == seed_map // 10000
        assert all(int(entry['index']) != seed_map for entry in definitions), 'Seed must select a missing private instance, not an authored map'
        pid, account_id = seeded_owners[0]
        # All normal account/position/height/HP seeding is complete. No Database
        # or GameServer child has started yet, so no player cache can undo this.
        query('UPDATE player.player SET map_index=' + str(seed_map) +
              ' WHERE id=' + str(pid) + ' AND account_id=' + account_id)
        expected_x, expected_y = int(fixture['StartX']) * 100, int(fixture['StartY']) * 100
        actual = query('SELECT map_index,x,y FROM player.player WHERE id=' + str(pid) +
                       ' AND account_id=' + account_id).split('\t')
        assert actual == [str(seed_map), str(expected_x), str(expected_y)], 'Private-map seed readback differs'
        proof['location_validation'] = dict(pid=pid, seed_map_index=seed_map, expected_map_index=start_map,
                                          x=expected_x, y=expected_y, applied_before_server_start=True)
    (output / 'account-seed.json').write_text(json.dumps(proof, indent=2) + '\n')
    return query


def insert_legacy_savepoint(query, package, config, fixture):
    """Create one otherwise-empty slot on the verified fixture player's cloned row."""
    pid, slot = int(fixture['Accounts'][0]['Pid']), fixture['LegacySavepointSlot']
    assert type(slot) is int and 0 <= slot <= 5 and fixture['FirstPrivateMapAckRequired']
    name = 'owned_' + fixture['Token']
    map_root = (package / config['game_defaults']['server']['data_path'] / 'map').resolve()
    definitions = json.loads((map_root / 'index.json').read_text())['maps']
    first, = [map_root / row['name'] for row in definitions if int(row['index']) == 1]
    assert first.resolve().is_relative_to(map_root)
    base = json.loads((first / 'setting.json').read_text())['base_position']
    x, y = json.loads((first / 'town.json').read_text())['spawn']
    gx, gy = base[0] + x * 100, base[1] + y * 100
    fields = ('id', 'slot', 'name', 'map', 'x', 'y', 'g_x', 'g_y')
    values = (pid, slot, name, 10000, x, y, gx, gy)
    assert all(type(v) is int for v in (pid, slot, x, y, gx, gy)) and re.fullmatch('owned_[0-9a-f]{8}', name)
    key = f'id={pid} AND slot={slot}'
    assert query('SELECT COUNT(*) FROM player.savepoint WHERE ' + key) == '0', 'Fixture requires an unused savepoint slot'
    sql_values = ','.join(repr(v) for v in values)
    query('INSERT INTO player.savepoint (' + ','.join(fields) + ') VALUES (' + sql_values + ')')

    def verify_and_remove():
        condition = ' AND '.join(f'{k}={v!r}' for k, v in zip(fields, values))
        # A successful conditional delete proves every saved field survived the command.
        assert query('DELETE FROM player.savepoint WHERE ' + condition + '; SELECT ROW_COUNT();') == '1'
        assert query('SELECT COUNT(*) FROM player.savepoint WHERE ' + key) == '0'
        return dict(pid=pid, slot=slot, map=10000, preserved=True, fixture_removed=True)
    return verify_and_remove


def run(args):
    package = args.package.resolve()
    project = args.unity_project.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    prepared = json.loads((package.parent / 'fixture-prepared.json').read_text())
    assert Path(prepared['package']).resolve() == package and prepared['database_cloned']
    assert prepared['sql_port'] != 3307 and prepared['sql_datadir_verified']
    snapshot = json.loads((project / 'validation-source-snapshot.json').read_text())
    assert Path(snapshot['source']).resolve() != project
    assert '6000.3.27f1' in (project / 'ProjectSettings/ProjectVersion.txt').read_text()
    config = json.loads((package / 'server.json').read_text())
    fixture = json.loads(args.fixture.read_text())
    assert fixture['Host'] == '127.0.0.1' and len(fixture['Accounts']) == 2
    assert Path(fixture['OutputRoot']).resolve() == output
    assert all(v['host'] == '127.0.0.1' and v['port'] == prepared['sql_port']
               for v in config['common']['sql'].values())
    names = ['database', *config['game_servers'], 'login']
    sections = dict(config['game_servers'], database=config['database'], login=config['login'])
    endpoints = {}
    for name in names:
        value = sections[name]
        ports = ([value['network']['bind_port']] if name == 'database' else
                 [value['port']] if name == 'login' else
                 [value['network']['port'], value['network']['p2p_port']])
        assert all(40000 <= p <= 65535 for p in ports)
        for port in ports:
            with socket.socket() as probe:
                probe.bind(('127.0.0.1', port))
        endpoints[name] = ports
    assert not (args.crowd_load and fixture.get('LocationValidationRequired')), 'Location fallback uses only the owned two-client fixture'
    assert not (fixture.get('MapFileExportRequired') and (args.crowd_load or args.native_only)), 'Map export requires the owned two-client Unity flow'
    export_probe = prepare_map_file_export(package, config, fixture, output)
    query = seed_clone_accounts(package, prepared, config, fixture, output)
    if args.crowd_load:
        from CrowdLoadFixture import seed_crowd
        seed_crowd(package,prepared,fixture,args.fixture,output)
    children = []
    record = dict(success=False, scope='Unity TLS map integration; no rendered scene/FPS or crowd combat',
                  package=str(package), binary_sha256={}, children=[], cleanup=[])
    unity = None
    log_offsets = {}
    no_window = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0
    remove_savepoint = None
    try:
        if fixture.get('LegacySavepointRequired'):
            remove_savepoint = insert_legacy_savepoint(query, package, config, fixture)
        for name in names:
            binary_name = 'Database' if name == 'database' else 'LoginServer' if name == 'login' else 'GameServer'
            binary = package / 'bin' / (binary_name + '.exe')
            record['binary_sha256'][binary_name] = hashlib.sha256(binary.read_bytes()).hexdigest()
            directory = (package / sections[name]['working_directory']).resolve()
            assert directory.is_relative_to(package / 'run')
            directory.mkdir(parents=True, exist_ok=True)
            if args.crowd_load and (directory/'crowd-frames.csv').exists():
                (directory/'crowd-frames.csv').unlink()
            for relative in ('console.log', 'log/syslog.txt'):
                path = directory / relative
                log_offsets[(name, relative)] = path.stat().st_size if path.exists() else 0
            token = secrets.token_hex(24)
            with (directory / 'console.log').open('ab') as log:
                process = subprocess.Popen([str(binary), '--config', str(package / 'server.json'), '--instance', name],
                                           cwd=directory, env=dict(os.environ, AURIGA_SHUTDOWN_TOKEN=token,
                                               AURIGA_CROWD_METRICS='1' if args.crowd_load else '0'),
                                           stdout=log, stderr=subprocess.STDOUT, creationflags=no_window)
            children.append((name, process, directory, token))
            record['children'].append(dict(name=name, pid=process.pid))
            (output / 'stack.json').write_text(json.dumps(record, indent=2))
            pending = set(endpoints[name])
            deadline = time.monotonic() + 120
            while pending:
                assert all(p.poll() is None for _, p, _, _ in children), 'Owned server exited; inspect its console.log'
                if time.monotonic() > deadline:
                    raise TimeoutError('Owned server readiness: ' + name)
                for port in list(pending):
                    try:
                        with socket.create_connection(('127.0.0.1', port), timeout=.2):
                            pending.remove(port)
                    except OSError:
                        pass
                time.sleep(.2)
            print('LISTENING', name, flush=True)
        # A listening socket alone can precede map/bootstrap completion. Require
        # the pinned TLS endpoint to produce an actual application byte as well.
        record['tls_application_ready'] = []
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE  # explicit certificate pin below
        expected_pin = fixture['Pin'].replace(':', '').replace('-', '').lower()
        assert len(expected_pin) == 64
        for name in [*config['game_servers'], 'login']:
            deadline = time.monotonic() + 180
            while True:
                assert all(p.poll() is None for _, p, _, _ in children), 'Server exited before TLS readiness'
                try:
                    with socket.create_connection(('127.0.0.1', endpoints[name][0]), timeout=3) as raw:
                        with context.wrap_socket(raw, server_hostname=fixture['ServerName']) as tls:
                            assert hashlib.sha256(tls.getpeercert(binary_form=True)).hexdigest() == expected_pin
                            assert tls.recv(1), 'Endpoint closed without an application response'
                    record['tls_application_ready'].append(name)
                    print('TLS_APPLICATION_READY', name, flush=True)
                    break
                except (OSError, ssl.SSLError):
                    if time.monotonic() >= deadline:
                        raise TimeoutError('Owned TLS/application readiness: ' + name) from None
                    time.sleep(.2)
        if args.native_only:
            record['scope'] = 'Native isolated stack readiness and shutdown; no Unity game flow'
            record['success'] = True
            return
        result = output / 'result.json'
        assert not result.exists(), 'Use a fresh output directory for each run'
        with (output / 'unity.log').open('wb') as log:
            unity = subprocess.Popen([str(args.unity_editor), '-batchmode', '-nographics', '-projectPath', str(project),
                                      '-executeMethod', ('Metin2.Editor.Metin2CrowdLoadValidator.RunFromCommandLine' if args.crowd_load else 'Metin2.Editor.Metin2MapRuntimeLiveValidator.RunFromCommandLine'),
                                      '-logFile', str(output / 'editor.log')],
                                     env=dict(os.environ, AURIGA_MAP_LIVE_CONFIG=str(args.fixture.resolve())),
                                     stdout=log, stderr=subprocess.STDOUT, creationflags=no_window)
        started = time.monotonic()
        while unity.poll() is None:
            if args.crowd_load:
                from CrowdLoadFixture import process_sample
                with (output/'process-samples.jsonl').open('a') as samples:
                    samples.write(json.dumps(process_sample([(name,p.pid) for name,p,_,_ in children]+[('unity-load',unity.pid)]))+'\n')
            if time.monotonic() - started > args.timeout:
                raise TimeoutError('Owned Unity integration deadline')
            assert all(p.poll() is None for _, p, _, _ in children), 'Server exited during the Unity flow'
            time.sleep(.5)
        proof = json.loads(result.read_text()) if result.exists() else {}
        assert unity.returncode == 0 and proof.get('Success'), proof.get('Error', 'Unity produced no success proof')
        if args.crowd_load:
            assert proof.get('VerifiedCounts')==fixture['CrowdCounts']
            assert proof.get('Connected')==max(fixture['CrowdCounts'])
            for count in fixture['CrowdCounts']:
                phases=[p for p in proof['Phases'] if p['Players']==count]
                assert [p['Name'] for p in phases]==['idle','moving','combat']
                for phase in phases[1:]:
                    assert phase['Expected']==phase['Received'] and not phase['Duplicates'] and not phase['Invalid']
                assert phases[2]['MinimumHitsPerAttacker']>0
            record['scope']='Real headless Unity crowd TLS clients; idle, synchronized movement, native starter-equipment melee; no rendering/AoE'
        if fixture.get('PrivateTemplateIndex', 0):
            start_map = json.loads((output / 'account-seed.json').read_text())['start_map']
            if fixture.get('FirstPrivateMapAckRequired'):
                assert fixture['PrivateTemplateIndex'] == 1 and proof.get('AcknowledgedPrivateMapIndex') == 10000
                record['acknowledged_private_map_index'] = 10000
            else:
                assert fixture['PrivateTemplateIndex'] == start_map
            record['return_map_index'] = start_map
            assert proof.get('PrivateMapCreations') == 1 and proof.get('PrivateMapWarps') == 2
            record['private_template_index'] = fixture['PrivateTemplateIndex']
        if fixture.get('LocationValidationRequired'):
            seeded = json.loads((output / 'account-seed.json').read_text())['location_validation']
            assert proof.get('LocationFallbacks') == 1 and proof.get('LocationSeedMapIndex') == seeded['seed_map_index']
            assert proof.get('LocationResolvedMapIndex') == proof.get('LocationObserverMapIndex') == seeded['expected_map_index']
            assert proof.get('LocationX') == proof.get('LocationMainX') == seeded['x']
            assert proof.get('LocationY') == proof.get('LocationMainY') == seeded['y']
            record['location_validation'] = dict(seeded, resolved_map_index=proof['LocationResolvedMapIndex'],
                                                 observer_map_index=proof['LocationObserverMapIndex'], verified=True)
        if export_probe:
            assert proof.get('MapFileExports') == 1 and proof.get('MapFileExportMapIndex') == export_probe['map_index']
            assert proof.get('MapFileExportFile') == export_probe['filename']
            record['map_file_export_ack'] = True
        if fixture.get('OccupiedDungeonExitRequired'):
            from OccupiedDungeonFixture import verify_exit
            record['occupied_dungeon'] = verify_exit(fixture, config, children, log_offsets, proof)
        if fixture.get('LegacySavepointRequired'):
            assert record['return_map_index'] == 41 and proof.get('RejectedLegacySavepoints') == 1
        record['success'] = True
        record['unity_checks'] = proof['Checks']
    finally:
        if unity is not None and unity.poll() is None:
            unity.terminate()
            unity.wait(timeout=30)
        for name, process, directory, token in reversed(children):
            forced = False
            if process.poll() is None:
                temporary = directory / ('.auriga-stop-' + secrets.token_hex(4))
                temporary.write_text(str(process.pid) + ' ' + token, encoding='ascii')
                temporary.replace(directory / '.auriga-stop')
                deadline = time.monotonic() + args.shutdown_timeout
                while process.poll() is None and time.monotonic() < deadline:
                    time.sleep(.2)
                if process.poll() is None:
                    forced = True
                    process.terminate()
                    process.wait(timeout=20)
            record['cleanup'].append(dict(name=name, exit_code=process.returncode, forced=forced))
        # These native mains return 1 on normal shutdown as well. A forced stop
        # or an exception/crash exit is still a failed integration result.
        record['clean_shutdown'] = all(not v['forced'] and v['exit_code'] in (0, 1) for v in record['cleanup'])
        if remove_savepoint:
            record['legacy_savepoint'] = remove_savepoint()
        if export_probe:
            try:
                record['map_file_export'] = collect_map_file_export(export_probe, children)
            except Exception as error:
                record['map_file_export'] = dict(verified=False, error=type(error).__name__ + ': ' + str(error))
        if args.crowd_load:
            import shutil
            (output/'frames').mkdir(exist_ok=True)
            for name,_,directory,_ in children:
                path=directory/'crowd-frames.csv'
                if path.exists():shutil.copy2(path,output/'frames'/(name+'.csv'))
            entered=set()
            for name,_,directory,_ in children:
                path=directory/'log/syslog.txt'
                recent=path.read_bytes()[log_offsets[(name,'log/syslog.txt')]:].decode(errors='replace') if path.exists() else ''
                entered.update(re.findall(r'ENTERGAME: ('+re.escape('L'+fixture['CrowdToken'])+r'\d{3})\s+[^\r\n]*\bmap_index '+str(fixture['PrivateTemplateIndex']*10000)+r'\b',recent))
            record['crowd_private_entries']=len(entered)
            record['crowd_private_entry_proof']=len(entered)==max(fixture['CrowdCounts'])
        if record.get('private_template_index'):
            indices = []
            server_round_trips = set()
            actor_name = re.escape(fixture['Accounts'][0]['Name'])
            for name, _, directory, _ in children:
                for relative in ('console.log', 'log/syslog.txt'):
                    path = directory / relative
                    recent = path.read_bytes()[log_offsets[(name, relative)]:].decode(errors='replace') if path.exists() else ''
                    indices.extend(int(v) for v in re.findall(r'PRIVATE_MAP: (\d+) created', recent))
                    entered = [int(v) for v in re.findall(r'ENTERGAME: ' + actor_name + r'\s+[^\r\n]*\bmap_index (\d+)', recent)]
                    for i, index in enumerate(entered):
                        if index >= 10000 and index // 10000 == record['private_template_index'] and record['return_map_index'] in entered[i + 1:]:
                            server_round_trips.add(index)
            record['private_instance_indices'] = sorted(set(v for v in indices if v // 10000 == record['private_template_index']))
            record['private_server_round_trips'] = sorted(server_round_trips)
            record['private_instance_proof'] = len(record['private_instance_indices']) == 1 and record['private_instance_indices'][0] in server_round_trips
            if fixture.get('FirstPrivateMapAckRequired'):
                record['private_instance_proof'] &= record['private_instance_indices'] == [10000]
        if fixture.get('PureMapWorldRequired'):
            record['ecs_only_worlds'] = {}
            for name, _, directory, _ in children:
                if name not in config['game_servers']:
                    continue
                path = directory / 'log/syslog.txt'
                recent = path.read_bytes()[log_offsets[(name, 'log/syslog.txt')]:].decode(errors='replace') if path.exists() else ''
                record['ecs_only_worlds'][name] = bool(re.search(r'MAP_WORLD_ECS_ONLY=true maps=\d+ sectors=\d+', recent))
            record['ecs_only_world_proof'] = len(record['ecs_only_worlds']) == len(config['game_servers']) and all(record['ecs_only_worlds'].values())
        completed_flow = record['success']
        record['success'] = completed_flow and record['clean_shutdown'] and record.get('private_instance_proof', True) and record.get('ecs_only_world_proof', True) and record.get('crowd_private_entry_proof',True)
        if export_probe:
            record['success'] = record['success'] and record.get('map_file_export_ack', False) and record['map_file_export']['verified']
        (output / 'stack.json').write_text(json.dumps(record, indent=2) + '\n')
        if completed_flow and not record['clean_shutdown']:
            raise RuntimeError('Owned stack needed forced/crash cleanup; inspect stack.json')
        if completed_flow and not record.get('private_instance_proof', True):
            raise RuntimeError('Private creation/entry/return proof missing from fresh server logs; inspect stack.json')
        if completed_flow and not record.get('ecs_only_world_proof', True):
            raise RuntimeError('ECS-only map boot proof missing from fresh game-server logs; inspect stack.json')
        if completed_flow and not record.get('crowd_private_entry_proof',True):
            raise RuntimeError('Crowd entry proof missing from fresh server logs; inspect stack.json')
        if completed_flow and export_probe and not record['map_file_export']['verified']:
            raise RuntimeError('Owned map TGA export proof failed; inspect stack.json and the archived image')
        if record['success']:
            print('MAP_RUNTIME_NATIVE_BOOT=SUCCESS' if args.native_only else
                  'MAP_RUNTIME_UNITY_LIVE=SUCCESS checks=' + str(record['unity_checks']), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('package', 'unity-project', 'fixture', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--unity-editor', type=Path,
                        default=Path('C:/Program Files/Unity/Hub/Editor/6000.3.27f1/Editor/Unity.exe'))
    parser.add_argument('--timeout', type=int, default=600)
    parser.add_argument('--shutdown-timeout', type=int, default=120)
    parser.add_argument('--native-only', action='store_true', help='Check stack readiness/shutdown without launching Unity')
    parser.add_argument('--crowd-load', action='store_true', help='Run the bounded real TLS crowd validator on dedicated cloned accounts')
    run(parser.parse_args())
