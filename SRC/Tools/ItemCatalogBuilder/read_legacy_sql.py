"""Read a Navicat item definition dump as data. No SQL is executed.

Only literal INSERT values and the six known definition schemas are accepted.
Decimal values retain their exact spelling; integral values are normalized to
integers for comparisons with the previous migration checkpoint.
"""
from decimal import Decimal
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'db/tools'))
from mariadb_client import statements

TABLES = {'item_proto', 'item_attr', 'item_attr_rare', 'item_attr_rare_8',
          'item_extra_proto', 'refine_proto'}


def values(text):
    at = 0
    result = []

    def space():
        nonlocal at
        while at < len(text) and text[at].isspace():
            at += 1

    def token():
        nonlocal at
        space()
        if at < len(text) and text[at] == "'":
            at += 1
            chars = []
            while at < len(text):
                char = text[at]; at += 1
                if char == "'":
                    if at < len(text) and text[at] == "'":
                        chars.append("'"); at += 1
                    else:
                        return ''.join(chars)
                elif char == '\\':
                    if at >= len(text):
                        raise ValueError('incomplete SQL escape')
                    escaped = text[at]; at += 1
                    chars.append({'0':'\0', 'n':'\n', 'r':'\r', 't':'\t', 'b':'\b', 'Z':'\x1a'}.get(escaped, escaped))
                else:
                    chars.append(char)
            raise ValueError('unterminated SQL string')
        match = re.match(r'(?:NULL|[-+]?[0-9]+(?:\.[0-9]+)?(?:[eE][-+]?[0-9]+)?)(?=\s*[,\)])', text[at:], re.I)
        if not match:
            raise ValueError('only literal SQL cells are supported')
        at += len(match[0])
        if match[0].upper() == 'NULL':
            return None
        value = Decimal(match[0])
        return int(value) if value == value.to_integral_value() else str(value)

    while True:
        space()
        if at >= len(text) or text[at] != '(':
            raise ValueError('expected SQL row')
        at += 1
        row = [token()]
        while True:
            space()
            if at >= len(text):
                raise ValueError('incomplete SQL row')
            char = text[at]; at += 1
            if char == ')':
                break
            if char != ',':
                raise ValueError('expected cell separator')
            row.append(token())
        result.append(row)
        space()
        if at == len(text):
            return result
        if text[at] != ',':
            raise ValueError('unexpected SQL after literal row')
        at += 1


def read_dump(path):
    schemas, rows = {}, {}
    text = Path(path).read_text(encoding='utf-8-sig')
    for statement in statements(text):
        create = re.fullmatch(r'CREATE TABLE\s+`([a-z_][a-z0-9_]*)`\s*\((.*)\)\s*.*', statement, re.S | re.I)
        if create:
            table = create[1]
            if table not in TABLES or table in schemas:
                raise ValueError('unexpected or duplicate definition schema: ' + table)
            columns = re.findall(r'^\s*`([^`]+)`\s+([a-z]+)', create[2], re.M | re.I)
            schemas[table] = dict(columns)
            if len(schemas[table]) != len(columns):
                raise ValueError('duplicate SQL column')
            rows[table] = []
            continue
        insert = re.fullmatch(r'INSERT INTO\s+`([a-z_][a-z0-9_]*)`\s*(?:\(([^)]*)\)\s*)?VALUES\s*(.*)', statement, re.S | re.I)
        if insert:
            table = insert[1]
            if table not in schemas:
                raise ValueError('INSERT without a known schema')
            columns = re.findall(r'`([^`]+)`', insert[2]) if insert[2] else list(schemas[table])
            if set(columns) != set(schemas[table]) or len(columns) != len(schemas[table]):
                raise ValueError('incomplete INSERT columns')
            for row in values(insert[3]):
                if len(row) != len(columns):
                    raise ValueError('SQL row width mismatch: ' + table)
                rows[table].append(dict(zip(columns, row)))
            continue
        if re.fullmatch(r'DROP TABLE IF EXISTS\s+`(?:'+ '|'.join(sorted(TABLES)) + r')`', statement, re.I):
            continue
        if re.fullmatch(r'SET (?:NAMES utf8mb4|FOREIGN_KEY_CHECKS\s*=\s*[01])', statement, re.I):
            continue
        raise ValueError('unsupported statement in definition dump')
    if set(rows) != TABLES:
        raise ValueError('incomplete item definition dump')
    for table, key in [('item_proto', 'vnum'), ('item_extra_proto', 'vnum'), ('refine_proto', 'id')]:
        ids = [r[key] for r in rows[table]]
        if any(type(n) is not int or n < 0 for n in ids) or len(ids) != len(set(ids)):
            raise ValueError('invalid or duplicate source identity: ' + table)
    return rows, schemas
