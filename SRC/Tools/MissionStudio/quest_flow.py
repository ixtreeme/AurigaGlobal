"""Editable control flow for one mission, lowered to native structured Mission nodes."""

from copy import deepcopy
from graphlib import CycleError, TopologicalSorter
from hashlib import sha256
from math import isfinite
import re
from uuid import uuid4

from mission_source import EVENTS, check_counter, objective_subject

TYPES = {
    "start": "Kezdés",
    "dialogue": "NPC-párbeszéd",
    "text": "Szövegdoboz",
    "task": "Feladat",
    "condition": "Feltétel",
    "parallel": "Párhuzamos feladatok",
    "join": "Összevárás",
    "reward": "Jutalom",
    "timer": "Várakozás",
    "module": "Modul",
    "state": "Állapotjelző",
    "deadline": "Időkeret",
    "deadline_end": "Időkeret vége",
    "fail": "Sikertelen lezárás",
    "dungeon_entry": "Belépés a kazamatába",
    "end": "Befejezés",
    "native": "Natív lépés",
}
ANSWER_KEYS = "ABCDEFGH"
CONDITION_MODES = {"all_of": "Mindegyik teljesült", "any_of": "Bármelyik teljesült",
                   "at_least_n": "Legalább ennyi teljesült", "exactly_n": "Pontosan ennyi teljesült"}


class FlowError(ValueError):
    def __init__(self, node, message):
        super().__init__(message)
        self.node = node


def condition_tasks(n):
    return n.get("tasks", [n["test"]] if n.get("test") else [])


def condition_result(n, completed):
    tasks = condition_tasks(n)
    count = sum(key in completed for key in tasks)
    mode = n.get("mode", "all_of")
    if mode == "exactly_n":
        return count == n["required"]
    if mode == "at_least_n":
        return count >= n["required"]
    return count == len(tasks) if mode == "all_of" else count > 0


def check_condition(n, nodes, building=False):
    tasks, mode = condition_tasks(n), n.get("mode", "all_of")
    if (not isinstance(tasks, list) or not all(isinstance(key, str) for key in tasks)
            or len(set(tasks)) != len(tasks) or len(tasks) > 64 or mode not in CONDITION_MODES):
        raise ValueError("Egy feltételhez legfeljebb 64 különböző feladat választható.")
    if building and (not tasks or any(nodes.get(key, {}).get("kind") not in ("task", "state", "module", "deadline_end") for key in tasks)):
        raise ValueError(title(n) + " · A feltételhez válassz létező feladatot.")
    if mode in ("at_least_n", "exactly_n"):
        threshold = n.get("required")
        if type(threshold) is not int or not int(mode == "at_least_n") <= threshold <= len(tasks):
            raise ValueError("A küszöbnek illeszkednie kell a kiválasztott feladatok számához.")


def duration_parts(milliseconds):
    seconds, ms = divmod(milliseconds, 1000)
    minutes, sec = divmod(seconds, 60)
    hours, minute = divmod(minutes, 60)
    return hours, minute, sec, ms


def node(kind, x, y, **fields):
    return {"kind": kind, "x": x, "y": y, **fields}


def ports(n):
    if n["kind"] == "end":
        return []
    if n["kind"] == "dialogue":
        return list(ANSWER_KEYS[: len(n["answers"])])
    if n["kind"] == "condition":
        return ["yes", "no"]
    if n["kind"] == "parallel":
        return n["branches"]
    if n["kind"] == "deadline":
        return ["body", "timeout"]
    return n.get("ports", ["next"])


def answer_ids(node):
    ids = node.get("answer_ids", ports(node))
    if (not isinstance(ids, list) or len(ids) != len(node["answers"]) or
            not all(isinstance(i, str) and i for i in ids) or len(set(ids)) != len(ids)):
        raise ValueError("Érvénytelen párbeszédválasz-azonosítók.")
    return ids


def edit_answers(node, answers):
    old = node["answers"]
    identities = answer_ids(node)
    # Preserve surviving replies even when an author removes a row in the multiline editor.
    available = list(range(len(old)))
    matches = []
    for text in answers:
        match = next((i for i in available if old[i] == text), None)
        matches.append(match)
        if match is not None:
            available.remove(match)
    new_ids = []
    for index in matches:
        if index is None and available:
            index = available.pop(0)
        new_ids.append(identities[index] if index is not None else uuid4().hex)
    node["answer_ids"] = new_ids
    node["answers"] = answers


