"""Make, build, package and install ClawPal plugins (docs/PLUGINS.md, docs/FIRST-PLUGIN.md).

    python plugin.py new <id> [--name "My app"] [--dir <folder>]  a new plugin from template/
    python plugin.py build <plugin folder>                     -> <folder>/build/<id>.clawpal-plugin
    python plugin.py run <plugin folder>                       build, install on the paired display, open it
    python plugin.py install <package>
    python plugin.py list
    python plugin.py remove <id>
    python plugin.py sign <package> --key <pem>         add a catalog signature (tests and the catalog)
    python plugin.py sdk-config <firmware build dir>    refresh include/sdkconfig.h (ClawPal's own tree)

This file works from ClawPal's source tree (plugins/sdk/, also reachable as scripts/plugin.py)
and from the SDK zip (scripts/package-plugin-sdk.py), which carries LVGL's and cJSON's headers
itself. Building needs the ESP-IDF 5.5.2 Xtensa compiler (xtensa-esp32s3-elf-gcc on PATH, in
IDF_TOOLS_PATH or ~/.espressif, or set CLAWPAL_XTENSA_GCC). Installing reads the PC app's pairing
from %USERPROFILE%/.clawpal/config.json (the token is decrypted with this Windows account's
DPAPI key and never printed or stored).
"""
import argparse
import ctypes
import glob
import hashlib
import hmac
import json
import os
import pathlib
import re
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import urllib.error
import urllib.request

SDK = pathlib.Path(__file__).resolve().parent
# ClawPal's source tree, when this runs from plugins/sdk there; None in the SDK zip.
REPO = SDK.parents[1] if (SDK.parents[1] / "firmware" / "main").is_dir() else None
ID_PATTERN = re.compile(r"^[a-z][a-z0-9_]{1,12}$")
KEY_PATTERN = re.compile(r"^[a-z0-9_]{1,15}$")
MAGIC = b"CLAWPLG1"
MANIFEST_MAX = 4096
SLOT_PACKAGE_MAX = 0x40000 - 0x1000
ELF_MAX = SLOT_PACKAGE_MAX - 20 - MANIFEST_MAX - 64
CHUNK = 32768


def api_version():
    text = (SDK / "include" / "clawpal_plugin.h").read_text(encoding="utf-8")
    major = int(re.search(r"#define CLAWPAL_API_MAJOR (\d+)", text).group(1))
    minor = int(re.search(r"#define CLAWPAL_API_MINOR (\d+)", text).group(1))
    return major, minor


def exports():
    """Every name a plugin may import, with the API minor that added it."""
    text = (SDK / "clawpal_exports.h").read_text(encoding="utf-8")
    names = {m.group(1): int(m.group(2)) for m in re.finditer(r"^CP_EXPORT\((\w+),\s*(\d+)\)", text, re.M)}
    names.update({m.group(1): int(m.group(3)) for m in re.finditer(r"^CP_EXPORT_AS\((\w+),\s*(\w+),\s*(\d+)\)", text, re.M)})
    return names


# ---- Building ----
def tool(name):
    gcc = os.environ.get("CLAWPAL_XTENSA_GCC")
    if gcc:
        candidate = pathlib.Path(gcc).with_name(pathlib.Path(gcc).name.replace("gcc", name))
        if candidate.exists():
            return str(candidate)
    found = shutil.which(f"xtensa-esp32s3-elf-{name}")
    if found:
        return found
    roots = [os.environ.get("IDF_TOOLS_PATH", ""), str(pathlib.Path.home() / ".espressif")]
    for root in filter(None, roots):
        hits = sorted(glob.glob(os.path.join(root, "tools", "xtensa-esp-elf", "*", "xtensa-esp-elf", "bin", f"xtensa-esp32s3-elf-{name}*")))
        if hits:
            return hits[-1]
    sys.exit(f"xtensa-esp32s3-elf-{name} not found: run from an ESP-IDF 5.5.2 shell or set CLAWPAL_XTENSA_GCC")


def cjson_dir():
    """cJSON's header, as ESP-IDF 5.5.2 has it: it ships in the SDK (cjson/)."""
    if not (SDK / "cjson" / "cJSON.h").exists():
        sys.exit("cjson/cJSON.h is missing from the SDK")
    return SDK / "cjson"


