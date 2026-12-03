"""Strict, offline translation of the reviewed dungeon quest subset to C++.

The serving process does not parse or execute Lua through this tool. Unsupported
syntax and unknown host operations are errors, never omitted instructions.
"""
from __future__ import annotations

import argparse
import ast
import hashlib
import json
import re
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class Token:
    text: str
    line: int


LEX = re.compile(r'''(?P<comment>--\[(?P<eq>=*)\[.*?\](?P=eq)\]|--[^\n]*)|(?P<space>\s+)|(?P<string>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|(?P<number>\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|(?P<name>[A-Za-z_]\w*)|(?P<symbol>\.\.\.|\.\.|==|~=|!=|<=|>=|[+*/%^#<>=.,:;(){}\[\]-])''', re.S)


def tokens(text):
    out, position, line = [], 0, 1
    for match in LEX.finditer(text):
        if match.start() != position:
            raise ValueError(f"Unsupported character on line {line}: {text[position:match.start()]!r}")
        value = match.group()
        if match.lastgroup not in ("space", "comment"):
            out.append(Token(value, line))
        line += value.count("\n")
        position = match.end()
    if position != len(text):
        raise ValueError(f"Unparsed input on line {line}")
    return out + [Token("<eof>", line)]


class Parser:
    precedence = {"or": 1, "and": 2, "==": 3, "~=": 3, "!=": 3, "<": 3, ">": 3,
                  "<=": 3, ">=": 3, "..": 4, "+": 5, "-": 5, "*": 6, "/": 6, "%": 6, "^": 8}

    def __init__(self, text):
        self.ts, self.i = tokens(text), 0

    def peek(self):
        return self.ts[self.i].text

    def pop(self, expected=None):
        token = self.ts[self.i]
        if expected is not None and token.text != expected:
            raise ValueError(f"Line {token.line}: expected {expected!r}, got {token.text!r}")
        self.i += 1
        return token.text

    def accept(self, value):
        if self.peek() == value:
            self.pop()
            return True
        return False

    def expr(self, minimum=0):
        value = self.pop()
        if value in ("not", "-", "#"):
            left = ("unary", value, self.expr(7))
        elif value == "(":
            left = self.expr()
            self.pop(")")
        elif value == "{":
            entries, ordinal = [], 1
            while self.peek() != "}":
                if self.accept("["):
                    key = self.expr()
                    self.pop("]")
                    self.pop("=")
                elif re.fullmatch(r"[A-Za-z_]\w*", self.peek()) and self.ts[self.i + 1].text == "=":
                    key = ("string", self.pop())
                    self.pop("=")
                else:
                    key, ordinal = ("number", ordinal), ordinal + 1
                entries.append((key, self.expr()))
                if not (self.accept(",") or self.accept(";")):
                    break
            self.pop("}")
            left = ("table", entries)
        elif value[:1] in ("'", '"'):
            left = ("string", ast.literal_eval(value))
        elif re.fullmatch(r"\d+(?:\.\d+)?(?:[eE][+-]?\d+)?", value):
            left = ("number", float(value) if any(c in value for c in ".eE") else int(value))
        elif value in ("true", "false", "nil"):
            left = ("literal", value)
        elif re.fullmatch(r"[A-Za-z_]\w*", value) and value not in ("end", "begin", "then", "else", "elseif", "do", "when"):
            left = ("name", value)
        else:
            raise ValueError(f"Line {self.ts[self.i-1].line}: invalid expression {value!r}")
        while True:
            if self.accept("."):
                left = ("index", left, ("string", self.pop()))
            elif self.accept("["):
                left = ("index", left, self.expr())
                self.pop("]")
            elif self.accept("("):
                args = [] if self.peek() == ")" else self.exprs()
                self.pop(")")
                left = ("call", left, args)
            else:
                break
        while self.peek() in self.precedence and self.precedence[self.peek()] >= minimum:
            op = self.pop()
            p = self.precedence[op]
            right = self.expr(p if op in ("^", "..") else p + 1)
            left = ("binary", op, left, right)
        return left

    def exprs(self):
        out = [self.expr()]
        while self.accept(","):
            out.append(self.expr())
        return out

    def block(self, stops=("end", "else", "elseif", "until")):
        out = []
        while self.peek() not in stops:
            if self.peek() == "<eof>":
                raise ValueError("Unexpected end of source")
            line = self.ts[self.i].line
            keyword = self.peek()
            if self.accept(";"):
                continue
            if self.accept("if"):
                branches = []
                while True:
                    condition = self.expr()
                    self.pop("then")
                    branches.append((condition, self.block()))
                    if not self.accept("elseif"):
                        break
                otherwise = self.block() if self.accept("else") else []
                self.pop("end")
                out.append(("if", branches, otherwise, line))
            elif self.accept("for"):
                names = [self.pop()]
                while self.accept(","):
                    names.append(self.pop())
                numeric = self.accept("=")
                if not numeric:
                    self.pop("in")
                values = self.exprs()
                self.pop("do")
                body = self.block()
                self.pop("end")
                out.append(("for", names, numeric, values, body, line))
            elif self.accept("return"):
                values = [] if self.peek() in stops or self.peek() == ";" or self.ts[self.i].line != line else self.exprs()
                out.append(("return", values, line))
            elif self.accept("break"):
                out.append(("break", line))
            elif keyword in ("while", "repeat", "function", "do"):
                raise ValueError(f"Line {line}: unsupported statement {keyword}")
            else:
                local = self.accept("local")
                lhs = self.exprs()
                if self.accept("="):
                    out.append(("assign", local, lhs, self.exprs(), line))
                elif local:
                    out.append(("assign", True, lhs, [], line))
                elif len(lhs) == 1 and lhs[0][0] == "call":
                    out.append(("call", lhs[0], line))
                else:
                    raise ValueError(f"Line {line}: expected assignment or call")
        return out

    def quest(self):
        self.pop("quest")
        name = self.pop()
        self.pop("begin")
        self.pop("state")
        state = self.pop()
        if state != "start":
            raise ValueError("Only reviewed single-state dungeon controllers are supported")
        self.pop("begin")
        functions, handlers = [], []
        while self.peek() != "end":
            line = self.ts[self.i].line
            if self.accept("function"):
                fn = self.pop()
                self.pop("(")
                params = []
                if self.peek() != ")":
                    params.append(self.pop())
                    while self.accept(","):
                        params.append(self.pop())
                self.pop(")")
                body = self.block()
                self.pop("end")
                functions.append(dict(name=fn, params=params, body=body, line=line))
            else:
                self.pop("when")
                events = []
                while True:
                    path = [self.pop()]
                    while self.accept("."):
                        path.append(self.pop())
                    events.append(path)
                    if not self.accept("or"):
                        break
                condition = self.expr() if self.accept("with") else ("literal", "true")
                self.pop("begin")
                body = self.block()
                self.pop("end")
                handlers.append(dict(events=events, condition=condition, body=body, line=line))
        self.pop("end")
        self.pop("end")
        self.pop("<eof>")
        return dict(name=name, functions=functions, handlers=handlers)


