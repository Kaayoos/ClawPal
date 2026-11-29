"""The plugin SDK as one zip for people outside ClawPal's source tree (docs/FIRST-PLUGIN.md):
dist/clawpal-plugin-sdk-<API major>.<minor>.zip, attached to each release.

    python scripts/package-plugin-sdk.py [--out dist] [--cjson <folder with cJSON.h>]

It holds plugins/sdk (plugin.py, the headers, the export list, the API list and the template),
the Hello example, the guides, and the LVGL 8.4 and cJSON headers a plugin compiles against, with
their licences. The compiler is not included: it is ESP-IDF 5.5.2's xtensa-esp32s3-elf-gcc.
Entries carry a fixed date, so the same sources give the same zip."""
import argparse
import os
import pathlib
import re
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SDK = ROOT / "plugins" / "sdk"
LVGL = ROOT / "vendor" / "components" / "lvgl__lvgl"
STAMP = (2024, 1, 1, 0, 0, 0)


def api_version():
    text = (SDK / "include" / "clawpal_plugin.h").read_text(encoding="utf-8")
    return (int(re.search(r"#define CLAWPAL_API_MAJOR (\d+)", text).group(1)),
            int(re.search(r"#define CLAWPAL_API_MINOR (\d+)", text).group(1)))


def cjson_folder(given):
    for folder in filter(None, [given, os.environ.get("IDF_PATH") and pathlib.Path(os.environ["IDF_PATH"]) / "components/json/cJSON"]):
        folder = pathlib.Path(folder)
        if (folder / "cJSON.h").is_file() and (folder / "LICENSE").is_file():
            return folder
    sys.exit("cJSON's header was not found: pass --cjson or set IDF_PATH to ESP-IDF 5.5.2")


def files(cjson):
    """(path in the zip, source file) for everything the SDK holds."""
    yield "plugin.py", SDK / "plugin.py"
    yield "README.md", SDK / "README.md"
    yield "API.md", SDK / "API.md"
    yield "clawpal_exports.h", SDK / "clawpal_exports.h"
    for header in sorted((SDK / "include").glob("*.h")):
        yield f"include/{header.name}", header
    for source in sorted((SDK / "template").iterdir()):
        yield f"template/{source.name}", source
    for name in ("hello.c", "plugin.json"):
        yield f"examples/hello/{name}", ROOT / "plugins/examples/hello" / name
    yield "docs/FIRST-PLUGIN.md", ROOT / "docs/FIRST-PLUGIN.md"
    yield "docs/PLUGINS.md", ROOT / "docs/PLUGINS.md"
    yield "lvgl/lvgl.h", LVGL / "lvgl.h"
    yield "lvgl/LICENCE.txt", LVGL / "LICENCE.txt"
    for header in sorted((LVGL / "src").rglob("*.h")):
        yield "lvgl/" + header.relative_to(LVGL).as_posix(), header
    yield "cjson/cJSON.h", cjson / "cJSON.h"
    yield "cjson/LICENSE", cjson / "LICENSE"


def check_api_list():
    """API.md is the stable list: it must name every export."""
    exports = re.findall(r"^CP_EXPORT(?:_AS)?\((\w+),", (SDK / "clawpal_exports.h").read_text(encoding="utf-8"), re.M)
    listed = (SDK / "API.md").read_text(encoding="utf-8")
    missing = [name for name in exports if f"`{name}`" not in listed]
    if missing:
        sys.exit("plugins/sdk/API.md does not list: " + ", ".join(missing))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "dist")
    parser.add_argument("--cjson", type=pathlib.Path)
    args = parser.parse_args()
    check_api_list()
    major, minor = api_version()
    name = f"clawpal-plugin-sdk-{major}.{minor}"
    args.out.mkdir(parents=True, exist_ok=True)
    for old in args.out.glob("clawpal-plugin-sdk-*.zip"):
        old.unlink()
    target = args.out / f"{name}.zip"
    partial = target.with_name(target.name + ".partial")
    count = 0
    with zipfile.ZipFile(partial, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for path, source in files(cjson_folder(args.cjson)):
            if not source.is_file():
                sys.exit(f"missing from the SDK: {source}")
            info = zipfile.ZipInfo(f"{name}/{path}", STAMP)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o755 if path == "plugin.py" else 0o644) << 16
            data = source.read_bytes()
            if source.suffix in (".py", ".md", ".h", ".c", ".json", ".txt") or source.name == "LICENSE":
                data = data.replace(b"\r\n", b"\n")
            archive.writestr(info, data)
            count += 1
    partial.replace(target)
    print(f"{target}: {count} files, API {major}.{minor}, {target.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