def title(n):
    return n.get("name") or TYPES[n["kind"]]


def fresh_id():
    return "n." + uuid4().hex


def empty_flow():
    return {
        "version": 1,
        "nodes": {"start": node("start", 20, 125), "end": node("end", 640, 125)},
        "wires": {"start": {"next": "end"}},
    }


def targets(flow, key):
    return list(flow["wires"].get(key, {}).values())


def validate(flow):
    if not isinstance(flow, dict) or not isinstance(flow.get("wires"), dict):
        raise TypeError("Érvénytelen küldetésgráf.")
    nodes = flow["nodes"]
    if flow.get("version") != 1 or not isinstance(nodes, dict) or not 2 <= len(nodes) <= 512:
        raise ValueError("Érvénytelen küldetésgráf.")
    if nodes.get("start", {}).get("kind") != "start" or nodes.get("end", {}).get("kind") != "end":
        raise ValueError("A gráfból hiányzik a kezdés vagy a befejezés.")
    for key, n in nodes.items():
        if (
            not isinstance(key, str)
            or not key
            or not isinstance(n, dict)
            or n.get("kind") not in TYPES
            or n["kind"] == "native"
            or not isinstance(n.get("name", ""), str)
            or (n["kind"] in ("start", "end") and n["kind"] != key)
            or not all(
                type(n.get(k)) in (int, float) and -100000 <= n[k] <= 100000 and isfinite(n[k])
                for k in ("x", "y")
            )
        ):
            raise ValueError("Érvénytelen csomópont.")
        if n["kind"] == "dialogue" and (
            not isinstance(n["answers"], list)
            or not 2 <= len(n["answers"]) <= len(ANSWER_KEYS)
            or not all(isinstance(v, str) and v.strip() for v in n["answers"])
        ):
            raise ValueError("Egy párbeszédhez 2–8 válasz szükséges.")
        if n["kind"] == "dialogue":
            answer_ids(n)
        if n["kind"] in ("dialogue", "text") and not all(
            isinstance(n.get(f), str) and n[f].strip() for f in ("speaker", "line")
        ):
            raise ValueError("Add meg a beszélőt és a párbeszéd szövegét.")
        if n["kind"] == "task":
            if (
                n.get("event") not in EVENTS
                or type(n.get("goal")) != int
                or not 1 <= n["goal"] <= 1_000_000_000
            ):
                raise ValueError("Érvénytelen feladat vagy darabszám.")
            if not isinstance(n.get("subject"), str):
                raise ValueError("A feladathoz válassz célpontot.")
            subject = objective_subject(n["event"], n["subject"])
            check_counter(subject, n["goal"], n.get("distinct", False))
        if n["kind"] == "text" and (not isinstance(n.get("continue_text", "Tovább"), str) or
                                    not n.get("continue_text", "Tovább").strip()):
            raise ValueError("Add meg a továbblépés gombjának feliratát.")
        if n["kind"] in ("timer","deadline") and (type(n.get("duration")) != int or not 1 <= n["duration"] <= 2**63 - 1):
            raise ValueError("A várakozásnak pozitívnak kell lennie.")
        if n["kind"] == "module" and (not isinstance(n.get("definition"), dict) or not isinstance(n.get("values", {}), dict)):
            raise ValueError("A modulpéldányból hiányzik a rögzített definíció.")
        if n["kind"] == "state" and (n.get("scope", "run") not in ("run", "character") or
                (n.get("scope") == "character" and (not isinstance(n.get("flag"), str) or
                  not re.fullmatch(r"[A-Za-z0-9_.:/-]{1,96}", n["flag"])) )):
            raise ValueError("Az állapothoz futás- vagy karakterhatókör, utóbbinál jelzőnév szükséges.")
        if n["kind"] == "reward" and not isinstance(n.get("bundle"), dict):
            raise ValueError("Érvénytelen jutalomcsomag.")
        if n["kind"] == "condition":
            check_condition(n, nodes)
        if n["kind"] == "parallel":
            branches = n.get("branches")
            if (not isinstance(branches, list) or not 2 <= len(branches) <= 16
                    or any(not isinstance(p, str) or not p.startswith("branch.") or not p[7:].isdigit() for p in branches)
                    or len(set(branches)) != len(branches) or not isinstance(n.get("join"), str)):
                raise ValueError("A párhuzamos csoporthoz 2–16 külön ág és egy összeváró pont szükséges.")
        if n["kind"] == "join" and not isinstance(n.get("parallel"), str):
            raise ValueError("Az összeváró ponthoz párhuzamos csoport szükséges.")
    for key, edges in flow["wires"].items():
        if (
            key not in nodes
            or not isinstance(edges, dict)
            or set(edges) - set(ports(nodes[key]))
            or any(t not in nodes or t == "start" for t in edges.values())
        ):
            raise ValueError("A vezeték ismeretlen csomópontra vagy kimenetre mutat.")


