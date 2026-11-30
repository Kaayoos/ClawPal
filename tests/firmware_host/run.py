"""Build and run the firmware parser host tests.

Usage: python tests/firmware_host/run.py [--cjson DIR] [--fuzz N]
DIR holds cJSON.c/cJSON.h; it defaults to ESP-IDF's copy under $IDF_PATH.
N is the number of mutated telemetry messages to try (default 200000).
Uses $CC, gcc, cc or clang, falling back to `python -m ziglang cc`.
"""
import argparse, importlib.util, os, pathlib, shutil, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parent.parent
MAIN = REPO / "firmware" / "main"


def compiler():
    if os.environ.get("CC"):
        return os.environ["CC"].split()
    for name in ("gcc", "cc", "clang"):
        if shutil.which(name):
            return [name]
    if importlib.util.find_spec("ziglang"):
        return [sys.executable, "-m", "ziglang", "cc"]
    sys.exit("No C compiler found; install gcc or run: python -m pip install --require-hashes -r tests/simulator/requirements.txt")


def main():
    parser = argparse.ArgumentParser()
    idf = os.environ.get("IDF_PATH")
    parser.add_argument("--cjson", type=pathlib.Path, default=pathlib.Path(idf) / "components/json/cJSON" if idf else None)
    parser.add_argument("--fuzz", type=int, default=200000, help="mutated telemetry messages and plugin manifests to try")
    parser.add_argument("--mbedtls", type=pathlib.Path, default=pathlib.Path(idf) / "components/mbedtls/mbedtls" if idf else None,
                        help="ESP-IDF's mbedTLS, for the plugin signature checks")
    args = parser.parse_args()
    if not args.cjson or not (args.cjson / "cJSON.c").exists():
        sys.exit("cJSON source not found; pass --cjson or set IDF_PATH")
    sources = [HERE / "test_parsers.c", MAIN / "settings/buddy_settings.c", MAIN / "ui/buddy_theme_data.c",
               MAIN / "weather/buddy_weather_parse.c",
               MAIN / "network/buddy_telemetry_parse.c", MAIN / "network/buddy_telemetry_sections.c", *sorted(MAIN.glob("apps/*/buddy_*_telemetry.c")), MAIN / "network/buddy_auth.c",
               MAIN / "plugins/buddy_plugin_pkg.c", MAIN / "plugins/buddy_plugin_manifest.c", MAIN / "plugins/buddy_plugin_json.c",
               MAIN / "network/buddy_shortcuts_parse.c", MAIN / "network/buddy_lyrics_parse.c", MAIN / "network/buddy_pin_jpeg.c", MAIN / "ui/buddy_shortcut_data.c", MAIN / "apps/printer/buddy_printer_watch.c",
               args.cjson / "cJSON.c"]
    includes = [HERE / "shim", args.cjson, MAIN / "settings", MAIN / "weather", MAIN / "language", MAIN / "ui",
                MAIN / "network", MAIN / "include", MAIN / "plugins", *sorted(p for p in (MAIN / "apps").iterdir() if p.is_dir())]
    with tempfile.TemporaryDirectory() as out:
        exe = pathlib.Path(out) / "firmware_parsers"
        # Each app's checks: apps/<key>.c defines <key>_checks(), found by name.
        tests = sorted((HERE / "apps").glob("*.c"))
        table = [f'#include "{t.as_posix()}"' for t in tests]
        table += ["static void app_checks(void)", "{", *[f"    {t.stem}_checks();" for t in tests], "}", ""]
        (pathlib.Path(out) / "app_checks.inc").write_text("\n".join(table), encoding="utf-8")
        includes.append(pathlib.Path(out))
        command = [*compiler(), "-std=gnu17", "-O1", "-Wall", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                   "-include", str(HERE / "shim/host_string.h"),
                   *[f"-I{p}" for p in includes], *map(str, sources), "-lm", "-o", str(exe)]
        if subprocess.run(command).returncode:
            # Some toolchains lack the sanitizer runtime; the checks still matter without it.
            command = [c for c in command if not c.startswith(("-fsanitize", "-fno-sanitize"))]
            if subprocess.run(command).returncode:
                sys.exit("Firmware parser tests did not compile")
        result = subprocess.run([str(exe), str(args.fuzz)]).returncode
        if result:
            sys.exit(result)
        sys.exit(signature_checks(args.mbedtls, pathlib.Path(out)))


def signature_checks(mbedtls, out):
    """The plugin catalog signature (plugins/buddy_plugin_sig.c) against the real mbedTLS."""
    if not mbedtls or not (mbedtls / "library" / "ecdsa.c").exists():
        sys.exit("mbedTLS source not found; pass --mbedtls or set IDF_PATH")
    here = HERE / "signature"
    library = ["ecdsa", "ecp", "ecp_curves", "bignum", "bignum_core", "constant_time", "platform", "platform_util", "sha256", "asn1parse", "asn1write"]
    exe = out / "plugin_signature"
    command = [*compiler(), "-std=gnu17", "-O1", "-w", f'-DMBEDTLS_CONFIG_FILE="{(here / "host_mbedtls_config.h").as_posix()}"',
               f"-I{mbedtls / 'include'}", f"-I{mbedtls / 'library'}", f"-I{MAIN / 'plugins'}", f"-I{here}",
               str(here / "test_plugin_signature.c"), str(MAIN / "plugins/buddy_plugin_sig.c"),
               *[str(mbedtls / "library" / f"{name}.c") for name in library], "-o", str(exe)]
    if subprocess.run(command).returncode:
        sys.exit("Plugin signature tests did not compile")
    return subprocess.run([str(exe)]).returncode


if __name__ == "__main__":
    main()