def walk(node):
    if isinstance(node, (list, tuple)):
        yield node
        for child in node:
            yield from walk(child)
    elif isinstance(node, dict):
        for child in node.values():
            yield from walk(child)


def call_name(node):
    if node[0] == "name":
        return node[1]
    if node[0] == "index" and node[2][0] == "string":
        return call_name(node[1]) + "." + node[2][1]
    raise ValueError(f"Dynamic host calls are not permitted: {node}")


def inspect_sources(folder):
    result = []
    for path in sorted(folder.glob("*.lua")):
        try:
            parsed = Parser(path.read_text(encoding="utf-8-sig")).quest()
        except Exception as error:
            raise ValueError(f"{path}: {error}") from error
        parsed["file"] = path.name
        canonical = path.read_text(encoding="utf-8-sig").replace("\r\n", "\n").encode("utf-8")
        parsed["sha256"] = hashlib.sha256(canonical).hexdigest()
        parsed["calls"] = sorted({call_name(n[1]) for n in walk(parsed) if n and n[0] == "call" and len(n) == 3 and isinstance(n[2], list)})
        result.append(parsed)
    if len(result) != 15:
        raise ValueError(f"Expected the 15 reviewed dungeon sources, found {len(result)}")
    return result


MAPS = dict(catacombe=216, christmas_zone1=26, christmas_zone2=25,
            deviltower_zone=66, dragonlair_zone=208, dungeon_spider=217,
            enchanted_forest=210, meleylair_zone=212, monkey_tower_razor93=367,
            nemere_zone=352, owl_zone_razor93=18, razador_zone=351,
            slime_dungeon=27, temple_ochao=209, underwater_zone=67)
