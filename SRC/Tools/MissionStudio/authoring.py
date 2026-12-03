"""Quick authoring operations; independent of Tk and of the gameplay runtime."""
from copy import deepcopy
from dataclasses import dataclass
from graphlib import CycleError, TopologicalSorter
from uuid import uuid4

from campaign import place_missing
from mission_source import new_mission, objective_subject
from quest_assets import change_stack
from quest_flow import (answer_ids, condition_tasks, empty_flow, fresh_id, import_flow, materialize,
                        node, ports, title, validate)


class History:
    """Whole-document undo, including campaign gates, admissions and source text."""
    def __init__(self, state, limit=50):
        self.limit = limit
        self.states = [deepcopy(state)]
        self.index = 0

    @property
    def can_undo(self):
        return self.index > 0

    @property
    def can_redo(self):
        return self.index + 1 < len(self.states)

    def record(self, state):
        if state == self.states[self.index]:
            return False
        del self.states[self.index + 1:]
        self.states.append(deepcopy(state))
        if len(self.states) > self.limit + 1:
            self.states.pop(0)
        self.index = len(self.states) - 1
        return True

    def step(self, direction):
        index = self.index + direction
        if direction not in (-1, 1) or not 0 <= index < len(self.states):
            return None
        self.index = index
        return deepcopy(self.states[index])


def copy_fragment(flow, selected):
    if flow.get("readonly"):
        raise ValueError("Ez az importált gráf csak olvasható.")
    keys = set(selected) - {"start", "end"}
    if not keys or not keys <= flow["nodes"].keys():
        raise ValueError("Jelöld ki a másolandó lépéseket. Ctrl+kattintással többet is kijelölhetsz.")
    for key in list(keys):
        n = flow["nodes"][key]
        if n["kind"] in ("deadline","deadline_end"):
            fork=key if n["kind"]=="deadline" else n["deadline"]
            close=flow["nodes"][fork]["join"]
            common=flow["wires"].get(close,{}).get("next")
            seen={fork,close}
            for first,stop in ((flow["wires"][fork].get("body"),close),
                               (flow["wires"][fork].get("timeout"),common)):
                pending=[first] if first else []
                while pending:
                    current=pending.pop()
                    if current!=stop and current not in seen:
                        seen.add(current)
                        pending.extend(flow["wires"].get(current,{}).values())
            keys.update(seen)
        if n["kind"] in ("parallel", "join"):
            fork = key if n["kind"] == "parallel" else n["parallel"]
            join = flow["nodes"][fork]["join"]
            pending = [fork]
            seen = set()
            while pending:
                current = pending.pop()
                if current not in seen:
                    seen.add(current)
                    if current != join:
                        pending.extend(flow["wires"].get(current, {}).values())
            keys.update(seen | {join})
    for key in keys:
        n = flow["nodes"][key]
        if n["kind"] == "condition" and set(condition_tasks(n)) - keys:
            raise ValueError("A feltétellel együtt jelöld ki a hivatkozott feladatokat is.")
    return deepcopy({"nodes": {k: n for k, n in flow["nodes"].items() if k in keys},
                     "wires": {k: {p: d for p, d in edges.items() if d in keys}
                               for k, edges in flow["wires"].items() if k in keys}})


