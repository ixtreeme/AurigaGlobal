"""Offline refinement audit. Produces a review plan; never writes game data.

Names are evidence, not sufficient identity: a proposed family also requires
an explicit source refinement edge, matching item policy and an unbranched,
contiguous sequence. Existing native states and their bonuses are preserved in
the report. Neither source numbers nor native key arithmetic infer a family.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import unicodedata

from legacy_item_migration import decode_table, value_hash, LEVEL_FIELDS, NAME_FIELDS
from convert_full_catalog import content_code


def label(text):
    text = unicodedata.normalize('NFC', text or '').strip()
    match = re.fullmatch(r'(.*?)\s*[+xX]\s*([0-9]{1,3})\s*', text)
    if not match or int(match[2]) > 255:
        return None
    return match[1].strip().casefold(), int(match[2])


def localized_state(row):
    # The old base name and locale_name frequently contain the same stale +9.
    labels = {k: parsed for k in NAME_FIELDS if k.startswith('locale_name_')
              and (parsed := label(row.get(k))) is not None}
    levels = {n for _, n in labels.values()}
    if len(labels) < 2 or len(levels) != 1:
        return None, labels
    return next(iter(levels)), labels


def category(row):
    if row['type'] == 1 and row['subtype'] != 6:
        return 1
    if row['type'] == 2:
        return 3 if row['subtype'] in (3, 5, 6) else 2
    return None


def audit(source, catalog, proposal):
    tables = {k: [dict(zip(catalog['columns'][k], r)) for r in rows]
              for k, rows in catalog['tables'].items()}
    by_code = {r['content_code']: r for r in tables['item_base']}
    by_key = {(int(r['category_id']), int(r['local_id'])): r
              for r in tables['item_base']}
    planned = {r['source_id']: r for r in proposal['mapping']}
    levels = defaultdict(list)
    for r in tables['refinement_level']:
        levels[r['profile_id']].append(int(r['level']))
    by_id = {r['vnum']: r for r in source if category(r)}
    if len(by_id) != sum(bool(category(r)) for r in source):
        raise ValueError('duplicate source prototype')
    states = {}
    unmapped = []
    ambiguous = []
    for identity, row in by_id.items():
        candidates = {}
        ref = planned.get(identity)
        if ref and (base := by_code.get(ref.get('content_code'))):
            key = int(base['category_id']), int(base['local_id'])
            if ref.get('target') == dict(category_id=key[0], local_id=key[1]):
                candidates[key] = ref['refinement_level']
        if base := by_code.get(content_code(row, category(row))):
            key = int(base['category_id']), int(base['local_id'])
            available = levels[base['refinement_profile_id']]
            if len(available) == 1:
                candidates[key] = available[0]
        if len(candidates) != 1:
            (ambiguous if candidates else unmapped).append(identity)
            continue
        key, native_level = next(iter(candidates.items()))
        if native_level not in levels[by_key[key]['refinement_profile_id']]:
            raise ValueError('mapping points to absent native level: ' + str(identity))
        expected, labels = localized_state(row)
        states[identity] = dict(source_id=identity, source_row_hash=value_hash(row),
                                native_key=list(key), native_level=native_level,
                                suggested_level=expected, labels=labels,
                                source_name=row.get('locale_name_hu') or row.get('locale_name_en'),
                                source_bonuses=[dict(type=row['applytype'+str(i)], value=row['applyvalue'+str(i)])
                                                for i in range(5) if row['applytype'+str(i)]])
    edges = {}
    incoming = defaultdict(set)
    rejected = Counter()
    for identity, row in by_id.items():
        target = by_id.get(row['refined_vnum'])
        if not target:
            continue
        a, names_a = localized_state(row)
        b, names_b = localized_state(target)
        if a is None or b is None:
            rejected['ambiguous_localized_levels'] += 1
            continue
        if b != a + 1:
            rejected['level_reset_or_gap'] += 1
            continue
        if (row['type'], row['subtype']) != (target['type'], target['subtype']):
            rejected['different_item_kind'] += 1
            continue
        matched = sum(names_a[k][0] == names_b[k][0] for k in names_a.keys() & names_b.keys())
        if matched < 2:
            rejected['different_family_name'] += 1
            continue
        invariant = set(row) - LEVEL_FIELDS - set(NAME_FIELDS) - {'vnum'}
        if any(row[k] != target[k] for k in invariant):
            rejected['different_item_policy'] += 1
            continue
        edges[identity] = target['vnum']
        incoming[target['vnum']].add(identity)
    edges = {a: b for a, b in edges.items() if len(incoming[b]) == 1}
    incoming = set(edges.values())
    families = []
    visited = set()
    for start in sorted(set(by_id) - incoming):
        members = []
        current = start
        while current not in visited:
            visited.add(current)
            members.append(current)
            if current not in edges:
                break
            current = edges[current]
        if len(members) < 2:
            continue
        expected_levels = [localized_state(by_id[n])[0] for n in members]
        complete = expected_levels == list(range(len(members)))
        mapped = [states[n] for n in members if n in states]
        root = states.get(start)
        keys = {tuple(s['native_key']) for s in mapped}
        wrong = [s for s in mapped if s['suggested_level'] != s['native_level']]
        if not wrong and len(keys) <= 1:
            continue
        families.append(dict(name=by_id[start].get('locale_name_hu'),
                             source_ids=members, suggested_levels=expected_levels,
                             complete_source_family=complete, fully_mapped=len(mapped) == len(members),
                             root_native_key=root['native_key'] if root else None,
                             native_key_count=len(keys), wrong_native_level_count=len(wrong),
                             members=mapped))
    if visited != set(by_id):
        raise ValueError('source family accounting incomplete')
    wrong_states = [s for s in states.values() if s['suggested_level'] is not None
                    and s['native_level'] != s['suggested_level']]
    native_states = defaultdict(set)
    for state in states.values():
        if state['suggested_level'] is not None:
            native_states[(*state['native_key'], state['native_level'])].add(state['suggested_level'])
    conflicts = [dict(native_state=list(k), suggested_levels=sorted(v))
                 for k, v in native_states.items() if len(v) > 1]
    return dict(format_version=1, applied=False, catalog_hash=catalog['hash'],
                source_rows_hash=value_hash(source),
                summary=dict(equipment_source_rows=len(by_id), mapped_states=len(states),
                             unmapped_states=len(unmapped), ambiguous_native_mappings=len(ambiguous),
                             affected_families=len(families),
                             affected_mapped_states=sum(len(f['members']) for f in families),
                             wrong_native_levels=len(wrong_states),
                             wrong_native_levels_in_linked_families=sum(f['wrong_native_level_count'] for f in families),
                             native_state_conflicts=len(conflicts),
                             fully_mapped_complete_families=sum(f['fully_mapped'] and f['complete_source_family'] for f in families)),
                families=families, wrong_level_states=wrong_states, native_state_conflicts=conflicts,
                unmapped_source_ids=unmapped, ambiguous_source_ids=ambiguous,
                rejected_edges=dict(rejected))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'catalog', 'proposal', 'output'):
        parser.add_argument('--'+name, required=True, type=Path)
    args = parser.parse_args()
    rows = decode_table(json.loads(args.source.read_text(encoding='utf-8-sig')))
    result = audit(rows, json.loads(args.catalog.read_text(encoding='utf-8-sig')),
                   json.loads(args.proposal.read_text(encoding='utf-8-sig')))
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    print(json.dumps(result['summary']))


if __name__ == '__main__':
    main()