def connect(flow, key, port, target):
    if (
        key not in flow["nodes"]
        or target not in flow["nodes"]
        or target == "start"
        or port not in ports(flow["nodes"][key])
    ):
        raise ValueError("Kimenetet egy másik csomópont bemenetére húzz.")
    pending, seen = [target], set()
    while pending:
        current = pending.pop()
        if current == key:
            raise ValueError("Ez a vezeték visszacsatolást hozna létre.")
        if current not in seen:
            seen.add(current)
            pending.extend(targets(flow, current))
    flow["wires"].setdefault(key, {})[port] = target


def drop_node(flow, key):
    if key in ("start", "end"):
        raise ValueError("A kezdés és a befejezés a küldetés része.")
    n = flow["nodes"][key]
    removed = {key}
    if n["kind"] in ("parallel", "join", "deadline", "deadline_end"):
        removed.add(n["join"] if n["kind"] in ("parallel","deadline") else n.get("parallel",n.get("deadline")))
    for removed_key in removed:
        flow["nodes"].pop(removed_key, None)
        flow["wires"].pop(removed_key, None)
    for edges in flow["wires"].values():
        for port in [p for p, v in edges.items() if v in removed]:
            del edges[port]


def make_parallel(flow, x, y, count=2):
    if not 2 <= count <= 16 or len(flow["nodes"]) + 2 > 512:
        raise ValueError("A csoporthoz két szabad csomópont és 2–16 ág szükséges.")
    fork, join = fresh_id(), fresh_id()
    branches = [f"branch.{i + 1}" for i in range(count)]
    flow["nodes"][fork] = node("parallel", x, y, branches=branches, join=join)
    flow["nodes"][join] = node("join", min(100000, x + 500), y, parallel=fork)
    flow["wires"][fork] = {p: join for p in branches}
    return fork, join


def add_parallel_branch(flow, fork):
    n = flow["nodes"][fork]
    if n["kind"] != "parallel" or len(n["branches"]) >= 16:
        raise ValueError("Egy párhuzamos csoporthoz legfeljebb 16 ág tartozhat.")
    port = f"branch.{max(int(p[7:]) for p in n['branches']) + 1}"
    n["branches"].append(port)
    flow["wires"].setdefault(fork, {})[port] = n["join"]
    return port


def set_parallel_branch_count(flow, fork, count):
    n = flow["nodes"][fork]
    if type(count) is not int or not 2 <= count <= 16 or n["kind"] != "parallel":
        raise ValueError("Egy párhuzamos csoportban 2–16 ág lehet.")
    wires = flow["wires"].setdefault(fork, {})
    removed = n["branches"][count:]
    if any(wires.get(port) not in (None, n["join"]) for port in removed):
        raise ValueError("Bekötött ág nem törölhető. Előbb bontsd a felesleges ág feladatának vezetékét.")
    for port in removed:
        wires.pop(port, None)
    del n["branches"][count:]
    while len(n["branches"]) < count:
        add_parallel_branch(flow, fork)


def group_parallel(flow, selected):
    """Turn selected standalone tasks or a task sequence into independent branches."""
    selected = set(selected)
    keys = [k for k in flow["nodes"] if k in selected]
    if (flow.get("readonly") or not 2 <= len(keys) <= 16 or any(
            flow["nodes"][k]["kind"] != "task" for k in keys)):
        raise ValueError("Jelölj ki 2–16 feladatot a párhuzamos csoporthoz.")
    continuation = {d for k in keys for d in targets(flow, k) if d not in selected}
    entrances = [(k, p) for k, edges in flow["wires"].items() if k not in selected
                 for p, d in edges.items() if d in selected]
    if len(continuation) > 1 or len(entrances) > 1:
        raise ValueError("A kijelölt feladatoknak egy közös belépésük és egy közös folytatásuk lehet.")
    result = deepcopy(flow)
    x = max(-100000, min(result["nodes"][k]["x"] for k in keys) - 240)
    y = min(result["nodes"][k]["y"] for k in keys)
    fork, join = make_parallel(result, x, y, len(keys))
    for port, key in zip(ports(result["nodes"][fork]), keys):
        result["wires"][fork][port] = key
        result["wires"][key] = {"next": join}
    for k, port in entrances:
        result["wires"][k][port] = fork
    if continuation:
        result["wires"][join] = {"next": next(iter(continuation))}
    validate(result)
    return result, fork


