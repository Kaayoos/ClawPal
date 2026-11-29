"""Room left in each board's firmware update (OTA) slot: print it, and fail when any board's image
leaves less than 256 KB free (docs/PLUGINS.md, Size). The next release has to fit the slot the
current one does not run from, so a board this close to full would soon stop taking Wi-Fi updates.

    python scripts/check-image-space.py                      every board packaged in payload/
    python scripts/check-image-space.py --board ID IMAGE     one image (package-firmware.py uses it)
    python scripts/check-image-space.py --dist DIR           the release copies (clawpal-release.json)

Runs in the firmware builds (build-firmware.py through package-firmware.py), after signing in CI,
and before packaging a release (package-release.ps1)."""
import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
RESERVE = 256 * 1024


def report(board, image, slot):
    free = slot - image
    ok = free >= RESERVE
    print(f"{board:<36} {image:>9,} of {slot:>9,} bytes  {free:>9,} free ({free // 1024:,} KB)" + ("" if ok else "  UNDER 256 KB"))
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--board")
    parser.add_argument("image", nargs="?", type=pathlib.Path)
    parser.add_argument("--dist", type=pathlib.Path)
    args = parser.parse_args()
    catalog = json.loads((ROOT / "boards/catalog.json").read_text(encoding="utf-8"))
    models = {b["Id"]: b for b in catalog["Boards"]}
    rows = []
    if args.board:
        if args.board not in models or not args.image:
            parser.error("--board takes a known board id and its image")
        rows.append((args.board, args.image))
    elif args.dist:
        manifest = json.loads((args.dist / "clawpal-release.json").read_text(encoding="utf-8-sig"))
        rows = [(row["board"], args.dist / row["firmware"]["file"]) for row in manifest["boards"]]
    else:
        for board in models:
            profile = json.loads((ROOT / "payload/boards" / f"{board}.json").read_text(encoding="utf-8"))
            part = next(p for p in profile["Parts"] if p["File"].endswith("/clawpal.bin"))
            rows.append((board, ROOT / "payload" / part["File"]))
    ok = True
    for board, image in rows:
        if not image.is_file():
            print(f"{board}: {image} is missing")
            ok = False
            continue
        ok = report(board, image.stat().st_size, models[board]["MaxBytes"]) and ok
    if not ok:
        sys.exit(f"Every board must keep at least {RESERVE // 1024} KB of its OTA slot free; make the image smaller first.")


if __name__ == "__main__":
    main()
