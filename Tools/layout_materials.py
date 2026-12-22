"""Arranges the LoadingFX material graphs with MaterialToolbox's auto layout, in the open UE 5.5 editor.

The builders only decide which nodes each comment box holds. The positions come from this pass, so run it
after every builder run, for the assets that builder wrote (see "Graph layout" in CLAUDE.md):

    python Tools/layout_materials.py                  every material and Material Function
    python Tools/layout_materials.py M_LoadingArc     only these assets

MaterialToolbox is installed in Plugins/MaterialToolbox (ignored by git), so every UE 5.5 editor on this
checkout has it. The layout measures live Slate widgets, so it needs a GUI editor whose window is not
minimized, and it applies each graph, so run it only on materials that compile (their builder's [TEST] passed).
When the layout changed M_LoadingDotRing, the prototype's GameTime copy of it is made again afterwards.
"""
import argparse
import json
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
UE_EXEC = REPO / "Tools" / "ue_exec.py"
GAMETIME_BUILDER = REPO / "Plugins" / "DevMaterialTools" / "Tools" / "build_proto_gametime_variant.py"
GAMETIME_SOURCE = REPO / "Plugins" / "LoadingFX" / "Content" / "Materials" / "M_LoadingDotRing.uasset"
FOLDERS = ("/LoadingFX/MaterialFunctions", "/LoadingFX/Materials")
# Room for four lines of comment text. The plugin's default, 64, holds two.
CONFIG = {"comment_pad_top": 130.0}
TIMEOUT_SECONDS = 120


def run(code):
    """Runs Python in the editor and returns its last line of output."""
    result = subprocess.run([sys.executable, str(UE_EXEC), "-c", code], capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"The editor command failed:\n{result.stdout}{result.stderr}")
    return result.stdout.strip().splitlines()[-1]


def run_file(path):
    """Runs a script file in the editor and returns its whole output."""
    result = subprocess.run([sys.executable, str(UE_EXEC), str(path)], capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{path.name} failed in the editor:\n{result.stdout}{result.stderr}")
    return result.stdout


def list_assets():
    code = ("import json, unreal\n"
            f"folders = {FOLDERS!r}\n"
            "unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(list(folders), True)\n"
            "print(json.dumps([p.split('.')[0] for f in folders\n"
            "                  for p in unreal.EditorAssetLibrary.list_assets(f, recursive=False)]))")
    return json.loads(run(code))


def comment_count(path):
    return int(run("import unreal\n"
                   f"a = unreal.load_asset({path!r})\n"
                   "tools = unreal.DevMaterialTools\n"
                   "print(len(tools.get_function_comment_texts(a) if isinstance(a, unreal.MaterialFunction)\n"
                   "          else tools.get_material_comment_texts(a)))"))


def layout(path):
    code = (f"import mtb_auto_layout as m; print(m.layout_asset({path!r}, apply=True, save=True, close=True, "
            f"config={CONFIG!r}))")
    if run(code) != "True":
        return {"ok": False, "message": "the layout was not scheduled"}
    deadline = time.monotonic() + TIMEOUT_SECONDS
    while time.monotonic() < deadline:
        time.sleep(0.5)
        result = json.loads(run("import mtb_auto_layout as m; print(m.get_last_result_json())"))
        if result.get("state") != "pending":
            return result
    return {"ok": False, "message": f"no result after {TIMEOUT_SECONDS} s"}


def main():
    parser = argparse.ArgumentParser(description="Arrange the LoadingFX material graphs.")
    parser.add_argument("names", nargs="*", help="asset names (default: all)")
    args = parser.parse_args()

    if "ModuleNotFoundError" in run("try:\n    import mtb_auto_layout\n    print('ok')\n"
                                    "except ImportError as e:\n    print('ModuleNotFoundError')"):
        sys.exit("MaterialToolbox is not loaded in the editor: install it into Plugins/MaterialToolbox and restart "
                 "the editor (see \"Graph layout\" in CLAUDE.md).")

    assets = list_assets()
    if args.names:
        unknown = sorted(set(args.names) - {a.rsplit("/", 1)[1] for a in assets})
        if unknown:
            sys.exit(f"Not a LoadingFX material or Material Function: {', '.join(unknown)}")
        assets = [a for a in assets if a.rsplit("/", 1)[1] in args.names]
    # A layout that moves nothing saves the same bytes.
    dot_ring_before = GAMETIME_SOURCE.read_bytes()
    failed = 0
    for path in assets:
        name = path.rsplit("/", 1)[1]
        comments = comment_count(path)
        result = layout(path)
        kept = result.get("comment_blocks", 0)
        if not result.get("ok") or not result.get("saved"):
            print(f"{name}: FAILED: {result.get('message')}")
            failed += 1
        elif result.get("unmeasured", 0):
            # Laid out with a default size: the window was minimized or the editor tab was behind another.
            print(f"{name}: {result['unmeasured']} nodes were not measured: bring the editor window up and run again")
            failed += 1
        elif kept != comments:
            # A comment with no node entirely inside its box stays where it is, away from the group it describes.
            print(f"{name}: only {kept} of {comments} comments hold nodes: fix the boxes in its builder")
            failed += 1
        else:
            print(f"{name}: {result['arranged']} nodes, {kept} comments, {result['crossings']} crossings")
    print(f"{len(assets) - failed} of {len(assets)} arranged")

    if GAMETIME_SOURCE.read_bytes() != dot_ring_before:
        output = run_file(GAMETIME_BUILDER)
        passed = "[TEST] RESULT: PASS" in output
        print(f"{GAMETIME_BUILDER.name}: {'PASS' if passed else 'FAIL'}")
        if not passed:
            print(output)
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
