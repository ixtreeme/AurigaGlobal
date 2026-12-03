"""Offline translator, source identity and fresh-package native installation checks."""
from pathlib import Path
import hashlib
import json
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'SRC/Tools'))
from DungeonMigration.compile_dungeons import Parser, Emitter, emit_native, inspect_sources
from server_package.native_dungeons import install_native_dungeons
from server_package.legacy import PackageError
SOURCES = ROOT / 'SRC/Server/Resources/quest/Quest/dungeon'
PROGRAMS = ROOT / 'SRC/Server/GameServer/dungeon/native/Programs.generated.cpp'

class Migration(unittest.TestCase):
    def test_complete_reproducible_native_source(self):
        definitions = inspect_sources(SOURCES)
        self.assertEqual(len(definitions), 15)
        self.assertEqual(sum(len(q['handlers']) for q in definitions), 201)
        config = json.loads((ROOT / 'config/native_dungeons.json').read_text(encoding='utf-8'))
        self.assertEqual(config['sources'], {q['file']:q['sha256'] for q in definitions})
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / 'Programs.generated.cpp'
            emit_native(definitions, output)
            self.assertEqual(output.read_bytes(), PROGRAMS.read_bytes())

    def test_unknown_operations_rejected(self):
        q = Parser('quest unknown begin state start begin when login begin pc.unknown_dungeon_api() end end end').quest()
        with self.assertRaisesRegex(ValueError, 'No reviewed native operation'):
            Emitter(q).generate()
        with self.assertRaises(ValueError):
            Parser('quest unknown begin state start begin when login begin while true do end end end end').quest()

    def test_reviewed_sources_cannot_be_silently_omitted(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaisesRegex(ValueError, '15 reviewed'):
                inspect_sources(Path(folder))

    def fixture(self, folder):
        data = Path(folder); quest = data / 'quest'; (quest / 'libraries').mkdir(parents=True)
        config = json.loads((ROOT / 'config/native_dungeons.json').read_text(encoding='utf-8'))
        # The exporter parses literal data rather than executing Lua.
        (quest / 'libraries/dungeonlib.lua').write_text('dungeonInfo.table = {' + ','.join('{map_index='+str(i)+'}' for i in range(1,20)) + '}\n', encoding='utf-8')
        (data / 'translate.lua').write_text('\n'.join('gameforge["hu"].'+key+' = '+json.dumps(value,ensure_ascii=False) for key,value in config['locales']['hu'].items())+'\n', encoding='utf-8')
        (quest / 'Quest/dungeon').mkdir(parents=True)
        paths = []
        for source in SOURCES.glob('*.lua'):
            target = quest / 'Quest/dungeon' / source.name
            target.write_bytes(source.read_bytes()); paths.append(target.relative_to(quest).as_posix())
        (quest / 'quest_list').write_text('\n'.join(paths)+'\n', encoding='utf-8')
        return data

    def test_package_activates_all_fifteen_with_utf8_locales(self):
        with tempfile.TemporaryDirectory() as folder:
            data = self.fixture(folder)
            report = install_native_dungeons(data)
            self.assertEqual(len(report['active_native_sources']),15)
            doc = json.loads((data / 'native_dungeons.json').read_text(encoding='utf-8'))
            self.assertIn('Tovább',doc['locales']['hu']['common.next'])
            self.assertEqual(len(doc['sources']),15)

    def test_custom_source_preserved_and_package_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            data = self.fixture(folder)
            target = data / 'quest/Quest/dungeon/slime_dungeon.lua'
            changed = target.read_bytes()+b'\n-- custom encounter\n';target.write_bytes(changed)
            with self.assertRaisesRegex(PackageError,'Custom dungeon'):
                install_native_dungeons(data)
            self.assertEqual(target.read_bytes(),changed)
            self.assertFalse((data / 'native_dungeons.json').exists())

    def test_unconverted_dungeon_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            data = self.fixture(folder);listing=data / 'quest/quest_list'
            listing.write_text(listing.read_text(encoding='utf-8')+'Quest/dungeon/custom.lua\n',encoding='utf-8')
            with self.assertRaisesRegex(PackageError,'no reviewed C\\+\\+ controller'):
                install_native_dungeons(data)

if __name__ == '__main__':
    unittest.main(verbosity=2)
