"""Install/update the standalone manager beside an owned server package."""
import argparse
import datetime
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import secrets

if __package__:
    from .package_layout import REPO, digest, document_payloads, manager_members, relative, write_json
else:
    from package_layout import REPO, digest, document_payloads, manager_members, relative, write_json


def load(path):
    value = json.loads(path.read_text(encoding='utf-8-sig'))
    if value.get('version') != 1 or not isinstance(value.get('files'), dict):
        raise ValueError('Invalid release manifest: ' + str(path))
    return value


def members(root):
    for path in sorted(root.rglob('*')):
        rel = path.relative_to(root)
        if rel.parts[0] in ('run', 'logs') or '__pycache__' in rel.parts or path.name in ('package-manifest.json', 'server-files-ready.json', '.storage.lock'):
            continue
        if path.is_file(): yield rel.as_posix(), path


def paths(root, manager_dir=None, docs_dir=None):
    root = root.resolve()
    manager = (manager_dir or root.parent / 'manager').absolute()
    docs = (docs_dir or root.parent / 'MD files').absolute()
    for path in (manager, docs):
        if path.resolve() != path or not path.is_relative_to(root.parent) or path == root.parent or path.is_relative_to(root):
            raise ValueError('Manager and documentation must be unlinked sibling directories of the server')
    if manager == docs or manager.is_relative_to(docs) or docs.is_relative_to(manager):
        raise ValueError('Manager and documentation directories must be separate')
    return root, manager, docs, root.parent / 'Szerverkezelo.cmd'


def launcher_bytes(root, manager, launcher):
    server = relative(root, launcher.parent).replace('/', '\\')
    executable = relative(manager / 'AurigaServerManager.exe', launcher.parent).replace('/', '\\')
    if any(c in server + executable for c in '%!\r\n"'):
        raise ValueError('Unsupported launcher path characters')
    return ('@echo off\r\nstart "" "%~dp0' + executable + '" --package "%~dp0' + server + '"\r\n').encode('utf-8')


