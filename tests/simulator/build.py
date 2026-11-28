"""Build the ClawPal display simulator with zig cc (pip install ziglang).

Compiles the vendored LVGL 8.4, the unmodified firmware UI/asset/language
sources and sim_main.c into .sim-output/<profile>/clawpal_sim.exe.
"""
import concurrent.futures as futures
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parent.parent
PROFILE = int(sys.argv[1]) if len(sys.argv)>1 else 0
OUT = REPO / ".sim-output" / str(PROFILE)
OBJ = OUT / "obj"
LVGL = REPO / "vendor" / "components" / "lvgl__lvgl"
FW = REPO / "firmware" / "main"

INCLUDES = [HERE, HERE / "shim", LVGL, LVGL / "src", FW / "include", FW / "ui", FW / "assets",
            FW / "language", FW / "weather", FW / "settings", FW / "network", REPO / "firmware" / "components" / "board" / "include"]
# Each app keeps its files in firmware/main/apps/<name>/.
INCLUDES += sorted(p for p in (FW / "apps").iterdir() if p.is_dir())
FLAGS = ["-O2", "-std=gnu17", "-target", "x86_64-windows-gnu", "-w",
         f"-DCLAWPAL_PROFILE={PROFILE}", '-DLV_CONF_KCONFIG_EXTERNAL_INCLUDE="sdkconfig.h"', "-DLV_CONF_INCLUDE_SIMPLE",
         "-include", str(HERE / "shim" / "sim_force.h")] + [f"-I{p}" for p in INCLUDES]


def sources():
    files = sorted((LVGL / "src").rglob("*.c"))
    files += sorted((FW / "ui").glob("*.c"))
    # Telemetry parsers need cJSON; the scenes hand the apps their state directly.
    files += sorted(f for f in (FW / "apps").glob("*/*.c") if not f.name.endswith("_telemetry.c"))
    files += sorted((FW / "assets").glob("*.c"))
    files += sorted((FW / "language").glob("*.c"))
    # The Pins scenes check their pictures as POST /pin does.
    files.append(FW / "network" / "buddy_pin_jpeg.c")
    files.append(HERE / "sim_main.c")
    # One scene file per app in scenes/ (sim_scene.h), found by name: scenes/<key>.c.
    scenes = sorted((HERE / "scenes").glob("*.c"))
    files += scenes
    files.append(scene_table(scenes))
    return files


def scene_table(scenes):
    """Writes the list of app scenes for `clawpal_sim.exe <dir> <look> - app <key>`."""
    OUT.mkdir(parents=True, exist_ok=True)
    names = [s.stem for s in scenes]
    lines = ['#include "sim_scene.h"', '#include <string.h>']
    lines += [f"int sim_scene_{n}(void);" for n in names]
    lines += ["int sim_app_scene(const char *key)", "{"]
    lines += [f'    if (!strcmp(key, "{n}")) return sim_scene_{n}();' for n in names]
    lines += ["    return 2;", "}", ""]
    path = OUT / "sim_scenes.c"
    text = "\n".join(lines)
    if not path.exists() or path.read_text(encoding="utf-8") != text: path.write_text(text, encoding="utf-8")
    return path


def compile_one(src: pathlib.Path):
    rel = src.relative_to(REPO) if REPO in src.parents and OUT not in src.parents else src.name
    obj = OBJ / (str(rel).replace(os.sep, "_").replace("/", "_") + ".o")
    deps = [src, *FW.rglob("*.h"), *FW.rglob("*.inc"), * (REPO / "firmware" / "components" / "board" / "include").glob("*.h"), HERE / "shim" / "sim_force.h", HERE / "shim" / "sdkconfig.h"]
    if obj.exists() and obj.stat().st_mtime > max(d.stat().st_mtime for d in deps):
        return obj, None
    cmd = [sys.executable, "-m", "ziglang", "cc", *FLAGS, "-c", str(src), "-o", str(obj)]
    result = subprocess.run(cmd, capture_output=True, text=True)
    return obj, (result.stderr if result.returncode else None)


def main():
    OBJ.mkdir(parents=True, exist_ok=True)
    objs, errors = [], []
    with futures.ThreadPoolExecutor(max_workers=min(8,os.cpu_count() or 4)) as pool:
        for obj, error in pool.map(compile_one, sources()):
            objs.append(obj)
            if error:
                errors.append(error)
    if errors:
        print("\n".join(errors[:5]))
        sys.exit(1)
    exe = OUT / "clawpal_sim.exe"
    # A response file keeps the command line under Windows' limit in deep checkouts such as worktrees.
    rsp = OUT / "link.rsp"
    rsp.write_text("\n".join('"' + str(o).replace("\\", "/") + '"' for o in objs), encoding="utf-8")
    link = [sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu", "-O2", "-o", str(exe), "@" + str(rsp)]
    result = subprocess.run(link, capture_output=True, text=True)
    if result.returncode:
        print(result.stderr)
        sys.exit(1)
    print(exe)


if __name__ == "__main__":
    main()
