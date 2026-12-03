"""Versioned, portable authoring modules; expanded into the existing native graph."""
from copy import deepcopy
from hashlib import sha256
from uuid import uuid4


def parameter_fields(flow):
    """Only expose supported editor fields, never arbitrary JSON/native properties."""
    from quest_flow import title
    rows = []
    for key, n in flow["nodes"].items():
        fields = [("name", "Név", "text", "")] if n["kind"] not in ("start", "end", "join") else []
        if n["kind"] in ("text", "dialogue"):
            fields += [("speaker", "Beszélő", "text", ""), ("line", "Szöveg", "text", "")]
        if n["kind"] == "task":
            fields += [("subject", "Célpont", "target", n["event"]), ("goal", "Darabszám", "count", "")]
            for field,caption in (("spawn_x","Megjelenés X (helyi csempe)"),("spawn_y","Megjelenés Y (helyi csempe)")):
                if field in n:
                    fields.append((field,caption,"coordinate",""))
        if n["kind"] in ("timer","deadline"):
            fields += [("duration", "Várakozás (ms)", "duration", "")]
        if n["kind"] == "reward":
            for field, caption in (("gold", "Yang"), ("experience", "Tapasztalat"), ("gold_cost", "Yang-költség")):
                if field in n["bundle"]:
                    fields.append(("bundle." + field, caption, "amount", ""))
            for role in ("typed_items", "typed_consume_items", "typed_requirements"):
                for i, _ in enumerate(n["bundle"].get(role, [])):
                    fields += [(f"bundle.{role}.{i}", "Tárgy", "item", "item_collected"),
                               (f"bundle.{role}.{i}.count", "Tárgy darabszám", "stack_count", "")]
        for field, caption, kind, event in fields:
            path = [key, *[int(s) if s.isdecimal() else s for s in field.split(".")]]
            ident = "p." + sha256(repr(path).encode()).hexdigest()[:16]
            rows.append({"id": ident, "label": title(n) + " · " + caption, "kind": kind,
                         "path": path, "event": event})
    return rows


def value_at(flow, path, value=None, write=False):
    current = flow["nodes"]
    for key in path[:-1]:
        current = current[key]
    if write:
        current[path[-1]] = value
    return current[path[-1]]


def validate_definition(definition, stack=(), budget=None):
    from quest_flow import ordered
    if (not isinstance(definition, dict) or definition.get("schema") != 1
            or not isinstance(definition.get("id"), str) or not 1 <= len(definition["id"]) <= 96
            or type(definition.get("version")) is not int or not 1 <= definition["version"] <= 2**31-1
            or not isinstance(definition.get("name"), str) or not definition["name"].strip()
            or len(definition["name"]) > 128 or not isinstance(definition.get("description", ""), str)):
        raise ValueError("Érvénytelen modulfejléc.")
    identity = definition["id"]
    duration = definition.get("timeout_ms", 0)
    if type(duration) is not int or not 0 <= duration <= 604800000:
        raise ValueError("A modul időkerete 0–604800000 ms lehet (0: nincs időkorlát).")
    if identity in stack or len(stack) >= 8:
        raise ValueError("Körkörös vagy nyolc szintnél mélyebb modulhivatkozás.")
    flow = definition["flow"]
    if (not isinstance(flow, dict) or not isinstance(flow.get("nodes"), dict)
            or not all(isinstance(n, dict) for n in flow["nodes"].values())):
        raise ValueError("Érvénytelen modulgráf.")
    budget = [4096] if budget is None else budget
    budget[0] -= len(flow.get("nodes", {}))
    if budget[0] < 0:
        raise ValueError("A moduldefiníciók összesen legfeljebb 4096 lépést tartalmazhatnak.")
    # Validate nested pins with one shared recursion stack before the graph validator.
    for n in flow.get("nodes", {}).values():
        if n.get("kind") == "module":
            validate_definition(n["definition"], (*stack, identity), budget)
    ordered(flow)
    allowed = {p["id"]: p for p in parameter_fields(flow)}
    params = definition.get("parameters")
    if (not isinstance(params, list) or len(params) > 64 or any(p not in allowed.values() for p in params)
            or len({p["id"] for p in params}) != len(params)):
        raise ValueError("A modul legfeljebb 64 támogatott, különböző paramétert tartalmazhat.")


