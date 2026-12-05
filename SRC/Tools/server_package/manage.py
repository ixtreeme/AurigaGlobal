"""Self-contained localhost server/owned MariaDB supervisor. See README.md."""
import argparse
import contextlib
import ctypes
import datetime
import hashlib
import importlib.util
import json
import os
import re
from pathlib import Path
import secrets
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent
PACKAGE_CONTROL_VERSION = 2
CRASH_MONITOR_VERSION = 1
CORE_CONTROL_VERSION = 1
GAME_STOP_TIMEOUT = 120


class StopRequested(Exception):
    pass


class ChildExited(RuntimeError):
    """An existing stack member exited; the remaining children must shut down."""


def read_json(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def replace_file(source, target):
    # Windows readers may briefly open a state/request file without DELETE
    # sharing. Preserve atomic publication and retry only that transient error.
    deadline = time.monotonic() + 2
    while True:
        try:
            os.replace(source, target)
            return
        except PermissionError:
            if os.name != 'nt' or time.monotonic() >= deadline: raise
            time.sleep(0.01)


def save_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + '.new-' + secrets.token_hex(4))
    descriptor = os.open(temporary, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
        json.dump(value, handle, indent=2)
        handle.flush()
        os.fsync(handle.fileno())
    replace_file(temporary, path)
    if os.name != 'nt':
        descriptor = os.open(path.parent, os.O_RDONLY)
        try:
            os.fsync(descriptor)
        finally:
            os.close(descriptor)


def identity(pid):
    """PID alone is never enough to identify a process after a restart."""
    if os.name == 'nt':
        from ctypes import wintypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
        kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
        kernel.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
        handle = kernel.OpenProcess(0x1000, False, pid)
        if not handle: return None
        try:
            exit_code = wintypes.DWORD()
            if not kernel.GetExitCodeProcess(handle, ctypes.byref(exit_code)) or exit_code.value != 259: return None
            times = [wintypes.FILETIME() for _ in range(4)]
            size, name = wintypes.DWORD(32768), ctypes.create_unicode_buffer(32768)
            if not kernel.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)): return None
            if not kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size)): return None
            return dict(pid=pid, created=(times[0].dwHighDateTime << 32) | times[0].dwLowDateTime,
                        image=os.path.normcase(name.value))
        finally:
            kernel.CloseHandle(handle)
    try:
        stat = Path('/proc/%d/stat' % pid).read_text().rsplit(')', 1)[1].split()
        if stat[0] == 'Z': return None
        return dict(pid=pid, created=stat[19], image=os.readlink('/proc/%d/exe' % pid))
    except OSError:
        if not sys.platform.startswith('freebsd'):
            return None
    # FreeBSD does not require procfs. Keep the PID, start time and executable
    # together, using ps(1)'s stable, header-free fields in the C locale.
    try:
        result = subprocess.run(['ps', '-ww', '-p', str(int(pid)), '-o', 'lstart=', '-o', 'state=', '-o', 'comm='],
            capture_output=True, text=True, timeout=3, env=dict(os.environ, LC_ALL='C'))
        fields = result.stdout.strip().split(None, 6)
        if result.returncode or len(fields) != 7 or fields[5].startswith('Z'):
            return None
        return dict(pid=pid, created=' '.join(fields[:5]), image=fields[6])
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return None


def owned(record):
    return bool(record and identity(record['pid']) == record)


def config():
    if not (ROOT / '.auriga-package.json').is_file(): raise RuntimeError('Not an owned Auriga package directory')
    value = read_json(ROOT / 'server.json')
    sql = value.get('common', {}).get('sql', {})
    if 'mission' in sql and 'player' in sql:
        sql['mission'] = dict(dict(sql['player'], database='mission'), **sql['mission'])
    return value


