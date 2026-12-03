"""Export reviewed dungeon UI data as UTF-8 JSON; no Lua runtime is used."""
from pathlib import Path
import argparse
import ast
import hashlib
import json
import re
try:
    from .compile_dungeons import Parser, inspect_sources
except ImportError:
    from compile_dungeons import Parser, inspect_sources


def constant(node):
    kind = node[0]
    if kind in ('number', 'string'):
        return node[1]
    if kind == 'table':
        pairs = [(constant(k), constant(v)) for k, v in node[1]]
        if [k for k, v in pairs] == list(range(1, len(pairs) + 1)):
            return [v for k, v in pairs]
        return dict(pairs)
    if kind == 'unary' and node[1] == '-':
        return -constant(node[2])
    if kind == 'binary' and node[1] in ('+', '-', '*', '/'):
        a, b = constant(node[2]), constant(node[3])
        return {'+': lambda: a+b, '-': lambda: a-b, '*': lambda: a*b, '/': lambda: a/b}[node[1]]()
    raise ValueError('Dungeon metadata must be literal data: ' + str(node))


def export(data, sources, programs):
    definitions = inspect_sources(sources)
    library = data / 'quest/libraries/dungeonlib.lua'
    raw = library.read_bytes()
    try:
        text = raw.decode('utf-8-sig')
    except UnicodeDecodeError:
        text = raw.decode('cp1250')
    marker = 'dungeonInfo.table ='
    assert text.count(marker) == 1
    catalog = constant(Parser(text.split(marker, 1)[1]).expr())
    assert isinstance(catalog, list) and len(catalog) > 15
    used_keys = set(re.findall(r'ctx\.Locale\("([^"]+)"\)', programs.read_text(encoding='utf-8')))
    translations = {}
    translate = data / 'translate.lua'
    for raw_line in translate.read_bytes().splitlines():
        match = re.match(rb'\s*gameforge\["([a-z]+)"\]\.([\w.]+)\s*=\s*((?:"(?:\\.|[^"\\])*"|\x27(?:\\.|[^\x27\\])*\x27))\s*;?\s*(?:--.*)?$', raw_line)
        if not match:
            continue
        lang, key = match[1].decode('ascii'), match[2].decode('ascii')
        if key not in used_keys:
            continue
        literal = match[3]
        try:
            decoded = literal.decode('utf-8')
        except UnicodeDecodeError:
            decoded = literal.decode({'ru': 'cp1251', 'gr': 'cp1253', 'tr': 'cp1254'}.get(lang, 'cp1250'))
        translations.setdefault(lang, {})[key] = ast.literal_eval(decoded)
    missing = used_keys - translations.get('hu', {}).keys()
    if missing:
        raise ValueError('Missing Hungarian dungeon texts: ' + ', '.join(sorted(missing)))
    continuation = dict(hu='Tovább', en='Continue', de='Weiter', it='Avanti', ro='Continuă',
                        pl='Dalej', tr='Devam', ru='Продолжить', gr='Συνέχεια', es='Continuar',
                        pt='Continuar', cz='Pokračovat', fr='Continuer', nl='Verder', dk='Fortsæt')
    for language, table in translations.items():
        table['common.next'] = continuation.get(language, 'Continue')
    return {'schema': 1, 'sources': {q['file']: q['sha256'] for q in definitions},
            'catalog': catalog, 'locales': translations,
            'provenance': {'dungeonlib_sha256': hashlib.sha256(raw).hexdigest(),
                           'translate_sha256': hashlib.sha256(translate.read_bytes()).hexdigest()}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--sources', type=Path, default=Path(__file__).resolve().parents[2] / 'Server/Resources/quest/Quest/dungeon')
    parser.add_argument('--programs', type=Path, default=Path(__file__).resolve().parents[2] / 'Server/GameServer/dungeon/native/Programs.generated.cpp')
    args = parser.parse_args()
    result = export(args.data, args.sources, args.programs)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('NATIVE_DUNGEON_DATA_OK maps=' + str(len(result['catalog'])) + ' languages=' + str(len(result['locales'])))


if __name__ == '__main__':
    main()