def configured_flow(instance):
    definition = instance["definition"]
    validate_definition(definition)
    values = instance.get("values", {})
    params = {p["id"]: p for p in definition["parameters"]}
    if not isinstance(values, dict) or values.keys() - params.keys():
        raise ValueError("A modulpéldány ismeretlen paramétert tartalmaz.")
    flow = deepcopy(definition["flow"])
    for key, value in values.items():
        p = params[key]
        kind = p["kind"]
        if kind in ("text", "target", "item"):
            if not isinstance(value, str) or not value.strip() or len(value.encode("utf-8")) > 4096:
                raise ValueError(p["label"] + " · Nem üres, legfeljebb 4096 bájtos szöveg szükséges.")
        elif type(value) is not int or not (1 if kind in ("count", "stack_count", "duration") else 0) <= value <= (
                2**63-1 if kind in ("duration", "amount") else 50000 if kind == "stack_count" else 9999 if kind=="coordinate" else 1_000_000_000):
            raise ValueError(p["label"] + " · Érvénytelen egész szám.")
        if kind == "item":
            from mission_source import objective_subject
            value = objective_subject("item_collected", value)
            _, category, local, level = value.split(".")
            value = {**value_at(flow, p["path"]), "category": int(category), "local": int(local), "level": int(level)}
        value_at(flow, p["path"], value, True)
        if p["path"][-1] == "subject":
            flow["nodes"][p["path"][0]].pop("subject_name", None)
    return flow


def capture(flow, selected, name, description="", identity=None, version=1):
    from authoring import copy_fragment
    from quest_flow import empty_flow, node, ordered, ports
    fragment = copy_fragment(flow, selected)
    keys = set(fragment["nodes"])
    incoming = {d for edges in fragment["wires"].values() for d in edges.values()}
    entries = keys - incoming
    outgoing = [(k, p) for k in keys for p in ports(fragment["nodes"][k])
                if p not in fragment["wires"].get(k, {})]
    outside_entries = {d for k, edges in flow["wires"].items() if k not in keys for d in edges.values() if d in keys}
    destinations = {flow["wires"].get(k, {}).get(p) for k, p in outgoing}
    if (len(entries) != 1 or not outgoing or outside_entries - entries or len(destinations) != 1):
        raise ValueError("A modulnak egy belépési pont és egy közös folytatás kell. Jelöld ki a teljes részfolyamatot.")
    result = empty_flow()
    result["nodes"].update(fragment["nodes"])
    result["wires"] = fragment["wires"]
    result["wires"]["start"] = {"next": next(iter(entries))}
    for key, port in outgoing:
        result["wires"].setdefault(key, {})[port] = "end"
    for n in result["nodes"].values():
        n.pop("original", None)
        if n["kind"] not in ("start", "end", "join"):
            from quest_flow import title
            n.setdefault("name", title(n))
    ordered(result)
    definition = {"schema": 1, "id": identity or "module." + uuid4().hex, "version": version,
                  "name": name, "description": description, "flow": result,
                  "parameters": parameter_fields(result)[:64]}
    validate_definition(definition)
    return definition


def instance(definition, x=260, y=100):
    from quest_flow import node
    validate_definition(definition)
    return node("module", x, y, name=definition["name"], definition=deepcopy(definition), values={},
                timeout_ms=definition.get("timeout_ms", 0))