def deploy(root, bundle, *, manager_dir=None, docs_dir=None, backup_dir=None, updating=False):
    root, manager, docs, launcher = paths(root, manager_dir, docs_dir)
    bundle = bundle.resolve()
    if not (root / '.auriga-package.json').is_file() or not (root / 'server.json').is_file():
        raise ValueError('An owned server package is required')
    if not (bundle / 'AurigaServerManager.exe').is_file():
        raise ValueError('Missing built manager executable')
    if bundle == manager or bundle.is_relative_to(manager) or manager.is_relative_to(bundle):
        raise ValueError('The incoming build must be separate from the installed manager')
    server_manifest = load(root / 'package-manifest.json')
    own_manifest = manager / 'manager-manifest.json'
    legacy = {name.removeprefix('manager/'): value for name, value in server_manifest['files'].items() if name.startswith('manager/')}
    adopted = not own_manifest.exists() and bool(legacy)
    existing = dict(manager_members(manager)) if manager.is_dir() else {}
    if own_manifest.exists():
        if not updating: raise FileExistsError('Manager already installed; use --update')
        owned = load(own_manifest)
        if (manager / owned.get('server_package', '')).resolve() != root:
            raise ValueError('This manager belongs to a different server package')
        expected = owned['files']
        if set(existing) != set(expected): raise ValueError('Installed manager inventory changed')
    elif existing:
        if not updating or not adopted or set(existing) != set(legacy):
            raise ValueError('Existing manager files cannot be adopted without the original server manifest')
        expected = legacy
    else:
        if updating: raise ValueError('No installed manager to update')
        expected = {}
    for name, value in expected.items():
        if digest(existing[name]) != value: raise ValueError('Manager file edited outside the release: ' + name)

    if (docs / 'documentation-manifest.json').is_file():
        document_manifest = load(docs / 'documentation-manifest.json')
        if (docs / document_manifest.get('server_package', '')).resolve() != root:
            raise ValueError('Documentation belongs to another server package')
        old_docs = document_manifest['files']
    else:
        old_docs = {}
    for name, value in old_docs.items():
        if not (docs / name).is_file() or digest(docs / name) != value:
            raise ValueError('Documentation edited outside the release: ' + name)
    rendered = document_payloads(root, docs)
    for name in rendered:
        path = docs / name
        if path.exists() and name not in old_docs:
            previous = server_manifest['files'].get(name)
            if previous is None or digest(path) != previous:
                raise ValueError('Unowned documentation would be overwritten: ' + name)
    if launcher.exists():
        previous = load(own_manifest).get('launcher_sha256') if own_manifest.exists() else server_manifest['files'].get('Szerverkezelo.cmd')
        if not previous or digest(launcher) != previous:
            raise ValueError('Launcher edited outside the release')

    remaining = {}
    for name, value in server_manifest['files'].items():
        if name.startswith('manager/') or name == 'Szerverkezelo.cmd' or name.lower().endswith('.md'):
            if (root / name).exists():
                raise ValueError('Move the manager/Markdown/launcher out of the server first: ' + name)
            continue
        path = root / name
        if not path.is_file(): raise ValueError('Missing server package file: ' + name)
        if adopted and digest(path) != value:
            raise ValueError('Server file changed before layout adoption: ' + name)
        remaining[name] = value

    incoming = {manager / name: path.read_bytes() for name, path in manager_members(bundle)}
    incoming.update({docs / name: data for name, data in rendered.items()})
    incoming[launcher] = launcher_bytes(root, manager, launcher)
    suffix = '.exe' if os.name == 'nt' else ''
    helper = root / 'bin' / ('CatalogEditorTool' + suffix)
    if not helper.is_file():
        tools = bundle / '_internal/validators'
        original = tools / helper.name
        if not original.is_file(): raise ValueError('Missing native drop helper: ' + helper.name)
        for dll in tools.glob('*.dll'):
            if dll.name == 'ServerPackageCheck.exe': continue
            target = root / 'bin' / dll.name
            if target.is_file() and digest(target) != digest(dll):
                raise ValueError('Conflicting server helper library: ' + dll.name)
            if not target.is_file(): incoming[target] = dll.read_bytes()
        incoming[helper] = original.read_bytes()
    if adopted and "manager/_internal/validators" in (root / 'drop_reload.py').read_text(encoding='utf-8'):
        incoming[root / 'drop_reload.py'] = (REPO / 'SRC/Tools/server_package/drop_reload.py').read_bytes()
    changed = {path: data for path, data in incoming.items() if not path.is_file() or path.read_bytes() != data}
    for path in changed:
        if path.exists() and path.suffix.lower() in ('.exe', '.dll', '.pyd'):
            with path.open('r+b'): pass  # A running GUI is never terminated by the updater.
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S-') + secrets.token_hex(4)
    backup = (backup_dir or Path(tempfile.gettempdir()) / 'auriga-manager-updates') / stamp
    if backup.resolve().is_relative_to(root.parent): raise ValueError('Update backups must be outside the deployment directory')
    backup.mkdir(parents=True)
    metadata = [root / 'package-manifest.json', own_manifest, docs / 'documentation-manifest.json']
    before = {path: path.read_bytes() if path.is_file() else None for path in [*changed, *metadata]}
    for index, (path, data) in enumerate(before.items()):
        if data is not None: (backup / ('%04d.bin' % index)).write_bytes(data)
    write_json(backup / 'inventory.json', dict(files=[str(path) for path in before]))
    try:
        for path, data in changed.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            temporary = path.with_name(path.name + '.update-' + secrets.token_hex(4))
            try:
                temporary.write_bytes(data); os.replace(temporary, path)
            finally: temporary.unlink(missing_ok=True)
        for path in incoming:
            if path.is_relative_to(root): remaining[path.relative_to(root).as_posix()] = digest(path)
        write_json(root / 'package-manifest.json', dict(server_manifest, files=remaining))
        write_json(own_manifest, dict(version=1, server_package=relative(root, manager), documentation=relative(docs, manager),
                   launcher=relative(launcher, manager), launcher_sha256=digest(launcher),
                   files={name: digest(path) for name, path in manager_members(manager)}))
        write_json(docs / 'documentation-manifest.json', dict(version=1, server_package=relative(root, docs), files={name: digest(docs / name) for name in rendered}))
    except BaseException:
        for path, data in reversed(list(before.items())):
            if data is None: path.unlink(missing_ok=True)
            else: path.write_bytes(data)
        raise
    result = dict(manager=str(manager), docs=str(docs), server=str(root), changed_files=len(changed),
                  adopted_layout=adopted, server_files=len(remaining), manager_files=len(dict(manager_members(manager))),
                  documentation_files=len(rendered), backup=str(backup))
    print(json.dumps(result, ensure_ascii=True))
    return result


def install(root, bundle, **kwargs):
    return deploy(root, bundle, **kwargs)


def update(root, bundle, **kwargs):
    return deploy(root, bundle, updating=True, **kwargs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', required=True, type=Path)
    parser.add_argument('--bundle', required=True, type=Path)
    parser.add_argument('--manager-dir', type=Path)
    parser.add_argument('--docs-dir', type=Path)
    parser.add_argument('--backup-dir', type=Path)
    parser.add_argument('--update', action='store_true')
    args = parser.parse_args()
    try:
        (update if args.update else install)(args.package, args.bundle, manager_dir=args.manager_dir,
                                           docs_dir=args.docs_dir, backup_dir=args.backup_dir)
    except (OSError, ValueError, KeyError) as error:
        print('INSTALL_FAILED:', error, file=sys.stderr); return 1
    return 0


if __name__ == '__main__': raise SystemExit(main())
