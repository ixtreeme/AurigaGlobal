"""Exercise the actual offline compiler and loader across filesystem boundaries."""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


PARSER = argparse.ArgumentParser()
PARSER.add_argument("--compiler", required=True)
PARSER.add_argument("--source", required=True)
ARGS, REST = PARSER.parse_known_args()


class MissionPackageToolsTests(unittest.TestCase):
    def run_tool(self, *args, code=0):
        result = subprocess.run([ARGS.compiler, *map(str, args)], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        return result

    def test_compile_check_and_preserve_good_output(self):
        with tempfile.TemporaryDirectory(prefix="auriga-mission-package-") as directory:
            folder = Path(directory)
            first, second = folder / "first.aurmission", folder / "second.aurmission"
            self.run_tool("compile", ARGS.source, first)
            self.run_tool("compile", ARGS.source, second)
            self.assertEqual(first.read_bytes(), second.read_bytes())
            self.run_tool("check", first)
            original = hashlib.sha256(first.read_bytes()).hexdigest()
            bad = folder / "invalid.json"
            data = json.loads(Path(ARGS.source).read_text(encoding="utf-8"))
            data["missions"][0]["nodes"][0]["children"].append("unknown.node")
            bad.write_text(json.dumps(data), encoding="utf-8")
            self.run_tool("compile", bad, first, code=1)
            self.assertEqual(hashlib.sha256(first.read_bytes()).hexdigest(), original)
            self.assertEqual(list(folder.glob("*.tmp")), [])
            self.run_tool("compile", ARGS.source, first)
            self.assertEqual(hashlib.sha256(first.read_bytes()).hexdigest(), original)
            broken = folder / "broken.aurmission"
            broken.write_bytes(first.read_bytes()[:-1])
            self.run_tool("check", broken, code=1)
            self.run_tool("compile", ARGS.source, folder / "wrong.extension", code=1)

    def test_schema_has_only_implemented_native_primitives(self):
        with tempfile.TemporaryDirectory(prefix="auriga-mission-schema-") as directory:
            output = Path(directory) / "schema.json"
            self.run_tool("schema", output)
            schema = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(schema["scripting"], "none")
            ids = [entry["type_id"] for entry in schema["types"]]
            self.assertEqual(len(ids), len(set(ids)))
            self.assertEqual({entry["type_id"] for entry in schema["types"] if entry["gameplay_bound"]},
                             {0x3001, 0x3002, 0x3003, 0x3004, 0x3006, 0x3007, 0x300A})
            self.assertIn("core.await_reward_receipt", [entry["name"] for entry in schema["types"]])

    def test_studio_checks_live_events_separately_from_domain_syntax(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            source = folder / "source.json"
            package = folder / "story.aurmission"
            content = json.loads(Path(ARGS.source).read_text(encoding="utf-8"))
            self.run_tool("compile", ARGS.source, package)
            self.assertIn("missing gameplay event adapter", self.run_tool("check-events", package, code=1).stderr)
            for mission in content["missions"]:
                for node in mission["nodes"]:
                    if node.get("objective", {}).get("event") == "puzzle_solved":
                        node["objective"]["event"] = "mob_killed"
            source.write_text(json.dumps(content), encoding="utf-8")
            self.run_tool("compile", source, package)
            self.run_tool("check-events", package)

    def test_studio_exports_and_reopens_whole_and_nested_dungeon_objectives(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "SRC/Tools/MissionStudio"))
        try:
            from campaign import empty_board, place_missing
            from dungeon_objectives import DUNGEONS, MODES, dungeon_title
            from mission_source import add_objective, build_draft, new_mission, new_package, objective_subject, read_json
            from quest_flow import import_flow, package_source
            from target_names import display
        finally:
            sys.path.pop(0)
        event = "dungeon_completed"
        for template in DUNGEONS:
            for mode in MODES:
                target = f"dungeon.{template}.{mode}"
                self.assertEqual(objective_subject(event, target), target)
                self.assertEqual(display(target), dungeon_title(target))
        for target in ("*", "dungeon.9999.solo", "dungeon.66", "dungeon.066.solo", "dungeon.66.any"):
            with self.subTest(target=target), self.assertRaises(ValueError):
                objective_subject(event, target)

        source, board = new_package(), empty_board()
        solo = new_mission(source, "Démontorony", "Teljesítsd egyedül!")
        group = new_mission(source, "Az őr kérése", "Térj vissza a kazamata után!")
        add_objective(source, solo, "Démontorony (szóló)", event, "dungeon.66.solo", 1)
        add_objective(source, group, "Beszélj az őrrel", "npc_interacted", "npc.20374", 1)
        add_objective(source, group, "Nemere őrtornya (csoportos)", event, "dungeon.352.group", 2)
        add_objective(source, group, "Térj vissza", "npc_interacted", "npc.20374", 1)
        place_missing(board, source)
        for graph in source["missions"]:
            board["cards"][graph["mission"]]["flow"] = import_flow(source, graph)
        with tempfile.TemporaryDirectory() as directory:
            rules = {g["mission"]: [20374, 1] for g in source["missions"]}
            bundle = build_draft(ARGS.compiler, source, rules, Path(directory), board)
            self.run_tool("check-events", bundle / "mission.aurmission")
            restored = read_json(bundle / "forras.json")
            recovered_board = read_json(bundle / "kampanyterv.json")["campaign"]
            self.assertEqual(package_source(restored, recovered_board), restored)
            for graph, expected in zip(restored["missions"], [
                    [("dungeon.66.solo", 1)],
                    [("npc.20374", 1), ("dungeon.352.group", 2), ("npc.20374", 1)]]):
                flow = import_flow(restored, graph)
                key = flow["wires"]["start"]["next"]
                actual = []
                while key != "end":
                    task = flow["nodes"][key]
                    actual.append((task["subject"], task["goal"]))
                    key = flow["wires"][key]["next"]
                self.assertEqual(actual, expected)

    def test_studio_asset_drops_compile_and_preserve_wires_and_typed_stacks(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "SRC/Tools/MissionStudio"))
        try:
            from quest_assets import Asset, apply_drop, change_stack, reorder_answer
            from quest_flow import example_flow, package_source
            from campaign import empty_board, place_missing
            from mission_source import build_draft, new_mission, new_package
        finally:
            sys.path.pop(0)
        source, board = new_package(), empty_board()
        graph = new_mission(source, "A messenger", "Test")
        code = graph["mission"]
        place_missing(board, source)
        flow = board["cards"][code]["flow"] = example_flow()
        ns, wires = flow["nodes"], flow["wires"]
        talk = wires["start"]["next"]
        first, second = wires[talk].values()
        reward, other_reward = wires[first]["next"], wires[second]["next"]
        initial_answers = ns[talk]["answers"].copy()
        reorder_answer(flow, talk, "A", "B")
        self.assertEqual(ns[talk]["answers"], initial_answers[::-1])
        self.assertEqual(wires[talk], {"A":second,"B":first})
        text = apply_drop(flow, Asset("phrase","Notice",line="Welcome"), (60,20), edge=("start","next"))
        self.assertEqual(wires[text], {"next":talk})
        self.assertEqual(wires["start"], {"next":text})
        apply_drop(flow, Asset("npc","Merchant","npc.9003"), (0,0), text)
        apply_drop(flow, Asset("item","Pearl","item.6.117.0",count=3), (0,0), reward)
        apply_drop(flow, Asset("item","Pearl","item.6.117.0",count=2), (0,0), reward)
        apply_drop(flow, Asset("stack","Pearl","item.6.117.0",count=5,origin=reward), (0,0), other_reward)
        before = copy.deepcopy(ns[other_reward]["bundle"])
        with self.assertRaises(ValueError):
            change_stack(ns[other_reward]["bundle"],"item.6.117.0",50000)
        self.assertEqual(before,ns[other_reward]["bundle"])
        apply_drop(flow, Asset("enemy","Wolf","mob.103"), (0,0), first)
        final = apply_drop(flow, Asset("npc","Guard","npc.20374"),(740,30),"end")
        self.assertEqual(wires[other_reward],{"next":final})
        self.assertEqual(wires[reward],{"next":final})
        self.assertEqual(wires[final],{"next":"end"})
        with tempfile.TemporaryDirectory() as directory:
            dest=build_draft(ARGS.compiler,source,{code:[9003,1]},Path(directory),board)
            pkg=json.loads((dest / "forras.json").read_bytes())
            native=pkg["missions"][0]
            self.assertEqual(native["choices"][text+".reply"],["OK"])
            self.assertIn("Merchant · Welcome",pkg["presentation"]["locales"]["hu"].values())
            self.assertEqual(native["rewards"][other_reward]["typed_items"],[dict(category=6,local=117,level=0,count=5)])
            self.assertFalse(native["rewards"][reward].get("typed_items"))
            self.assertEqual(package_source(pkg,board),pkg)

    def test_quest_graph_compiles_branches_shared_continuation_and_editor_sidecar(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "SRC/Tools/MissionStudio"))
        try:
            from campaign import empty_board, place_missing
            from mission_source import build_draft, new_mission, new_package, source_digest
            from quest_flow import connect, example_flow, fresh_id, import_flow, node, package_source, task_flag
        finally:
            sys.path.pop(0)
        source, board = new_package(), empty_board()
        graph = new_mission(source, "Border patrol", "Choose a path")
        code = graph["mission"]
        place_missing(board, source)
        flow = board["cards"][code]["flow"] = example_flow()
        ns = flow["nodes"]
        talk = next(k for k,n in ns.items() if n["kind"] == "dialogue")
        hunt, report = flow["wires"][talk].values()
        big, small = flow["wires"][hunt]["next"], flow["wires"][report]["next"]
        condition, timer = fresh_id(), fresh_id()
        ns[condition] = node("condition", 850, 320, test=hunt)
        ns[timer] = node("timer", 970, 100, duration=2000)
        for k in (big, small):
            connect(flow, k, "next", condition)
        connect(flow, condition, "yes", timer)
        connect(flow, condition, "no", "end")
        connect(flow, timer, "next", "end")
        original = copy.deepcopy((source, board))
        with self.assertRaises(ValueError):
            connect(flow, timer, "next", talk)
        rules = {code: [9003, 1]}
        with tempfile.TemporaryDirectory() as directory:
            output = build_draft(ARGS.compiler, source, rules, Path(directory), board)
            recovered = json.loads((output / "forras.json").read_bytes())
            sidecar = json.loads((output / "kampanyterv.json").read_bytes())
            self.assertEqual(source_digest(recovered), sidecar["source_digest"])
            self.assertEqual(sidecar["campaign"], board)
            self.assertEqual(package_source(recovered, board), recovered)
            self.assertTrue(import_flow(recovered, recovered["missions"][0])["readonly"])
            native = recovered["missions"][0]
            by_id = {n["id"]: n for n in native["nodes"]}
            self.assertEqual(by_id[native["root"]]["children"], [talk, talk+".branch", condition+".branch"])
            self.assertEqual(by_id[hunt]["completion_flags"], [task_flag(graph,hunt)])
            self.assertEqual(native["choices"][talk+".reply"], ["A","B"])
            self.assertEqual(sum(n["id"] == timer for n in native["nodes"]),1)
            self.run_tool("check-events", output / "mission.aurmission")
        self.assertEqual((source,board), original)
        del flow["wires"][talk]["A"]
        with self.assertRaisesRegex(ValueError, "Hiányzó vezeték"):
            package_source(source, board)

    def test_campaign_edges_preserve_native_prerequisites_and_layout(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "SRC/Tools/MissionStudio"))
        try:
            from campaign import empty_board, gate, links, place_missing, set_link
            from mission_source import add_objective, build_draft, new_mission, new_package
        finally:
            sys.path.pop(0)
        source = new_package()
        rules = {}
        for title in ("First", "Second", "Afterwards"):
            graph = new_mission(source, title, title)
            add_objective(source, graph, title, "npc_interacted", "9003", 1)
            rules[graph["mission"]] = [9003, 1]
        first, second, target = [g["mission"] for g in source["missions"]]
        native_rule = {"op": "not_flag", "key": "existing.story.rule"}
        graph["prerequisite"] = native_rule.copy()
        board = empty_board()
        place_missing(board, source)
        for parent in (first, second):
            set_link(source, parent, target)
        before = copy.deepcopy(source)
        with self.assertRaises(ValueError):
            set_link(source, target, first)
        with self.assertRaises(ValueError):
            set_link(source, second, target)
        self.assertEqual(source, before)
        gate(graph)["op"] = "any_of"
        with tempfile.TemporaryDirectory() as directory:
            folder = build_draft(ARGS.compiler, source, rules, Path(directory), board)
            recovered = json.loads((folder / "forras.json").read_bytes())
            self.assertEqual(links(recovered), [(first, target), (second, target)])
            self.assertEqual(gate(recovered["missions"][-1])["op"], "any_of")
            self.assertEqual(json.loads((folder / "kampanyterv.json").read_bytes())["campaign"], board)
        for parent in (first, second):
            set_link(source, parent, target, remove=True)
        self.assertEqual(graph["prerequisite"], native_rule)
        self.assertFalse(links(source))


if __name__ == "__main__":
    unittest.main(argv=[__file__, *REST])
