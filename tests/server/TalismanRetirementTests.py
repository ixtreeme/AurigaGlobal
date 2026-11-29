"""Retirement preserves issued identities and refuses live dependencies."""
import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'SRC/Tools/ItemCatalogBuilder'))
from retire_unreachable_talismans import apply_policy, validate_source


def fixture():
    data = {
        'item_base': (['category_id','local_id','content_code','refinement_profile_id','retired'], [
            ['2','100','catalog.foo_0','1','0'], ['2','101','catalog.foo_2','2','0'],
            ['2','102','catalog.foo_3','3','0'], ['2','200','catalog.bar_0','4','0']]),
        'item_armor': (['category_id','local_id','equip_slot'], [['2',str(n),'21'] for n in [100,101,102,200]]),
        'refinement_level': (['profile_id','level'], [['1','0'],['1','1'],['2','2'],['3','3'],['4','0'],['4','1']]),
        'item_definition_rules': (['category_id','local_id','refinement_level','available','allow_acquire'],
                                  [['2',str(k),str(l),'1','1'] for k,l in [(100,0),(100,1),(101,2),(102,3),(200,0),(200,1)]]),
        'refinement_recipe': (['recipe_id','source_category_id','source_local_id','source_level','target_category_id','target_local_id','target_level'],
                              [['1','2','100','0','2','100','1'],['2','2','101','2','2','102','3']]),
        'refinement_ingredient': (['recipe_id','category_id','local_id','refinement_level'], [['1','5','1','0'],['2','5','2','0']]),
        'loot_entry': (['item_category_id','item_local_id','refinement_level'], []),
        'bonus_profile_entry': (['profile_id','bonus_id','value_scaled'], [['1','154','1667']]),
    }
    packet = dict(hash='before', columns={k:v[0] for k,v in data.items()}, tables={k:v[1] for k,v in data.items()}, sequences={'2':'201'})
    policy = dict(format_version=1, families=[
        dict(source_root=1,native_root=[2,100],content_code='catalog.foo_0',maximum_available_level=1),
        dict(source_root=10,native_root=[2,200],content_code='catalog.bar_0',maximum_available_level=0)], states=[
        dict(native_key=[2,101],level=2,content_code='catalog.foo_2'),
        dict(native_key=[2,102],level=3,content_code='catalog.foo_3'),
        dict(native_key=[2,200],level=1,content_code='catalog.bar_0')])
    source = dict(item_proto=[dict(vnum=n,locale_name_hu='Talizmán+'+str(level),type=2,subtype=7,refined_vnum=target,refine_set=recipe)
                              for n,level,target,recipe in [(1,0,2,1),(2,1,0,0),(10,0,11,2),(11,1,0,0)]],refine_proto=[dict(id=1)])
    return packet, policy, source


class Retirement(unittest.TestCase):
    def test_preserves_keys_counters_stats_and_source_packet(self):
        packet, policy, source = fixture(); before = copy.deepcopy(packet)
        candidate, audit = apply_policy(packet, policy, source)
        self.assertEqual(packet, before)
        self.assertEqual([r[:4] for r in candidate['tables']['item_base']], [r[:4] for r in packet['tables']['item_base']])
        for table in ['refinement_level','bonus_profile_entry']:
            self.assertEqual(candidate['tables'][table], packet['tables'][table])
        self.assertEqual(candidate['sequences'], packet['sequences'])
        self.assertEqual((audit['retired_keys'],audit['unavailable_states']), (2,3))

    def test_only_unavailable_state_of_retained_root_is_disabled(self):
        packet, policy, _ = fixture(); candidate, _ = apply_policy(packet, policy)
        root = next(r for r in candidate['tables']['item_base'] if r[1]=='200')
        self.assertEqual(root[-1], '0')
        states = [r for r in candidate['tables']['item_definition_rules'] if r[1]=='200']
        self.assertEqual([r[-2:] for r in states], [['1','1'],['0','0']])

    def test_removes_only_retired_recipes_and_their_material_rows(self):
        packet, policy, _ = fixture(); candidate, audit = apply_policy(packet, policy)
        self.assertEqual([r[0] for r in candidate['tables']['refinement_recipe']], ['1'])
        self.assertEqual(candidate['tables']['refinement_ingredient'], [['1','5','1','0']])
        self.assertEqual((audit['removed_recipes'], audit['removed_ingredients']), (1,1))

    def test_refuses_loot_and_retained_recipe_dependencies(self):
        for table,row in [('loot_entry',['2','101','2']),('refinement_ingredient',['1','2','101','2'])]:
            packet, policy, _ = fixture(); packet['tables'][table].append(row)
            with self.assertRaisesRegex(ValueError, 'external_reference'):
                apply_policy(packet, policy)

    def test_refuses_identity_or_armor_slot_changes(self):
        for table,column,value in [('item_base',2,'changed.identity'),('item_armor',2,'1')]:
            packet, policy, _ = fixture(); packet['tables'][table][1][column]=value
            with self.assertRaisesRegex(ValueError, 'identity_changed'):
                apply_policy(packet, policy)

    def test_requires_review_when_missing_recipe_becomes_available(self):
        _, policy, source = fixture(); validate_source(source, policy)
        source['refine_proto'].append(dict(id=2))
        with self.assertRaisesRegex(ValueError, 'limit_changed_requires_review'):
            validate_source(source, policy)

    def test_idempotent_and_reapplies_after_reimport(self):
        packet, policy, _ = fixture(); candidate, _ = apply_policy(packet, policy)
        repeated, _ = apply_policy(candidate, policy)
        self.assertEqual(candidate['tables'], repeated['tables'])
        candidate['tables']['item_base'][1][-1]='0'
        candidate['tables']['item_definition_rules'][2][-2:]=['1','1']
        repaired, _ = apply_policy(candidate, policy)
        self.assertEqual(repaired['tables'], repeated['tables'])

    def test_requires_review_when_a_retired_profile_gains_other_levels(self):
        packet, policy, _ = fixture(); packet['tables']['refinement_level'].append(['2','1'])
        with self.assertRaisesRegex(ValueError, 'profile_changed'):
            apply_policy(packet, policy)


if __name__ == '__main__':
    unittest.main()