def expand_flow(flow):
    """Deterministic isolated identities, including actions, choices, flags and text IDs."""
    from quest_flow import FlowError, validate
    result = deepcopy(flow)
    owners = {k: k for k in result["nodes"]}
    pending = [k for k, n in result["nodes"].items() if n["kind"] == "module"]
    while pending:
        key = pending.pop(0)
        n = result["nodes"][key]
        try:
            inner = configured_flow(n)
            mapping = {i: "m." + sha256((key + "|" + i).encode()).hexdigest()[:32]
                       for i in inner["nodes"] if i not in ("start", "end")}
            # An exit marker makes module completion addressable inside this run.
            mapping["end"] = key
            entry = mapping[inner["wires"]["start"]["next"]]
            for edges in result["wires"].values():
                for port, dest in list(edges.items()):
                    if dest == key:
                        edges[port] = entry
            result["nodes"][key] = {"kind": "state", "scope": "run", "name": n.get("name", n["definition"]["name"]),
                                     "x": n["x"], "y": n["y"]}
            duration = n.get("timeout_ms", n["definition"].get("timeout_ms", 0))
            if type(duration) is not int or not 0 <= duration <= 604800000:
                raise ValueError("A modul időkerete 0–604800000 ms lehet.")
            if duration:
                limit = "m." + sha256((key + "|deadline").encode()).hexdigest()[:32]
                failed = limit + ".failed"
                result["nodes"][limit] = {"kind":"deadline", "name": n.get("name", "Modul") + " · időkeret",
                    "duration":duration, "join":key, "x":n["x"]-100, "y":n["y"]}
                result["nodes"][failed] = {"kind":"fail", "name":"Lejárt az időkeret", "x":n["x"], "y":n["y"]+180}
                result["nodes"][key].update(kind="deadline_end", deadline=limit)
                for edges in result["wires"].values():
                    for port, dest in list(edges.items()):
                        if dest == entry:
                            edges[port] = limit
                result["wires"][limit] = {"body":entry, "timeout":failed}
                result["wires"][failed] = deepcopy(result["wires"].get(key, {"next":"end"}))
                owners[limit] = owners[failed] = owners[key]
                entry = limit
            dungeon = n.get("dungeon", n["definition"].get("dungeon"))
            if dungeon:
                if "_dungeon" in result:
                    raise ValueError("Egy küldetés egy kazamatapéldányt vezérelhet.")
                enter = "m." + sha256((key + "|enter").encode()).hexdigest()[:32]
                for edges in result["wires"].values():
                    for port, dest in list(edges.items()):
                        if dest == entry:
                            edges[port] = enter
                result["nodes"][enter] = {"kind":"dungeon_entry", "name":"Belépés a kazamatába", "x":n["x"]-200,"y":n["y"]}
                result["wires"][enter] = {"next":entry}
                result["_dungeon"] = {**deepcopy(dungeon), "entry_node":enter, "complete_node":key}
                owners[enter] = owners[key]
            for ident, original in inner["nodes"].items():
                if ident in ("start", "end"):
                    continue
                copied = deepcopy(original)
                copied.pop("original", None)
                if copied["kind"] == "condition":
                    from quest_flow import condition_tasks
                    copied["tasks"] = [mapping[t] for t in condition_tasks(copied)]
                    copied.pop("test", None)
                if copied["kind"] == "parallel":
                    copied["join"] = mapping[copied["join"]]
                if copied["kind"] == "join":
                    copied["parallel"] = mapping[copied["parallel"]]
                if copied["kind"] == "deadline":
                    copied["join"] = mapping[copied["join"]]
                if copied["kind"] == "deadline_end":
                    copied["deadline"] = mapping[copied["deadline"]]
                result["nodes"][mapping[ident]] = copied
                result["wires"][mapping[ident]] = {p: mapping[d] for p, d in inner["wires"].get(ident, {}).items()}
                owners[mapping[ident]] = owners[key]
                if copied["kind"] == "module":
                    pending.append(mapping[ident])
            if len(result["nodes"]) > 512:
                raise ValueError("A kibontott küldetés legfeljebb 512 lépést tartalmazhat.")
        except (ValueError, KeyError, TypeError) as error:
            raise FlowError(owners[key], n.get("name", "Modul") + " · " + str(error)) from error
    validate(result)
    return result, owners


