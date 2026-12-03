"""Quick-authoring regression tests; --ui also exercises real Tk callbacks."""
import argparse
from copy import deepcopy
import importlib.machinery
import importlib.util
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

PARSER = argparse.ArgumentParser()
PARSER.add_argument("--compiler")
PARSER.add_argument("--map-ecs-compiler")
PARSER.add_argument("--ui", action="store_true")
PARSER.add_argument("--parallel-output", type=Path)
PARSER.add_argument("--runtime", type=Path)
PARSER.add_argument("--systems-runtime", type=Path)
PARSER.add_argument("--systems-output", type=Path)
PARSER.add_argument("--dungeon-runtime", type=Path)
PARSER.add_argument("--dungeon-output", type=Path)
ARGS, REST = PARSER.parse_known_args()
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "SRC/Tools/MissionStudio"))

from authoring import History, TEMPLATES, arrange, compiler_diagnostics, copy_fragment, create_from_template, diagnostics, paste_fragment
from campaign import empty_board, set_link
from mission_source import build_draft, new_mission, new_package, read_json, save_draft
from quest_flow import condition_tasks, example_flow, fresh_id, materialize, node, package_source, validate
from quest_flow import add_parallel_branch, empty_flow, group_parallel, make_parallel, drop_node, ports, set_parallel_branch_count
from quest_preview import FlowPreview
from quest_modules import builtins, capture, configured_flow, expand_flow, instance, unpack, validate_definition


def settings(template="choice"):
    return dict(template=template, name="Az őrség próbája", summary="Vadászd le az ellenfeleket, és hozd el az anyagot!",
                npc="npc.9003", enemy="mob.101", boss="mob.1091", item="item.6.1.0", target_npc="npc.9004",
                level=1, count=3, experience=120, gold=250)


def document(template="choice"):
    source, board, rules, code = create_from_template(new_package(), empty_board(), {}, settings(template))
    return dict(source=source, campaign=board, admissions=rules), code


def map_fixture(root):
    folder = root / "data/map"
    save_draft(folder / "index.json", {"maps": [{"index": 1, "name": "arena"}, {"index": 41, "name": "main"}]})
    for name, size, base, spawn in (("arena", [2, 2], [1177600, 409600], [134, 176]),
                                   ("main", [5, 5], [921600, 204800], [700, 700])):
        save_draft(folder / name / "setting.json", {"cell_scale": 200, "map_size": size, "base_position": base})
        save_draft(folder / name / "town.json", {"spawn": spawn, "empire_spawn": [[1, 1], [2, 2], [3, 3]]})
    return folder


def parallel_document():
    source, board = new_package(), empty_board()
    g = new_mission(source, "Szörnyek elszabadulása", "Győzd le mindkét ellenfelet, majd térj vissza Urielhez.")
    from campaign import place_missing
    place_missing(board, source)
    flow = empty_flow()
    flow["nodes"].update({
        "hunt": node("task", 250, 20, name="Fekete ork", event="mob_killed", subject="mob.636", goal=5),
        "boss": node("task", 250, 220, name="Démon király", event="boss_defeated", subject="mob.1091", goal=1),
        "report": node("task", 800, 100, name="Visszatérés Urielhez", event="npc_interacted", subject="npc.20011", goal=1),
        "reward": node("reward", 1050, 100, bundle={"schema": 3, "gold": 1000}),
    })
    flow["wires"].update({"start": {"next": "hunt"}, "hunt": {"next": "boss"},
                          "boss": {"next": "report"}, "report": {"next": "reward"}, "reward": {"next": "end"}})
    flow, fork = group_parallel(flow, {"hunt", "boss"})
    board["cards"][g["mission"]]["flow"] = flow
    return source, board, {g["mission"]: [20011, 1]}, g, flow, fork


def systems_document():
    from campaign import place_missing
    source, board = new_package(), empty_board()
    g = new_mission(source, "Két NPC szolgáltatása", "Két külön paraméterezett tárgycsere és tartós mérföldkő.")
    g["repeatable"] = True
    place_missing(board, source)
    flow = empty_flow()
    definition = builtins()[0]
    first, second = instance(definition, 250, 100), instance(definition, 500, 100)
    for p in definition["parameters"]:
        if p["path"] == ["contact", "subject"]: second["values"][p["id"]] = "npc.20012"
        if p["path"] == ["delay", "duration"]: second["values"][p["id"]] = 2000
        if p["path"] == ["exchange", "bundle", "gold"]: second["values"][p["id"]] = 700
        if p["path"][-1] == "count": second["values"][p["id"]] = 2
    flow["nodes"].update({
        "first": first, "second": second,
        "stale": node("condition", 50, 100, tasks=["first"], mode="all_of"),
        "bad": node("task", 250, 350, name="Hibás korábbi állapot", event="npc_interacted", subject="npc.99999", goal=1),
        "milestone": node("state", 750, 100, name="Szolgáltatás feloldva", scope="character", flag="story.service_unlocked"),
        "check": node("condition", 950, 100, tasks=["first", "second", "milestone"], mode="all_of"),
        "report": node("task", 1150, 100, name="Jelentés", event="npc_interacted", subject="npc.20013", goal=1),
    })
    flow["wires"] = {"start": {"next": "stale"}, "stale": {"yes": "bad", "no": "first"},
        "bad": {"next": "end"}, "first": {"next": "second"}, "second": {"next": "milestone"},
        "milestone": {"next": "check"}, "check": {"yes": "report", "no": "end"}, "report": {"next": "end"}}
    board["cards"][g["mission"]]["flow"] = flow
    board["module_library"] = [deepcopy(definition)]
    return source, board, {g["mission"]: [20011, 1]}, g, flow