def lvgl_dir():
    """LVGL 8.4's headers: the SDK zip's own copy, else the firmware's vendored LVGL."""
    if (SDK / "lvgl" / "lvgl.h").exists():
        return SDK / "lvgl"
    if REPO and (REPO / "vendor" / "components" / "lvgl__lvgl" / "lvgl.h").exists():
        return REPO / "vendor" / "components" / "lvgl__lvgl"
    sys.exit("LVGL's headers are missing: use the SDK zip or ClawPal's source tree")


def compile_elf(source_dir, sources, out_dir, minor=None):
    gcc = tool("gcc")
    out_dir.mkdir(parents=True, exist_ok=True)
    elf = out_dir / "plugin.elf"
    lvgl = lvgl_dir()
    flags = ["-mlongcalls", "-Os", "-std=gnu17", "-Wall", "-Werror=implicit-function-declaration", "-fPIC", "-fno-common",
             "-ffunction-sections", "-fdata-sections", "-fvisibility=hidden", "-fstrict-volatile-bitfields",
             "-fno-jump-tables", "-fno-tree-switch-conversion",
             '-DLV_CONF_KCONFIG_EXTERNAL_INCLUDE="sdkconfig.h"', "-DLV_CONF_INCLUDE_SIMPLE", "-DCLAWPAL_PLUGIN_BUILD=1",
             *([f"-DCLAWPAL_PLUGIN_API_MINOR={minor}"] if minor is not None else []),
             f"-I{SDK / 'include'}", f"-I{lvgl}", f"-I{lvgl / 'src'}", f"-I{cjson_dir()}"]
    link = ["-nostdlib", "-nostartfiles", "-shared", "-Wl,-e,clawpal_plugin_main", "-Wl,--gc-sections",
            "-Wl,--strip-debug", "-Wl,--strip-discarded"]
    command = [gcc, *flags, *[str(source_dir / s) for s in sources], *link, "-o", str(elf)]
    if subprocess.run(command).returncode:
        sys.exit("the plugin did not compile")
    strip = [tool("strip"), "--strip-unneeded", "--remove-section=.comment", "--remove-section=.xt.lit",
             "--remove-section=.xt.prop", "--remove-section=.xtensa.info", str(elf)]
    subprocess.run(strip, check=True)
    return elf


def check_layout(elf):
    """elf_loader 2.1.0 rounds .text up to 4 bytes when it maps addresses; .rodata must not start
    inside that rounding, or its first bytes are handed out as instruction-bus addresses that
    fault on a byte read. CLAWPAL_PLUGIN keeps .rodata aligned; this catches a plugin without it."""
    out = subprocess.run([tool("readelf"), "-S", "-W", str(elf)], capture_output=True, text=True, check=True).stdout
    sections = {}
    for line in out.splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)", line)
        if m:
            sections[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16))
    if ".text" not in sections:
        sys.exit("the plugin has no code")
    text_end = sum(sections[".text"])
    for name in (".rodata", ".got.loc", ".data", ".bss"):
        if name in sections and sections[name][1] and sections[".text"][0] < sections[name][0] < (text_end + 3) & ~3:
            sys.exit(f"{name} starts inside .text's last word: use CLAWPAL_PLUGIN() for the entry point")


def imports(elf):
    out = subprocess.run([tool("nm"), "-D", "--undefined-only", str(elf)], capture_output=True, text=True, check=True).stdout
    return sorted({line.split()[-1] for line in out.splitlines() if line.strip()})


# Calls the compiler makes by itself: a plugin may never name them in its source.
COMPILER_CALLS = {"strcpy": 'snprintf(buffer, size, "%s", "text") or sprintf with "%s"', "stpcpy": "string copies",
                  "memcpy": "struct copies", "memset": "zeroing a struct or array", "strlen": "string handling",
                  "memmove": "overlapping copies", "strcat": "string building", "memchr": "strchr on a known length"}


def check_imports(elf, minor):
    """Every import must be one the display exports; returns the oldest API minor that has them
    all. A call the API doesn't have, or one newer than the SDK, stops the build with its name."""
    known = exports()
    problems, needs = [], 0
    for name in imports(elf):
        if name not in known:
            hint = f" (the compiler calls it for {COMPILER_CALLS[name]})" if name in COMPILER_CALLS else ""
            problems.append(f"{name}: not part of the plugin API {api_version()[0]}.{minor}{hint}")
        elif known[name] > minor:
            problems.append(f"{name}: added in API {api_version()[0]}.{known[name]}, newer than this SDK")
        else:
            needs = max(needs, known[name])
    if problems:
        sys.exit("the plugin calls what the display doesn't export, so no display could load it:" + chr(10) + "  " +
                 (chr(10) + "  ").join(problems) + chr(10) + "See API.md for what a plugin may call.")
    return needs