def paste_fragment(flow, fragment, position):
    if flow.get("readonly"):
        raise ValueError("Ez az importált gráf csak olvasható.")
    if len(flow["nodes"]) + len(fragment["nodes"]) > 512:
        raise ValueError("Egy gráf legfeljebb 512 csomópontot tartalmazhat.")
    candidate = deepcopy(flow)
    ids = {key: fresh_id() for key in fragment["nodes"]}
    ox = min(n["x"] for n in fragment["nodes"].values())
    oy = min(n["y"] for n in fragment["nodes"].values())
    for key, original in fragment["nodes"].items():
        n = deepcopy(original)
        # A copied step receives its own action, story flags and localization IDs.
        n.pop("original", None)
        n["x"], n["y"] = position[0] + n["x"] - ox, position[1] + n["y"] - oy
        if n["kind"] == "condition":
            n["tasks"] = [ids[t] for t in condition_tasks(n)]
            n.pop("test", None)
        if n["kind"] == "parallel":
            n["join"] = ids[n["join"]]
        if n["kind"] == "join":
            n["parallel"] = ids[n["parallel"]]
        if n["kind"] == "deadline":
            n["join"] = ids[n["join"]]
        if n["kind"] == "deadline_end":
            n["deadline"] = ids[n["deadline"]]
        if n["kind"] == "dialogue":
            n["answer_ids"] = [uuid4().hex for _ in answer_ids(n)]
        candidate["nodes"][ids[key]] = n
    for key, edges in fragment["wires"].items():
        candidate["wires"][ids[key]] = {p: ids[d] for p, d in edges.items()}
    validate(candidate)
    return candidate, list(ids.values())


def arrange(flow):
    """Lay out even disconnected drafts, without changing their connections."""
    candidate = deepcopy(flow)
    order = TopologicalSorter()
    for key in flow["nodes"]:
        order.add(key)
    for key, edges in flow["wires"].items():
        for dest in edges.values():
            order.add(dest, key)
    try:
        sequence = list(order.static_order())
    except CycleError as error:
        raise ValueError("A gráfban visszacsatolás van.") from error
    depths, rows = {}, {}
    for key in sequence:
        depth = depths.get(key, 0)
        rows[depth] = rows.get(depth, 0) + 1
        for dest in flow["wires"].get(key, {}).values():
            depths[dest] = max(depths.get(dest, 0), depth + 1)
    sx = min(250, 99000 / max(1, max(depths.values(), default=0)))
    sy = min(215, 99000 / max(1, max(rows.values()) - 1))
    rows = {}
    for key in sequence:
        depth = depths.get(key, 0)
        candidate["nodes"][key].update(x=30 + depth * sx, y=30 + rows.get(depth, 0) * sy)
        rows[depth] = rows.get(depth, 0) + 1
    validate(candidate)
    return candidate


TEMPLATES = {
    "hunt": ("Vadászat", "NPC → szörnyek legyőzése → visszatérés → jutalom"),
    "delivery": ("Gyűjtés és leadás", "NPC → tárgyak gyűjtése → visszatérés → leadás és jutalom"),
    "craft": ("Tárgykészítés", "NPC → tárgyak készítése → visszatérés → jutalom"),
    "talk": ("Hírvivő", "NPC → másik NPC felkeresése → jutalom"),
    "choice": ("Vadászat, gyűjtés és választás", "NPC → vadászat → gyűjtés → választás → leadás és jutalom"),
    "dungeon": ("Időkorlátos kazamata", "NPC → saját kazamata → párhuzamos célok időkerettel → kilépés → jutalom"),
}


