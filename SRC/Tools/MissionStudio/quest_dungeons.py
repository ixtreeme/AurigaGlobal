"""Derive the native dungeon binding from the exact expanded, parameterized flow."""
from quest_modules import expand_flow


def scope_nodes(flow):
    binding=flow.get("_dungeon")
    if not binding:
        return set()
    close=binding["complete_node"]
    marker=flow["nodes"].get(close,{})
    if marker.get("kind")!="deadline_end":
        raise ValueError("A kazamatamodulhoz pozitív időkeret szükséges.")
    fork=marker["deadline"]
    first=flow["wires"].get(fork,{}).get("body")
    pending=[first] if first else []
    seen=set()
    while pending:
        key=pending.pop()
        if key!=close and key not in seen:
            seen.add(key)
            pending.extend(flow["wires"].get(key,{}).values())
    return seen


def runtime_binding(flow):
    expanded, _ = expand_flow(flow)
    binding = expanded.get("_dungeon")
    if not binding:
        return None
    if any(type(binding.get(k)) is not int or not (1 if k=="map" else 0)<=binding[k]<=9999
           for k in ("map","entry_x","entry_y")):
        raise ValueError("A kazamatához érvényes alaptérkép és helyi belépési koordináták szükségesek.")
    if expanded["nodes"].get(binding["entry_node"],{}).get("kind") != "dungeon_entry":
        raise ValueError("Hiányzik a kazamata belépési pontja.")
    if sum(n["kind"]=="dungeon_entry" for n in expanded["nodes"].values()) != 1:
        raise ValueError("Egy kazamatának egy belépési pontja lehet.")
    if expanded["nodes"].get(binding["complete_node"],{}).get("kind") != "deadline_end":
        raise ValueError("A kazamatamodulhoz pozitív időkeret szükséges.")
    spawns = {}
    scoped=scope_nodes(expanded)
    for key,n in expanded["nodes"].items():
        if key not in scoped or n["kind"] != "task":
            continue
        if n["event"] not in ("mob_killed","boss_defeated") or n["subject"]=="*" or n.get("distinct"):
            raise ValueError("A kazamata céljaihoz konkrét szörnyet vagy főellenséget válassz.")
        race=int(n["subject"].removeprefix("mob."))
        if not 1<=race<=2**31-1:
            raise ValueError("A kazamata ellenfélazonosítója 1–2147483647 lehet.")
        x=n.get("spawn_x",binding["entry_x"]+8+len(spawns)*5)
        y=n.get("spawn_y",binding["entry_y"]+8)
        if any(type(v) is not int or not 0<=v<=9999 for v in (x,y)):
            raise ValueError("Az ellenfelek helyi megjelenési koordinátája 0–9999 lehet.")
        key=(race,x,y)
        spawns[key]=max(spawns.get(key,0),n["goal"])
    if not spawns or sum(spawns.values())>128:
        raise ValueError("A mintakazamata összesen 1–128 ellenfelet hozhat létre.")
    return {**binding,"spawns":[{"race":race,"count":count,"x":x,"y":y}
                               for (race,x,y),count in spawns.items()]}
