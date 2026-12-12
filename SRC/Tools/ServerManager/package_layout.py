"""Shared release layout and documentation rendering for packaging tools."""
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
from urllib.parse import quote, unquote, urlsplit

REPO = Path(__file__).resolve().parents[3]
DOCUMENTS = {
    'README.md': 'server_package_readme.md',
    'server_manager.md': 'server_manager.md',
    'server_configuration.md': 'server_configuration.md',
    'server2_package.md': 'server2_package.md',
    'lua55_quest_migration.md': 'lua55_quest_migration.md',
    'local_installed_database.md': 'local_installed_database.md',
    'deployment_layout.md': 'deployment_layout.md',
}
LINK = re.compile(r'(!?)\[([^\]]*)\]\(([^\s)]+)\)')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def relative(path, base):
    try:
        return Path(os.path.relpath(path, base)).as_posix()
    except ValueError:
        # Source documentation can be on another Windows drive. Runtime
        # components are constrained to the same deployment parent.
        return Path(path).absolute().as_posix()


def write_json(path, value):
    temporary = path.with_name(path.name + '.new-' + secrets.token_hex(4))
    try:
        temporary.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def manager_members(folder):
    for path in sorted(folder.rglob('*')):
        if path.is_file() and path.name != 'manager-manifest.json' and '__pycache__' not in path.parts:
            if path.resolve() != path or path.is_symlink():
                raise ValueError('Linked manager file: ' + str(path))
            yield path.relative_to(folder).as_posix(), path


def document_payloads(root, folder, repo=REPO):
    root, folder, repo = root.resolve(), folder.resolve(), repo.resolve()
    destinations = {(repo / 'docs' / source).resolve(): folder / target for target, source in DOCUMENTS.items()}
    output = {}
    for target, source in DOCUMENTS.items():
        original = repo / 'docs' / source
        text = original.read_text(encoding='utf-8-sig')
        def link(match):
            image, label, href = match.groups()
            parts = urlsplit(href)
            if parts.scheme or parts.netloc or not parts.path:
                return match.group(0)
            source_path = (original.parent / unquote(parts.path)).resolve()
            if source_path in destinations:
                destination = destinations[source_path]
            elif source_path.is_relative_to(repo / 'config') and (root / source_path.relative_to(repo)).is_file():
                destination = root / source_path.relative_to(repo)
            elif source_path.is_relative_to(repo / 'docs/schemas') and (root / 'schemas' / source_path.name).is_file():
                destination = root / 'schemas' / source_path.name
            elif source_path.exists():
                destination = source_path
            else:
                # Historical reports removed from the source release remain text,
                # rather than hyperlinks claiming an artifact is still present.
                return label + (' (az előnézet nem része a kiadásnak)' if image else ' (`' + href + '`, történeti hivatkozás)')
            url = quote(relative(destination, folder), safe='/.:')
            if parts.fragment: url += '#' + parts.fragment
            return image + '[' + label + '](' + url + ')'
        text = LINK.sub(link, text)
        text = text.replace('{{SERVER_DIRECTORY}}', relative(root, folder)).replace('{{SOURCE_DIRECTORY}}', relative(repo, folder))
        output[target] = text.encode('utf-8')
    return output


def write_documents(root, folder, repo=REPO):
    manifest = folder / 'documentation-manifest.json'
    if manifest.is_file():
        existing = json.loads(manifest.read_text(encoding='utf-8'))
        if (folder / existing.get('server_package', '')).resolve() != root.resolve():
            raise ValueError('Documentation belongs to another server package')
        if any(not (folder / name).is_file() or digest(folder / name) != value for name, value in existing['files'].items()):
            raise ValueError('Documentation was edited outside the release')
    elif any((folder / name).exists() for name in DOCUMENTS):
        raise ValueError('Unowned documentation already exists')
    folder.mkdir(parents=True, exist_ok=True)
    for name, content in document_payloads(root, folder, repo).items():
        (folder / name).write_bytes(content)
    write_json(folder / 'documentation-manifest.json', dict(version=1, server_package=relative(root.resolve(), folder.resolve()), files={
        name: digest(folder / name) for name in DOCUMENTS}))