def create_from_template(source, board, rules, settings):
    """Build in private copies, committing nothing when parameters are invalid."""
    source, board, rules = deepcopy((source, board, rules))
    if len(source["missions"]) >= 32:
        raise ValueError("Egy játékbeli csomagban legfeljebb 32 küldetés lehet.")
    kind = settings["template"]
    if kind not in TEMPLATES:
        raise ValueError("Válassz küldetéssablont.")
    name, summary = settings["name"].strip(), settings["summary"].strip()
    if not name or not summary:
        raise ValueError("Adj meg küldetésnevet és leírást.")
    if any(len(text.encode("utf-8")) > 4096 or "\0" in text for text in (name, summary)):
        raise ValueError("A név és a leírás legfeljebb 4096 UTF-8 bájt lehet.")
    npc = objective_subject("npc_interacted", settings["npc"])
    npc_id = int(npc.split(".")[1])
    level, count = settings["level"], settings.get("count", 1)
    if type(level) is not int or not 0 <= level <= 255 or type(count) is not int or not 1 <= count <= 50000:
        raise ValueError("A szint 0–255, a darabszám 1–50 000 közötti egész szám lehet.")
    bundle = {"schema": 3}
    for field in ("experience", "gold"):
        value = settings.get(field, 0)
        if type(value) is not int or not 0 <= value <= 2**63 - 1:
            raise ValueError("A jutalom nemnegatív egész szám lehet.")
        bundle[field] = value
    g = new_mission(source, name, summary)
    code = g["mission"]
    rules[code] = [npc_id, level]
    place_missing(board, source, settings.get("act", 0))
    flow = empty_flow()
    flow["wires"] = {}
    chain = []

    def add(kind, **fields):
        key = fresh_id()
        flow["nodes"][key] = node(kind, 0, 0, **fields)
        chain.append(key)
        return key

    speaker = settings.get("speaker") or "Küldetésadó"
    add("text", name="Megbízás", speaker=speaker, speaker_target=npc, line=summary)
    if kind in ("hunt", "choice"):
        target = objective_subject("mob_killed", settings["enemy"])
        add("task", name="Vadászat", event="mob_killed", subject=target, goal=count)
    if kind == "dungeon":
        from quest_modules import builtins, instance
        definition=next(d for d in builtins() if d["id"]=="studio.module.dungeon")
        key=fresh_id()
        pin=instance(definition,0,0)
        for p in definition["parameters"]:
            if p["path"]==["wolves","subject"]: pin["values"][p["id"]]=objective_subject("mob_killed",settings["enemy"])
            if p["path"]==["wolves","goal"]: pin["values"][p["id"]]=count
            if p["path"]==["boss","subject"]: pin["values"][p["id"]]=objective_subject("boss_defeated",settings.get("boss") or "mob.1091")
        if settings.get("dungeon_map") is not None:
            from map_catalog import apply_map
            pin = apply_map(pin, settings["dungeon_map"])
        flow["nodes"][key]=pin
        chain.append(key)
        g["repeatable"]=True
    if kind in ("delivery", "craft", "choice"):
        event = "item_crafted" if kind == "craft" else "item_collected"
        target = objective_subject(event, settings["item"])
        if target == "*":
            raise ValueError("Ehhez a sablonhoz válassz konkrét tárgyat.")
        add("task", name="Tárgykészítés" if kind == "craft" else "Gyűjtés",
            event=event, subject=target, goal=count)
        if kind != "craft":
            change_stack(bundle, target, count, "typed_consume_items")
    target = objective_subject("npc_interacted", settings["target_npc"]) if kind == "talk" else npc
    add("task", name="Hírvivő" if kind == "talk" else "Visszatérés az NPC-hez",
        event="npc_interacted", subject=target, goal=1)
    if kind == "choice":
        branch = add("dialogue", name="Jutalomválasztás", speaker=speaker, speaker_target=npc,
                     line="Melyik jutalmat választod?", answers=["Tapasztalatot kérek.", "Yangot kérek."],
                     answer_ids=[uuid4().hex, uuid4().hex])
        first, second = deepcopy(bundle), deepcopy(bundle)
        first["gold"], second["experience"] = 0, 0
        for port, reward, caption in (("A", first, "Tapasztalatjutalom"), ("B", second, "Yang-jutalom")):
            key = fresh_id()
            flow["nodes"][key] = node("reward", 0, 0, name=caption, bundle=reward)
            flow["wires"].setdefault(branch, {})[port] = key
            flow["wires"][key] = {"next": "end"}
    else:
        add("reward", name="Leadás és jutalom" if kind == "delivery" else "Jutalom", bundle=bundle)
    for before, after in zip(["start", *chain], [*chain, "end"]):
        if before not in flow["wires"]:
            flow["wires"][before] = {"next": after}
    board["cards"][code]["flow"] = arrange(flow)
    if kind == "dungeon":
        from quest_dungeons import runtime_binding
        binding = runtime_binding(board["cards"][code]["flow"])
        if settings.get("dungeon_map") is not None:
            settings["dungeon_map"].validate_binding(binding)
    materialize(source, g, board["cards"][code]["flow"])
    return source, board, rules, code