def check_spec(spec):
    """The rules the display applies to a manifest (firmware/main/plugins/buddy_plugin_manifest.c),
    so a mistake shows here rather than as bad_manifest at install."""
    problems = []
    if not isinstance(spec.get("id"), str) or not ID_PATTERN.match(spec["id"]):
        problems.append("id: 2 to 13 lower-case letters, digits or _, starting with a letter")
    if not isinstance(spec.get("name"), str) or not 1 <= len(spec["name"].encode()) <= 24:
        problems.append("name: 1 to 24 bytes")
    if not isinstance(spec.get("version"), str) or not re.match(r"^[0-9A-Za-z.+-]{1,16}$", spec["version"]):
        problems.append("version: up to 16 letters, digits and . + -")
    if len(str(spec.get("author", "")).encode()) > 32:
        problems.append("author: at most 32 bytes")
    for language, table in spec.get("strings", {}).items():
        if len(table) > 24:
            problems.append(f"strings.{language}: at most 24")
        for key, value in table.items():
            if not re.match(r"^[a-z0-9_]{1,23}$", key) or not isinstance(value, str) or not 1 <= len(value.encode()) <= 160:
                problems.append(f"strings.{language}.{key}: a key of a-z 0-9 _ and 1 to 160 bytes of text")
    permissions = spec.get("permissions", [])
    if (not isinstance(permissions, list) or len(permissions) > 8 or len(set(map(str, permissions))) != len(permissions) or
            any(not isinstance(w, str) or not KEY_PATTERN.match(w) for w in permissions)):
        problems.append("permissions: up to 8 different words of a-z, 0-9 and _ (network, storage, settings, autoload)")
    domains = spec.get("domains", [])
    if not isinstance(domains, list) or len(domains) > 8:
        problems.append("domains: a list of at most 8")
        domains = []
    for n, d in enumerate(domains):
        host = d.get("host") if isinstance(d, dict) else None
        if not isinstance(host, str) or not re.match(r"^(\*\.)?[a-z0-9.-]{1,61}$", host) or len(host) > 63:
            problems.append(f"domains[{n}].host: a lower-case host name such as api.example.com or *.example.com")
        if isinstance(d, dict) and len(str(d.get("why", "")).encode()) > 160:
            problems.append(f"domains[{n}].why: at most 160 bytes")
    settings = spec.get("settings", [])
    if not isinstance(settings, list) or len(settings) > 6:
        problems.append("settings: a list of at most 6")
        settings = []
    keys = set()

    def label(where, value):
        if not isinstance(value, dict) or not isinstance(value.get("en"), str) or not 1 <= len(value["en"].encode()) <= 160:
            problems.append(f"{where}: a label needs English text (\"en\"), 1 to 160 bytes")

    for n, s in enumerate(settings):
        where = f"settings[{n}]"
        if not isinstance(s, dict):
            problems.append(f"{where}: an object")
            continue
        key, kind, default = s.get("key"), s.get("type"), s.get("default")
        if not isinstance(key, str) or not KEY_PATTERN.match(key) or key in keys:
            problems.append(f"{where}.key: unique, 1 to 15 lower-case letters, digits or _")
        keys.add(key)
        label(f"{where}.label", s.get("label"))
        if kind == "switch":
            if default is not None and not isinstance(default, bool):
                problems.append(f"{where}.default: true or false")
        elif kind == "choice":
            choices = s.get("choices")
            if not isinstance(choices, list) or not 2 <= len(choices) <= 6:
                problems.append(f"{where}.choices: 2 to 6")
                continue
            values = [c.get("value") if isinstance(c, dict) else None for c in choices]
            if any(not isinstance(v, str) or not KEY_PATTERN.match(v) for v in values) or len(set(values)) != len(values):
                problems.append(f"{where}.choices: unique values of 1 to 15 lower-case letters, digits or _")
            for i, c in enumerate(choices):
                label(f"{where}.choices[{i}].label", c.get("label") if isinstance(c, dict) else None)
            if default is not None and default not in values:
                problems.append(f"{where}.default: one of the choices' values")
        elif kind == "number":
            low, high = s.get("min"), s.get("max")
            if not all(isinstance(v, int) and not isinstance(v, bool) and abs(v) <= 10**9 for v in (low, high)) or low >= high:
                problems.append(f"{where}: whole numbers min < max, within a billion either way")
            elif default is not None and (not isinstance(default, int) or isinstance(default, bool) or not low <= default <= high):
                problems.append(f"{where}.default: a whole number from min to max")
        elif kind == "text":
            longest = s.get("max_length", 32)
            if not isinstance(longest, int) or isinstance(longest, bool) or not 1 <= longest <= 64:
                problems.append(f"{where}.max_length: 1 to 64")
            elif default is not None and (not isinstance(default, str) or len(default.encode()) > longest):
                problems.append(f"{where}.default: text of at most max_length bytes")
        else:
            problems.append(f"{where}.type: switch, choice, number or text")
    if problems:
        sys.exit("plugin.json:\n  " + "\n  ".join(problems))


