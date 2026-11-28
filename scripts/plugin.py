"""Build, package and install ClawPal plugins (docs/PLUGINS.md).

    python scripts/plugin.py build plugins/examples/hello      -> build/hello.clawpal-plugin
    python scripts/plugin.py run plugins/examples/hello        build, install on the paired display, open it
    python scripts/plugin.py install <package>
    python scripts/plugin.py list
    python scripts/plugin.py remove <id>
    python scripts/plugin.py sign <package> --key <pem>         add a catalog signature (tests and the catalog)
    python scripts/plugin.py sdk-config <firmware build dir>    refresh plugins/sdk/include/sdkconfig.h

Building needs the ESP-IDF 5.5.2 Xtensa compiler (on PATH, in IDF_TOOLS_PATH, or set
CLAWPAL_XTENSA_GCC) and cJSON's header from IDF_PATH. Installing reads the PC app's pairing from
%USERPROFILE%/.clawpal/config.json (the token is decrypted with this Windows account's DPAPI key
and never printed or stored).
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

ROOT = pathlib.Path(__file__).resolve().parents[1]
SDK = ROOT / "plugins" / "sdk"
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
    idf = os.environ.get("IDF_PATH")
    path = pathlib.Path(idf) / "components" / "json" / "cJSON" if idf else None
    if not path or not (path / "cJSON.h").exists():
        sys.exit("cJSON.h not found: set IDF_PATH to ESP-IDF 5.5.2")
    return path


def compile_elf(source_dir, sources, out_dir):
    gcc = tool("gcc")
    out_dir.mkdir(parents=True, exist_ok=True)
    elf = out_dir / "plugin.elf"
    lvgl = ROOT / "vendor" / "components" / "lvgl__lvgl"
    flags = ["-mlongcalls", "-Os", "-std=gnu17", "-Wall", "-Werror=implicit-function-declaration", "-fPIC", "-fno-common",
             "-ffunction-sections", "-fdata-sections", "-fvisibility=hidden", "-fstrict-volatile-bitfields",
             "-fno-jump-tables", "-fno-tree-switch-conversion",
             '-DLV_CONF_KCONFIG_EXTERNAL_INCLUDE="sdkconfig.h"', "-DLV_CONF_INCLUDE_SIMPLE", "-DCLAWPAL_PLUGIN_BUILD=1",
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


def check_imports(elf, minor):
    known = exports()
    problems = []
    for name in imports(elf):
        if name not in known:
            problems.append(f"{name} is not part of the plugin API")
        elif known[name] > minor:
            problems.append(f"{name} needs API minor {known[name]}")
    if problems:
        sys.exit("the plugin calls what the display doesn't export:\n  " + "\n  ".join(problems))


def manifest_for(spec, elf_bytes, api):
    manifest = {"format": 1, "id": spec["id"], "name": spec["name"], "version": spec["version"], "author": spec.get("author", ""),
                "api": f"{api[0]}.{api[1]}", "size": len(elf_bytes), "sha256": hashlib.sha256(elf_bytes).hexdigest()}
    for key in ("autoload", "icon", "strings"):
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
    spec = json.loads((directory / "plugin.json").read_text(encoding="utf-8"))
    api = api_version()
    out = directory / "build"
    elf = compile_elf(directory, spec.get("sources", ["main.c"]), out)
    check_imports(elf, api[1])
    check_layout(elf)
    elf_bytes = elf.read_bytes()
    data = package(manifest_for(spec, elf_bytes, api), elf_bytes)
    target = out / f"{spec['id']}.clawpal-plugin"
    target.write_bytes(data)
    print(f"{target.relative_to(ROOT) if target.is_relative_to(ROOT) else target}: {len(data)} bytes, ELF {len(elf_bytes)} bytes, "
          f"{len(imports(elf))} imports, API {api[0]}.{api[1]}, sha256 {hashlib.sha256(elf_bytes).hexdigest()[:16]}")
    return target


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
    if args.command == "build":
        build(args.directory)
    elif args.command == "run":
        install(build(args.directory), args.address, open_after=True)
    elif args.command == "install":
        install(args.package, args.address)
    elif args.command == "list":
        status, answer = Display(args.address).request("GET", "/plugins")
        if status != 200:
            sys.exit(f"this display has no plugins endpoint ({status})")
        print(f"API {answer['api']}, {answer['slots']} slots, developer mode {'on' if answer['developer'] else 'off'}")
        for p in answer["plugins"]:
            print(f"  {p['id']} {p['version']} ({p['state']}, {'verified' if p['verified'] else 'unverified'}) {p['sha256'][:16]}"
                  + (f" error {p['error']}" if p["error"] != "ok" else "") + (f" needs {p['missing']}" if p["missing"] else ""))
    elif args.command == "remove":
        status, _ = Display(args.address).request("POST", "/plugin-remove", json.dumps({"id": args.id}).encode(), "application/json")
        print("removed" if status == 200 else f"not removed ({status})")
    elif args.command == "sign":
        sign(args.package, args.key)
    elif args.command == "sdk-config":
        source = pathlib.Path(args.build_dir) / "config" / "sdkconfig.h"
        lines = [l for l in source.read_text(encoding="utf-8").splitlines() if l.startswith("#define CONFIG_LV_")]
        header = ["/* LVGL's configuration in ClawPal's firmware, which a plugin must compile against: the same on",
                  " * every board. Regenerate with scripts/plugin.py sdk-config <firmware build dir>; a change here",
                  " * changes LVGL's structures and so the plugin API (docs/PLUGINS.md). */", "#pragma once"]
        (SDK / "include" / "sdkconfig.h").write_text("\n".join(header + lines) + "\n", encoding="utf-8")
        print(f"{len(lines)} LVGL settings written")


if __name__ == "__main__":
    main()