ASYNC = {"select", "wait", "d.typed_enter", "pc.typed_dungeon_item_exchange", "pc.typed_dungeon_item_redeem"}
PURE = {"string.format", "math.floor", "table.getn", "ipairs"}
HOST = set('''addimage clear_server_timer d.attack_meley d.clear_regen d.complete
 d.count_monster d.exit_all_lobby d.find d.getf d.jump_all d.kill_all
 d.kill_all_monsters d.kill_meley d.notice d.regen_file d.set_meley_last_statue
 d.set_regen_file d.set_vid_invincible d.setf d.spawn_mob d.typed_check_entrance
 d.typed_enter d.typed_item_cleanup d.typed_item_target d.typed_ticket_name
 game.drop_typed_item game.get_event_flag get_global_time get_server_timer_arg
 guild.get_id math.random mob_name notice_all npc.get_race npc.get_vid npc.kill
 npc.npc_decrease_hp_by_percent_razor93 npc.purge npc.set_vid_attack_mul
 npc.set_vid_damage_mul number party.get_leader_name party.give_blacksmith
 party.is_leader party.is_party pc.can_drop pc.get_channel_id pc.get_language
 pc.get_map_index pc.get_name pc.get_player_id pc.getf pc.in_dungeon
 pc.set_warp_location pc.setf pc.typed_dungeon_item_exchange
 pc.typed_dungeon_item_redeem pc.typed_item_grant pc.warp say say_reward say_title
 select server_loop_timer server_timer setskin syschat wait'''.split())