def parallel_regions(flow, post):
    """Validate paired, single-entry regions before lowering to the native tree."""
    nodes, wires = flow["nodes"], flow["wires"]
    owners = {}
    incoming = {key: set() for key in nodes}
    for key, edges in wires.items():
        for dest in edges.values():
            incoming[dest].add(key)
    for key, n in nodes.items():
        if n["kind"] != "parallel":
            continue
        join = n["join"]
        label = title(n)
        if nodes.get(join, {}).get("kind") != "join" or nodes[join].get("parallel") != key:
            raise FlowError(key, label + " · Hiányzó vagy másik csoporthoz tartozó összeváró pont.")
        if join in owners or join not in post[key]:
            raise FlowError(key, label + " · Minden ágnak a saját összeváró pontjába kell érkeznie.")
        owners[join] = key
        seen = set()
        for port in ports(n):
            first = wires[key][port]
            if first == join:
                raise FlowError(key, label + " · Az üres ágba helyezz egy feladatot: " + port)
            region, pending = set(), [first]
            while pending:
                current = pending.pop()
                if current != join and current not in region:
                    region.add(current)
                    pending.extend(targets(flow, current))
            if seen & region:
                raise FlowError(key, label + " · A párhuzamos ágakat csak az összeváró pontnál egyesítsd.")
            for current in region:
                if nodes[current]["kind"] in ("dialogue", "text", "reward"):
                    raise FlowError(current, title(nodes[current]) +
                                    " · A párbeszédet, szövegdobozt és jutalmat a párhuzamos csoport elé vagy az összevárás után helyezd.")
                permitted = region | ({key} if current == first else set())
                if incoming[current] - permitted:
                    raise FlowError(current, label + " · Egy ág belső lépéséhez kívülről érkezik vezeték.")
            seen.update(region)
        if incoming[join] - seen:
            raise FlowError(join, label + " · Az összeváró pontra idegen ág csatlakozik.")
    for key, n in nodes.items():
        if n["kind"] == "join" and owners.get(key) != n["parallel"]:
            raise FlowError(key, title(n) + " · Az összeváró pont párhuzamos csoportja hiányzik.")


def ordered(flow):
    validate(flow)
    nodes = flow["nodes"]
    if len(nodes) == 2:
        raise ValueError("A kezdés és a befejezés közé adj egy lépést.")
    order = TopologicalSorter()
    for key, n in nodes.items():
        order.add(key)
        for port in ports(n):
            dest = flow["wires"].get(key, {}).get(port)
            if not dest:
                raise ValueError(f"Hiányzó vezeték: {title(n)} · {port}.")
            order.add(dest, key)
    try:
        sequence = list(order.static_order())
    except CycleError as error:
        raise ValueError("A gráfban visszacsatolás van.") from error
    reachable = {"start"}
    for key in sequence:
        if key not in reachable:
            raise ValueError("A kezdéstől nem elérhető: " + title(nodes[key]))
        reachable.update(targets(flow, key))
    return sequence