def unpack(flow, key):
    """Keep the instance's native identities and translations when making it editable."""
    from quest_flow import node
    if flow["nodes"][key]["kind"] != "module":
        raise ValueError("Válassz modulpéldányt.")
    # Expand only this pin; leave unrelated instances collapsed.
    isolated = {"version": 1, "nodes": {"start": node("start", 0, 0), "end": node("end", 600, 0),
                                        key: deepcopy(flow["nodes"][key])},
                "wires": {"start": {"next": key}, key: {"next": "end"}}}
    expanded, _ = expand_flow(isolated)
    result = deepcopy(flow)
    if "_dungeon" in expanded:
        result["_dungeon"] = expanded["_dungeon"]
    entry = expanded["wires"]["start"]["next"]
    for edges in result["wires"].values():
        for port, dest in list(edges.items()):
            if dest == key:
                edges[port] = entry
    for ident, n in expanded["nodes"].items():
        if ident not in ("start", "end"):
            result["nodes"][ident] = n
            if ident != key:
                result["wires"][ident] = expanded["wires"][ident]
    return result, entry


def builtins():
    from quest_flow import empty_flow, node
    f = empty_flow()
    f["nodes"].update({
        "contact": node("task", 200, 100, name="Szolgáltató felkeresése", event="npc_interacted", subject="npc.20011", goal=1),
        "delay": node("timer", 430, 100, name="Elkészítési idő", duration=1000),
        "exchange": node("reward", 660, 100, name="Tárgyak leadása és ellenérték", bundle={"schema": 3,
            "typed_consume_items": [{"category": 6, "local": 1, "level": 0, "count": 5}], "gold": 1000}),
    })
    f["wires"] = {"start": {"next": "contact"}, "contact": {"next": "delay"},
                  "delay": {"next": "exchange"}, "exchange": {"next": "end"}}
    # Typed item keys use the exact existing reward schema; no legacy item-ID inference.
    definition = capture(f, {"contact", "delay", "exchange"}, "NPC-s tárgycsere",
                         "NPC felkeresése → várakozás → tárgyleadás és Yang egyetlen tranzakcióban.",
                         "studio.module.npc_exchange")
    from quest_flow import group_parallel
    hunt = empty_flow()
    hunt["nodes"].update({
        "wolves":node("task",220,20,name="A falka legyőzése",event="mob_killed",subject="mob.103",goal=5,spawn_x=142,spawn_y=184),
        "boss":node("task",220,220,name="A főellenség legyőzése",event="boss_defeated",subject="mob.1091",goal=1,spawn_x=147,spawn_y=184)})
    hunt["wires"]={"start":{"next":"wolves"},"wolves":{"next":"boss"},"boss":{"next":"end"}}
    hunt, fork = group_parallel(hunt, {"wolves","boss"})
    # Stable built-in identities are essential for locale/version pins across launches.
    join = hunt["nodes"][fork]["join"]
    remap = {fork:"parallel", join:"join"}
    hunt["nodes"] = {remap.get(k,k): {**v, **({"join":"join"} if k==fork else {"parallel":"parallel"} if k==join else {})}
                       for k,v in hunt["nodes"].items()}
    hunt["wires"] = {remap.get(k,k):{p:remap.get(v,v) for p,v in edges.items()} for k,edges in hunt["wires"].items()}
    challenge = capture(hunt, {"parallel"}, "Időkorlátos kazamata", "Saját térképpéldány, párhuzamos célok, időkeret és biztonságos kilépés.",
                        "studio.module.dungeon", version=2)
    challenge["timeout_ms"] = 300000
    # Map 1 in this deployment is the 512x512 daily-boss arena. Use its town
    # point and verified walkable combat cells, not the legacy village entry.
    challenge["dungeon"] = {"map":1, "entry_x":134, "entry_y":176}
    return [definition, challenge]
