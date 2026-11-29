"""Reviewed, hash-pinned source repairs. Offline converter use only."""
from functools import lru_cache
import json
from pathlib import Path

PATH = Path(__file__).resolve().parents[3] / 'config/item_combat/equipment_refinement_level_review.json'


@lru_cache(maxsize=1)
def records():
    document = json.loads(PATH.read_text(encoding='utf-8'))
    if document['format_version'] != 1:
        raise ValueError('unknown refinement review format')
    result = {}
    for state in document['states']:
        if state['source_id'] in result or not 0 <= state['level'] <= 255:
            raise ValueError('invalid refinement review')
        result[state['source_id']] = state
    return result


def reviewed_level(row):
    from legacy_item_migration import MigrationError, value_hash
    state = records().get(row.get('vnum'))
    if state is None:
        return None
    if value_hash(row) != state['source_row_sha256']:
        raise MigrationError('reviewed_refinement_source_changed_requires_reaudit:' + str(row['vnum']))
    return state['level']
