"""Offline, reviewed talisman retirement. Durable native keys are never erased."""
from __future__ import annotations

import argparse
import copy
import json
from pathlib import Path
import re

POLICY = Path(__file__).resolve().parents[3] / 'config/item_combat/talisman_retirement.json'


def validate_source(source, policy):
    rows = {r['vnum']: r for r in source['item_proto']}
    recipes = {r['id'] for r in source['refine_proto']}
    for family in policy['families']:
        row = rows[family['source_root']]
        level = 0
        seen = set()
        while True:
            match = re.search(r'\+(\d+)\s*$', row['locale_name_hu'])
            if not match or int(match[1]) != level or (row['type'], row['subtype']) != (2, 7) or row['vnum'] in seen:
                raise ValueError('talisman_source_chain_requires_review')
            seen.add(row['vnum'])
            if not row['refined_vnum'] or row['refine_set'] not in recipes:
                break
            row = rows[row['refined_vnum']]
            level += 1
        if level != family['maximum_available_level']:
            raise ValueError('talisman_limit_changed_requires_review:' + str(family['source_root']))


def apply_policy(packet, policy=None, source=None):
    policy = policy or json.loads(POLICY.read_text(encoding='utf-8'))
    if policy['format_version'] != 1:
        raise ValueError('unsupported_talisman_retirement_policy')
    if source is not None:
        validate_source(source, policy)
    result = copy.deepcopy(packet)
    tables = {k: [dict(zip(packet['columns'][k], r)) for r in rows] for k, rows in packet['tables'].items()}
    key = lambda row: (int(row['category_id']), int(row['local_id']))
    items = {key(r): r for r in tables['item_base']}
    armors = {key(r): r for r in tables['item_armor']}
    levels = {(r['profile_id'], int(r['level'])) for r in tables['refinement_level']}
    roots = {tuple(f['native_root']) for f in policy['families']}
    bad = {(tuple(s['native_key']), s['level']) for s in policy['states']}
    if len(bad) != len(policy['states']):
        raise ValueError('duplicate_retired_talisman_state')
    retired = {k for k, _ in bad if k not in roots}
    for k in retired:
        reviewed = {level for state_key, level in bad if state_key == k}
        actual = {level for profile, level in levels if profile == items[k]['refinement_profile_id']}
        if actual != reviewed:
            raise ValueError('talisman_retirement_profile_changed')
    for family in policy['families']:
        root = tuple(family['native_root'])
        if items[root]['content_code'] != family['content_code'] or items[root]['retired'] != '0':
            raise ValueError('talisman_root_identity_changed')
    for state in policy['states']:
        k = tuple(state['native_key'])
        if k not in items or items[k]['content_code'] != state['content_code'] or armors[k]['equip_slot'] != '21':
            raise ValueError('talisman_retirement_identity_changed')
        if (items[k]['refinement_profile_id'], state['level']) not in levels:
            raise ValueError('retired_talisman_state_missing')

    def affected(row, category, local, level=None):
        if row[category] is None or row[local] is None:
            return False
        k = (int(row[category]), int(row[local]))
        return k in retired or level is not None and row[level] is not None and (k, int(row[level])) in bad

    removed = {r['recipe_id'] for r in tables['refinement_recipe'] if
               affected(r, 'source_category_id', 'source_local_id', 'source_level') or
               affected(r, 'target_category_id', 'target_local_id', 'target_level')}
    # Own definition rows remain as tombstones. Any external use must be resolved explicitly.
    owned = {'item_base', 'item_armor', 'item_attribute_binding', 'item_definition_rules'}
    for table, rows in tables.items():
        if table in owned or table == 'refinement_recipe':
            continue
        for category in packet['columns'][table]:
            local = category[:-11] + 'local_id'
            if not category.endswith('category_id') or local not in packet['columns'][table]:
                continue
            level = 'refinement_level' if 'refinement_level' in packet['columns'][table] else None
            for row in rows:
                if affected(row, category, local, level) and not (table == 'refinement_ingredient' and row['recipe_id'] in removed):
                    raise ValueError('retired_talisman_has_external_reference:' + table)
    for k in retired:
        items[k]['retired'] = '1'
    found = set()
    for row in tables['item_definition_rules']:
        state = (key(row), int(row['refinement_level']))
        if state in bad:
            row['available'] = row['allow_acquire'] = '0'
            found.add(state)
    if found != bad:
        raise ValueError('retired_talisman_rule_missing')
    old_ingredients = len(tables['refinement_ingredient'])
    tables['refinement_recipe'] = [r for r in tables['refinement_recipe'] if r['recipe_id'] not in removed]
    tables['refinement_ingredient'] = [r for r in tables['refinement_ingredient'] if r['recipe_id'] not in removed]
    result['tables'] = {k: [[r[c] for c in packet['columns'][k]] for r in rows] for k, rows in tables.items()}
    result.pop('hash', None)
    return result, dict(retired_keys=len(retired), unavailable_states=len(bad), removed_recipes=len(removed),
                        removed_ingredients=old_ingredients-len(tables['refinement_ingredient']), durable_keys_preserved=len(items))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('catalog', 'source', 'helper', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--policy', type=Path, default=POLICY)
    args = parser.parse_args()
    packet = json.loads(args.catalog.read_text(encoding='utf-8'))
    packet = packet.get('packet', packet)
    policy = json.loads(args.policy.read_text(encoding='utf-8'))
    candidate, audit = apply_policy(packet, policy, json.loads(args.source.read_text(encoding='utf-8')))
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'ServerManager'))
    import item_catalog
    candidate['hash'] = item_catalog.run_tool(dict(action='validate', tables=candidate['tables']), executable=args.helper)['hash']
    args.output.write_text(json.dumps(dict(packet=candidate, expected_hash=packet['hash'], retirement=audit), ensure_ascii=False), encoding='utf-8')
    print(json.dumps(dict(hash=candidate['hash'], **audit)))


if __name__ == '__main__':
    main()
