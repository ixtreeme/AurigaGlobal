"""Stage reviewed native name keys for the client; no runtime legacy-number lookup."""
import argparse, hashlib, json
from pathlib import Path


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source', type=Path, default=Path('config/server_manager/content_names_hu.json'))
    p.add_argument('--project', type=Path, default=Path('D:/Auriga-Unity6/SRC/AurigaUnity-20261103'))
    a = p.parse_args()
    raw = a.source.read_bytes()
    source = json.loads(raw.decode('utf-8-sig'))
    assert source['version'] == 1 and source['language'] == 'hu'
    entries = []
    for key, value in sorted(source['items'].items()):
        assert key.startswith('item.') and key.endswith('.name') and value.strip()
        entries.append(dict(key=key, text=value, kind=0))
    target = a.project/'Assets/Metin2/Resources/Metin2/Locales/hu_typed_catalog.json'
    target.write_text(json.dumps(dict(entries=entries), ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    print('NATIVE_ITEM_NAMES=STAGED count=%d source_sha256=%s' % (len(entries), hashlib.sha256(raw).hexdigest()))


if __name__ == '__main__': main()