class Emitter:
    def __init__(self, quest):
        self.quest, self.sequence = quest, 0
        self.helpers = {quest['name'] + '.' + fn['name'] for fn in quest['functions']}

    def fresh(self, prefix):
        self.sequence += 1
        return prefix + '_' + str(self.sequence)

    def expression(self, node, scope, coroutine):
        kind = node[0]
        if kind in ('number', 'string'):
            literal = json.dumps(node[1], ensure_ascii=True)
            if kind == 'number' and isinstance(node[1], int):
                literal = 'std::int64_t{' + str(node[1]) + '}'
            return 'Value(' + literal + ')'
        if kind == 'literal':
            return 'Value{}' if node[1] == 'nil' else 'Value(' + node[1] + ')'
        if kind == 'name':
            if node[1] == 'NOWINDOW':
                return 'Value(0)'
            return scope.get(node[1], 'ctx.Global(' + json.dumps(node[1]) + ')')
        if kind == 'index':
            parts, cursor = [], node
            while cursor[0] == 'index' and cursor[2][0] == 'string':
                parts.insert(0, cursor[2][1])
                cursor = cursor[1]
            if cursor[0] == 'index' and cursor[1] == ('name', 'gameforge'):
                return 'ctx.Locale(' + json.dumps('.'.join(parts)) + ')'
            return 'At(' + self.expression(node[1], scope, coroutine) + ', ' + self.expression(node[2], scope, coroutine) + ')'
        if kind == 'table':
            return 'MakeTable({' + ', '.join('{' + self.expression(k, scope, coroutine) + ', ' + self.expression(v, scope, coroutine) + '}' for k, v in node[1]) + '})'
        if kind == 'unary':
            value = self.expression(node[2], scope, coroutine)
            return {'not': 'Value(!Truth(' + value + '))', '-': 'Value(-Number(' + value + '))', '#': 'Length(' + value + ')'}[node[1]]
        if kind == 'binary':
            left, right = (self.expression(n, scope, coroutine) for n in node[2:])
            op = node[1]
            if op in ('and', 'or'):
                return ('And' if op == 'and' else 'Or') + '([&]{return ' + left + ';}, [&]{return ' + right + ';})'
            if op in ('==', '!=', '~='):
                return 'Value(' + ('' if op == '==' else '!') + 'Equal(' + left + ', ' + right + '))'
            if op == '..':
                return 'Value(String(' + left + ') + String(' + right + '))'
            if op == '%':
                return 'Value(std::fmod(Number(' + left + '), Number(' + right + ')))'
            if op == '^':
                return 'Value(std::pow(Number(' + left + '), Number(' + right + ')))'
            return 'Value(Number(' + left + ') ' + op + ' Number(' + right + '))'
        if kind == 'call':
            name = call_name(node[1])
            args = ', '.join(self.expression(n, scope, coroutine) for n in node[2])
            if name in self.helpers:
                return self.quest['name'] + '_' + name.split('.')[-1] + '(ctx' + (', ' if args else '') + args + ')'
            if name == 'string.format':
                return 'Format({' + args + '})'
            if name == 'math.floor':
                return 'Value(std::floor(Number(' + args + ')))'
            if name == 'table.getn':
                return 'Length(' + args + ')'
            if name not in HOST:
                raise ValueError('No reviewed native operation for ' + name)
            call = 'ctx.' + ('Async' if name in ASYNC else 'Call') + '(Operation::' + name.replace('.', '_') + ', {' + args + '})'
            if name in ASYNC:
                if not coroutine:
                    raise ValueError('Yielding operation in a synchronous condition/helper: ' + name)
                return '(co_await ' + call + ')'
            return call
        raise ValueError('Unknown expression ' + str(node))

    def block(self, statements, scope, coroutine, depth=1):
        lines = []
        def emit(line):
            lines.append('    ' * depth + line)
        for statement in statements:
            kind = statement[0]
            if kind == 'call':
                emit(self.expression(statement[1], scope, coroutine) + ';')
            elif kind == 'assign':
                _, local, targets, expressions, line = statement
                values = self.fresh('values')
                emit('auto ' + values + ' = Unpack({' + ', '.join(self.expression(n, scope, coroutine) for n in expressions) + '}, ' + str(len(targets)) + ');')
                for index, target in enumerate(targets):
                    rhs = values + '[' + str(index) + ']'
                    if local:
                        if target[0] != 'name':
                            raise ValueError('Non-name local on line ' + str(line))
                        name = self.fresh('local_' + target[1])
                        scope[target[1]] = name
                        emit('Value ' + name + ' = ' + rhs + ';')
                    elif target[0] == 'index':
                        emit('Put(' + self.expression(target[1], scope, coroutine) + ', ' + self.expression(target[2], scope, coroutine) + ', ' + rhs + ');')
                    else:
                        emit(self.expression(target, scope, coroutine) + ' = ' + rhs + ';')
            elif kind == 'if':
                for index, (condition, body) in enumerate(statement[1]):
                    emit(('if' if index == 0 else 'else if') + ' (Truth(' + self.expression(condition, scope, coroutine) + ')) {')
                    lines.extend(self.block(body, dict(scope), coroutine, depth + 1))
                    emit('}')
                if statement[2]:
                    emit('else {')
                    lines.extend(self.block(statement[2], dict(scope), coroutine, depth + 1))
                    emit('}')
            elif kind == 'return':
                if statement[1]:
                    raise ValueError('Unexpected return values in reviewed void handler')
                emit('co_return;' if coroutine else 'return {};')
            elif kind == 'break':
                emit('break;')
            elif kind == 'for':
                _, names, numeric, values, body, line = statement
                child_scope = dict(scope)
                cpp_names = [self.fresh('loop_' + name) for name in names]
                child_scope.update(zip(names, cpp_names))
                if numeric:
                    if len(names) != 1 or len(values) not in (2, 3):
                        raise ValueError('Invalid range on line ' + str(line))
                    args = [self.expression(v, scope, coroutine) for v in values]
                    if len(args) == 2:
                        args.append('Value(1)')
                    emit('for (auto ' + cpp_names[0] + ' : Range(' + ', '.join(args) + ')) {')
                else:
                    if len(names) != 2 or len(values) != 1 or values[0][0] != 'call' or call_name(values[0][1]) != 'ipairs' or len(values[0][2]) != 1:
                        raise ValueError('Unsupported generic iterator on line ' + str(line))
                    emit('for (auto [' + ', '.join(cpp_names) + '] : IPairs(' + self.expression(values[0][2][0], scope, coroutine) + ')) {')
                lines.extend(self.block(body, child_scope, coroutine, depth + 1))
                emit('}')
            else:
                raise ValueError('Unsupported statement ' + str(statement))
        return lines

    def generate(self):
        name = self.quest['name']
        lines, rows = [], []
        for fn in self.quest['functions']:
            params = ', '.join('Value arg_' + p for p in fn['params'])
            lines.append('static Value ' + name + '_' + fn['name'] + '(Context& ctx' + (', ' if params else '') + params + ');')
        for fn in self.quest['functions']:
            params = ', '.join('Value arg_' + p for p in fn['params'])
            lines.append('static Value ' + name + '_' + fn['name'] + '(Context& ctx' + (', ' if params else '') + params + ') {')
            lines.extend(self.block(fn['body'], {p: 'arg_' + p for p in fn['params']}, False))
            lines.extend(('    return {};', '}'))
        for index, handler in enumerate(self.quest['handlers']):
            stem = name + '_handler_' + str(index)
            lines.append('static bool ' + stem + '_condition(Context& ctx) { return Truth(' + self.expression(handler['condition'], {}, False) + '); }')
            lines.append('static Task ' + stem + '(Context& ctx) {')
            lines.extend(self.block(handler['body'], {}, True))
            lines.extend(('    co_return;', '}'))
            for path in handler['events']:
                if len(path) == 1:
                    target, event, argument = '', path[0], ''
                else:
                    target, event = path[:2]
                    if target[:1] in ('"', "'"):
                        target = ast.literal_eval(target)
                    argument = ast.literal_eval(path[2]) if len(path) == 3 else ''
                event_type = dict(login='Login', logout='Logout', kill='Kill', chat='Chat', click='Click', server_timer='Timer', typed_use='ItemUse').get(event)
                if event_type is None:
                    raise ValueError('Unsupported event ' + event)
                rows.append('    {' + json.dumps(name) + ', ' + str(MAPS[name]) + ', Event::' + event_type + ', ' + json.dumps(target) + ', ' + json.dumps(argument) + ', ' + str(handler['line']) + ', &' + stem + '_condition, &' + stem + '},')
        return lines, rows