def manifest_for(spec, elf_bytes, api):
    manifest = {"format": 1, "id": spec["id"], "name": spec["name"], "version": spec["version"], "author": spec.get("author", ""),
                "api": f"{api[0]}.{api[1]}", "size": len(elf_bytes), "sha256": hashlib.sha256(elf_bytes).hexdigest()}
    for key in ("autoload", "icon", "strings", "settings", "permissions", "domains"):
        if key in spec:
            manifest[key] = spec[key]
    return json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def package(manifest, elf_bytes, signature=b""):
    if len(manifest) > MANIFEST_MAX:
        sys.exit(f"the manifest is {len(manifest)} bytes; the limit is {MANIFEST_MAX}")
    if len(elf_bytes) > ELF_MAX:
        sys.exit(f"the ELF is {len(elf_bytes)} bytes; the limit is {ELF_MAX}")
    return MAGIC + struct.pack("<III", len(manifest), len(signature), len(elf_bytes)) + manifest + signature + elf_bytes


def unpack(data):
    if data[:8] != MAGIC or len(data) < 20:
        sys.exit("not a ClawPal plugin package")
    m, s, e = struct.unpack_from("<III", data, 8)
    if 20 + m + s + e != len(data):
        sys.exit("the package's lengths don't add up")
    return data[20:20 + m], data[20 + m:20 + m + s], data[20 + m + s:]


def build(directory):
    directory = pathlib.Path(directory).resolve()
    spec = json.loads((directory / "plugin.json").read_text(encoding="utf-8-sig"))
    check_spec(spec)
    sdk = api_version()
    out = directory / "build"
    sources = spec.get("sources", ["main.c"])
    elf = compile_elf(directory, sources, out)
    needs = check_imports(elf, sdk[1])
    # plugin.json may ask for a newer minor than the calls need (for a hook added later), never
    # an older one.
    declared = re.fullmatch(r"(\d+)\.(\d+)", str(spec.get("api", "")))
    if declared and int(declared.group(1)) != sdk[0]:
        sys.exit(f"plugin.json says API {spec['api']}, but this SDK is API {sdk[0]}.{sdk[1]}")
    if declared and int(declared.group(2)) < needs:
        newer = sorted(n for n in imports(elf) if exports().get(n, 0) > int(declared.group(2)))
        sys.exit(f"plugin.json says API {spec['api']}, but {', '.join(newer)} need API {sdk[0]}.{needs}: change \"api\" to \"{sdk[0]}.{needs}\"")
    if declared and int(declared.group(2)) > sdk[1]:
        sys.exit(f"plugin.json says API {spec['api']}, newer than this SDK's {sdk[0]}.{sdk[1]}")
    minor = max(needs, int(declared.group(2)) if declared else 0)
    # Stamped with the oldest minor that has what the plugin calls, so older displays run it.
    if minor != sdk[1]:
        elf = compile_elf(directory, sources, out, minor)
        check_imports(elf, minor)
    check_layout(elf)
    api = (sdk[0], minor)
    elf_bytes = elf.read_bytes()
    data = package(manifest_for(spec, elf_bytes, api), elf_bytes)
    target = out / f"{spec['id']}.clawpal-plugin"
    target.write_bytes(data)
    shown = target.relative_to(pathlib.Path.cwd()) if target.is_relative_to(pathlib.Path.cwd()) else target
    print(f"{shown}: {len(data)} bytes, ELF {len(elf_bytes)} bytes, "
          f"{len(imports(elf))} imports, API {api[0]}.{api[1]}, sha256 {hashlib.sha256(elf_bytes).hexdigest()[:16]}")
    return target


