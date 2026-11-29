"""Build a native catalog correction without changing keys or bonus values.

Only unambiguous mapped source states with matching localized levels are
accepted. Missing siblings do not create invented states. A split singleton
receives a new ExactState profile at its reviewed level; old profiles
remain immutable. Native recipe/drop/donor references follow the same state.
This tool produces a candidate only. It does not connect to a database.
"""
import argparse
import copy
from collections import Counter
import json
from pathlib import Path


REFERENCE_COLUMNS = {
    'item_definition_rules': [('category_id', 'local_id', 'refinement_level')],
    'loot_entry': [('item_category_id', 'item_local_id', 'refinement_level')],
    'mob_drop_entry': [('category_id', 'local_id', 'refinement_level')],
    'refinement_ingredient': [('category_id', 'local_id', 'refinement_level')],
    'refinement_recipe': [('source_category_id', 'source_local_id', 'source_level'),
                          ('target_category_id', 'target_local_id', 'target_level')],
    'sash_donor_profile': [('category_id', 'local_id', 'refinement_level')],
    'sash_donor_component': [('category_id', 'local_id', 'refinement_level')],
    'tool_level': [('success_category_id', 'success_local_id', 'success_level')],
}


def candidate(catalog, plan):
    if catalog['hash'] != plan['catalog_hash'] or plan['native_state_conflicts']:
        raise ValueError('catalog changed or source state is ambiguous')
    tables = {k: [dict(zip(catalog['columns'][k], r)) for r in rows]
              for k, rows in catalog['tables'].items()}
    families = plan['families']
    changes = {}
    for state in plan['wrong_level_states']:
        if state['suggested_level'] is None or len(state['labels']) < 2:
            raise ValueError('source level is not confirmed')
        key = (*state['native_key'], state['native_level'])
        if key in changes and changes[key] != state['suggested_level']:
            raise ValueError('conflicting native state correction')
        changes[key] = state['suggested_level']
    by_key = {(int(r['category_id']), int(r['local_id'])): r for r in tables['item_base']}
    profiles = {r['profile_id']: r for r in tables['refinement_profile']}
    next_profile = max(int(r['profile_id']) for r in tables['refinement_profile']) + 1
    repairs = []
    for (category, local, before), after in sorted(changes.items()):
        base = by_key[category, local]
        old_id = base['refinement_profile_id']
        levels = [r for r in tables['refinement_level'] if r['profile_id'] == old_id]
        if len(levels) != 1 or int(levels[0]['level']) != before:
            raise ValueError('correction requires a singleton state: ' + str((category, local, before)))
        identity = str(next_profile)
        next_profile += 1
        profile = dict(profiles[old_id], profile_id=identity,
                       code=f'repair.exact_c{category}_i{local}', profile_kind='10', max_level=str(after))
        tables['refinement_profile'].append(profile)
        tables['refinement_level'].append(dict(levels[0], profile_id=identity, level=str(after)))
        base['refinement_profile_id'] = identity
        repairs.append(dict(category_id=category, local_id=local, old_level=before, new_level=after,
                            old_profile=old_id, new_profile=identity))
    counts = Counter()
    for table, references in REFERENCE_COLUMNS.items():
        for row in tables[table]:
            for category, local, level in references:
                if any(row[c] is None for c in (category, local, level)):
                    continue
                key = tuple(int(row[c]) for c in (category, local, level))
                if key in changes:
                    # Failure level refers to the source item's own profile.
                    if table == 'refinement_recipe' and level == 'source_level' and row['failure_kind'] == '3':
                        failure = (*key[:2], int(row['failure_level']))
                        if failure in changes:
                            row['failure_level'] = str(changes[failure])
                    row[level] = str(changes[key])
                    counts[table] += 1
    result = copy.deepcopy(catalog)
    result['tables'] = {k: [[r[c] for c in catalog['columns'][k]] for r in rows]
                        for k, rows in tables.items()}
    result.pop('hash')
    return dict(applied=False, expected_hash=catalog['hash'], packet=result, repairs=repairs,
                reference_updates=dict(counts), reviewed_families=families,
                deferred_wrong_states=[s for s in plan['wrong_level_states']
                                       if (*s['native_key'], s['native_level']) not in changes])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('catalog', 'plan', 'output'):
        parser.add_argument('--'+name, required=True, type=Path)
    args = parser.parse_args()
    read = lambda p: json.loads(p.read_text(encoding='utf-8-sig'))
    result = candidate(read(args.catalog), read(args.plan))
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    print(f"Candidate: {len(result['repairs'])} level corrections, "
          f"{len(result['deferred_wrong_states'])} deferred states; no SQL written")


if __name__ == '__main__':
    main()
