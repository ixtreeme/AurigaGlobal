"""SQL definition ingestion accepts data literals and never executes SQL."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'SRC/Tools/ItemCatalogBuilder'))
from read_legacy_sql import values, read_dump, TABLES
from legacy_equipment_rules import bonus_tiers
from update_legacy_definitions import validate_changed_policy
from legacy_item_migration import PROTO_FIELDS, NAME_FIELDS


class SqlDefinitions(unittest.TestCase):
    def test_mixed_percentage_tiers_use_one_exact_unit(self):
        self.assertEqual(bonus_tiers(15,[1,'1.667',2]),[
            dict(bonus_id='154',value_scaled='1000'),dict(bonus_id='154',value_scaled='1667'),dict(bonus_id='154',value_scaled='2000')])

    def test_mixed_speed_tiers_and_excess_precision(self):
        self.assertEqual([e['value_scaled'] for e in bonus_tiers(7,[27,'27.2',28])],['27000','27200','28000'])
        with self.assertRaises(ValueError):bonus_tiers(7,[27,'27.2001'])

    def test_changed_flight_flag_is_a_reviewed_gameplay_field(self):
        before={k:'' if k in NAME_FIELDS else 0 for k in PROTO_FIELDS}
        before.update(vnum=630069,type=28,subtype=2)
        after=dict(before,value5=1)
        validate_changed_policy(after,before)
        after['value1']=31000
        with self.assertRaisesRegex(ValueError,'value1'):validate_changed_policy(after,before)

    def test_unhandled_policy_changes_fail_closed(self):
        before={k:'' if k in NAME_FIELDS else 0 for k in PROTO_FIELDS}
        after=dict(before,antiflag=4)
        with self.assertRaisesRegex(ValueError,'antiflag'):validate_changed_policy(after,before)

    def test_exact_numbers_quotes_and_multiple_rows(self):
        self.assertEqual(values("(7,1.667,27.200,99999999999999999999,NULL,'a; b, c'),(8,-0.001,1e3,0,NULL,'it''s \\\'ok\\\'')"),
                         [[7,'1.667','27.200',99999999999999999999,None,'a; b, c'],
                          [8,'-0.001',1000,0,None,"it's 'ok'"]])

    def test_malformed_and_expression_values_are_rejected(self):
        for text in ("(1,LOAD_FILE('/secret'))", '(1); DROP TABLE t', '(1,2', "('unterminated)", '(1,,2)'):
            with self.subTest(text=text), self.assertRaises(ValueError): values(text)

    def dump(self, extra=''):
        parts = ['/* source note */ SET NAMES utf8mb4; SET FOREIGN_KEY_CHECKS=0;']
        for table in sorted(TABLES):
            key = 'vnum' if table in ('item_proto','item_extra_proto') else 'id' if table == 'refine_proto' else 'apply'
            parts += [f'DROP TABLE IF EXISTS `{table}`;',
                      f'CREATE TABLE `{table}` (\n `{key}` int NOT NULL,\n `text` varchar(255)\n) ENGINE=InnoDB;',
                      f"INSERT INTO `{table}` VALUES (1,'hello; world');"]
        return '\n'.join(parts)+extra

    def read(self, text):
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/'items.sql';path.write_text(text,encoding='utf-8')
            return read_dump(path)

    def test_six_definition_tables_include_digit_suffix(self):
        tables, schemas = self.read(self.dump())
        self.assertEqual(set(tables),TABLES)
        self.assertEqual(tables['item_attr_rare_8'][0]['text'],'hello; world')

    def test_duplicate_source_identity_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'duplicate source identity'):
            self.read(self.dump()+"INSERT INTO `item_proto` VALUES(1,'duplicate');")

    def test_executable_and_unexpected_schema_statements_are_rejected(self):
        for extra in ("CALL change_players();", "DELETE FROM player.player;", "CREATE TABLE `account` (`id` int);", "USE player;"):
            with self.subTest(extra=extra), self.assertRaises(ValueError): self.read(self.dump()+extra)


if __name__ == '__main__':
    unittest.main()