def new(plugin_id, name, folder):
    """A plugin folder from template/: plugin.json and main.c, ready to build."""
    if not ID_PATTERN.match(plugin_id):
        sys.exit("an id is 2 to 13 lower-case letters, digits or _, starting with a letter")
    target = pathlib.Path(folder or plugin_id).resolve()
    if target.exists() and any(target.iterdir()):
        sys.exit(f"{target} already exists and is not empty")
    target.mkdir(parents=True, exist_ok=True)
    name = name or plugin_id.replace("_", " ").title()
    if len(name.encode()) > 24:
        sys.exit("a name has at most 24 bytes")
    for source in sorted((SDK / "template").iterdir()):
        text = source.read_text(encoding="utf-8")
        text = text.replace("@ID@", plugin_id).replace("@NAME@", json.dumps(name)[1:-1] if source.suffix == ".json" else name)
        (target / source.name).write_text(text, encoding="utf-8", newline="\n")
    check_spec(json.loads((target / "plugin.json").read_text(encoding="utf-8-sig")))
    print(f"made {target}: edit main.c and plugin.json, then: python {pathlib.Path(__file__).name} run {target}")


def sign(path, key_path):
    """Adds the catalog signature: ECDSA P-256 over SHA-256 of the manifest, raw r || s."""
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    data = pathlib.Path(path).read_bytes()
    manifest, _, elf_bytes = unpack(data)
    key = serialization.load_pem_private_key(pathlib.Path(key_path).read_bytes(), password=None)
    r, s = utils.decode_dss_signature(key.sign(manifest, ec.ECDSA(hashes.SHA256())))
    pathlib.Path(path).write_bytes(package(manifest, elf_bytes, r.to_bytes(32, "big") + s.to_bytes(32, "big")))
    print(f"signed {path}")


# ---- The paired display ----
class DataBlob(ctypes.Structure):
    _fields_ = [("cbData", ctypes.c_uint32), ("pbData", ctypes.POINTER(ctypes.c_char))]


def unprotect(text):
    import base64
    raw = base64.b64decode(text)
    buffer = ctypes.create_string_buffer(raw, len(raw))
    blob_in, blob_out = DataBlob(len(raw), buffer), DataBlob()
    if not ctypes.windll.crypt32.CryptUnprotectData(ctypes.byref(blob_in), None, None, None, None, 1, ctypes.byref(blob_out)):
        sys.exit("the PC app's pairing could not be decrypted on this Windows account")
    try:
        return ctypes.string_at(blob_out.pbData, blob_out.cbData).decode("utf-8")
    finally:
        ctypes.windll.kernel32.LocalFree(blob_out.pbData)


class Display:
    def __init__(self, address=None):
        config = json.loads((pathlib.Path.home() / ".clawpal" / "config.json").read_text(encoding="utf-8-sig"))
        self.token = unprotect(config["ProtectedToken"]) if config.get("ProtectedToken") else ""
        self.device = config.get("DeviceId", "")
        self.address = address or config.get("LastAddress", "")
        if len(self.token) != 64 or not self.address:
            sys.exit("pair the display with the ClawPal PC app first")
        self.challenge, self.counter = self.discover(), 0

    def discover(self):
        nonce = secrets.token_hex(16)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.settimeout(1.0)
            for _ in range(5):
                udp.sendto(f"BUDDYOS_DISCOVER_V1 {nonce}".encode(), (self.address, 42170))
                try:
                    data, sender = udp.recvfrom(1024)
                except socket.timeout:
                    continue
                hello = json.loads(data)
                if hello.get("nonce") != nonce or (self.device and hello.get("id") != self.device):
                    continue
                expected = hmac.new(self.token.encode(), f"{nonce}|{hello['id']}|42171|{hello.get('challenge', '')}".encode(), hashlib.sha256).hexdigest()
                if not hmac.compare_digest(expected, hello.get("proof", "")):
                    sys.exit("the display at that address did not prove it holds this pairing")
                return hello["challenge"]
        sys.exit(f"no ClawPal answered at {self.address}")

    def request(self, method, path, body=b"", content_type="application/octet-stream"):
        self.counter += 1
        body_hash = hashlib.sha256(body).hexdigest()
        message = f"clawpal-auth-v2\n{method}\n{path}\n{self.challenge}\n{self.counter}\n{body_hash}"
        signature = hmac.new(self.token.encode(), message.encode(), hashlib.sha256).hexdigest()
        headers = {"Authorization": f"ClawPal-HMAC c={self.challenge},n={self.counter},s={signature}"}
        if body:
            headers["X-ClawPal-Body-SHA256"] = body_hash
            headers["Content-Type"] = content_type
        request = urllib.request.Request(f"http://{self.address}:42171{path}", data=body if method == "POST" else None,
                                         headers=headers, method=method)
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                return response.status, json.loads(response.read() or b"{}")
        except urllib.error.HTTPError as error:
            text = error.read()
            try:
                return error.code, json.loads(text)
            except ValueError:
                return error.code, {"error": text.decode("utf-8", "replace")}

    def install(self, data):
        for offset in range(0, len(data), CHUNK):
            status, answer = self.request("POST", f"/plugin?offset={offset}&total={len(data)}", data[offset:offset + CHUNK])
            if status != 200:
                sys.exit(f"the display refused the package: {answer.get('error', status)}")
        return answer