def import_flow(source, graph):
    """Only translate a linear native source when its original nodes can round-trip."""
    by_id = {n["id"]: n for n in graph["nodes"]}
    root = by_id[graph["root"]]
    binding = source["presentation"]["missions"][graph["mission"]]
    texts = source["presentation"]["locales"][source["default_locale"]]
    names = {r["node"]: texts[r["title"]] for r in binding["objectives"]}
    keys = root.get("children", [])
    simple = (
        root["kind"] == "sequence"
        and len(keys) == len(by_id) - 1
        and all(
            by_id[k]["kind"] in ("objective", "reward", "timer")
            and (by_id[k]["kind"] != "objective" or by_id[k]["objective"]["event"] in EVENTS)
            for k in keys
        )
        and not ({"start", "end"} & by_id.keys())
    )
    flow = empty_flow()
    if simple:
        tail = "start"
        for i, k in enumerate(keys, 1):
            old = by_id[k]
            kind = {"objective": "task", "reward": "reward", "timer": "timer"}[old["kind"]]
            n = node(kind, 20 + i * 200, 125, name=names.get(k, TYPES[kind]), original=deepcopy(old))
            if kind == "task":
                n.update(old["objective"])
            if kind == "reward":
                n["bundle"] = deepcopy(graph.get("rewards", {}).get(old["reward"], {}))
            if kind == "timer":
                n["duration"] = old["duration"]
            flow["nodes"][k] = n
            flow["wires"][tail] = {"next": k}
            tail = k
        flow["wires"][tail] = {"next": "end"}
        flow["nodes"]["end"]["x"] = 20 + 200 * (len(keys) + 1)
        return flow
    flow["readonly"] = True
    flow["wires"] = {}
    pending = [(graph["root"], 0)]
    seen = set()
    rows = {}
    while pending:
        k, depth = pending.pop(0)
        if k in seen:
            continue
        seen.add(k)
        raw = by_id[k]
        children = list(raw.get("children", [])) + [a["child"] for a in raw.get("branches", [])]
        if "fallback" in raw:
            children.append(raw["fallback"])
        labels = [str(i + 1) for i in range(len(children))]
        nk = "native." + k
        flow["nodes"][nk] = node(
            "native",
            210 + 190 * depth,
            30 + 98 * rows.get(depth, 0),
            name=names.get(k, raw["kind"]),
            original=raw,
            ports=labels,
        )
        rows[depth] = rows.get(depth, 0) + 1
        flow["wires"][nk] = dict(zip(labels, ("native." + c for c in children)))
        pending.extend((c, depth + 1) for c in children)
    flow["wires"]["start"] = {"next": "native." + graph["root"]}
    del flow["nodes"]["end"]
    return flow


def materialize(source, graph, flow):
    """Compile a single-entry/single-exit flow in a private copy of the package."""
    from quest_modules import expand_flow
    flow, owners = expand_flow(flow)
    try:
        return _materialize_expanded(source, graph, flow)
    except FlowError as error:
        error.node = owners.get(error.node, error.node)
        raise


