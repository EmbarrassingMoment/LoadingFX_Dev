"""
Rebuilds every LoadingFX material asset in dependency order (Material Functions first).
Run it with UE 5.5 so the saved assets stay loadable in 5.5.

Usage:
  UnrealEditor-Cmd.exe LoadingFX_Dev.uproject -run=pythonscript -script="<repo>/Plugins/DevMaterialTools/Tools/build_all.py"
"""
import os
import runpy

import unreal

TOOLS_DIR = os.path.join(
    unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_plugins_dir()),
    "DevMaterialTools", "Tools")

SCRIPTS = [
    "build_mf_glslmod.py",
    "build_mf_spinnercoords.py",
    "build_m_loadingdotring.py",
    "build_m_loadingdotgrid.py",
    "build_m_loadingboxes.py",
    "build_m_loadingspokes.py",
    "build_m_loadingarc.py",
    "build_m_loadingcomet.py",
    "build_m_loadingdotrow.py",
    "build_m_loadingdualarc.py",
    "build_m_loadingsegments.py",
    "build_m_loadingtimer.py",
    "build_m_loadinghourglass.py",
    "build_m_loadingbounce.py",
    "build_m_loadingripple.py",
    "build_m_loadingequalizer.py",
    "build_m_loadinggooey.py",
    "build_m_loadingmorph.py",
    "build_m_loadingbarslide.py",
    "build_m_loadingbarstripes.py",
    "build_m_loadingbarfill.py",
    "build_m_loadingline.py",
    "build_m_loadingchase.py",
    "build_m_loadingheartbeat.py",
    "build_m_loadingradar.py",
    "build_m_loadingdotwave.py",
    "build_m_loadingroll.py",
    "build_m_loadinghoneycomb.py",
    "build_m_loadingringfill.py",
]

for name in SCRIPTS:
    print(f"[BUILD] {name}")
    runpy.run_path(os.path.join(TOOLS_DIR, name), run_name="__main__")