def emit_native(definitions, output):
    lines = ['// Generated by SRC/Tools/DungeonMigration/compile_dungeons.py. Do not edit.', '#include "Program.hpp"', '', 'namespace auriga::dungeon::native {', 'namespace {']
    rows = []
    for definition in definitions:
        bodies, handlers = Emitter(definition).generate()
        lines.extend(['', '// ' + definition['file'] + ' SHA256 ' + definition['sha256'], *bodies])
        rows.extend(handlers)
    lines.extend(['', 'const Handler handlers[] = {', *rows, '};', 'const SourceIdentity sources[] = {'])
    for q in definitions:
        lines.append('    {' + ', '.join(json.dumps(q[k]) for k in ('file', 'name', 'sha256')) + ', ' + str(MAPS[q['name']]) + '},')
    lines.extend(['};', '}', 'std::span<const Handler> Programs(){return handlers;}', 'std::span<const SourceIdentity> Sources(){return sources;}', '}', ''])
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text('\n'.join(lines), encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parents[2]
    parser.add_argument("--sources", type=Path, default=root / "Server/Resources/quest/Quest/dungeon")
    parser.add_argument("--audit", type=Path, required=True)
    parser.add_argument("--cpp", type=Path)
    args = parser.parse_args()
    definitions = inspect_sources(args.sources)
    audit = {"schema": 1, "source_count": len(definitions), "handler_count": sum(len(q["handlers"]) for q in definitions), "dungeons": definitions}
    args.audit.parent.mkdir(parents=True, exist_ok=True)
    args.audit.write_text(json.dumps(audit, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if args.cpp:
        emit_native(definitions, args.cpp)
    print(f"DUNGEON_SOURCES_PARSED sources={audit['source_count']} handlers={audit['handler_count']}")


if __name__ == "__main__":
    main()