def _materialize_expanded(source, graph, flow):
    from quest_dungeons import scope_nodes
    dungeon_scope=scope_nodes(flow)
    sequence = ordered(flow)
    nodes = flow["nodes"]
    wires = flow["wires"]
    # A shared continuation executes once, after the selected arm has finished.
    post = {}
    for k in reversed(sequence):
        children = targets(flow, k)
        post[k] = {k} | (set.intersection(*(post[c] for c in children)) if children else set())
    parallel_regions(flow, post)
    for key, n in nodes.items():
        if n["kind"] == "deadline":
            close = n["join"]
            first = wires[key]["body"]
            if first == close or close not in post[first] or nodes[close].get("deadline") != key:
                raise FlowError(key, "Az időkeret minden belső útja a saját lezárójához vezessen.")
    natives = []
    generated = set()

    def emit(n):
        if n["id"] in generated:
            raise ValueError("A kereszteződő ágakat közös folytatásnál egyesítsd.")
        generated.add(n["id"])
        natives.append(n)
        return n["id"]

    old_root = next(n for n in graph["nodes"] if n["id"] == graph["root"])
    binding = source["presentation"]["missions"][graph["mission"]]
    old_labels = {r["node"]: r for r in binding["objectives"]}
    labels = []
    locales = source["presentation"]["locales"]
    default = source["default_locale"]
    rewards = {}
    choices = graph.setdefault("choices", {})
    for old in graph["nodes"]:
        obj = old.get("objective", {})
        if obj.get("event") == "dialogue_choice" and obj.get("subject") == old["id"] + ".reply":
            choices.pop(obj["subject"], None)

    def caption(k, value):
        if len(value.encode("utf-8")) > 4096:
            raise ValueError("A küldetésnaplóban egy lépés szövege legfeljebb 4096 UTF-8 bájt lehet.")
        entry = old_labels.get(k)
        if entry and locales[default][entry["title"]] == value:
            labels.append(entry)
            return
        # Editing an imported caption must preserve other missions using the same text.
        suffix = sha256((graph["mission"] + "|" + k).encode()).hexdigest()[:32]
        key = "studio.label." + suffix
        if entry:
            for texts in locales.values():
                texts[key] = texts.get(entry["title"], value)
        entry = {"node": k, "title": key}
        labels.append(entry)
        for lang, texts in locales.items():
            if lang == default or entry["title"] not in texts:
                texts[entry["title"]] = value

    visited = set()

    def section(k, stop):
        result = []
        while k != stop:
            if k in visited:
                raise ValueError("A részlegesen összefutó ágakat egyetlen közös folytatásnál kösd össze.")
            visited.add(k)
            n = nodes[k]
            kind = n["kind"]
            if kind == "deadline":
                close = n["join"]
                common = next(v for v in sequence if v != k and v in post[k])
                body = section(wires[k]["body"], close)
                body.append(emit({"id":close, "kind":"success"}))
                visited.add(close)
                main = emit({"id":k+".body", "kind":"sequence", "children":body})
                timer = emit({"id":k+".timer", "kind":"timer", "duration":n["duration"]})
                caption(timer, title(n))
                fail = emit({"id":k+".fail", "kind":"failure"})
                timeout = emit({"id":k+".clock", "kind":"sequence", "children":[timer,fail]})
                race = emit({"id":k+".race", "kind":"parallel", "parallel":"first_terminal", "children":[main,timeout]})
                recovered = emit({"id":k+".recovered", "kind":"success"})
                result.append(emit({"id":k+".recover", "kind":"recovery", "children":[race,recovered]}))
                arms = []
                for port, start in (("yes",wires[close]["next"]),("no",wires[k]["timeout"])):
                    ids = section(start, common)
                    arms.append(emit({"id":k+".arm."+port, "kind":"sequence", "children":ids}
                                     if ids else {"id":k+".arm."+port, "kind":"success"}))
                result.append(emit({"id":k+".branch", "kind":"branch", "branches":[
                    {"when":{"op":"node_completed","key":close}, "child":arms[0]}], "fallback":arms[1]}))
                k = common
                continue
            if kind == "deadline_end":
                raise FlowError(k, "Az időkeret lezárójához a saját csoportján át érkezz.")
            if kind == "parallel":
                join = n["join"]
                arms = []
                for port in ports(n):
                    ids = section(wires[k][port], join)
                    arms.append(emit({"id": k + ".arm." + port, "kind": "sequence", "children": ids}))
                result.append(emit({"id": k, "kind": "parallel", "parallel": "all", "children": arms}))
                visited.add(join)
                k = wires[join]["next"]
                continue
            if kind == "join":
                raise ValueError(title(n) + " · Az összeváró pontra a saját párhuzamos csoportján át érkezz.")
            if kind in ("dialogue", "condition"):
                branch_key = k + ".branch"
                out = ports(n)
                if kind == "dialogue":
                    subject = k + ".reply"
                    choices[subject] = out
                    result.append(
                        emit(
                            {
                                "id": k,
                                "kind": "objective",
                                "objective": {"event": "dialogue_choice", "subject": subject, "goal": 1},
                            }
                        )
                    )
                    prompt = (
                        n["speaker"]
                        + " · "
                        + n["line"]
                        + "\n"
                        + "\n".join(f"{p}. {s}" for p, s in zip(out, n["answers"]))
                    )
                    caption(k, prompt)
                    conditions = [{"op": "choice_is", "key": subject, "value": p} for p in out[:-1]]
                else:
                    check_condition(n, nodes, building=True)
                    operands = [{"op": "has_flag", "key": nodes[t]["flag"]}
                                if nodes[t]["kind"] == "state" and nodes[t].get("scope") == "character"
                                else {"op": "node_completed", "key": t} for t in condition_tasks(n)]
                    mode = n.get("mode", "all_of")
                    predicate = {"op": mode, "children": operands}
                    if mode in ("exactly_n", "at_least_n"):
                        predicate["required"] = n["required"]
                    elif len(operands) == 1:
                        predicate = operands[0]
                    conditions = [predicate]
                join = next(v for v in sequence if v != k and v in post[k])
                arm_ids = []
                for p in out:
                    ids = section(wires[k][p], join)
                    aid = k + ".arm." + p
                    arm_ids.append(
                        emit(
                            {"id": aid, "kind": "sequence", "children": ids}
                            if ids
                            else {"id": aid, "kind": "success"}
                        )
                    )
                result.append(
                    emit(
                        {
                            "id": branch_key,
                            "kind": "branch",
                            "branches": [{"when": c, "child": v} for c, v in zip(conditions, arm_ids)],
                            "fallback": arm_ids[-1],
                        }
                    )
                )
                k = join
                continue
            native = deepcopy(n.get("original", {}))
            native["id"] = k
            if kind == "text":
                subject = k + ".reply"
                choices[subject] = ["OK"]
                native.update(
                    kind="objective", objective={"event": "dialogue_choice", "subject": subject, "goal": 1}
                )
            elif kind == "task":
                native.update(
                    kind="objective",
                    objective={
                        **native.get("objective", {}),
                        "event": n["event"],
                        "subject": objective_subject(n["event"], n["subject"]),
                        "goal": n["goal"],
                    },
                )
                if k in dungeon_scope:
                    if "_dungeon" not in flow or n["subject"] == "*" or n["event"] not in ("mob_killed","boss_defeated"):
                        raise FlowError(k,"A kazamatafeladat konkrét ellenfelet és kazamatakötést igényel.")
                    native["objective"]["subject"] = "dungeon."+graph["mission"]+"."+native["objective"]["subject"]
                if "distinct" in n:
                    native["objective"]["distinct"] = n["distinct"]
            elif kind == "reward":
                reward = native.get("reward", k)
                native.update(kind="reward", reward=reward)
                if reward in rewards and rewards[reward] != n["bundle"]:
                    raise ValueError("Két jutalomlépés eltérően módosítana egy közös jutalomcsomagot.")
                rewards[reward] = deepcopy(n["bundle"])
            elif kind == "timer":
                native.update(kind="timer", duration=n["duration"])
            elif kind == "state":
                native.update(kind="success")
                if n.get("scope") == "character":
                    native["completion_flags"] = [n["flag"]]
            elif kind == "fail":
                native.update(kind="failure")
            elif kind == "dungeon_entry":
                native.update(kind="objective", objective={"event":"area_discovered", "subject":"dungeon."+graph["mission"]+".entered", "goal":1})
            else:
                raise ValueError("Nem fordítható lépés: " + title(n))
            result.append(emit(native))
            if kind != "state":
                caption(k, n["speaker"] + " · " + n["line"] if kind == "text" else title(n))
            k = wires[k]["next"]
        return result

    children = section(wires["start"]["next"], "end")
    emit({**old_root, "kind": "sequence", "children": children})
    graph["nodes"] = natives
    graph["rewards"] = rewards
    binding["objectives"] = labels


