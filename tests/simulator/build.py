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
            FW / "language", FW / "weather", FW / "settings", FW / "network", REPO / "firmware" / "components" / "board" / "include",
            FW / "plugins", REPO / "plugins" / "sdk" / "include"]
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
    # Plugins: the host the display runs, a stand-in for its flash and loader, and the example
    # plugins compiled in (plugin_sources).
    files += [FW / "plugins" / "buddy_plugin_pkg.c", FW / "plugins" / "buddy_plugin_host.c", HERE / "sim_plugins.c"]
    files += [src for src, _ in plugin_sources()]
    files.append(plugin_table())
    # One scene file per app in scenes/ (sim_scene.h), found by name: scenes/<key>.c.
    scenes = sorted((HERE / "scenes").glob("*.c"))
    files += scenes
    files.append(scene_table(scenes))
    return files


def example_plugins():
    """plugins/examples/<dir>/plugin.json, each built into the simulator."""
    import json
    for spec_path in sorted((REPO / "plugins" / "examples").glob("*/plugin.json")):
        yield spec_path.parent, json.loads(spec_path.read_text(encoding="utf-8"))


def plugin_sources():
    return [(folder / name, spec["id"]) for folder, spec in example_plugins() for name in spec.get("sources", ["main.c"])]


def c_string(text):
    """A C string literal; non-ASCII bytes as hex escapes, each closing its literal."""
    out = []
    for c in text:
        if c in '"\\':
            out.append('\\' + c)
        elif c.isascii() and c.isprintable():
            out.append(c)
        else:
            out.append(''.join(f'\\x{b:02x}""' for b in c.encode('utf-8')))
    return '"' + ''.join(out) + '"'


def plugin_table():
    """Each example's manifest as C, so the simulator needs no JSON parser for it."""
    lines = ['#include <string.h>', '#include "buddy_plugin_pkg.h"']
    entries = []
    for folder, spec in example_plugins():
        pid = spec["id"]
        lines.append(f"int sim_plugin_main_{pid}(int argc, char **argv);")
        lines.append(f"static void manifest_{pid}(buddy_plugin_manifest_t *m)")
        lines.append("{")
        for field in ("id", "name", "version", "author"):
            lines.append(f"    strcpy(m->{field}, {c_string(spec.get(field, ''))});")
        lines.append("    m->api_major = 1; m->api_minor = 0;")
        icon = spec.get("icon", {})
        for i, line in enumerate(icon.get("lines", [])):
            lines.append(f"    memcpy(m->lines[{i}], (const unsigned char[]){{{', '.join(map(str, line))}}}, 4);")
        for i, box in enumerate(icon.get("boxes", [])):
            lines.append(f"    memcpy(m->boxes[{i}], (const unsigned char[]){{{', '.join(map(str, box))}}}, 5);")
        lines.append(f"    m->icon_lines = {len(icon.get('lines', []))}; m->icon_boxes = {len(icon.get('boxes', []))};")
        pool = 0
        for language, index in (("en", 0), ("pl", 1)):
            for n, (key, value) in enumerate(spec.get("strings", {}).get(language, {}).items()):
                for text, field in ((key, "string_key"), (value, "string_value")):
                    lines.append(f"    strcpy(m->pool + {pool}, {c_string(text)}); m->{field}[{index}][{n}] = {pool};")
                    pool += len(text.encode("utf-8")) + 1
                lines.append(f"    m->string_count[{index}] = {n + 1};")
        # Settings the same way the display's parser keeps them (buddy_plugin_pkg.h).
        def pooled(text):
            nonlocal pool
            lines.append(f"    strcpy(m->pool + {pool}, {c_string(text)});")
            pool += len(text.encode("utf-8")) + 1
            return pool - len(text.encode("utf-8")) - 1

        def label(target, value):
            for index, language in enumerate(("en", "pl")):
                lines.append(f"    {target}[{index}] = {pooled(value[language]) if value.get(language) else 'BUDDY_PLUGIN_NO_TEXT'};")

        kinds = {"switch": 0, "choice": 1, "number": 2, "text": 3}
        known = [s for s in spec.get("settings", []) if s.get("type") in kinds]
        for n, s in enumerate(known):
            at = f"m->settings[{n}]"
            lines.append(f"    strcpy({at}.key, {c_string(s['key'])}); {at}.type = {kinds[s['type']]};")
            label(f"{at}.label", s["label"])
            if s["type"] == "switch":
                lines.append(f"    {at}.initial = {1 if s.get('default') else 0};")
            elif s["type"] == "choice":
                values = [c["value"] for c in s["choices"]]
                for i, choice in enumerate(s["choices"]):
                    lines.append(f"    {at}.choice_value[{i}] = {pooled(choice['value'])};")
                    label(f"{at}.choice_label[{i}]", choice["label"])
                lines.append(f"    {at}.choice_count = {len(values)}; {at}.initial = {values.index(s.get('default', values[0]))};")
            elif s["type"] == "number":
                lines.append(f"    {at}.min = {s['min']}; {at}.max = {s['max']}; {at}.initial = {s.get('default', s['min'])};")
            else:
                lines.append(f"    {at}.max_length = {s.get('max_length', 32)}; {at}.text = {pooled(s.get('default', ''))};")
        lines.append(f"    m->setting_count = {len(known)};")
        lines.append(f"    m->pool_used = {pool};")
        lines.append("}")
        entries.append(f'    {{"{pid}", manifest_{pid}, sim_plugin_main_{pid}}},')
    lines.append("typedef struct { const char *id; void (*manifest)(buddy_plugin_manifest_t *); int (*entry)(int, char **); } sim_plugin_t;")
    lines.append("const sim_plugin_t sim_plugin_table[] = {")
    lines += entries or ['    {"", 0, 0},']
    lines.append("};")
    lines.append(f"const unsigned sim_plugin_count = {len(entries)};")
    path = OUT / "sim_plugin_table.c"
    text = "\n".join(lines) + "\n"
    OUT.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text(encoding="utf-8") != text: path.write_text(text, encoding="utf-8")
    return path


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
    deps = [src, *FW.rglob("*.h"), *(REPO / "plugins" / "sdk").rglob("*.h"), *FW.rglob("*.inc"), * (REPO / "firmware" / "components" / "board" / "include").glob("*.h"), HERE / "shim" / "sim_force.h", HERE / "shim" / "sdkconfig.h"]
    if obj.exists() and obj.stat().st_mtime > max(d.stat().st_mtime for d in deps):
        return obj, None
    # An example plugin's entry is renamed so several can live in one program.
    plugin = {str(path): pid for path, pid in plugin_sources()}.get(str(src))
    extra = [f"-Dclawpal_plugin_main=sim_plugin_main_{plugin}"] if plugin else []
    cmd = [sys.executable, "-m", "ziglang", "cc", *FLAGS, *extra, "-c", str(src), "-o", str(obj)]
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
