"""Evidence-backed family detection without icon/name-only deduplication."""
from pathlib import Path
import copy
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'SRC/Tools/ItemCatalogBuilder'))
from audit_refinement_families import audit, label, localized_state
from repair_refinement_levels import candidate, REFERENCE_COLUMNS
from reviewed_refinement_levels import reviewed_level
from legacy_item_migration import MigrationError, value_hash


class RefinementFamilyAuditTests(unittest.TestCase):
    def row(self, identity, level, target=0, name='Fülbevaló', **changes):
        row = dict(vnum=identity, type=2, subtype=6, refined_vnum=target,
                   name='stale+9', locale_name_hu=name+'+'+str(level),
                   locale_name_en=name+'+'+str(level), antiflag=0)
        row.update({f'apply{kind}{i}': 0 for i in range(5) for kind in ('type', 'value')})
        row.update(changes)
        return row

    def fixture(self, rows, native_levels=None):
        native_levels = native_levels or [0]*len(rows)
        catalog = dict(hash='pinned', columns=dict(
            item_base=['category_id', 'local_id', 'content_code', 'refinement_profile_id'],
            refinement_level=['profile_id', 'level']), tables=dict(
                item_base=[['3', str(i+1), 'issued.'+str(i+1), str(i+1)] for i in range(len(rows))],
                refinement_level=[[str(i+1), str(level)] for i, level in enumerate(native_levels)]))
        mapping = [dict(source_id=r['vnum'], target=dict(category_id=3, local_id=i+1),
                        content_code='issued.'+str(i+1), refinement_level=native_levels[i])
                   for i, r in enumerate(rows)]
        return audit(rows, catalog, dict(mapping=mapping))

    def test_distinct_bonuses_and_keys_remain_in_review_plan(self):
        rows = [self.row(900, 0, 71, applytype0=1, applyvalue0=100),
                self.row(71, 1, applytype0=1, applyvalue0=200)]
        before = copy.deepcopy(rows)
        result = self.fixture(rows)
        self.assertEqual(rows, before)
        self.assertEqual(result['summary']['wrong_native_levels'], 1)
        self.assertEqual(result['families'][0]['source_ids'], [900, 71])
        self.assertEqual(result['families'][0]['suggested_levels'], [0, 1])
        self.assertEqual(result['families'][0]['members'][1]['source_bonuses'][0]['value'], 200)
        self.assertFalse(result['applied'])

    def test_names_without_explicit_edges_never_merge(self):
        self.assertEqual(self.fixture([self.row(1, 0), self.row(2, 1)])['families'], [])

    def test_transformation_and_real_variant_remain_separate(self):
        self.assertEqual(self.fixture([self.row(1, 0, 2), self.row(2, 0, name='Royal')])['families'], [])

    def test_changed_policy_is_reported_instead_of_merged(self):
        result = self.fixture([self.row(1, 0, 2), self.row(2, 1, antiflag=4)])
        self.assertEqual(result['families'], [])
        self.assertEqual(result['rejected_edges']['different_item_policy'], 1)

    def test_x10_and_plus10_agree_but_conflicting_languages_do_not(self):
        row = self.row(1, 10, locale_name_en='Fülbevaló x10')
        self.assertEqual(localized_state(row)[0], 10)
        row['locale_name_en'] = 'Fülbevaló+9'
        self.assertIsNone(localized_state(row)[0])
        self.assertIsNone(label('Fülbevaló+256'))

    def test_missing_zero_never_becomes_a_complete_family(self):
        result = self.fixture([self.row(1, 10, 2), self.row(2, 11)])
        self.assertFalse(result['families'][0]['complete_source_family'])

    def test_branched_predecessors_are_not_collapsed(self):
        result = self.fixture([self.row(1, 0, 3), self.row(2, 0, 3), self.row(3, 1)])
        self.assertEqual(result['families'], [])


class RefinementCorrectionTests(unittest.TestCase):
    def fixture(self):
        columns = {t: list(dict.fromkeys(c for ref in refs for c in ref))
                   for t, refs in REFERENCE_COLUMNS.items()}
        columns.update(item_base=['category_id','local_id','refinement_profile_id','base_bonus_profile_id'],
                       refinement_profile=['profile_id','code','profile_kind','max_level'],
                       refinement_level=['profile_id','level','physical_attack_gain_raw','extra_bonus_profile_id'])
        columns['refinement_recipe'] += ['failure_kind','failure_level']
        tables = {t: [] for t in columns}
        tables.update(item_base=[['3','60','7','99']],
                      refinement_profile=[['7','old.profile','1','0']],
                      refinement_level=[['7','0','0','81']],
                      item_definition_rules=[['3','60','0']],
                      refinement_recipe=[['3','60','0','3','61','0','2',None]])
        catalog = dict(hash='before', columns=columns, tables=tables)
        plan = dict(catalog_hash='before', native_state_conflicts=[], families=[],
                    wrong_level_states=[dict(native_key=[3,60], native_level=0,
                                             suggested_level=1, labels={'hu':('ear',1),'en':('ear',1)})])
        return catalog, plan

    def test_repair_preserves_keys_bonuses_old_profiles_and_recipe_target(self):
        catalog, plan = self.fixture()
        before = copy.deepcopy(catalog)
        result = candidate(catalog, plan)
        self.assertEqual(catalog, before)
        tables = result['packet']['tables']
        self.assertEqual(tables['item_base'], [['3','60','8','99']])
        self.assertEqual(tables['refinement_level'], [['7','0','0','81'],['8','1','0','81']])
        self.assertEqual(tables['refinement_profile'][1][2:], ['10','1'])
        self.assertEqual(tables['refinement_recipe'], [['3','60','1','3','61','0','2',None]])
        self.assertEqual(result['repairs'][0]['new_level'], 1)

    def test_changed_catalog_and_ambiguous_source_cannot_be_repaired(self):
        catalog, plan = self.fixture()
        plan['catalog_hash'] = 'stale'
        with self.assertRaises(ValueError): candidate(catalog, plan)
        plan['catalog_hash'] = 'before'; plan['native_state_conflicts'] = [1]
        with self.assertRaises(ValueError): candidate(catalog, plan)

    def test_curve_cannot_be_replaced_by_a_singleton(self):
        catalog, plan = self.fixture()
        catalog['tables']['refinement_level'].append(['7','1','0','81'])
        with self.assertRaises(ValueError): candidate(catalog, plan)

    def test_source_review_requires_exact_source_bytes_and_preserves_zero(self):
        row = dict(vnum=77, name='bad+9')
        review = {77:dict(source_row_sha256=value_hash(row), level=0)}
        with patch('reviewed_refinement_levels.records', return_value=review):
            self.assertEqual(reviewed_level(row), 0)
            with self.assertRaises(MigrationError): reviewed_level(dict(row, name='changed+9'))


if __name__ == '__main__':
    unittest.main()
