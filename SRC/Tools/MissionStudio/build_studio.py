"""Package the standalone Windows editor with the same compiler as the server."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from target_names import make_index


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--map-ecs-compiler", type=Path, help="Compiler for the map-system-to-ecs server export")
    inputs = parser.add_mutually_exclusive_group(required=True)
    inputs.add_argument("--catalog", type=Path, help="Published CatalogEditorTool read response")
    inputs.add_argument("--targets", type=Path, help="Previously exported mission_targets.json")
    parser.add_argument("--actors", type=Path, help="Named actor types exported from player.mob_proto, indexed by race")
    parser.add_argument("--maps", type=Path, help="Server data/map directory; bundle its index, settings and town spawn files")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    compiler = args.compiler.resolve(strict=True)
    crypto = compiler.with_name("libcrypto-3-x64.dll").resolve(strict=True)
    output = args.output.resolve()
    if (output / "MissionStudio").exists():
        parser.error("Choose a new output directory to preserve the existing release.")
    with tempfile.TemporaryDirectory() as work:
        labels = Path(__file__).resolve().parents[3] / "config/server_manager/content_names_hu.json"
        index = Path(work) / "mission_targets.json"
        if args.targets:
            if args.actors:
                parser.error("--actors is used with --catalog, not --targets.")
            targets = json.loads(args.targets.read_bytes())
            if not isinstance(targets, dict) or any(not isinstance(targets.get(k), dict) for k in ("mob", "item")):
                parser.error("--targets must contain the exported mob and item indexes.")
        else:
            actors = json.loads(args.actors.read_bytes()) if args.actors else None
            targets = make_index(json.loads(labels.read_bytes()), json.loads(args.catalog.read_bytes()), actors)
        index.write_text(json.dumps(targets, ensure_ascii=False), encoding="utf-8")
        map_args = []
        if args.maps:
            from map_catalog import export_map_files
            maps = export_map_files(args.maps, Path(work) / "maps")
            map_args = ["--add-data", f"{maps}:maps"]
        ecs_args = []
        if args.map_ecs_compiler:
            ecs = args.map_ecs_compiler.resolve(strict=True)
            ecs_crypto = ecs.with_name("libcrypto-3-x64.dll").resolve(strict=True)
            ecs_args = ["--add-binary", f"{ecs}:map-ecs", "--add-binary", f"{ecs_crypto}:map-ecs"]
        subprocess.run([sys.executable, "-m", "PyInstaller", "--windowed", "--onedir",
                        "--name", "MissionStudio", "--icon", str(Path(__file__).with_name("art") / "nexoria.ico"),
                        "--distpath", str(output),
                        "--workpath", str(Path(work)/"build"), "--specpath", work,
                        "--add-binary", f"{compiler}:.", "--add-binary", f"{crypto}:.", "--add-data", f"{index}:.",
                        "--add-data", f"{Path(__file__).with_name('art').resolve()}:art",
                        *map_args, *ecs_args,
                        str(Path(__file__).with_name("studio.pyw").resolve())], check=True)
        shutil.copy2(Path(__file__).with_name("README.md"), output / "MissionStudio/README.md")


if __name__ == "__main__":
    main()