def mission_module():
    path = Path(__file__).with_name('mission_database.py')
    if not path.is_file():
        if getattr(sys, 'frozen', False):
            from server_package import mission_database
            return mission_database
        raise RuntimeError('Package update required: missing mission_database.py')
    spec = importlib.util.spec_from_file_location('_auriga_mission_database', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def dungeon_roles(module, cfg, target):
    endpoint = (target['host'], target.get('port') or 3306)
    return [(role, conn, database) for role, conn, database in module.dungeon_roles(cfg)
            if (conn['host'], conn.get('port') or 3306) == endpoint]


def local_mission_rights(module, cfg, player, roles):
    account = dict(cfg['common']['sql'].get('account', {}), **cfg.get('database', {}).get('sql', {}).get('account', {}))
    for role, conn, database in roles:
        if role == 'mission':
            sql(module.local_grants(conn, dict(player, database=database), account))
        else:
            sql(module.dungeon_grants(role, database, conn['user'], '127.0.0.1'))


def init_mission_db(admin_options=None):
    """Explicit additive installation; never starts/reinitializes external SQL."""
    state = ROOT / 'run/supervisor.json'
    if state.is_file():
        retained = read_json(state)
        if owned(retained.get('supervisor')) or any(owned(child.get('identity')) for child in retained.get('children', [])):
            raise RuntimeError('Stop the owned game server before installing the Mission schema')
    module = mission_module()
    cfg = config()
    target, player = module.connection(cfg)
    roles = dungeon_roles(module, cfg, target)
    ddl = module.install_sql(ROOT / 'db', target['database'])
    for database in sorted({database for _, _, database in roles}):
        ddl += '\n' + module.dungeon_sql(ROOT / 'db', database)
    # Do not silently start a fresh campaign beside an old experimental store.
    statements = module.legacy_check(player['database'])
    if database_mode() == 'managed' and (db_folder() / 'owner.json').is_file():
        verify_datadir()
        if sql(statements).strip() != '0':
            raise RuntimeError('Legacy Mission tables exist in player; migrate their data before installing a new Mission store')
        sql(ddl)
        local_mission_rights(module, cfg, player, roles)
    else:
        binary = database_client()
        def quoted(value):
            value = str(value)
            if '\x00' in value:
                raise ValueError('Invalid SQL connection setting')
            return '"' + value.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\r', '\\r') + '"'
        with tempfile.TemporaryDirectory(prefix='auriga-mission-install-') as directory:
            def client(conn, options=None):
                if options is None:
                    options = Path(directory) / (secrets.token_hex(8) + '.cnf')
                    descriptor = os.open(options, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
                    with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
                        handle.write('[client]\n' + '\n'.join(key + '=' + quoted(conn[key]) for key in ('user', 'password')) + '\n')
                return [binary, '--defaults-file=' + str(options), '--protocol=tcp', '--host=' + conn['host'],
                        '--port=' + str(conn.get('port') or 3306), '--connect-timeout=5', '--batch', '--skip-column-names']
            if admin_options is not None and not admin_options.is_file():
                raise RuntimeError('MariaDB administrator option file is missing')
            argv = client(target, admin_options)
            result = native(argv, input=statements, timeout=30)
            if result.returncode or result.stdout.strip() != '0':
                raise RuntimeError('Legacy Mission tables found or unable to inspect player; no new Mission database was installed')
            if admin_options is not None:
                # Resolve the account on the server: the matching MariaDB host can be e.g. localhost or %.
                for role, conn, database in roles:
                    identity = native(client(conn), input='SELECT CURRENT_USER();', timeout=30)
                    username, _, host = identity.stdout.strip().rpartition('@')
                    if identity.returncode or username != conn['user'] or not host:
                        raise RuntimeError('Unable to verify the configured dungeon SQL account')
                    if role == 'mission':
                        account = dict(cfg['common']['sql'].get('account', {}), **cfg.get('database', {}).get('sql', {}).get('account', {}))
                        ddl += '\n' + module.local_grants(conn, dict(player, database=database), account, host, create_user=False)
                    else:
                        ddl += '\n' + module.dungeon_grants(role, database, username, host)
            result = native(argv, input=ddl, timeout=120)
            if result.returncode:
                log = ROOT / 'run/mission-install-error.log'
                log.parent.mkdir(parents=True, exist_ok=True)
                descriptor = os.open(log, os.O_CREAT | os.O_TRUNC | os.O_WRONLY, 0o600)
                with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
                    handle.write(result.stderr)
                raise RuntimeError('Mission schema installation failed; inspect run/mission-install-error.log or supply --sql-admin-options for player schema upgrades')
            for role, conn, database in roles:
                probe = native(client(conn), input=module.check_dungeon_rights(role, database), timeout=30)
                if probe.returncode:
                    raise RuntimeError('Dungeon SQL rights missing for the ' + role +
                                       ' connection; run init-mission-db with --sql-admin-options')
    print('MISSION_DATABASE_INITIALIZED ' + target['database'])


def executable(name):
    return ROOT / 'bin' / (name + ('.exe' if os.name == 'nt' else ''))


def native(argv, input=None, timeout=90):
    result = subprocess.run([str(v) for v in argv], input=input, capture_output=True, text=True, encoding='utf-8', timeout=timeout,
                            creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
    return result


def file_check():
    cfg = config()
    result = native([sys.executable, '-B', ROOT / 'run_server.py', '--config', ROOT / 'server.json', '--bin-dir', ROOT / 'bin', '--check-config'])
    print(result.stdout, end=''); print(result.stderr, end='', file=sys.stderr)
    if result.returncode: raise RuntimeError('Native configuration check failed')
    committed = quest_module().current(SimpleNamespace(**globals()))
    runtime = Path(committed['snapshot']) if committed else ROOT / 'data'
    extra = ['--quest-runtime', runtime] if committed else []
    result = native([executable('ServerPackageCheck'), ROOT / 'data', *extra])
    print(result.stdout, end=''); print(result.stderr, end='', file=sys.stderr)
    if result.returncode: raise RuntimeError('Native data/Lua check failed')
    result = native([executable('ServerPackageCheck'), '--check-libraries', runtime])
    print(result.stdout, end=''); print(result.stderr, end='', file=sys.stderr)
    if result.returncode: raise RuntimeError('Quest library bootstrap/dialog check failed')
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    cert, key = cfg['common']['tls']['cert_file'], cfg['common']['tls']['key_file']
    context.load_cert_chain(str(ROOT / cert), str(ROOT / key))
    print('TLS_KEY_PAIR_OK')
    return cfg


def free_port(port):
    with socket.socket() as probe:
        if os.name == 'nt': probe.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        probe.bind(('127.0.0.1', port))


@contextlib.contextmanager
def named_lock(name):
    if name not in ('supervisor', 'quest-publication', 'drop-publication'):
        raise RuntimeError('Unknown runtime lock')
    path = ROOT / 'run' / (name + '.lock')
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a+b') as handle:
        handle.seek(0, 2)
        if handle.tell() == 0: handle.write(b'0'); handle.flush()
        handle.seek(0)
        try:
            if os.name == 'nt':
                import msvcrt
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            raise RuntimeError('Supervisor startup is already in progress or running' if name == 'supervisor' else 'Quest publication/edit already in progress') from None
        try:
            yield
        finally:
            handle.seek(0)
            if os.name == 'nt':
                msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                fcntl.flock(handle, fcntl.LOCK_UN)


@contextlib.contextmanager
def supervisor_lock():
    with named_lock('supervisor'):
        yield


def quest_module():
    spec = importlib.util.spec_from_file_location('_auriga_quest_reload', ROOT / 'quest_reload.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def quest_reload_status():
    if not (ROOT / 'quest_reload.py').is_file():
        return dict(available=False, cores=[])
    return quest_module().status(SimpleNamespace(**globals()))


def reload_quests():
    return quest_module().reload(SimpleNamespace(**globals()))


def apply_quests():
    return quest_module().apply_offline(SimpleNamespace(**globals()))


def drop_module():
    spec=importlib.util.spec_from_file_location('_auriga_drop_reload',ROOT/'drop_reload.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);return module


def drop_reload_status():
    return drop_module().status(SimpleNamespace(**globals())) if (ROOT/'drop_reload.py').is_file() else dict(available=False,cores=[])


def wait_drop_reload(expected_hash,release,timeout=30):
    return drop_module().wait(SimpleNamespace(**globals()),expected_hash,release,timeout)


def reload_drops():
    return drop_module().reload(SimpleNamespace(**globals()))


def mariadb_bin(explicit=None):
    if explicit:
        folder = Path(explicit).resolve()
    else:
        installed = list(Path(os.environ.get('ProgramFiles', 'C:/Program Files')).glob('MariaDB */bin'))
        installed.sort(reverse=True)
        candidates = [ROOT / 'tools/mariadb/bin', *installed]
        folder = next((p for p in candidates if (p / 'mariadbd.exe').is_file()), None)
        if folder is None: raise RuntimeError('MariaDB binaries not found; supply --mariadb-bin')
    suffix = '.exe' if os.name == 'nt' else ''
    if any(not (folder / (name + suffix)).is_file() for name in ('mariadbd','mariadb','mariadb-admin')):
        raise RuntimeError('MariaDB executables are missing')
    return folder


def database_settings():
    """Management policy is separate from the native server configuration."""
    path = ROOT / 'config/database.json'
    value = read_json(path) if path.is_file() else {}
    if (not isinstance(value, dict) or set(value) - {'mode', 'client', 'admin_options_file'} or
            value.get('mode', 'managed' if os.name == 'nt' else 'external') not in ('managed', 'external')):
        raise RuntimeError('Invalid database management settings in config/database.json')
    for key in ('client', 'admin_options_file'):
        if key in value and (not isinstance(value[key], str) or not value[key] or '\x00' in value[key]):
            raise RuntimeError('Invalid database management path: ' + key)
    return value


def database_mode():
    return database_settings().get('mode', 'managed' if os.name == 'nt' else 'external')


def database_client():
    explicit = database_settings().get('client')
    if explicit:
        path = Path(explicit)
        if not path.is_absolute(): path = ROOT / path
        if not path.is_file(): raise RuntimeError('The configured MariaDB client does not exist')
        return str(path)
    for name in ('mariadb', 'mysql'):
        found = shutil.which(name)
        if found: return found
        for directory in ('/usr/local/bin', '/usr/bin'):
            path = Path(directory) / name
            if path.is_file(): return str(path)
    if os.name == 'nt':
        for directory in sorted(Path(os.environ.get('ProgramFiles', 'C:/Program Files')).glob('MariaDB */bin'), reverse=True):
            path = directory / 'mariadb.exe'
            if path.is_file(): return str(path)
    raise RuntimeError('Install a MariaDB client or configure client in config/database.json')


@contextlib.contextmanager
def database_options_file(admin=True):
    if database_mode() == 'managed' and admin:
        yield db_folder() / 'admin.cnf'
        return
    explicit = database_settings().get('admin_options_file') if admin else None
    if explicit:
        path = Path(explicit)
        if not path.is_absolute(): path = ROOT / path
        if not path.is_file(): raise RuntimeError('The configured SQL administrator option file does not exist')
        yield path
        return
    connection = config()['common']['sql']['player']
    def quoted(value):
        return '"' + str(value).replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\r', '\\r') + '"'
    with tempfile.TemporaryDirectory(prefix='auriga-sql-') as directory:
        path = Path(directory) / 'client.cnf'
        descriptor = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
            handle.write('[client]\n' + '\n'.join(key + '=' + quoted(connection.get(key, '')) for key in ('user', 'password')) + '\n')
        yield path


def editor_database_auth():
    connection = config()['common']['sql']['player']
    if (connection['host'] not in ('127.0.0.1', 'localhost') or connection['database'] != 'player' or
            config().get('common', {}).get('table_postfix', '')):
        raise RuntimeError('The local item tools require localhost and the unprefixed player database')
    return dict(port=connection['port'] or 3306, user=connection['user'], password=connection['password'])


def db_folder():
    config()
    return ROOT / 'run/mariadb'


def credentials(password):
    path = db_folder() / 'admin.cnf'
    # Passwords generated by this tool contain no option-file escape characters.
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
        handle.write('[client]\nuser=root\npassword=' + password + '\n')


def sql(text, admin=True):
    if database_mode() == 'external':
        connection = config()['common']['sql']['player']
        with database_options_file(admin) as options:
            result = native([database_client(), '--defaults-file=' + str(options), '--protocol=tcp',
                             '--host=' + connection['host'], '--port=' + str(connection['port']),
                             '--connect-timeout=2', '--default-character-set=utf8mb4', '--batch', '--skip-column-names'], input=text, timeout=120)
        if result.returncode: raise RuntimeError('External SQL command failed; the SQL service was not changed')
        return result.stdout
    cfg, folder = config(), db_folder()
    local = read_json(folder / 'owner.json')
    binary = Path(local['binary_dir']) / ('mariadb.exe' if os.name == 'nt' else 'mariadb')
    argv = [binary]
    if admin: argv.append('--defaults-extra-file=' + str(folder / 'admin.cnf'))
    argv += ['--protocol=tcp', '--host=127.0.0.1', '--port=' + str(local['port']), '--connect-timeout=2', '--default-character-set=utf8mb4', '--batch', '--skip-column-names']
    result = native(argv, input=text, timeout=120)
    if result.returncode:
        (folder / 'client-error.log').write_text(result.stderr, encoding='utf-8')
        raise RuntimeError('Local SQL command failed; see run/mariadb/client-error.log')
    return result.stdout


def verify_datadir():
    owner = read_json(db_folder() / 'owner.json')
    if any(c['port'] != owner['port'] or c['host'] != '127.0.0.1' for c in config()['common']['sql'].values()):
        raise RuntimeError('server.json SQL endpoint differs from the owned local MariaDB')
    value = sql('SELECT @@datadir;').strip()
    if os.path.normcase(str(Path(value).resolve())) != os.path.normcase(str((db_folder() / 'data').resolve())):
        raise RuntimeError('SQL endpoint belongs to a different data directory; operation refused')


def start_db():
    if database_mode() == 'external': raise RuntimeError('The installed SQL service is managed outside the server package')
    folder = db_folder()
    owner = read_json(folder / 'owner.json')
    record = read_json(folder / 'process.json') if (folder / 'process.json').is_file() else None
    if owned(record):
        verify_datadir(); return False
    free_port(owner['port'])
    executable = Path(owner['binary_dir']) / ('mariadbd.exe' if os.name == 'nt' else 'mariadbd')
    with (folder / 'server.log').open('ab') as log:
        process = subprocess.Popen([str(executable), '--defaults-file=' + str(folder / 'data/my.ini'), '--bind-address=127.0.0.1', '--console'],
                                   stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
    record = identity(process.pid)
    if not record: raise RuntimeError('Cannot identify newly created MariaDB process')
    save_json(folder / 'process.json', record)
    deadline = time.monotonic() + 45
    while time.monotonic() < deadline:
        if process.poll() is not None: raise RuntimeError('Local MariaDB exited; see run/mariadb/server.log')
        try:
            verify_datadir(); print('LOCAL_MARIADB_READY port=' + str(owner['port'])); return True
        except RuntimeError:
            time.sleep(0.2)
    # The stored identity is retained for a safe retry/explicit stop-db.
    raise RuntimeError('Local MariaDB readiness deadline exceeded; see run/mariadb/server.log')


def stop_db():
    if database_mode() == 'external': raise RuntimeError('The installed SQL service is managed outside the server package')
    folder = db_folder()
    stack = ROOT / 'run/supervisor.json'
    if stack.is_file() and any(owned(child['identity']) for child in read_json(stack)['children']):
        raise RuntimeError('Stop the owned server stack before stopping its local MariaDB')
    if not (folder / 'process.json').exists(): return
    record = read_json(folder / 'process.json')
    if not owned(record):
        print('Local MariaDB is already stopped'); return
    verify_datadir()
    owner = read_json(folder / 'owner.json')
    binary = Path(owner['binary_dir']) / ('mariadb-admin.exe' if os.name == 'nt' else 'mariadb-admin')
    result = native([binary, '--defaults-extra-file=' + str(folder / 'admin.cnf'), '--protocol=tcp', '--host=127.0.0.1', '--port=' + str(owner['port']), 'shutdown'])
    if result.returncode: raise RuntimeError('Local MariaDB did not accept shutdown')
    deadline = time.monotonic() + 20
    while owned(record) and time.monotonic() < deadline: time.sleep(0.1)
    if owned(record): raise RuntimeError('Local MariaDB has not exited; its identity was retained')
    print('LOCAL_MARIADB_STOPPED')


def native_base_schema():
    """Keep the original schema as an offline restore/conversion input only."""
    source = (ROOT / 'db/schema.sql').read_text(encoding='utf-8')
    retired = json.loads((ROOT / 'db/retired_item_tables.json').read_text(encoding='utf-8'))
    if not retired or any(not re.fullmatch('[a-z_]+', name) for name in retired):
        raise RuntimeError('Invalid retired item table manifest')
    for name in retired:
        source = re.sub(r'(?ms)^CREATE TABLE IF NOT EXISTS `player`\.`' + name + r'` \(\r?\n.*?^\) ENGINE=[^\r\n]+;\r?\n', '', source)
    if any(re.search(r'CREATE TABLE[^;]*`player`\.`' + name + '`', source) for name in retired):
        raise RuntimeError('Retired item state remains in native bootstrap')
    return source


def init_db(explicit=None, legacy_restore=False):
    if database_mode() == 'external': raise RuntimeError('Local database initialization is disabled in external SQL mode')
    cfg, folder = config(), db_folder()
    if (folder / 'data').exists(): raise RuntimeError('Database data directory already exists; initialization refused')
    ports = {connection['port'] for connection in cfg['common']['sql'].values()}
    if len(ports) != 1 or any(c['host'] != '127.0.0.1' for c in cfg['common']['sql'].values()):
        raise RuntimeError('Local bootstrap requires one loopback SQL endpoint')
    port = ports.pop(); free_port(port)
    binaries = mariadb_bin(explicit)
    installer = binaries / ('mariadb-install-db.exe' if os.name == 'nt' else 'mariadb-install-db')
    if os.name != 'nt': raise RuntimeError('This local database bootstrap currently targets Windows')
    folder.mkdir(parents=True, exist_ok=True)
    save_json(folder / 'owner.json', dict(package=str(ROOT), binary_dir=str(binaries), port=port))
    credentials('')
    result = native([installer, '--datadir=' + str(folder / 'data'), '--port=' + str(port)], timeout=120)
    (folder / 'initialize.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    if result.returncode: raise RuntimeError('Local MariaDB initialization failed; see initialize.log')
    start_db()
    try:
        for name in ('schema.sql','seed_core.sql','live_locale.sql','motion.sql'):
            path = ROOT / 'db' / name
            if path.is_file(): sql(native_base_schema() if name == 'schema.sql' and not legacy_restore else path.read_text(encoding='utf-8'))
        module = mission_module()
        target, player = module.connection(cfg)
        sql(module.install_sql(ROOT / 'db', target['database']))
        roles = dungeon_roles(module, cfg, target)
        for database in sorted({database for _, _, database in roles}):
            sql(module.dungeon_sql(ROOT / 'db', database))
        grants = []
        connections = dict(cfg['common']['sql'], mission=target)
        for name, connection in connections.items():
            user, password, database = connection['user'], connection['password'], connection['database']
            if not all(c.isalnum() or c == '_' for c in user + database): raise RuntimeError('Unsupported SQL identifier')
            if not all(c.isalnum() or c in '_-' for c in password): raise RuntimeError('Unsupported generated SQL password')
            grants += ["CREATE USER IF NOT EXISTS '%s'@'127.0.0.1' IDENTIFIED BY '%s';" % (user,password),
                       "GRANT ALL ON `%s`.* TO '%s'@'127.0.0.1';" % (database,user)]
        sql('\n'.join(grants))
        local_mission_rights(module, cfg, player, roles)
        password = secrets.token_urlsafe(40)
        sql("ALTER USER 'root'@'localhost' IDENTIFIED BY '%s';" % password)
        credentials(password)
        save_json(folder / 'initialized.json', dict(version=1, schema_sha256=hashlib.sha256((ROOT / 'db/schema.sql').read_bytes()).hexdigest()))
        print('LOCAL_DATABASE_INITIALIZED; reference/player data import is required')
    finally:
        stop_db()


def database_check():
    folder = db_folder()
    if database_mode() == 'external':
        return external_database_check()
    if (folder / 'import-in-progress.json').exists(): raise RuntimeError('A database import is incomplete; inspect its private import journal')
    if not (folder / 'initialized.json').is_file(): raise RuntimeError('Run init-db before database-check')
    start_db()
    verify_datadir()
    rows = sql((ROOT / 'db/check_ready.sql').read_text(encoding='utf-8'))
    print(rows, end='')
    if any(line and not line.endswith('\tREADY') for line in rows.splitlines()):
        raise RuntimeError('Database reference data is missing or invalid; import the adapted SQL backup first')


def external_database_check():
    """Read-only checks for a FreeBSD/system MariaDB, using server.json roles.

    Never starts, stops, initializes or imports the external SQL service.
    Credentials go into private temporary option files, never process arguments.
    """
    cfg = config()
    binary = database_client()
    postfix = cfg.get('common', {}).get('table_postfix', '')
    if not isinstance(postfix, str) or not re.fullmatch('[A-Za-z0-9_]*', postfix):
        raise RuntimeError('Unsupported SQL table postfix')
    connections = dict(cfg['common']['sql'])
    if 'player' in connections:
        connections['mission'] = mission_module().connection(cfg)[0]
    queries = {name: [] for name in connections}
    readiness = ROOT / 'db/check_ready.sql'
    if not readiness.is_file():
        raise RuntimeError('The package is missing db/check_ready.sql')
    for statement in re.split(r'\bUNION\s+ALL\b', readiness.read_text(encoding='utf-8'), flags=re.I):
        statement = re.sub(r'(?m)^\s*--[^\n]*$', '', statement).strip().rstrip(';')
        if (not statement.upper().startswith('SELECT ') or ';' in statement or
                re.search(r'\b(INTO|OUTFILE|DUMPFILE|UPDATE|INSERT|DELETE|DROP|ALTER|CREATE|CALL|LOAD|REPLACE|TRUNCATE|SLEEP|BENCHMARK)\b', statement, re.I)):
            raise RuntimeError('Database readiness checks must contain only read-only SELECT queries')
        match = re.search(r'\bFROM\s+(common|player)\.([A-Za-z0-9_]+)', statement, re.I)
        if not match: raise RuntimeError('Unsupported database readiness query')
        role, table = match.group(1).lower(), match.group(2)
        suffix = postfix if role == 'player' and table not in ('item_persistence_format', 'item_native_award') else ''
        query = statement[:match.start()] + 'FROM `' + table + suffix + '`' + statement[match.end():]
        queries[role].append(query.strip().rstrip(';') + ';')
    def quoted(value):
        text = str(value)
        if '\x00' in text: raise RuntimeError('Invalid SQL connection setting')
        return '"' + text.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\r', '\\r').replace('\t', '\\t') + '"'
    with tempfile.TemporaryDirectory(prefix='auriga-sql-check-') as directory:
        for name, connection in connections.items():
            options = Path(directory) / 'client.cnf'
            descriptor = os.open(options, os.O_CREAT | os.O_TRUNC | os.O_WRONLY, 0o600)
            with os.fdopen(descriptor, 'w', encoding='utf-8') as handle:
                handle.write('[client]\n' + '\n'.join(key + '=' + quoted(connection[key]) for key in ('host', 'port', 'user', 'password', 'database')) + '\n')
            argv = [binary, '--defaults-file=' + str(options), '--protocol=tcp', '--connect-timeout=5',
                    '--default-character-set=utf8mb4', '--batch', '--skip-column-names']
            result = native(argv, input='SELECT 1;\n' + '\n'.join(queries.get(name, [])), timeout=30)
            if result.returncode:
                log = ROOT / 'run/sql-check-error.log'
                log.parent.mkdir(parents=True, exist_ok=True)
                descriptor = os.open(log, os.O_CREAT | os.O_TRUNC | os.O_WRONLY, 0o600)
                with os.fdopen(descriptor, 'w', encoding='utf-8') as handle: handle.write(result.stderr)
                raise RuntimeError('External SQL check failed for role ' + name + '; see run/sql-check-error.log')
            lines = result.stdout.splitlines()
            invalid = [line for line in lines[1:] if line and not line.endswith('\tREADY')]
            if not lines or lines[0] != '1' or invalid:
                details = '; '.join(invalid)[:2000]
                raise RuntimeError('External SQL reference data is missing or invalid for role ' + name + (': ' + details if details else ''))
            print('EXTERNAL_SQL_READY ' + name)


def load_backup_import():
    spec = importlib.util.spec_from_file_location('_auriga_backup_import', ROOT / 'db/backup_import.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def setup_database(backup=None, explicit=None):
    if database_mode() == 'external': raise RuntimeError('Local database setup is disabled in external SQL mode')
    backup = backup or ROOT / 'db/backup'
    if (db_folder() / 'data').exists():
        raise RuntimeError('The local database already exists; setup will not overwrite it')
    module = load_backup_import()
    module.validate_backup(backup, ROOT / 'db/schema.sql')
    init_db(explicit, legacy_restore=True)
    module.import_backup(SimpleNamespace(**globals()), backup)
    try:
        database_check()
    finally:
        stop_db()
    print('LOCAL_DATABASE_SETUP_COMPLETE')


def request_child_stop(process, name, token):
    if process.poll() is not None: return
    request = instance_file(config(), name, 'stop')
    temporary = request.with_name(request.name + '-' + secrets.token_hex(4))
    temporary.write_text(str(process.pid) + ' ' + token, encoding='ascii')
    replace_file(temporary, request)


def select_instances(cfg, channels, all_channels=False):
    available = {core['server']['channel'] for core in cfg['game_servers'].values()}
    ordinary = available - {99}
    selected = set(channels or [min(ordinary or available)]) if available else set(channels or [])
    games = [name for name, core in cfg['game_servers'].items()
             if all_channels or core['server']['channel'] in selected or core['server']['channel'] == 99]
    if selected - available: raise RuntimeError('Unknown selected channel')
    return ['database'] + games + ['login']


def instance_ports(cfg, name):
    if name == 'database': return [cfg['database']['network']['bind_port']]
    if name == 'login': return [cfg['login']['port']]
    network = cfg['game_servers'][name]['network']
    return [network['port'], network['p2p_port']]


def reachable_host(bind_ip):
    """The address to reach a listener bound to bind_ip: itself, or loopback for all interfaces."""
    if not bind_ip or bind_ip == '0.0.0.0': return '127.0.0.1'
    return '::1' if bind_ip == '::' else bind_ip


def instance_endpoints(cfg, name):
    """(host, port) pairs each server listens on, as server.json binds them.

    A core bound to the VPS address does not answer on 127.0.0.1, so readiness and the
    free-port check use the configured bind_ip. LoginListener binds every IPv4 interface."""
    if name == 'login': return [('127.0.0.1', port) for port in instance_ports(cfg, name)]
    if name == 'database':
        bind_ip = cfg['database'].get('network', {}).get('bind_ip', '0.0.0.0')
    else:
        bind_ip = cfg['game_servers'][name]['network'].get(
            'bind_ip', cfg.get('game_defaults', {}).get('network', {}).get('bind_ip', ''))
    host = reachable_host(bind_ip)
    return [(host, port) for port in instance_ports(cfg, name)]


def free_endpoint(name, host, port):
    with socket.socket(socket.AF_INET6 if ':' in host else socket.AF_INET) as probe:
        if os.name == 'nt': probe.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        try: probe.bind((host, port))
        except OSError as error:
            raise RuntimeError('%s cannot listen on %s:%d: the port is in use or the address is not on this machine (%s)'
                               % (name, host, port, error)) from None


def instance_directory(cfg, name):
    section = cfg[name] if name in ('database', 'login') else cfg['game_servers'][name]
    path = (ROOT / section.get('working_directory', '.')).resolve()
    if path != ROOT.resolve() and not path.is_relative_to((ROOT / 'run').resolve()):
        raise RuntimeError('Managed working_directory must be the package root or stay under package/run')
    return path


def instance_file(cfg, name, kind, logs=False):
    if name not in ('database', 'login') and name not in cfg['game_servers']:
        raise RuntimeError('Unknown instance')
    if not re.fullmatch('[A-Za-z0-9][A-Za-z0-9_-]{0,63}', name):
        raise RuntimeError('Invalid instance identifier')
    base = ROOT / ('logs' if logs else 'run/control')
    base.mkdir(parents=True, exist_ok=True)
    return base / (name + '.' + kind + ('.log' if logs else ''))


def instance_ready(cfg, name, pid, token):
    if name not in cfg['game_servers']: return True
    try:
        path = instance_file(cfg, name, 'ready')
        return (not path.is_symlink() and path.stat().st_size <= 256 and
                path.read_text(encoding='ascii').split() == [str(pid), token])
    except (OSError, UnicodeError): return False


def prepare_runtime(cfg, names=None):
    names = list(names) if names is not None else ['database'] + list(cfg['game_servers']) + ['login']
    for folder in ('logs', 'run/control', 'data/guild'):
        target = ROOT / folder
        if target.resolve() != ROOT.resolve() / folder:
            raise RuntimeError('Shared runtime storage must not redirect outside the package')
        target.mkdir(parents=True, exist_ok=True)
    # Inspect all legacy stores before copying. Different atlases cannot safely
    # be overlaid: their slot indices may refer to different guilds.
    candidates = {}
    def collect(original, target):
        if not original.is_file(): return
        if original.is_symlink() or not original.resolve().is_relative_to(ROOT.resolve()):
            raise RuntimeError('Linked legacy runtime input: ' + str(original))
        data = original.read_bytes()
        prior = candidates.get(target, target.read_bytes() if target.is_file() else None)
        if prior is not None and prior != data:
            # Empty legacy seeds never replace a real shared store.
            empty = (b'', b'\0\0\0\0') if target.name == 'guild_symbol.tga' else (b'',)
            if data in empty: return
            if prior not in empty:
                raise RuntimeError('Conflicting legacy guild/command stores; migrate explicitly: ' + str(original))
        candidates[target] = data
    defaults = ROOT / 'runtime_defaults'
    legacy = [ROOT / 'run' / name for name in cfg['game_servers']]
    legacy += [instance_directory(cfg, name) for name in cfg['game_servers'] if instance_directory(cfg, name) != ROOT.resolve()]
    for folder in [defaults, *legacy]:
        if (folder / 'CMD').is_file() and (folder / 'CMD').stat().st_size:
            collect(folder / 'CMD', ROOT / 'data/CMD')
        for original in (folder / 'mark').glob('*'):
            collect(original, ROOT / 'data/guild' / original.name)
        collect(folder / 'guild_symbol.tga', ROOT / 'data/guild/guild_symbol.tga')
    for original in (defaults / 'instances').glob('*/guild_symbol.tga'):
        collect(original, ROOT / 'data/guild/guild_symbol.tga')
    created = 0
    for target, data in candidates.items():
        if target.exists() and target.read_bytes() == data: continue
        temporary = target.with_name(target.name + '.migration-new')
        temporary.write_bytes(data); replace_file(temporary, target); created += 1
    for name in names: instance_directory(cfg, name).mkdir(parents=True, exist_ok=True)
    return dict(instances=names, seeded_files=created)


def prepare_package():
    # This workflow completes the server files without starting SQL or game services.
    with supervisor_lock():
        cfg = file_check()
        state_path = ROOT / 'run/supervisor.json'
        if state_path.is_file() and any(owned(c['identity']) for c in read_json(state_path)['children']):
            raise RuntimeError('Stop the owned server stack before preparing its runtime files')
        runtime = prepare_runtime(cfg)
        report = dict(status='SERVER_FILES_READY', checked_at=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                      database_stage='DEFERRED', services_started=False, **runtime)
        save_json(ROOT / 'server-files-ready.json', report)
    print('SERVER_FILES_READY instances=%d seeded_files=%d' % (len(runtime['instances']), runtime['seeded_files']))
    return report


def enable_child_cores():
    """Only change this supervisor's inherited limit, never global sysctls."""
    if os.name == 'nt': return
    try:
        import resource
        soft, hard = resource.getrlimit(resource.RLIMIT_CORE)
        if soft != hard: resource.setrlimit(resource.RLIMIT_CORE, (hard, hard))
        if hard == 0: print('CRASH_MONITOR: core dump disabled by hard resource limit', flush=True)
    except (OSError, ValueError) as error:
        print('CRASH_MONITOR: core limit could not be enabled: ' + str(error), flush=True)


def crash_launch(program, directory, fingerprints):
    stat = program.stat()
    key = (str(program), stat.st_size, stat.st_mtime_ns)
    if key not in fingerprints:
        with program.open('rb') as stream:
            fingerprints[key] = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(program=str(program), sha256=fingerprints[key], started_ns=time.time_ns(),
                before={str(p): (p.stat().st_size, p.stat().st_mtime_ns) for base in {directory, ROOT / 'logs'} for p in base.iterdir()
                        if p.is_file() and not p.is_symlink() and
                        (p.name == 'core' or '.core' in p.name or p.suffix in ('.dmp', '.mdmp'))})


def record_crash(name, process, directory, launch, phase):
    """Persist an unexpected exit before the normal sibling shutdown removes state."""
    code = process.poll()
    if code is None: return None
    event_id = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S-') + secrets.token_hex(6)
    folder = ROOT / 'run/crashes' / event_id
    folder.mkdir(mode=0o700, parents=True)
    reason = ('Windows exception 0x%08X' % (code & 0xffffffff) if os.name == 'nt' and code & 0x80000000 else
              signal.Signals(-code).name if os.name != 'nt' and code < 0 and -code in signal.valid_signals() else
              'Unexpected exit (%d)' % code)
    event = dict(schema_version=1, id=event_id, timestamp=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                 instance=name, pid=process.pid, exit_code=code, reason=reason, phase=phase,
                 program=launch['program'], binary_sha256=launch['sha256'], binary=None, cores=[], errors=[])
    save_json(folder / 'event.json', event)
    try:
        for original in [p for base in {directory, ROOT / 'logs'} for p in base.iterdir()]:
            if not original.is_file() or original.is_symlink(): continue
            if (directory == ROOT.resolve() or original.parent == ROOT / 'logs') and not re.search(r'(?<![0-9])' + str(process.pid) + r'(?![0-9])', original.name): continue
            stat = original.stat()
            if not (original.name == 'core' or '.core' in original.name or original.suffix in ('.dmp', '.mdmp')): continue
            if (stat.st_size, stat.st_mtime_ns) == tuple(launch['before'].get(str(original), ())): continue
            if stat.st_mtime_ns < launch['started_ns']: continue
            with original.open('rb') as source: header = source.read(18)
            elf_core = (header[:4] == b'\x7fELF' and len(header) >= 18 and
                        int.from_bytes(header[16:18], 'little' if header[5] == 1 else 'big') == 4)
            if not elf_core and header[:4] != b'MDMP': continue
            target = folder / original.name
            os.replace(original, target)
            if os.name != 'nt': target.chmod(0o600)
            event['cores'].append(target.relative_to(ROOT).as_posix())
        for filename in ('console', 'syserr', 'syslog', 'crash'):
            original = instance_file(config(), name, filename, logs=True)
            if original.is_file() and not original.is_symlink():
                with original.open('rb') as stream:
                    stream.seek(max(0, original.stat().st_size - 160000))
                    (folder / (filename + '.tail.log')).write_bytes(stream.read(160000))
        program = Path(launch['program'])
        with program.open('rb') as stream: current = hashlib.file_digest(stream, 'sha256').hexdigest()
        if current != launch['sha256']:
            event['errors'].append('Executable changed after launch; current binary was not archived.')
        else:
            binaries = ROOT / 'run/crashes/binaries' / current
            binaries.mkdir(mode=0o700, parents=True, exist_ok=True)
            target = binaries / program.name
            if not target.exists():
                temporary = target.with_name(target.name + '.new-' + event_id)
                try:
                    shutil.copy2(program, temporary)
                    with temporary.open('rb') as stream:
                        if hashlib.file_digest(stream, 'sha256').hexdigest() != current:
                            raise RuntimeError('Executable changed while archiving crash binary')
                    replace_file(temporary, target)
                finally: temporary.unlink(missing_ok=True)
            event['binary'] = target.relative_to(ROOT).as_posix()
            pdb = program.with_suffix('.pdb')
            if pdb.is_file() and not (binaries / pdb.name).exists(): shutil.copy2(pdb, binaries / pdb.name)
    except (OSError, ValueError, RuntimeError) as error:
        event['errors'].append(str(error))
    finally:
        save_json(folder / 'event.json', event)
    print('CRASH_RECORDED ' + event_id + ' ' + name + ' ' + reason, flush=True)
    return event


def supervise_owned(channels, all_channels=False):
    for journal in (ROOT / 'run/backup-restores').glob('*/result.json'):
        try: pending = read_json(journal).get('status') in ('restoring','rollback-failed')
        except (OSError,ValueError): pending = True
        if pending: raise RuntimeError('Unfinished backup restore; recover from the Backup Center before starting the server')
    cfg = file_check()
    database_check()
    names = select_instances(cfg, channels, all_channels)
    state_file, stop_file = ROOT / 'run/supervisor.json', ROOT / 'run/stop.request'
    if state_file.exists():
        previous = read_json(state_file)
        if owned(previous['supervisor']) or any(owned(c['identity']) for c in previous['children']):
            raise RuntimeError('An owned stack is still running; use status/stop')
    for name in names:
        for host, port in instance_endpoints(cfg, name): free_endpoint(name, host, port)
    state_file.parent.mkdir(parents=True, exist_ok=True)
    token = secrets.token_hex(24)
    state = dict(supervisor=identity(os.getpid()), token=token, children=[], phase='starting',
                 crash_monitor=CRASH_MONITOR_VERSION, core_control_version=CORE_CONTROL_VERSION)
    children, shutdown_errors = [], []
    stopping = set()
    launches, fingerprints = {}, {}
    control = ROOT / 'run/control'

    def stop_requested():
        if stop_file.is_file() and stop_file.read_text(encoding='ascii').strip() == token:
            stop_file.unlink(); raise StopRequested()

    def detect_exit(skip=()):
        exited = [(name, process, directory) for name, process, directory, _ in children
                  if name not in skip and process.poll() is not None]
        unexpected = False
        for name, process, directory in exited:
            if name in stopping:
                forget(name)
                print('STOPPED ' + name, flush=True)
                continue
            unexpected = True
            try: record_crash(name, process, directory, launches[name], state['phase'])
            except Exception as error: print('CRASH_MONITOR_ERROR ' + str(error), file=sys.stderr, flush=True)
        return unexpected

    def forget(name):
        # Keep ownership until the process has actually exited, including on errors.
        entry = next(child for child in children if child[0] == name)
        record = next(child for child in state['children'] if child['name'] == name)
        children.remove(entry); state['children'].remove(record)
        stopping.discard(name)
        save_json(state_file, state)
        return entry, record

    def adopt(entry, record):
        # A core added later goes before LoginServer, which stops first at shutdown.
        at = next((i for i, child in enumerate(children) if child[0] == 'login'), len(children))
        children.insert(at, entry); state['children'].insert(at, record)
        save_json(state_file, state)

    def launch(name):
        directory = instance_directory(cfg, name)
        child_token = secrets.token_hex(24)
        env = dict(os.environ, AURIGA_SHUTDOWN_TOKEN=child_token)
        program = executable('Database' if name == 'database' else 'LoginServer' if name == 'login' else 'GameServer')
        launches[name] = crash_launch(program, directory, fingerprints)
        with instance_file(cfg, name, 'console', logs=True).open('ab') as log:
            process = subprocess.Popen([str(program), '--config', str(ROOT / 'server.json'), '--instance', name],
                cwd=directory, env=env, stdout=log, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        adopt((name, process, directory, child_token),
              dict(name=name, identity=identity(process.pid), token=child_token, directory=str(directory)))
        return process

    def wait_listening(name, process, later=False, world=True):
        """Wait for ports and a PID/token-matched world boot acknowledgement.
        A core started later fails on its own;
        during the stack's start any exit stops everything, as before."""
        deadline = time.monotonic() + 90
        pending = set(instance_endpoints(cfg, name))
        child_token = next(child['token'] for child in state['children'] if child['name'] == name)
        while (pending or (world and not instance_ready(cfg, name, process.pid, child_token))) and time.monotonic() < deadline:
            stop_requested()
            if later and process.poll() is not None:
                entry, _ = forget(name)
                try: record_crash(name, process, entry[2], launches[name], 'starting')
                except Exception as error: print('CRASH_MONITOR_ERROR ' + str(error), file=sys.stderr, flush=True)
                return '%s exited during startup (code %s); see run/crashes and its console.log' % (name, process.poll())
            if detect_exit(skip=(name,) if later else ()):
                raise ChildExited('A server exited during startup; see run/crashes and logs/*.console.log')
            for endpoint in list(pending):
                try:
                    with socket.create_connection(endpoint, timeout=0.2): pending.remove(endpoint)
                except OSError: pass
            time.sleep(0.2)
        if pending:
            return ('Readiness deadline exceeded for %s: nothing listens on %s'
                    % (name, ', '.join('%s:%d' % endpoint for endpoint in sorted(pending))))
        if world and not instance_ready(cfg, name, process.pid, child_token):
            return 'World initialization deadline exceeded for %s; inspect logs/%s.syserr.log' % (name, name)
        print(('BOUND ' if not world and name in cfg['game_servers'] else 'LISTENING ') + name, flush=True)
        return None

    def stop_child(name):
        entry = next(child for child in children if child[0] == name)
        _, process, directory, child_token = entry
        request_child_stop(process, name, child_token)
        stopping.add(name)
        deadline = time.monotonic() + GAME_STOP_TIMEOUT
        while process.poll() is None and time.monotonic() < deadline:
            stop_requested()
            if detect_exit(skip=(name,)): raise ChildExited('A server exited; see run/crashes; shutting down the remaining owned servers')
            time.sleep(0.2)
        if process.poll() is None:
            # The normal monitor will finish this intended stop when it exits.
            return '%s did not stop within %d seconds' % (name, GAME_STOP_TIMEOUT)
        forget(name)
        print('STOPPED ' + name, flush=True)
        return None

    def control_core(action, name):
        running = any(child[0] == name for child in children)
        if action == 'stop':
            return (stop_child(name) or 'stopped') if running else 'not running'
        if running: return 'already running'
        try:
            for host, port in instance_endpoints(cfg, name): free_endpoint(name, host, port)
        except RuntimeError as error: return str(error)
        try:
            prepare_runtime(cfg, [name])
            process = launch(name)
            failure = wait_listening(name, process, later=True)
        except ChildExited:
            raise
        except (OSError, RuntimeError, ValueError) as error:
            failure = '%s could not start: %s: %s' % (name, type(error).__name__, error)
        if failure and any(child[0] == name for child in children):
            cleanup_error = stop_child(name)
            if cleanup_error: failure += '; ' + cleanup_error
        return failure or 'started'

    def serve_control():
        # run/control/<id>.request.json from control_cores(); answered in <id>.result.json.
        if not control.is_dir(): return
        for path in sorted(control.glob('*.request.json')):
            identity_ = path.name[:-len('.request.json')]
            try: request = read_json(path)
            except (OSError, ValueError): request = {}
            path.unlink(missing_ok=True)
            if not re.fullmatch('[a-f0-9]{24}', identity_): continue
            result = dict(id=identity_, ok=False, instances={})
            names = request.get('instances')
            if request.get('token') != token: result['error'] = 'The request does not carry this supervisor\'s token'
            elif request.get('action') not in ('start', 'stop'): result['error'] = 'Unknown core action'
            elif not isinstance(names, list) or not names or any(name not in cfg['game_servers'] for name in names):
                result['error'] = 'Only configured game cores can be started or stopped one by one'
            else:
                for name in names:
                    try: result['instances'][name] = control_core(request['action'], name)
                    except ChildExited: raise
                    except (OSError, RuntimeError, ValueError) as error:
                        result['instances'][name] = '%s: %s' % (type(error).__name__, error)
                result['ok'] = all(outcome in ('started', 'stopped', 'already running', 'not running')
                                   for outcome in result['instances'].values())
            save_json(control / (identity_ + '.result.json'), result)

    try:
        save_json(state_file, state)
        prepare_runtime(cfg, names)
        enable_child_cores()
        starting_games = []
        for name in names:
            stop_requested()
            process = launch(name)
            failure = wait_listening(name, process, world=False)
            if failure: raise RuntimeError(failure)
            if name in cfg['game_servers']: starting_games.append((name, process))
        # All cores initialize their worlds concurrently. Ports alone are not
        # a readiness signal, and waiting per launch would serialize map loading.
        for name, process in starting_games:
            failure = wait_listening(name, process)
            if failure: raise RuntimeError(failure)
        state['phase'] = 'listening'; save_json(state_file, state)
        print('STACK_LISTENING; Ctrl+C or server.ps1 stop requests graceful shutdown', flush=True)
        while True:
            if stop_file.is_file() and stop_file.read_text(encoding='ascii').strip() == token:
                stop_file.unlink(); break
            if detect_exit(): raise RuntimeError('A server exited; see run/crashes; shutting down the remaining owned servers')
            serve_control()
            time.sleep(0.25)
    except (KeyboardInterrupt, StopRequested):
        print('Graceful shutdown requested')
    finally:
        state['phase'] = 'stopping'; save_json(state_file, state)
        for name, process, directory, child_token in reversed(children):
            if name == 'database' and shutdown_errors:
                shutdown_errors.append(name)
                continue # Keep the cache alive while an unresponsive game can still write.
            request_child_stop(process, name, child_token)
            try:
                process.wait(timeout=GAME_STOP_TIMEOUT if name in cfg['game_servers'] else 60)
                print('STOPPED ' + name, flush=True)
            except subprocess.TimeoutExpired:
                shutdown_errors.append(name)
        if not shutdown_errors:
            state_file.unlink(missing_ok=True)
        else:
            print('Shutdown not complete; process identities retained: ' + ', '.join(shutdown_errors), file=sys.stderr)


def control_cores(action, channels=None, instances=None):
    """Start or stop game cores of the running stack one by one ('start' / 'stop')."""
    cfg = config()
    names = []
    for name in instances or []:
        if name not in cfg['game_servers']:
            raise RuntimeError('Not a configured game core: %s (Database and LoginServer belong to the whole stack)' % name)
        if name not in names: names.append(name)
    if channels:
        known = {core['server']['channel'] for core in cfg['game_servers'].values()}
        if set(channels) - known: raise RuntimeError('Unknown selected channel')
        names += [name for name, core in cfg['game_servers'].items() if core['server']['channel'] in channels and name not in names]
    if not names: raise RuntimeError('Select at least one game core (--instance) or channel (--channel)')
    state_file = ROOT / 'run/supervisor.json'
    if not state_file.is_file(): raise RuntimeError('No managed stack is running; start the server first')
    state = read_json(state_file)
    if not owned(state['supervisor']): raise RuntimeError('The supervisor is not running; stop the stack and start it again')
    if state.get('phase') != 'listening': raise RuntimeError('The stack is starting or stopping; try again once it runs')
    if state.get('core_control_version') != CORE_CONTROL_VERSION:
        raise RuntimeError('The running supervisor does not support core control; stop the stack and start it again with the updated manage.py')
    control = ROOT / 'run/control'
    control.mkdir(parents=True, exist_ok=True)
    request_id = secrets.token_hex(12)
    temporary = control / (request_id + '.tmp')
    temporary.write_text(json.dumps(dict(token=state['token'], action=action, instances=names)), encoding='utf-8')
    replace_file(temporary, control / (request_id + '.request.json'))
    result_path = control / (request_id + '.result.json')
    deadline = time.monotonic() + min(570, 150 * len(names) + 30)
    while time.monotonic() < deadline:
        if result_path.is_file():
            result = read_json(result_path)
            result_path.unlink(missing_ok=True)
            for name, outcome in result.get('instances', {}).items(): print('%s: %s' % (name, outcome), flush=True)
            if result.get('error'): raise RuntimeError(result['error'])
            if not result.get('ok'): raise RuntimeError('Not every core could be ' + ('started' if action == 'start' else 'stopped'))
            return
        if not owned(state['supervisor']): raise RuntimeError('The supervisor stopped before it answered; see its start log')
        time.sleep(0.2)
    print('The supervisor is still working on the request; refresh the status later', flush=True)


def supervise(channels, all_channels=False):
    with supervisor_lock():
        supervise_owned(channels, all_channels)


def stop():
    path = ROOT / 'run/supervisor.json'
    if not path.is_file(): print('No managed stack'); return
    state = read_json(path)
    if not owned(state['supervisor']):
        # The supervisor may have crashed. Retained PID+creation-time+image and
        # the per-child token still allow graceful recovery without killing by PID.
        cfg = config()
        for child in reversed(state['children']):
            if not owned(child['identity']): continue
            directory = instance_directory(cfg, child['name'])
            if directory != Path(child['directory']).resolve(): raise RuntimeError('Retained child directory differs from current config')
            request = instance_file(cfg, child['name'], 'stop')
            request.write_text(str(child['identity']['pid']) + ' ' + child['token'], encoding='ascii')
            deadline = time.monotonic() + (GAME_STOP_TIMEOUT if child['name'] in cfg['game_servers'] else 60)
            while owned(child['identity']) and time.monotonic() < deadline: time.sleep(0.2)
            if owned(child['identity']): raise RuntimeError('Owned child did not finish graceful recovery: ' + child['name'])
        path.unlink()
        print('Owned orphaned stack stopped gracefully'); return
    (ROOT / 'run/stop.request').write_text(state['token'], encoding='ascii')
    print('Graceful stop requested from the owning supervisor')


def status():
    config()
    path = ROOT / 'run/supervisor.json'
    if path.is_file():
        state = read_json(path)
        print('Supervisor:', 'running' if owned(state['supervisor']) else 'stale', state['phase'])
        for child in state['children']: print(child['name'] + ': ' + ('running' if owned(child['identity']) else 'stopped'))
    else: print('Server stack: stopped')
    if database_mode() == 'external':
        print('SQL: external service; use database-check to verify the configured connections')
    else:
        path = db_folder() / 'process.json'
        print('Local MariaDB:', 'running' if path.exists() and owned(read_json(path)) else 'stopped/not initialized')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['prepare','check','setup-db','init-db','init-mission-db','import-db','start-db','stop-db','database-check','start','stop','status','reload-quests','quest-status','apply-quests','start-cores','stop-cores','reload-drops','drop-status'])
    parser.add_argument('--channel', type=int, action='append')
    parser.add_argument('--instance', action='append')
    parser.add_argument('--all-channels', action='store_true')
    parser.add_argument('--mariadb-bin')
    parser.add_argument('--sql-admin-options', type=Path, help='MariaDB administrator option file for an external init-mission-db upgrade')
    parser.add_argument('--backup', type=Path)
    args = parser.parse_args()
    try:
        if args.action == 'prepare': prepare_package()
        elif args.action == 'check': file_check()
        elif args.action == 'init-db': init_db(args.mariadb_bin)
        elif args.action == 'init-mission-db': init_mission_db(args.sql_admin_options)
        elif args.action == 'setup-db': setup_database(args.backup, args.mariadb_bin)
        elif args.action == 'import-db':
            if database_mode() == 'external': raise RuntimeError('Local backup import is disabled in external SQL mode')
            if not args.backup: raise RuntimeError('import-db requires --backup <adapted backup directory>')
            load_backup_import().import_backup(SimpleNamespace(**globals()), args.backup)
        elif args.action == 'reload-quests': reload_quests()
        elif args.action == 'apply-quests': apply_quests()
        elif args.action == 'quest-status': print(json.dumps(quest_reload_status(), ensure_ascii=False))
        elif args.action == 'reload-drops': reload_drops()
        elif args.action == 'drop-status': print(json.dumps(drop_reload_status(), ensure_ascii=False))
        elif args.action == 'start-db': start_db()
        elif args.action == 'stop-db': stop_db()
        elif args.action == 'database-check': database_check()
        elif args.action == 'start': supervise(args.channel, args.all_channels)
        elif args.action == 'stop': stop()
        elif args.action in ('start-cores', 'stop-cores'): control_cores(args.action.split('-')[0], args.channel, args.instance)
        else: status()
        return 0
    except (RuntimeError, OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        # SQL values are never included in errors; subprocess SQL diagnostics stay in local files.
        print('SERVER_MANAGER_ERROR:', str(error) if isinstance(error, RuntimeError) else type(error).__name__, file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