def task_flag(graph, key):
    from mission_source import done_flag

    return done_flag(graph["mission"] + "." + key)


def package_source(source, board):
    result = deepcopy(source)
    for graph in result["missions"]:
        flow = board["cards"].get(graph["mission"], {}).get("flow")
        if flow:
            try:
                materialize(result, graph, flow)
            except ValueError as error:
                label = result["presentation"]["missions"][graph["mission"]]["title"]
                name = result["presentation"]["locales"][result["default_locale"]][label]
                raise ValueError(f"{name} · {error}") from error
    return result


def example_flow():
    f = empty_flow()
    talk, hunt, report, big, small = (fresh_id() for _ in range(5))
    f["nodes"] = {
        "start": node("start", 15, 142),
        talk: node(
            "dialogue",
            221,
            142,
            name="A kapitány kérése",
            speaker="Kapitány",
            portrait="kaldor",
            line="A farkasok a határig merészkedtek. Visszaszorítod őket, vagy inkább hírt viszel az őrnek?",
            answers=["Megkeresem a farkasokat.", "Beszélek az őrrel."],
        ),
        hunt: node(
            "task", 452, 58, name="Farkasok a határnál", event="mob_killed", subject="mob.103", goal=10
        ),
        report: node(
            "task", 452, 242, name="Jelentés az őrnek", event="npc_interacted", subject="npc.20374", goal=1
        ),
        big: node(
            "reward", 675, 58, name="A vadász jutalma", bundle={"schema": 3, "experience": 500, "gold": 1000}
        ),
        small: node(
            "reward", 675, 242, name="A hírvivő jutalma", bundle={"schema": 3, "experience": 100, "gold": 250}
        ),
        "end": node("end", 891, 142),
    }
    f["wires"] = {
        "start": {"next": talk},
        talk: {"A": hunt, "B": report},
        hunt: {"next": big},
        report: {"next": small},
        big: {"next": "end"},
        small: {"next": "end"},
    }
    return f