def install(path, address=None, open_after=False):
    data = pathlib.Path(path).read_bytes()
    manifest = json.loads(unpack(data)[0])
    display = Display(address)
    answer = display.install(data)
    print(f"installed {manifest['id']} {manifest['version']} in slot {answer['slot']}: "
          f"{'verified' if answer['verified'] else 'unverified'}, {'trusted' if answer['trusted'] else 'waiting for a Trust tap on the display'}")
    if open_after:
        status, _ = display.request("POST", "/plugin-open", json.dumps({"id": manifest["id"]}).encode(), "application/json")
        print("opened on the display" if status == 200 else f"could not open it ({status})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("new"); p.add_argument("id"); p.add_argument("--name"); p.add_argument("--dir")
    for name in ("build", "run"):
        p = sub.add_parser(name)
        p.add_argument("directory")
        p.add_argument("--address")
    p = sub.add_parser("install"); p.add_argument("package"); p.add_argument("--address")
    p = sub.add_parser("list"); p.add_argument("--address")
    p = sub.add_parser("remove"); p.add_argument("id"); p.add_argument("--address")
    p = sub.add_parser("sign"); p.add_argument("package"); p.add_argument("--key", required=True)
    p = sub.add_parser("sdk-config"); p.add_argument("build_dir")
    args = parser.parse_args()
    if args.command == "new":
        new(args.id, args.name, args.dir)
    elif args.command == "build":
        build(args.directory)
    elif args.command == "run":
        install(build(args.directory), args.address, open_after=True)
    elif args.command == "install":
        install(args.package, args.address)
    elif args.command == "list":
        status, answer = Display(args.address).request("GET", "/plugins")
        if status != 200:
            sys.exit(f"this display has no plugins endpoint ({status})")
        storage = f", {answer['used']} of {answer['slots']} slots used, {answer['bytes'] // 1024} KB" if "used" in answer else ""
        print(f"API {answer['api']}, {answer['slots']} slots{storage}, developer mode {'on' if answer['developer'] else 'off'}")
        for p in answer["plugins"]:
            print(f"  {p['id']} {p['version']} ({p['state']}, {'verified' if p['verified'] else 'unverified'}) {p['sha256'][:16]}"
                  + (f" error {p['error']}" if p["error"] != "ok" else "") + (f" needs {p['missing']}" if p["missing"] else ""))
    elif args.command == "remove":
        status, _ = Display(args.address).request("POST", "/plugin-remove", json.dumps({"id": args.id}).encode(), "application/json")
        print("removed" if status == 200 else f"not removed ({status})")
    elif args.command == "sign":
        sign(args.package, args.key)
    elif args.command == "sdk-config":
        if not REPO:
            sys.exit("sdk-config refreshes ClawPal's own source tree")
        source = pathlib.Path(args.build_dir) / "config" / "sdkconfig.h"
        lines = [l for l in source.read_text(encoding="utf-8").splitlines() if l.startswith("#define CONFIG_LV_")]
        header = ["/* LVGL's configuration in ClawPal's firmware, which a plugin must compile against: the same on",
                  " * every board. Regenerate with scripts/plugin.py sdk-config <firmware build dir>; a change here",
                  " * changes LVGL's structures and so the plugin API (docs/PLUGINS.md). */", "#pragma once"]
        (SDK / "include" / "sdkconfig.h").write_text("\n".join(header + lines) + "\n", encoding="utf-8")
        print(f"{len(lines)} LVGL settings written")


if __name__ == "__main__":
    main()
