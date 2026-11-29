"""Export the original Wiki PSD without example categories, items or article text."""
from pathlib import Path
import argparse, hashlib, json, re, shutil, subprocess, uuid
import NexoriaLiveText


def main():
    from psd_tools import PSDImage
    from PIL import Image
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--project', type=Path, default=Path('D:/Auriga-Unity6/SRC/AurigaUnity-20261103'))
    p.add_argument('--design', type=Path, default=Path('D:/Nexoria UI/Wiki'))
    p.add_argument('--cache', type=Path, default=Path('build/nexoria-wiki-export'))
    a = p.parse_args()
    out = a.project/'Assets/Metin2/Resources/Metin2/NexoriaUI'
    manifest = out/'item-windows-source.json'
    original = manifest.read_bytes()
    data = json.loads(original)
    prior = {x['Asset']: x['Sha256'] for w in data['Windows'] for x in w['Assets']}
    sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
    source = a.design/'Nexoria_Wiki.psd'
    geometry = a.design/'scripts/nx_build_wiki.jsx'
    source_hash = sha(source)
    psd = PSDImage.open(source)
    layers, specs, assets = [], [], []
    cache = a.cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)

    def walk(group, path=()):
        for layer in group:
            q = path+(layer.name,)
            layers.append((layer, q))
            if layer.is_group(): walk(layer, q)
    walk(psd)

    def asset(name, keep):
        name = 'nxi_wiki_'+name
        target = out/(name+'.png')
        if target.exists() and sha(target) != prior.get(name):
            raise RuntimeError('Unrecorded artwork edit: '+name)
        specs.append(dict(Asset=name, Path=[], States=[dict(Path=list(q), Visible=bool(keep(l, q))) for l, q in layers]))
        assets.append(dict(Asset=name))
        return name

    def only(path):
        path = tuple(path.split('/'))
        assert sum(q == path for _, q in layers) == 1, path
        return lambda l, q: l.visible and (q[:len(path)] == path or path[:len(q)] == q)

    def base_keep(l, q):
        if not l.visible: return False
        if q[0] == 'Ablakkeret és fejléc': return True
        if q[0] == 'Kategóriák (CategoriesSlot)':
            return len(q) == 1 or q[1] in ('Panel', 'Keresés', 'Keresés — ikon')
        if q[0] == 'Oldal (PageSlot)':
            if len(q) == 1 or q[1] == 'Panel': return True
            if q[1] == 'Fejléckép (Banner)':
                return l.kind != 'type'
        return False

    base = asset('base', base_keep)
    for name, path in [('category', 'Kategóriák (CategoriesSlot)/Kategória — Felszerelés'),
                       ('subcategory', 'Kategóriák (CategoriesSlot)/Kategória — Fegyverek'),
                       ('selected', 'Kategóriák (CategoriesSlot)/Kategória — Kövek')]:
        asset(name, only(path))
    NexoriaLiveText.prepare(layers, specs, assets, asset)
    config = dict(Source=source.as_posix(), Output=cache.as_posix(), Specs=specs, LiveText=NexoriaLiveText.VERSION)
    key = hashlib.sha256((json.dumps(config, sort_keys=True)+source_hash+sha(geometry)).encode()).hexdigest()
    record = cache/'record.json'
    saved = json.loads(record.read_text(encoding='utf-8')) if record.exists() else None
    if saved and saved['CacheKey'] == key and all((cache/(x['Asset']+'.cropped.png')).exists() and sha(cache/(x['Asset']+'.cropped.png')) == x['Sha256'] for x in saved['Window']['Assets']):
        window = saved['Window']
        NexoriaLiveText.refresh(window['Assets'], assets)
    else:
        jsx = cache/'export.jsx'
        jsx.write_text('var NX_EXPORT='+json.dumps(config, ensure_ascii=True)+';\n'+(Path(__file__).parent/'ExportNexoriaSettings.jsx').read_text(encoding='utf-8'), encoding='utf-8')
        subprocess.run(['powershell', '-NoProfile', '-STA', '-ExecutionPolicy', 'Bypass', '-File', str(Path(__file__).parent/'RunPhotoshopExport.ps1'), '-ScriptPath', str(jsx)], check=True)
        for x in assets:
            target = cache/(x['Asset']+'.cropped.png')
            with Image.open(cache/(x['Asset']+'.png')) as im:
                x.update(Bounds=NexoriaLiveText.crop(x, im.convert('RGBA'), target), Sha256=sha(target))
        window = dict(Key='wiki', Width=psd.width, Height=psd.height, Source=source.as_posix(), SourceSha256=source_hash,
                      GeometrySource=geometry.as_posix(), GeometrySha256=sha(geometry), NativePhotoshop=True,
                      Base=base, CloseRect=[1289,81,46,46], Assets=assets, Controls=[])
        record.write_text(json.dumps(dict(CacheKey=key, Window=window), ensure_ascii=False, indent=2), encoding='utf-8')
    assert sha(source) == source_hash
    assert manifest.read_bytes() == original, 'Shared manifest changed during export'
    template = (out/'nx_panel_sub.png.meta').read_text(encoding='utf-8')
    for x in window['Assets']:
        target = out/(x['Asset']+'.png')
        shutil.copy2(cache/(x['Asset']+'.cropped.png'), target)
        meta = target.with_suffix('.png.meta')
        if not meta.exists():
            meta.write_text(re.sub(r'guid: [a-f0-9]+', 'guid: '+uuid.uuid4().hex, template, count=1), encoding='utf-8')
    data['Windows'] = [w for w in data['Windows'] if w['Key'] != 'wiki']+[window]
    manifest.write_text(json.dumps(data, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    print('NEXORIA_WIKI=EXPORTED assets='+str(len(assets)), flush=True)


if __name__ == '__main__': main()