@dataclass(frozen=True)
class Issue:
    mission: str
    node: str
    message: str


def compiler_diagnostics(message, source, board):
    """Native diagnostics can name a generated node without naming its mission."""
    result = []
    for line in message.splitlines() or [message]:
        code = next((g["mission"] for g in source["missions"] if g["mission"] in line), "")
        selected = ""
        for mission, card in board["cards"].items():
            if code and mission != code:
                continue
            flow=card.get("flow", {})
            keys = (k for k in flow.get("nodes", {}) if k not in ("start", "end"))
            selected = next((k for k in keys if k in line), "")
            if not selected and flow and not flow.get("readonly"):
                try:
                    from quest_modules import expand_flow
                    _,owners=expand_flow(flow)
                    selected=next((owner for key,owner in owners.items() if key in line), "")
                except (ValueError,KeyError,TypeError):
                    pass
            if selected:
                code = mission
                break
        result.append(Issue(code, selected, line))
    return result


def diagnostics(source, board, rules):
    """Collect actionable draft errors instead of stopping at the first loose wire."""
    issues = []
    if not source["missions"]:
        return [Issue("", "", "A csomaghoz adj hozzá legalább egy küldetést.")]
    if len(source["missions"]) > 32:
        issues.append(Issue("", "", "Egy játékbeli csomagban legfeljebb 32 küldetés lehet."))
    for graph in source["missions"]:
        code = graph["mission"]
        npc, level = rules.get(code, (0, 0))
        if type(npc) is not int or not 1 <= npc <= 4294967295 or type(level) is not int or not 0 <= level <= 255:
            issues.append(Issue(code, "start", "Adj meg küldetésadót és 0–255 közötti belépési szintet."))
        flow = board["cards"].get(code, {}).get("flow")
        if flow is None:
            flow = import_flow(source, graph)
        if flow.get("readonly"):
            continue
        before = len(issues)
        for key, n in flow["nodes"].items():
            isolated = empty_flow()
            isolated["nodes"][key] = n
            try:
                validate(isolated)
            except (ValueError, TypeError, KeyError) as error:
                issues.append(Issue(code, key, str(error)))
        if len(issues) != before:
            continue
        try:
            validate(flow)
        except (ValueError, TypeError, KeyError) as error:
            issues.append(Issue(code, "", str(error)))
            continue
        reachable, pending = set(), ["start"]
        while pending:
            key = pending.pop()
            if key not in reachable:
                reachable.add(key)
                pending.extend(flow["wires"].get(key, {}).values())
        for key, n in flow["nodes"].items():
            for port in ports(n):
                if port not in flow["wires"].get(key, {}):
                    issues.append(Issue(code, key, f"Hiányzó vezeték: {title(n)} · {port}."))
            if key not in reachable:
                issues.append(Issue(code, key, "A kezdéstől nem elérhető lépés: " + title(n)))
            if n["kind"] == "condition" and (not condition_tasks(n) or any(
                    flow["nodes"].get(t, {}).get("kind") not in ("task", "state", "module", "deadline_end") for t in condition_tasks(n))):
                issues.append(Issue(code, key, "A feltételhez válassz létező feladatokat."))
        if len(issues) == before:
            try:
                copied = deepcopy(source)
                materialize(copied, next(g for g in copied["missions"] if g["mission"] == code), flow)
                from quest_dungeons import runtime_binding
                runtime_binding(flow)
            except (ValueError, TypeError, KeyError) as error:
                message = str(error)
                key = getattr(error, "node", None) or next((k for k, n in flow["nodes"].items() if title(n) in message
                                                            and k not in ("start", "end")), "start")
                issues.append(Issue(code, key, message))
    return issues