class AuthoringTests(unittest.TestCase):
    def test_unpacked_dungeon_new_parallel_task_is_automatically_scoped_and_spawned(self):
        from quest_assets import Asset,apply_drop
        from quest_dungeons import runtime_binding
        state,code=document("dungeon")
        flow=state["campaign"]["cards"][code]["flow"]
        key=next(k for k,n in flow["nodes"].items() if n["kind"]=="module")
        flow,_=unpack(flow,key)
        fork=next(k for k,n in flow["nodes"].items() if n["kind"]=="parallel")
        added=apply_drop(flow,Asset("enemy","Új célpont","mob.636"),(200,400),target=fork)
        binding=runtime_binding(flow)
        self.assertEqual(len(binding["spawns"]),3)
        self.assertEqual(sum(s["count"] for s in binding["spawns"]),5)
        state["campaign"]["cards"][code]["flow"]=flow
        compiled=package_source(state["source"],state["campaign"])
        raw=next(n for n in compiled["missions"][0]["nodes"] if n["id"]==added)
        self.assertEqual(raw["objective"]["subject"],"dungeon."+code+".mob.636")

    @unittest.skipUnless(ARGS.compiler,"Pass --compiler for dungeon integration")
    def test_dungeon_package_runtime_and_editor_roundtrip(self):
        import subprocess
        state,code=document("dungeon")
        with tempfile.TemporaryDirectory() as temporary:
            output=ARGS.dungeon_output or Path(temporary)
            result=build_draft(ARGS.compiler,state["source"],state["admissions"],output,state["campaign"])
            compiled=read_json(result/"forras.json")
            board=read_json(result/"kampanyterv.json")["campaign"]
            self.assertEqual(package_source(compiled,board),compiled)
            runtime=read_json(result/"typed_mission_runtime.json")
            self.assertIn("dungeon",runtime["missions"][0])
            if ARGS.dungeon_runtime:
                run=subprocess.run([str(ARGS.dungeon_runtime),str(result/"mission.aurmission"),str(result/"typed_mission_runtime.json"),str(output/"native-dungeon.json")],capture_output=True,text=True)
                self.assertEqual(run.returncode,0,run.stdout+run.stderr)
                evidence=read_json(output/"native-dungeon.json")
                self.assertGreater(evidence["checks"],40)
                self.assertIn("timeout",{s["stage"] for s in evidence["snapshots"]})

    def test_dungeon_module_preview_deadline_and_scoped_spawn_contract(self):
        from quest_dungeons import runtime_binding
        state,code=document("dungeon")
        flow=state["campaign"]["cards"][code]["flow"]
        binding=runtime_binding(flow)
        self.assertEqual({s["race"]:s["count"] for s in binding["spawns"]},{101:3,1091:1})
        self.assertEqual((binding["map"],binding["entry_x"],binding["entry_y"]),(1,134,176))
        for timeout in (False,True):
            preview=FlowPreview(flow)
            preview.advance(next(iter(preview.active))) # briefing
            preview.advance(next(iter(preview.active))) # authoritative entry, manually acknowledged here
            self.assertEqual(len(preview.active),2)
            self.assertEqual(len(preview.deadlines),1)
            if timeout:
                preview.expire(next(iter(preview.deadlines)))
                self.assertTrue(preview.finished)
                self.assertEqual(preview.outcome,"failed")
                self.assertFalse(preview.active)
            else:
                for task in list(preview.active): preview.advance(task)
                self.assertFalse(preview.deadlines)
                self.assertEqual(len(preview.active),1)
                self.assertEqual(preview.flow["nodes"][next(iter(preview.active))]["event"],"npc_interacted")

    def test_modules_have_stable_isolated_actions_and_pinned_parameters(self):
        source, board, rules, g, flow = systems_document()
        before = deepcopy((source, board))
        expanded, owners = expand_flow(flow)
        self.assertEqual(expand_flow(flow)[0], expanded)
        rewards = [(k, n) for k, n in expanded["nodes"].items() if n["kind"] == "reward"]
        self.assertEqual(len({k for k, _ in rewards}), 2)
        self.assertEqual(sorted(n["bundle"]["gold"] for _, n in rewards), [700, 1000])
        self.assertEqual(sorted(n["bundle"]["typed_consume_items"][0]["count"] for _, n in rewards), [2, 5])
        board["module_library"][0]["flow"]["nodes"]["exchange"]["bundle"]["gold"] = 9999
        self.assertEqual(expand_flow(flow)[0], expanded)
        self.assertEqual(source, before[0])
        self.assertEqual({owners[k] for k, _ in rewards}, {"first", "second"})
        self.assertEqual(diagnostics(source, board, rules), [])

    def test_module_unpack_copy_and_locale_ids_remain_correct(self):
        from mission_locales import localize
        source, board, rules, g, flow = systems_document()
        compiled = package_source(source, board)
        _, texts = localize(compiled, board)
        expanded_before, _ = expand_flow(flow)
        editable, entry = unpack(flow, "first")
        self.assertNotEqual(entry, "first")
        expanded_after, _ = expand_flow(editable)
        self.assertEqual(expanded_before["nodes"], expanded_after["nodes"])
        self.assertEqual(expanded_before["wires"], expanded_after["wires"])
        board["cards"][g["mission"]]["flow"] = editable
        self.assertEqual(localize(package_source(source, board), board)[1], texts)
        fragment = copy_fragment(flow, {"first"})
        copied, keys = paste_fragment(flow, fragment, (500, 500))
        duplicate = keys[0]
        copied["wires"][duplicate] = {"next": "end"}
        expanded, owners = expand_flow(copied)
        self.assertEqual(sum(n["kind"] == "reward" for n in expanded["nodes"].values()), 3)
        self.assertEqual({owners[k] for k, n in expanded["nodes"].items() if n["kind"] == "reward"}, {"first", "second", duplicate})

    def test_module_capture_rejects_external_references_cycles_and_invalid_parameters(self):
        source, board, rules, g, flow = systems_document()
        with self.assertRaises(ValueError): capture(flow, {"check"}, "Hiányos")
        with self.assertRaises(ValueError): capture(flow, {"first", "report"}, "Két belépés")
        definition = capture(flow, {"first", "second", "milestone"}, "Két szolgáltató")
        validate_definition(definition)
        nested = empty_flow()
        nested["nodes"]["nested"] = instance(definition)
        nested["wires"] = {"start": {"next": "nested"}, "nested": {"next": "end"}}
        self.assertFalse(any(n["kind"] == "module" for n in expand_flow(nested)[0]["nodes"].values()))
        definition["id"] = builtins()[0]["id"]
        with self.assertRaisesRegex(ValueError, "Körkörös"): validate_definition(definition)
        pin = instance(builtins()[0])
        param = next(p for p in pin["definition"]["parameters"] if p["path"] == ["delay", "duration"])
        pin["values"][param["id"]] = -1
        with self.assertRaises(ValueError): configured_flow(pin)
        pin["values"] = {"unknown": 1}
        with self.assertRaises(ValueError): configured_flow(pin)

    def test_modules_manual_preview_runs_inner_steps_and_scoped_state(self):
        source, board, rules, g, flow = systems_document()
        preview = FlowPreview(flow)
        owners = []
        while not preview.finished:
            key = next(iter(preview.active))
            self.assertNotEqual(key, "bad")
            owners.append(preview.owners[key])
            preview.advance(key)
        self.assertEqual(owners, ["first"]*3 + ["second"]*3 + ["report"])
        self.assertIn("story.service_unlocked", preview.flags)
        self.assertTrue({"first", "second", "milestone"} <= preview.completed)

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for systems package integration")
    def test_systems_package_native_runtime_and_reopen(self):
        import subprocess
        source, board, rules, g, flow = systems_document()
        with tempfile.TemporaryDirectory() as temporary:
            output = ARGS.systems_output or Path(temporary)
            result = build_draft(ARGS.compiler, source, rules, output, board)
            reopened = read_json(result / "forras.json")
            saved_board = read_json(result / "kampanyterv.json")["campaign"]
            self.assertEqual(package_source(reopened, saved_board), reopened)
            if ARGS.systems_runtime:
                package = next(result.glob("*.aurmission"))
                run = subprocess.run([str(ARGS.systems_runtime), str(package), str(output / "native-systems.json")], capture_output=True, text=True)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                native = read_json(output / "native-systems.json")
                self.assertGreaterEqual(native["checks"], 45)
                self.assertEqual(len(native["snapshots"]), 10)

    def test_six_and_sixteen_parallel_tasks_use_one_pair_and_all_gate_the_continuation(self):
        from quest_assets import Asset, apply_drop
        for count in (6, 16):
            with self.subTest(count=count):
                source, board, rules, g, flow, fork = parallel_document()
                join = flow["nodes"][fork]["join"]
                for i in range(count - 2):
                    apply_drop(flow, Asset("enemy", "Új vadászat", f"mob.{50000 + i}"), (400, 400 + i * 120), target=fork)
                self.assertEqual(len(ports(flow["nodes"][fork])), count)
                self.assertEqual(sum(n["kind"] == "parallel" for n in flow["nodes"].values()), 1)
                self.assertEqual(sum(n["kind"] == "join" for n in flow["nodes"].values()), 1)
                preview = FlowPreview(flow)
                keys = list(preview.active)
                self.assertEqual(len(keys), count)
                for key in reversed(keys[1:]):
                    preview.advance(key)
                    self.assertNotIn("report", preview.active)
                preview.advance(keys[0])
                self.assertEqual(set(preview.active), {"report"})
                self.assertEqual(flow["nodes"][fork]["join"], join)
                if count == 16:
                    before = deepcopy(flow)
                    with self.assertRaises(ValueError):
                        apply_drop(flow, Asset("step", "Feladat", "task"), (400, 500), target=fork)
                    self.assertEqual(flow, before)
                if ARGS.compiler:
                    with tempfile.TemporaryDirectory() as temp:
                        result = build_draft(ARGS.compiler, source, rules, Path(temp), board)
                        if ARGS.runtime:
                            import subprocess
                            run = subprocess.run([str(ARGS.runtime), str(result / "mission.aurmission"),
                                                  str(Path(temp) / "native.json")], capture_output=True, text=True, timeout=30)
                            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_parallel_drop_reuses_empty_port_and_attaches_a_detached_existing_task(self):
        from quest_assets import Asset, apply_drop
        source, board, rules, g, flow, fork = parallel_document()
        set_parallel_branch_count(flow, fork, 6)
        join = flow["nodes"][fork]["join"]
        key = apply_drop(flow, Asset("enemy", "Másik vadászat", "mob.102"), (400, 500), target=fork)
        self.assertEqual(len(ports(flow["nodes"][fork])), 6)
        self.assertEqual(flow["wires"][fork]["branch.3"], key)
        self.assertEqual(flow["wires"][key], {"next": join})
        flow["nodes"]["detached"] = node("task", 10, 800, event="mob_killed", subject="mob.103", goal=3)
        flow["wires"]["detached"] = {"next": "report"}
        asset = Asset("taskref", "Meglévő feladat", origin="detached")
        apply_drop(flow, asset, (400, 700), target=fork)
        self.assertEqual(flow["wires"][fork]["branch.4"], "detached")
        self.assertEqual(flow["wires"]["detached"], {"next": join})
        apply_drop(flow, asset, (400, 900), target=fork)
        self.assertEqual(len(ports(flow["nodes"][fork])), 6)
        flow["nodes"]["unrelated"] = node("task", 10, 1000, event="mob_killed", subject="mob.104", goal=1)
        flow["wires"]["unrelated"] = {"next": "detached"}
        before = deepcopy(flow)
        with self.assertRaises(ValueError):
            apply_drop(flow, asset, (400, 900), target=fork)
        self.assertEqual(flow, before)

    def test_parallel_branch_count_keeps_connected_tasks_and_rejects_overflow(self):
        source, board, rules, g, flow, fork = parallel_document()
        set_parallel_branch_count(flow, fork, 6)
        self.assertEqual(len(ports(flow["nodes"][fork])), 6)
        set_parallel_branch_count(flow, fork, 2)
        before = deepcopy(flow)
        for count in (1, 17):
            with self.assertRaises(ValueError):
                set_parallel_branch_count(flow, fork, count)
            self.assertEqual(flow, before)
        from quest_assets import Asset, apply_drop
        apply_drop(flow, Asset("step", "Feladat", "task"), (400, 500), target=fork)
        before = deepcopy(flow)
        with self.assertRaises(ValueError):
            set_parallel_branch_count(flow, fork, 2)
        self.assertEqual(flow, before)

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for the actual C++ package compiler")
    def test_parallel_palette_drop_builds_two_branches_with_an_internal_sequence(self):
        from campaign import place_missing
        from quest_assets import Asset, apply_drop
        source, board = new_package(), empty_board()
        g = new_mission(source, "Párhuzamos minta", "Két ág, az elsőben két egymás utáni lépés.")
        place_missing(board, source)
        flow = empty_flow()
        fork = apply_drop(flow, Asset("step", "Párhuzamos feladatok", "parallel"), (200, 50), edge=("start", "next"))
        first = apply_drop(flow, Asset("enemy", "Fekete ork", "mob.636"), (450, 0), edge=(fork, "branch.1"))
        second = apply_drop(flow, Asset("enemy", "Démon király", "mob.1091"), (450, 200), edge=(fork, "branch.2"))
        follow = apply_drop(flow, Asset("npc", "Uriel", "npc.20011"), (700, 0), edge=(first, "next"))
        board["cards"][g["mission"]]["flow"] = flow
        preview = FlowPreview(flow)
        self.assertEqual(set(preview.active), {first, second})
        preview.advance(first)
        self.assertEqual(set(preview.active), {follow, second})
        preview.advance(second)
        self.assertFalse(preview.finished)
        preview.advance(follow)
        self.assertTrue(preview.finished)
        with tempfile.TemporaryDirectory() as temp:
            result = build_draft(ARGS.compiler, source, {g["mission"]: [20011, 1]}, Path(temp), board)
            self.assertTrue((result / "mission.aurmission").is_file())

    def test_parallel_preview_waits_for_both_orders_and_rejects_early_reward(self):
        for order in (("hunt", "boss"), ("boss", "hunt")):
            source, board, rules, g, flow, fork = parallel_document()
            materialize(source, g, flow)
            parallel = next(n for n in g["nodes"] if n["kind"] == "parallel")
            self.assertEqual(parallel["parallel"], "all")
            self.assertEqual(len(parallel["children"]), 2)
            preview = FlowPreview(flow)
            self.assertEqual(set(preview.active), {"hunt", "boss"})
            with self.assertRaises(ValueError):
                preview.advance("reward")
            preview.advance(order[0])
            self.assertEqual(set(preview.active), {order[1]})
            preview.advance(order[1])
            self.assertEqual(set(preview.active), {"report"})
            preview.advance("report")
            self.assertEqual(set(preview.active), {"reward"})
            preview.advance("reward")
            self.assertTrue(preview.finished)

    def test_parallel_pairs_copy_delete_and_nested_branch_sequences(self):
        source, board, rules, g, flow, fork = parallel_document()
        fragment = copy_fragment(flow, {fork})
        self.assertEqual(len(fragment["nodes"]), 4)
        copied, keys = paste_fragment(flow, fragment, (0, 500))
        new_fork = next(k for k in keys if copied["nodes"][k]["kind"] == "parallel")
        new_join = copied["nodes"][new_fork]["join"]
        self.assertIn(new_join, keys)
        self.assertEqual(copied["nodes"][new_join]["parallel"], new_fork)
        drop_node(copied, new_join)
        self.assertNotIn(new_fork, copied["nodes"])
        self.assertNotIn(new_join, copied["nodes"])
        nested, join = make_parallel(flow, 300, 0)
        flow["nodes"]["extra"] = node("task", 500, 0, name="Másik ork", event="mob_killed", subject="mob.102", goal=2)
        flow["wires"][fork]["branch.1"] = nested
        flow["wires"][nested] = {"branch.1": "hunt", "branch.2": "extra"}
        outer_join = flow["nodes"][fork]["join"]
        flow["wires"]["hunt"] = {"next": join}
        flow["wires"]["extra"] = {"next": join}
        flow["wires"][join] = {"next": outer_join}
        materialize(source, g, flow)
        p = FlowPreview(flow)
        self.assertEqual(set(p.active), {"hunt", "extra", "boss"})
        for key in ("boss", "extra"):
            p.advance(key)
            self.assertNotIn("report", p.active)
        p.advance("hunt")
        self.assertEqual(set(p.active), {"report"})

    def test_parallel_rejects_empty_shared_bypassed_and_foreign_join_branches(self):
        for problem in ("empty", "shared", "bypass", "foreign", "interactive"):
            source, board, rules, g, flow, fork = parallel_document()
            join = flow["nodes"][fork]["join"]
            if problem == "empty":
                add_parallel_branch(flow, fork)
            elif problem == "shared":
                flow["wires"]["hunt"]["next"] = "boss"
            elif problem == "bypass":
                flow["wires"]["hunt"]["next"] = "report"
            elif problem == "interactive":
                flow["nodes"]["hunt"].update(kind="text", speaker="Uriel", line="Párbeszéd")
            else:
                flow["nodes"][join]["parallel"] = "unknown"
            with self.subTest(problem=problem), self.assertRaises(ValueError):
                materialize(source, g, flow)

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for the actual C++ package compiler")
    def test_parallel_build_reopen_and_native_runtime_fixture(self):
        source, board, rules, g, flow, fork = parallel_document()
        with tempfile.TemporaryDirectory() as temp:
            folder = ARGS.parallel_output or Path(temp)
            result = build_draft(ARGS.compiler, source, rules, folder, board)
            reopened = read_json(result / "forras.json")
            layout = read_json(result / "kampanyterv.json")["campaign"]
            self.assertEqual(package_source(reopened, layout), reopened)
            self.assertEqual(diagnostics(reopened, layout, rules), [])
            if ARGS.runtime:
                import subprocess
                run = subprocess.run([str(ARGS.runtime), str(result / "mission.aurmission"),
                                      str(folder / "native-snapshots.json")], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            if ARGS.parallel_output:
                from mission_source import save_draft
                save_draft(folder / "fixture.json", {"bundle": str(result.resolve()), "mission": g["mission"]})

    def test_history_restores_source_text_admissions_campaign_and_redo_branch(self):
        state, code = document()
        baseline = deepcopy(state)
        history = History(state)
        state["admissions"][code] = [9004, 15]
        state["source"]["presentation"]["locales"]["hu"][code + ".title"] = "Új cím"
        state["campaign"]["cards"][code]["x"] = 800
        changed = deepcopy(state)
        self.assertTrue(history.record(state))
        self.assertFalse(history.record(state))
        state["campaign"]["title"] = "Nem kerülhet a korábbi pillanatképbe"
        self.assertEqual(history.step(-1), baseline)
        restored = history.step(1)
        self.assertEqual(restored, changed)
        restored["campaign"]["title"] = "Másolat"
        history.step(-1)
        history.record(restored)
        self.assertFalse(history.can_redo)
        history = History(baseline, limit=2)
        for i in range(5):
            history.record({"value": i})
        self.assertEqual(len(history.states), 3)
        self.assertEqual(history.step(-1), {"value": 3})
        self.assertEqual(history.step(-1), {"value": 2})
        self.assertIsNone(history.step(-1))

    def test_templates_produce_distinct_complete_graphs_and_atomic_failures(self):
        for kind in TEMPLATES:
            with self.subTest(kind=kind):
                state, code = document(kind)
                self.assertEqual(diagnostics(state["source"], state["campaign"], state["admissions"]), [])
                graph = state["source"]["missions"][0]
                rewards = list(graph["rewards"].values())
                if kind in ("choice", "delivery"):
                    self.assertTrue(all(r["typed_consume_items"][0]["count"] == 3 for r in rewards))
                else:
                    self.assertTrue(all(not r.get("typed_consume_items") for r in rewards))
                if kind == "choice":
                    self.assertEqual([(r["experience"], r["gold"]) for r in rewards], [(120, 0), (0, 250)])
        source, board, rules = new_package(), empty_board(), {}
        original = deepcopy((source, board, rules))
        for key, value in (("npc", ""), ("item", "*"), ("count", 0), ("level", 256), ("gold", -1)):
            with self.assertRaises((ValueError, KeyError)):
                create_from_template(source, board, rules, {**settings(), key: value})
            self.assertEqual((source, board, rules), original)
        one = create_from_template(source, board, rules, settings())
        two = create_from_template(one[0], one[1], one[2], settings())
        self.assertNotEqual(one[3], two[3])
        self.assertTrue(set(one[1]["cards"][one[3]]["flow"]["nodes"]) &
                        set(two[1]["cards"][two[3]]["flow"]["nodes"]) == {"start", "end"})

    def test_wizard_can_add_to_an_incomplete_campaign(self):
        source, board = new_package(), empty_board()
        new_mission(source, "Még készül", "Nincsenek kész a célok.")
        result = create_from_template(source, board, {}, settings())
        self.assertEqual(len(result[0]["missions"]), 2)

    def test_copy_remaps_conditions_rewards_and_dialogue_and_preserves_original(self):
        flow = example_flow()
        task = next(k for k, n in flow["nodes"].items() if n["kind"] == "task")
        check = fresh_id()
        flow["nodes"][check] = node("condition", 50, 60, tasks=[task], mode="all_of")
        reward = next(n for n in flow["nodes"].values() if n["kind"] == "reward")
        reward["original"] = {"reward": "shared.old.action", "completion_flags": ["shared.old.flag"]}
        original = deepcopy(flow)
        with self.assertRaisesRegex(ValueError, "hivatkozott feladatokat"):
            copy_fragment(flow, [check])
        fragment = copy_fragment(flow, flow["nodes"])
        self.assertNotIn("start", fragment["nodes"])
        result, keys = paste_fragment(flow, fragment, (400, 500))
        self.assertEqual(flow, original)
        self.assertFalse(set(keys) & set(flow["nodes"]))
        for key in keys:
            n = result["nodes"][key]
            self.assertNotIn("original", n)
            self.assertTrue(set(result["wires"].get(key, {}).values()) <= set(keys))
            if n["kind"] == "condition":
                self.assertNotIn(task, condition_tasks(n))
                self.assertTrue(set(condition_tasks(n)) <= set(keys))
        validate(result)
        readonly = {**flow, "readonly": True}
        with self.assertRaises(ValueError):
            paste_fragment(readonly, fragment, (0, 0))
        with self.assertRaises(ValueError):
            paste_fragment(flow, fragment, (100001, 0))

    def test_diagnostics_report_multiple_errors_at_the_actual_nodes(self):
        state, code = document()
        flow = state["campaign"]["cards"][code]["flow"]
        task = next(k for k, n in flow["nodes"].items() if n["kind"] == "task")
        del flow["wires"][task]["next"]
        issues = diagnostics(state["source"], state["campaign"], {})
        self.assertTrue(any(i.node == "start" and "küldetésadót" in i.message for i in issues))
        self.assertTrue(any(i.node == task and "Hiányzó vezeték" in i.message for i in issues))
        self.assertTrue(any("nem elérhető" in i.message for i in issues))
        flow["nodes"][task]["goal"] = 0
        issues = diagnostics(state["source"], state["campaign"], state["admissions"])
        self.assertTrue(any(i.node == task and "darabszám" in i.message for i in issues))

    def test_arrange_preserves_gameplay_and_handles_disconnected_drafts(self):
        flow = example_flow()
        extra = fresh_id()
        flow["nodes"][extra] = node("timer", -1000, -1000, duration=500)
        arranged = arrange(flow)
        self.assertEqual(flow["wires"], arranged["wires"])
        self.assertEqual(arrange(arranged), arranged)
        for key, n in flow["nodes"].items():
            self.assertEqual({k: v for k, v in n.items() if k not in ("x", "y")},
                             {k: v for k, v in arranged["nodes"][key].items() if k not in ("x", "y")})
        from quest_flow import empty_flow
        large = empty_flow()
        previous = "start"
        for i in range(510):
            key = f"node.{i}"
            large["nodes"][key] = node("timer", 0, 0, duration=1)
            large["wires"][previous] = {"next": key}
            previous = key
        large["wires"][previous] = {"next": "end"}
        arranged = arrange(large)
        validate(arranged)
        self.assertEqual(len({(n["x"], n["y"]) for n in arranged["nodes"].values()}), 512)

    def test_native_errors_map_generated_nodes_to_the_owning_quest(self):
        state, code = document()
        key = next(k for k, n in state["campaign"]["cards"][code]["flow"]["nodes"].items() if n["kind"] == "dialogue")
        issues = compiler_diagnostics(f"nodes/{key}.arm.A: error\nsource: invalid payload", state["source"], state["campaign"])
        self.assertEqual((issues[0].mission, issues[0].node), (code, key))
        self.assertEqual(issues[1].mission, "")

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for the actual C++ package compiler")
    def test_copied_choice_graph_builds_as_an_independent_mission(self):
        from quest_flow import empty_flow
        state, first = document()
        original = state["campaign"]["cards"][first]["flow"]
        source, board, rules, second = create_from_template(state["source"], state["campaign"], state["admissions"], settings("talk"))
        fragment = copy_fragment(original, original["nodes"])
        flow, keys = paste_fragment(empty_flow(), fragment, (50, 50))
        ids = dict(zip(fragment["nodes"], keys))
        flow["wires"]["start"] = {"next": ids[original["wires"]["start"]["next"]]}
        for key, edges in original["wires"].items():
            if key in ids:
                for port, dest in edges.items():
                    if dest == "end":
                        flow["wires"].setdefault(ids[key], {})[port] = "end"
        board["cards"][second]["flow"] = flow
        with tempfile.TemporaryDirectory() as temp:
            bundle = build_draft(ARGS.compiler, source, rules, Path(temp), board)
            compiled = read_json(bundle / "forras.json")
            reward_keys = [set(g["rewards"]) for g in compiled["missions"]]
            self.assertFalse(reward_keys[0] & reward_keys[1])
            flags = [set(f for n in g["nodes"] for f in n.get("completion_flags", [])) for g in compiled["missions"]]
            self.assertFalse(flags[0] & flags[1])

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for the actual C++ package compiler")
    def test_all_templates_build_and_reopen_with_native_compiler(self):
        for kind in TEMPLATES:
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as temp:
                state, code = document(kind)
                result = build_draft(ARGS.compiler, state["source"], state["admissions"], Path(temp), state["campaign"])
                self.assertTrue((result / "mission.aurmission").is_file())
                source = read_json(result / "forras.json")
                board = read_json(result / "kampanyterv.json")["campaign"]
                self.assertEqual(package_source(source, board), source)
                self.assertEqual(diagnostics(source, board, state["admissions"]), [])


class MapFileTests(unittest.TestCase):
    def setUp(self):
        from map_catalog import MapCatalog
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.folder = map_fixture(self.root)
        self.catalog = MapCatalog(self.folder)

    def tearDown(self):
        self.temp.cleanup()

    def test_named_index_server_root_and_native_town_units(self):
        from map_catalog import MapCatalog
        self.assertEqual(MapCatalog(self.root).names, {1: "arena", 41: "main"})
        self.assertEqual(MapCatalog(self.root / "data").root, self.folder)
        info = self.catalog.get(41)
        self.assertEqual(info.binding, {"map": 41, "entry_x": 700, "entry_y": 700})
        self.assertEqual((info.width, info.height), (128000, 128000))
        self.assertEqual(len(info.town_hash), 64)

    def test_geometry_uses_cell_scale_and_128_cells_per_map_tile(self):
        path = self.folder / "arena/setting.json"
        data = read_json(path)
        data.update(cell_scale=100, map_size=[3, 2])
        save_draft(path, data)
        info = self.catalog.get(1)
        self.assertEqual((info.width, info.height), (38400, 25600))
        with self.assertRaisesRegex(ValueError, "kívül"):
            info.point(384, 200, "Pont")

    def test_outside_town_spawn_has_no_hardcoded_fallback(self):
        save_draft(self.folder / "arena/town.json", {"spawn": [469, 964]})
        with self.assertRaisesRegex(ValueError, "kívül"):
            self.catalog.get(1)

    def test_missing_spawn_does_not_guess_an_empire_or_origin(self):
        save_draft(self.folder / "arena/town.json", {"empire_spawn": [[1, 1], [2, 2], [3, 3]]})
        with self.assertRaisesRegex(ValueError, "spawn"):
            self.catalog.get(1)

    def test_missing_and_corrupt_files_remain_actionable(self):
        path = self.folder / "arena/town.json"
        path.unlink()
        with self.assertRaisesRegex(ValueError, "arena"):
            self.catalog.get(1)
        path.write_text('{"spawn":', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "arena"):
            self.catalog.get(1)

    def test_rejects_duplicate_index_and_path_escape(self):
        from map_catalog import MapCatalog
        for rows in ([{"index": 1, "name": "arena"}] * 2, [{"index": 1, "name": "../outside"}]):
            with self.subTest(rows=rows):
                save_draft(self.folder / "index.json", {"maps": rows})
                with self.assertRaises(ValueError):
                    MapCatalog(self.folder)

    def test_rejects_noninteger_geometry_and_overflow(self):
        path = self.folder / "arena/setting.json"
        original = read_json(path)
        for changes in ({"cell_scale": True}, {"map_size": [2.5, 2]}, {"base_position": [2**31 - 1, 0]}):
            with self.subTest(changes=changes):
                save_draft(path, {**original, **changes})
                with self.assertRaises(ValueError):
                    self.catalog.get(1)

    def test_map_change_moves_formation_and_keeps_portable_source(self):
        from map_catalog import apply_map, validate_module_map
        pin = instance(builtins()[1])
        before = deepcopy(pin)
        changed = apply_map(pin, self.catalog.get(41))
        validate_module_map(changed, self.catalog.get(41))
        self.assertEqual(pin, before)
        flow = configured_flow(changed)
        self.assertEqual((flow["nodes"]["wolves"]["spawn_x"], flow["nodes"]["wolves"]["spawn_y"]), (708, 708))
        self.assertEqual((flow["nodes"]["boss"]["spawn_x"], flow["nodes"]["boss"]["spawn_y"]), (713, 708))
        self.assertEqual(changed["map_source"]["kind"], "town.spawn")
        self.assertNotIn(str(self.root), repr(changed))

    def test_all_spawn_formation_cells_are_checked_at_map_edge(self):
        info = self.catalog.get(1)
        with self.assertRaisesRegex(ValueError, "kívül"):
            info.validate_binding({**info.binding, "spawns": [{"race": 103, "count": 5, "x": 508, "y": 500}]})

    def test_export_keeps_map_files_without_server_secrets_or_attributes(self):
        from map_catalog import MapCatalog, export_map_files
        (self.folder / "arena/server_attr").write_bytes(b"unused")
        target = export_map_files(self.root, self.root / "bundle/maps")
        self.assertEqual(MapCatalog(target).get(41), self.catalog.get(41))
        self.assertEqual(len([p for p in target.rglob("*") if p.is_file()]), 5)

    def test_template_resolves_map_and_keeps_runtime_wire_shape(self):
        from quest_dungeons import runtime_binding
        values = {**settings("dungeon"), "dungeon_map": self.catalog.get(41)}
        source, board, rules, code = create_from_template(new_package(), empty_board(), {}, values)
        binding = runtime_binding(board["cards"][code]["flow"])
        self.catalog.get(41).validate_binding(binding)
        self.assertEqual(set(binding), {"map", "entry_x", "entry_y", "entry_node", "complete_node", "spawns"})
        self.assertEqual(diagnostics(source, board, rules), [])

    def test_changed_town_is_reread_and_build_stops_before_creating_output(self):
        state, code = document("dungeon")
        save_draft(self.folder / "arena/town.json", {"spawn": [150, 190]})
        self.assertEqual(self.catalog.get(1).entry_x, 150)
        with self.assertRaisesRegex(ValueError, "megváltozott"):
            build_draft("unused", state["source"], state["admissions"], self.root / "output", state["campaign"], maps=self.catalog)
        self.assertFalse((self.root / "output").exists())

    @unittest.skipUnless(ARGS.compiler, "Pass --compiler for automatic map-entry integration")
    def test_file_derived_entry_is_in_the_real_compiled_bundle(self):
        values = {**settings("dungeon"), "dungeon_map": self.catalog.get(41)}
        source, board, rules, code = create_from_template(new_package(), empty_board(), {}, values)
        output = build_draft(ARGS.compiler, source, rules, self.root / "output", board, maps=self.catalog, map_ecs=True)
        row = read_json(output / "typed_mission_runtime.json")["missions"][0]
        self.assertEqual(row["dungeon"]["map"], 41)
        self.assertEqual((row["dungeon"]["entry_x"], row["dungeon"]["entry_y"]), (700, 700))


@unittest.skipUnless(ARGS.ui, "Pass --ui for real Tk integration")
class StudioUiTests(unittest.TestCase):
    @unittest.skipUnless(ARGS.compiler, "A mission compiler is required")
    def test_select_dungeon_modes_save_and_reopen_from_export(self):
        from tkinter import ttk
        from unittest.mock import patch
        from mission_source import add_objective
        import subprocess
        source = new_package()
        solo = new_mission(source, "Démontorony", "Teljesítsd egyedül!")
        group = new_mission(source, "Az őr kérése", "Térj vissza a kazamata után!")
        for graph, count in ((solo, 1), (group, 3)):
            for _ in range(count):
                add_objective(source, graph, "Feladat", "npc_interacted", "npc.20374", 1)
        self.app.load(source, {g["mission"]: [20374, 1] for g in (solo, group)})
        self.app.compiler = ARGS.compiler
        targets = [(solo["mission"], 0, 66, "solo"), (group["mission"], 1, 352, "group")]
        def visit(code, slot, template, mode, check=False):
            self.app.open_details(code)
            view = self.app.flow_view
            key = view.flow["wires"]["start"]["next"]
            for _ in range(slot):
                key = view.flow["wires"][key]["next"]
            def interact(d):
                if check:
                    self.assertEqual(d.dungeon.current(), d.templates.index(template))
                    self.assertEqual(d.mode.get(), mode)
                    d.cancel()
                    return
                combo = next(w for w in d.pick.master.winfo_children() if isinstance(w, ttk.Combobox))
                combo.set("Kazamata teljesítése")
                combo.event_generate("<<ComboboxSelected>>")
                d.dungeon.current(d.templates.index(template))
                with patch("tkinter.messagebox.showerror") as warning:
                    self.assertFalse(d.validate())
                    warning.assert_called_once()
                radios = d.dungeon_fields.winfo_children()[1].winfo_children()
                next(w for w in radios if isinstance(w, ttk.Radiobutton) and w.cget("value") == mode).invoke()
                d.ok()
            self.run_dialog(self.module.ObjectiveDialog, lambda: view.edit(key), interact)
            self.assertEqual(view.flow["nodes"][key]["subject"], f"dungeon.{template}.{mode}")
        for target in targets:
            visit(*target)
        self.app.save()
        draft = self.app.path
        self.app.blank()
        with patch.object(self.module.filedialog, "askopenfilename", return_value=str(draft)):
            self.app.open_source()
        for target in targets:
            visit(*target, check=True)
        self.assertEqual(self.app.export_target.get(), "Map-ECS")
        missing = Path(self.temp.name) / "missing-compat-compiler.exe"
        outputs = [("Map-ECS", "map-ecs-csomagok", ARGS.compiler, missing),
                   ("Studio · MapEntry", "csomagok", ARGS.compiler, missing)]
        if ARGS.map_ecs_compiler:
            outputs.append(("Map-ECS", "map-ecs-csomagok", ARGS.map_ecs_compiler, Path(ARGS.map_ecs_compiler)))
        for caption, folder, compiler, compatibility_compiler in outputs:
            with self.subTest(export=caption, compiler=compiler):
                self.app.ecs_compiler = compatibility_compiler
                self.app.export_target.set(caption)
                self.app.build()
                output = Path(self.app.status.get().removeprefix("Ellenőrzött helyi csomag · "))
                self.assertEqual(output.parent, self.app.path.parent / folder)
                binary = output / "mission.aurmission"
                subprocess.run([compiler, "check-events", str(binary)], check=True, capture_output=True)
                self.app.blank()
                with patch.object(self.module.filedialog, "askopenfilename", return_value=str(binary.with_name("forras.json"))):
                    self.app.open_source()
                for target in targets:
                    visit(*target, check=True)


    def test_dungeon_wizard_uses_named_map_files_without_coordinate_entries(self):
        from mission_wizard import MissionWizard
        from quest_dungeons import runtime_binding
        from tkinter import ttk
        from unittest.mock import patch
        def fill(d):
            d.template.current(list(TEMPLATES).index("dungeon"))
            d.update_template()
            d.values["name"].set("Térképfájlból készült kazamata")
            d.summary.insert("1.0", "Győzd le a párhuzamos célokat.")
            d.targets.update(npc="npc.9003", enemy="mob.101", boss="mob.1091")
            picker = d.map_picker
            self.assertEqual(str(picker.choice["state"]), "readonly")
            picker.choice.current(picker.indices.index(41))
            picker.choice.event_generate("<<ComboboxSelected>>")
            self.assertIn("700/700", picker.description.get())
            self.assertFalse(any(type(w) is ttk.Entry for w in picker.winfo_children()))
            d.ok()
        with patch("mission_wizard.messagebox.showerror", side_effect=AssertionError("automatic entry failed")):
            self.run_dialog(MissionWizard, self.app.quick_mission, fill)
        flow = self.app.flow_view.flow
        self.assertEqual(runtime_binding(flow)["entry_x"], 700)
        self.assertEqual(runtime_binding(flow)["map"], 41)
        saved = read_json(self.app.path)
        self.assertEqual(saved["campaign"], self.app.board)
        self.app.history_step(-1)
        self.assertEqual(len(self.app.source["missions"]), 1)

    def test_library_dungeon_insertion_requires_readable_town_and_can_cancel(self):
        from module_view import ModuleLibrary
        from unittest.mock import patch
        view = self.app.flow_view
        before = deepcopy(self.app.document())
        errors = []
        def insert(d):
            index = next(i for i, row in enumerate(d.rows) if row["id"] == "studio.module.dungeon")
            d.list.selection_clear(0, "end")
            d.list.selection_set(index)
            d.describe()
            save_draft(self.app.map_root / "arena/town.json", {"spawn": [469, 964]})
            self.assertFalse(d.validate())
            d.cancel()
        with patch("module_view.messagebox.showerror", side_effect=lambda *args, **kwargs: errors.append(args[1])):
            self.run_dialog(ModuleLibrary, view.modules, insert)
        self.assertIn("kívül", errors[0])
        self.assertEqual(self.app.document(), before)

    def test_map_directory_picker_remembers_normalized_server_root_and_cancel_keeps_it(self):
        from unittest.mock import patch
        server = self.app.map_root.parents[1]
        with patch.object(self.module.filedialog, "askdirectory", return_value=str(server)):
            self.assertTrue(self.app.choose_maps())
        self.assertEqual(read_json(self.app.map_settings)["map_root"], str(self.app.map_root))
        before = self.app.map_settings.read_bytes()
        with patch.object(self.module.filedialog, "askdirectory", return_value=""):
            self.assertFalse(self.app.choose_maps())
        self.assertEqual(self.app.map_settings.read_bytes(), before)

    def test_dungeon_parameters_real_preview_timeout_and_undo(self):
        from module_view import ModuleParameters
        from quest_dungeons import runtime_binding
        from unittest.mock import patch
        import tkinter as tk
        state,code=document("dungeon")
        self.app.load(state["source"],state["admissions"],board=state["campaign"])
        view=self.app.flow_view
        key=next(k for k,n in view.flow["nodes"].items() if n["kind"]=="module")
        view.selected,view.selection=key,{key}
        before=deepcopy(self.app.document())
        def parameters(d):
            d.timeout.set("45")
            d.map_picker.choice.current(d.map_picker.indices.index(41))
            d.map_picker.choice.event_generate("<<ComboboxSelected>>")
            d.ok()
        with patch("module_view.messagebox.showerror",side_effect=AssertionError("dungeon parameters invalid")):
            self.run_dialog(ModuleParameters,lambda:view.edit(key),parameters)
        binding=runtime_binding(view.flow)
        self.assertEqual((binding["map"],binding["entry_x"],binding["entry_y"]),(41,700,700))
        self.assertEqual({(s["x"],s["y"]) for s in binding["spawns"]},{(708,708),(713,708)})
        view.start_preview()
        view.advance("next")
        view.advance("next")
        self.assertEqual(len(view.preview_run.active),2)
        def widgets(w):return [w]+[child for item in w.winfo_children() for child in widgets(item)]
        button=next(w for w in widgets(view.preview) if isinstance(w,tk.Button) and w["text"]=="Időkeret lejáratása")
        button.invoke()
        self.assertEqual(view.preview_run.outcome,"failed")
        self.assertTrue(view.preview_run.finished)
        self.app.history_step(-1)
        self.assertEqual(self.app.document(),before)

    def run_dialog(self, kind, command, action):
        failures = []
        def descendants(w):
            return [w] + [item for child in w.winfo_children() for item in descendants(child)]
        def run():
            dialog = next(w for w in descendants(self.root) if isinstance(w, kind))
            try:
                action(dialog)
            except BaseException:
                failures.append(sys.exc_info())
                if dialog.winfo_exists(): dialog.cancel()
        self.root.after(50, run)
        command()
        if failures:
            _, error, traceback = failures[0]
            raise error.with_traceback(traceback)

    def test_module_library_insert_parameters_unpack_preview_and_undo(self):
        from module_view import ModuleLibrary, ModuleParameters
        from unittest.mock import patch
        view = self.app.flow_view
        view.selected, view.selection = "end", {"end"}
        before = deepcopy(self.app.document())
        self.run_dialog(ModuleLibrary, view.modules, lambda d: d.ok())
        key = view.selected
        self.assertEqual(view.flow["nodes"][key]["kind"], "module")
        self.assertEqual(diagnostics(self.app.source, self.app.board, self.app.rules), [])
        def parameters(d):
            d.name.set("Második csere")
            for p in d.n["definition"]["parameters"]:
                if p["path"] == ["contact", "subject"]: d.fields[p["id"]].set("npc.20012")
                if p["path"] == ["exchange", "bundle", "gold"]: d.fields[p["id"]].set("700")
            d.ok()
        with patch("module_view.messagebox.showerror", side_effect=AssertionError("module dialog validation failed")):
            self.run_dialog(ModuleParameters, lambda: view.edit(key), parameters)
        self.assertEqual(view.flow["nodes"][key]["name"], "Második csere")
        configured = configured_flow(view.flow["nodes"][key])
        self.assertEqual(configured["nodes"]["contact"]["subject"], "npc.20012")
        self.assertEqual(configured["nodes"]["exchange"]["bundle"]["gold"], 700)
        view.start_preview()
        for _ in range(30):
            if view.preview_run.finished: break
            active = next(iter(view.preview_run.active))
            view.advance(ports(view.preview_run.flow["nodes"][active])[0], active)
        self.assertTrue(view.preview_run.finished)
        view.selected, view.selection = key, {key}
        view.unpack_module()
        self.assertFalse(any(n["kind"] == "module" for n in view.flow["nodes"].values()))
        for _ in range(3): self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)

    def test_module_library_captures_selected_group_and_versions_without_changing_pins(self):
        from module_view import ModuleLibrary
        from unittest.mock import patch
        source, board, rules, g, flow, fork = parallel_document()
        self.app.load(source, rules, board=board)
        view = self.app.flow_view
        view.selected, view.selection = fork, {fork}
        before = deepcopy(self.app.document())
        def save(d):
            with patch("module_view.simpledialog.askstring", return_value="Két vadászat"):
                d.save_selection()
                self.assertEqual(d.rows[-1]["version"], 1)
                d.new_version()
                self.assertEqual(d.rows[-1]["version"], 2)
            d.cancel()
        with patch("module_view.messagebox.showerror", side_effect=AssertionError("module capture failed")):
            self.run_dialog(ModuleLibrary, view.modules, save)
        self.assertEqual(len(self.app.board["module_library"]), 2)
        self.assertEqual(view.flow, before["campaign"]["cards"][g["mission"]]["flow"])
        self.assertEqual(read_json(self.app.path)["campaign"]["module_library"], self.app.board["module_library"])
        self.app.history_step(-1)
        self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)

    def test_state_dialog_creates_named_character_milestone(self):
        from quest_flow_view import NodeDialog
        from unittest.mock import patch
        view = self.app.flow_view
        view.add("state")
        key = view.selected
        def edit(d):
            d.scope.current(1)
            # The persistent name already has a valid default; this is the real dialog validation path.
            d.ok()
        with patch("quest_flow_view.messagebox.showerror", side_effect=AssertionError("state dialog failed")):
            self.run_dialog(NodeDialog, lambda: view.edit(key), edit)
        self.assertEqual(view.flow["nodes"][key]["scope"], "character")
        self.assertEqual(view.flow["nodes"][key]["flag"], "story.service_unlocked")

    def setUp(self):
        import tkinter as tk
        loader = importlib.machinery.SourceFileLoader("auriga_studio_under_test", str(ROOT / "SRC/Tools/MissionStudio/studio.pyw"))
        spec = importlib.util.spec_from_loader(loader.name, loader)
        module = importlib.util.module_from_spec(spec)
        loader.exec_module(module)
        self.module = module
        self.temp = tempfile.TemporaryDirectory()
        self.root = tk.Tk()
        self.root.withdraw()
        self.errors = []
        self.root.report_callback_exception = lambda *error: self.errors.append(error)
        self.app = module.Studio(self.root, Path(self.temp.name))
        self.app.map_root = map_fixture(Path(self.temp.name) / "server")
        state, self.code = document()
        self.app.load(state["source"], state["admissions"], board=state["campaign"])
        self.root.update()

    def tearDown(self):
        self.root.destroy()
        self.temp.cleanup()
        self.assertEqual(self.errors, [])

    def test_inline_parallel_task_buttons_grow_one_group_to_six_and_undo(self):
        source, board, rules, g, flow, fork = parallel_document()
        self.app.load(source, rules, board=board)
        view = self.app.flow_view
        view.zoom, view.dx, view.dy, view.auto_fit = 1, 0, 0, True
        view.draw()
        before = deepcopy(self.app.document())
        join = view.flow["nodes"][fork]["join"]
        button_position = None
        for index in range(4):
            item = next(i for i, hit in view.hits.items() if hit == ("parallel_task", fork))
            x1, y1, x2, y2 = view.canvas.bbox(item)
            if button_position is not None:
                self.assertEqual((x1, y1, x2, y2), button_position)
            button_position = x1, y1, x2, y2
            event = SimpleNamespace(x=(x1+x2)/2, y=(y1+y2)/2, state=0)
            (view.press if index == 0 else view.double_click)(event)
        self.assertEqual(len(ports(view.flow["nodes"][fork])), 6)
        self.assertEqual(view.flow["nodes"][fork]["join"], join)
        self.assertEqual(sum(n["kind"] == "join" for n in view.flow["nodes"].values()), 1)
        self.assertTrue(any("6 párhuzamos ág" == view.canvas.itemcget(i, "text")
                            for i in view.canvas.find_all() if view.canvas.type(i) == "text"))
        self.assertEqual(diagnostics(self.app.source, self.app.board, self.app.rules), [])
        self.assertFalse(view.auto_fit)
        for _ in range(4):
            self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)

    def test_existing_task_can_be_dragged_onto_the_parallel_card_and_auto_wired(self):
        from unittest.mock import patch
        source, board, rules, g, flow, fork = parallel_document()
        flow["nodes"]["detached"] = node("task", 250, 800, name="Harmadik feladat", event="mob_killed", subject="mob.103", goal=3)
        flow["wires"]["detached"] = {"next": "report"}
        self.app.load(source, rules, board=board)
        view = self.app.flow_view
        before = deepcopy(self.app.document())
        view.zoom, view.dx, view.dy, view.auto_fit = 1, 0, 0, False
        view.selected, view.selection = "detached", {"detached"}
        view.move_origins = {"detached": (250, 800)}
        view.gesture = ("move", "detached", 280, 835, 250, 800)
        parent = view.flow["nodes"][fork]
        event = SimpleNamespace(x=parent["x"]+30, y=parent["y"]+35, x_root=0, y_root=0)
        with patch.object(view, "local_point", side_effect=lambda widget, *_: (1, 1) if widget is view.canvas else None):
            view.motion(event)
            hit = view.hit(event.x, event.y, view.selected_keys())
            self.assertTrue(hit, (event.x, event.y, view.zoom, view.dx, view.dy,
                                 [(value, view.canvas.bbox(i)) for i, value in view.hits.items() if value[1] == fork]))
            self.assertEqual(hit[1], fork)
            view.release(event)
        join = view.flow["nodes"][fork]["join"]
        self.assertEqual(view.flow["wires"][fork].get("branch.3"), "detached", self.app.status.get())
        self.assertEqual(view.flow["wires"]["detached"], {"next": join})
        self.assertEqual(view.flow["nodes"]["detached"]["goal"], 3)
        self.assertEqual(diagnostics(self.app.source, self.app.board, self.app.rules), [])
        self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)

    def test_single_task_drag_without_parallel_target_is_still_one_undoable_move(self):
        from unittest.mock import patch
        view = self.app.flow_view
        key = next(k for k, n in view.flow["nodes"].items() if n["kind"] == "task")
        before = deepcopy(self.app.document())
        view.selected, view.selection = key, {key}
        x, y = view.flow["nodes"][key]["x"], view.flow["nodes"][key]["y"]
        view.move_origins = {key: (x, y)}
        view.gesture = ("move", key, 0, 0, x, y)
        event = SimpleNamespace(x=-100, y=-100, x_root=0, y_root=0)
        with patch.object(view, "local_point", side_effect=lambda widget, *_: (1, 1) if widget is view.canvas else None):
            view.motion(event)
            view.release(event)
        self.assertNotEqual((view.flow["nodes"][key]["x"], view.flow["nodes"][key]["y"]), (x, y))
        self.assertEqual(len(self.app.history.states), 2)
        self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)

    def test_parallel_node_dialog_sets_six_branches_at_once(self):
        from quest_flow_view import NodeDialog
        from unittest.mock import patch
        source, board, rules, g, flow, fork = parallel_document()
        self.app.load(source, rules, board=board)
        view = self.app.flow_view
        failures = []
        def descendants(widget):
            return [widget] + [n for child in widget.winfo_children() for n in descendants(child)]
        def accept():
            dialog = next(w for w in descendants(self.root) if isinstance(w, NodeDialog))
            try:
                field = next(w for w in descendants(dialog) if w.winfo_class() == "TEntry" and w.get() == "2")
                field.delete(0, "end")
                field.insert(0, "6")
                name = next(w for w in descendants(dialog) if w.winfo_class() == "TEntry" and w.get() == "Párhuzamos feladatok")
                name.delete(0, "end")
                name.insert(0, "Vadászatok")
                dialog.ok()
                self.assertFalse(dialog.winfo_exists())
            except BaseException:
                failures.append(sys.exc_info())
                if dialog.winfo_exists():
                    dialog.cancel()
        with patch("quest_flow_view.messagebox.showerror", side_effect=AssertionError("branch-count dialog validation failed")):
            self.root.after(50, accept)
            view.edit(fork)
        if failures:
            _, error, traceback = failures[0]
            raise error.with_traceback(traceback)
        self.assertEqual(len(ports(view.flow["nodes"][fork])), 6)
        self.assertEqual(view.flow["wires"][fork]["branch.1"], "hunt")
        self.assertEqual(view.flow["wires"][fork]["branch.2"], "boss")
        self.assertTrue(any(view.canvas.itemcget(i, "text") == "6 ág · Vadászatok"
                            for i in view.canvas.find_all() if view.canvas.type(i) == "text"))


    def test_parallel_preview_buttons_complete_both_tasks_before_showing_npc(self):
        source, board, rules, g, flow, fork = parallel_document()
        self.app.load(source, rules, board=board)
        view = self.app.flow_view
        view.start_preview()
        self.assertEqual(set(view.preview_run.active), {"hunt", "boss"})
        def buttons(widget):
            import tkinter as tk
            return ([widget] if isinstance(widget, tk.Button) else []) + [b for child in widget.winfo_children() for b in buttons(child)]
        choices = [b for b in buttons(view.preview) if b["text"] == "Feladat teljesítése"]
        self.assertEqual(len(choices), 2)
        choices[1].invoke()
        self.assertNotIn("report", view.preview_run.active)
        [b for b in buttons(view.preview) if b["text"] == "Feladat teljesítése"][0].invoke()
        self.assertEqual(set(view.preview_run.active), {"report"})

    def test_parallel_group_branch_controls_copy_and_undo_use_real_editor_actions(self):
        source, board, rules, g, flow, fork = parallel_document()
        drop_node(flow, fork)
        flow["wires"].update({"start": {"next": "hunt"}, "hunt": {"next": "boss"}, "boss": {"next": "report"}})
        self.app.load(source, rules, board=board)
        before = deepcopy(self.app.document())
        view = self.app.flow_view
        view.selection, view.selected = {"hunt", "boss"}, "hunt"
        view.parallel_group()
        fork = view.selected
        self.assertEqual(view.flow["nodes"][fork]["kind"], "parallel")
        self.assertEqual(diagnostics(self.app.source, self.app.board, self.app.rules), [])
        view.parallel_branch()
        self.assertEqual(len(ports(view.flow["nodes"][fork])), 3)
        view.parallel_branch(True)
        self.assertEqual(len(ports(view.flow["nodes"][fork])), 2)
        view.copy()
        self.assertEqual(len(view.fragment["nodes"]), 4)
        for _ in range(3):
            self.app.history_step(-1)
        self.assertEqual(self.app.document(), before)


    def test_undo_redo_graph_group_copy_delete_and_saved_draft(self):
        app, view = self.app, self.app.flow_view
        before = deepcopy(app.document())
        view.select_all()
        original_ids = set(view.flow["nodes"])
        view.duplicate()
        copied = view.selected_keys()
        self.assertTrue(copied)
        self.assertFalse(copied & original_ids)
        self.assertEqual(len(app.history.states), 2)
        duplicated = deepcopy(app.document())
        app.history_step(-1)
        self.assertEqual(app.document(), before)
        app.history_step(1)
        self.assertEqual(app.document(), duplicated)
        view.selection, view.selected = copied, next(iter(copied))
        view.remove()
        self.assertEqual(set(view.flow["nodes"]), original_ids)
        app.history_step(-1)
        self.assertEqual(app.document(), duplicated)
        saved = read_json(app.path)
        self.assertEqual(saved["campaign"], app.board)
        self.assertNotEqual(str(app.undo_button["state"]), "disabled")

    def test_error_click_focuses_quest_and_node_and_updates_on_fix(self):
        app, view = self.app, self.app.flow_view
        task = next(k for k, n in view.flow["nodes"].items() if n["kind"] == "task")
        target = view.flow["wires"][task].pop("next")
        view.commit()
        app.check_errors()
        self.root.update()
        index = next(i for i, issue in enumerate(app.error_issues) if issue.node == task)
        app.error_list.selection_set(str(index))
        app.focus_issue()
        self.assertEqual(view.selected, task)
        self.assertFalse(view.auto_fit)
        view.flow["wires"][task]["next"] = target
        view.commit()
        self.assertEqual(app.error_issues, [])

    def test_wizard_validation_and_insertion_undo(self):
        # Open the real modal dialog; populate and submit it via Tk's event loop.
        import tkinter as tk
        from mission_wizard import MissionWizard
        def fill():
            dialog = next(w for w in self.root.winfo_children() if isinstance(w, MissionWizard))
            dialog.template.current(list(TEMPLATES).index("choice"))
            dialog.update_template()
            dialog.values["name"].set("Varázslóval készült")
            dialog.summary.insert("1.0", "Vadászat és gyűjtés két jutalomággal.")
            dialog.targets.update(npc="npc.9003", enemy="mob.101", item="item.6.1.0")
            dialog.ok()
        self.root.after(100, fill)
        self.app.quick_mission()
        self.assertEqual(len(self.app.source["missions"]), 2)
        self.assertEqual(diagnostics(self.app.source, self.app.board, self.app.rules), [])
        self.app.history_step(-1)
        self.assertEqual(len(self.app.source["missions"]), 1)

    def test_wizard_picker_buttons_open_filter_and_return_the_selected_target(self):
        from unittest.mock import patch
        from mission_wizard import MissionWizard
        catalog = {"mob": {"999": "Nem megfelelő célpont"},
                   "npc": {"9003": "Őr"}, "enemy": {"101": "Álfa farkas"},
                   "item": {"6.1": "Érc"}}
        failures = []

        def exercise():
            dialog = next(w for w in self.root.winfo_children() if isinstance(w, MissionWizard))
            try:
                for field, template, query, expected in (
                        ("npc", "choice", "or", "npc.9003"),
                        ("enemy", "choice", "alfa", "mob.101"),
                        ("item", "choice", "erc", "item.6.1.7"),
                        ("target_npc", "talk", "or", "npc.9003")):
                    dialog.template.current(list(TEMPLATES).index(template))
                    dialog.update_template()

                    def accept():
                        picker = next(w for w in dialog.winfo_children() if isinstance(w, self.module.TargetPicker))
                        try:
                            self.assertEqual(picker.list.size(), 1)
                            picker.query.set(query)
                            self.assertEqual(picker.list.size(), 1)
                            picker.level.set("7")
                            picker.ok()
                        except BaseException:
                            failures.append(sys.exc_info())
                            picker.cancel()

                    pending = self.root.after(50, accept)
                    try:
                        # Invoke the actual wizard button, including the nested modal picker.
                        dialog.target_buttons[field].invoke()
                    finally:
                        self.root.after_cancel(pending)
                    self.assertEqual(dialog.targets[field], expected)
                    self.assertNotEqual(dialog.target_buttons[field]["text"], "Kiválasztás…")
            except BaseException:
                failures.append(sys.exc_info())
            finally:
                dialog.cancel()

        with patch.object(self.module, "target_names", return_value=catalog):
            self.root.after(50, exercise)
            self.app.quick_mission()
        if failures:
            _, error, traceback = failures[0]
            raise error.with_traceback(traceback)

    def test_target_picker_cancel_keeps_the_existing_target(self):
        from unittest.mock import patch
        from mission_wizard import MissionWizard
        failures = []

        def exercise():
            dialog = next(w for w in self.root.winfo_children() if isinstance(w, MissionWizard))
            dialog.targets["npc"] = "npc.9003"
            try:
                def cancel():
                    picker = next(w for w in dialog.winfo_children() if isinstance(w, self.module.TargetPicker))
                    try:
                        self.assertEqual(picker.matches[picker.list.curselection()[0]][0], "9003")
                    except BaseException:
                        failures.append(sys.exc_info())
                    finally:
                        picker.cancel()
                pending = self.root.after(50, cancel)
                try:
                    dialog.target_buttons["npc"].invoke()
                finally:
                    self.root.after_cancel(pending)
                self.assertEqual(dialog.targets["npc"], "npc.9003")
            except BaseException:
                failures.append(sys.exc_info())
            finally:
                dialog.cancel()

        with patch.object(self.module, "target_names", return_value={"npc": {"9003": "Őr"}, "mob": {}, "item": {}}):
            self.root.after(50, exercise)
            self.app.quick_mission()
        if failures:
            _, error, traceback = failures[0]
            raise error.with_traceback(traceback)

    def test_group_drag_cancel_commit_and_undo_are_one_operation(self):
        view = self.app.flow_view
        keys = [k for k in view.flow["nodes"] if k not in ("start", "end")][:2]
        view.selection, view.selected = set(keys), keys[0]
        before = {k: (view.flow["nodes"][k]["x"], view.flow["nodes"][k]["y"]) for k in keys}
        view.move_origins = deepcopy(before)
        view.gesture = ("move", keys[0], 100, 100, *before[keys[0]])
        event = SimpleNamespace(x=140, y=150, x_root=-100, y_root=-100)
        view.motion(event)
        delta = 40 / view.zoom, 50 / view.zoom
        for k in keys:
            self.assertEqual((view.flow["nodes"][k]["x"], view.flow["nodes"][k]["y"]),
                             (before[k][0] + delta[0], before[k][1] + delta[1]))
        view.cancel()
        self.assertEqual({k: (view.flow["nodes"][k]["x"], view.flow["nodes"][k]["y"]) for k in keys}, before)
        view.gesture = ("move", keys[0], 100, 100, *before[keys[0]])
        view.motion(event)
        view.gesture = None
        view.commit(layout=True)
        self.assertEqual(len(self.app.history.states), 2)
        self.app.history_step(-1)
        self.assertEqual({k: (view.flow["nodes"][k]["x"], view.flow["nodes"][k]["y"]) for k in keys}, before)

    def test_imported_versions_and_campaign_links_survive_undo_and_reopen(self):
        state, first = document("hunt")
        source, board, rules, second = create_from_template(state["source"], state["campaign"], state["admissions"], settings("talk"))
        self.app.load(source, rules, imported=True, board=board)
        affected = set_link(self.app.source, first, second)
        self.app.changed(next(g for g in self.app.source["missions"] if g["mission"] == second), affected)
        changed = deepcopy(self.app.document())
        self.assertEqual(self.app.source["version"], 2)
        self.app.history_step(-1)
        self.assertEqual(self.app.source["version"], 1)
        self.app.history_step(1)
        self.assertEqual(self.app.document(), changed)
        self.app.save()
        saved = read_json(self.app.path)
        self.app.load(saved["source"], saved["admissions"], board=saved["campaign"])
        self.assertEqual(self.app.document(), changed)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *REST])
