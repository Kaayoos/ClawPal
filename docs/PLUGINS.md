# Plugins

A plugin is an app someone else wrote, installed on the display itself. It's a real compiled C
program: an ELF that the display loads from its own flash into PSRAM and runs at full speed, with
LVGL and the same kit the built-in apps use. It keeps working when the PC is off. Think of a
Flipper Zero external app rather than a web widget.

Plugin API 1.1 works end to end: build, install from the PC, trust on the display, run,
change a plugin's settings from the PC, update, remove, and recover from a plugin that crashes.
The SDK ships as a zip with each release; [FIRST-PLUGIN.md](FIRST-PLUGIN.md) starts from there.
The PC app's Plugins page lists the reviewed catalog (below) and installs from it.

## What's in the box

| Part | Where |
| --- | --- |
| The SDK: hooks, `cp_*` calls, the export list, the template | `plugins/sdk/` ([README](../plugins/sdk/README.md), [API list](../plugins/sdk/API.md)) |
| An example plugin | `plugins/examples/hello/` |
| New, build, package, install, list, remove | `plugins/sdk/plugin.py` (also `scripts/plugin.py`) |
| The SDK zip attached to releases | `scripts/package-plugin-sdk.py` |
| The display's loader, trust and recovery | `firmware/main/plugins/` |
| The loader itself | Espressif's `elf_loader` 2.1.0, vendored in `vendor/components/espressif__elf_loader` |
| Install from file, list, settings, remove on the PC | Settings > Plugins (`companion/SettingsForm.Plugins.cs`, `Plugins.cs`) |
| Plugins in the simulator | `tests/simulator/sim_plugins.c`, `scenes/p_hello.c` |
| Plugins that crash and hang on purpose | `tests/plugins/` |

## Space

Plugins live in the `storage` data partition that every partition table already has and nothing
else uses. No partition table changes, so plugins work on displays updated over Wi-Fi.

| Layout | Boards | Storage partition | Plugin slots |
| --- | --- | --- | --- |
| `ota-v1` (16 MB) | all 16 MB boards | 0x610000, 0x1B0000 bytes (1.69 MB) | 6 × 256 KiB, 192 KiB unused |
| `ota-8m-v1` (8 MB) | Waveshare 7" 8 MB | 0x620000, 0x1A0000 bytes (1.63 MB) | 6 × 256 KiB, 128 KiB unused |

A slot's first 4 KiB says what it holds; the package takes the rest, so a package can be
258,048 bytes and its ELF up to 253,888. Hello is 7 KB. The slots end below the `coredump`
partition in both layouts. USB installs write only the bootloader, the table, the app and the OTA
data, and Wi-Fi updates only an app slot, so installed plugins survive both.

The loader and everything around it add 51,876 bytes to the firmware image and 3.8 KB of static
internal RAM (Waveshare 4.3B: 2,591,189 → 2,643,065 bytes). [Space per board](#space-per-board)
lists each board's room left.

The PC app checks for room before it sends a package: a plugin needs a free slot, or the slot of
the version it replaces. Otherwise it says *"Not enough space: Hello needs 8 KB, 0 KB free.
Remove a plugin to make room."* and sends nothing. Settings > Plugins shows the slots in use and
the bytes they take, and so does the display's firmware info (`GET /firmware`, `plugins`).

The firmware's own room matters too: a Wi-Fi update must fit the OTA slot the display isn't
running from. `scripts/check-image-space.py` prints every board's room left and fails the build
when any image leaves less than 256 KB free. It runs in `package-firmware.py` (every board
build), after signing in CI, and in `package-release.ps1`. The display reports its image size in
`GET /firmware` (`image_bytes`, beside `max_bytes`). The PC app's About page shows
*"Firmware: 2.6 MB of 3.9 MB update space"*, or only a plain warning should a display ever have
less than 256 KB left.

## The trust model, and its honest risks

A plugin is native code with the display's full privileges. It can read the Wi-Fi password and
the pairing token from NVS, talk to anything on your network, show any screen, and crash or brick
the display until it's reinstalled over USB. There is no sandbox: that's the price of plugins
that are fast, can use all of LVGL and run without the PC. Trust decides whether it runs at all.

- **Unverified plugins** (anything not signed by the ClawPal catalog) need two yeses. The PC app
  warns before it uploads one. Then, the first time it's opened, the display shows a full-screen
  prompt in the style of its own Allow screens: *"Trust 'Hello'? Unverified app, full access to
  ClawPal, your Wi-Fi and network."* with **Don't trust** and **Trust**, and gives up after 30
  seconds. Only a finger on the display can say Trust; no request over the network can.
- **Trust is pinned to the ELF's SHA-256.** It's stored per slot in NVS. A plugin with a
  changed ELF, even with the same id and version, asks again. The display hashes the ELF again
  from flash every time it loads it, so bytes changed after the tap don't run.
- **Developer mode** is for people writing plugins. It's switched on the display (hold a
  plugin's tile to open its info, then **Developer mode**), and a **DEV** badge shows in the
  footer while it's on. The PC app's Plugins page says whether it's on. With it on, a new build of a plugin that was trusted replaces it without asking again, so
  `plugin.py run` can reload in a few seconds. It never trusts a plugin that wasn't trusted before.
- **Verified plugins** carry the catalog's signature, which the display checks before it calls
  them verified (below). They install with an ordinary confirmation on the PC and need no tap on
  the display. Firmware 0.16.0 and later know the catalog key.

What trust can't do: it can't make a malicious plugin safe once you've tapped Trust, and a
plugin you trust today can't be stopped from misbehaving later. Install only what you'd install
on your PC.

## Crash recovery

The display remembers which plugin is loaded in RTC memory, which survives a crash and a watchdog
reset but not a power cut. If the board resets by a panic or a watchdog while a plugin is loaded,
or while it's loading, that plugin is turned off at the next start, and once the start screen is
gone the display says **"Hello stopped working and was turned off"** with **Turn back on** and
**Remove**. A plugin that stalls the UI for 15 seconds (an infinite loop, say) counts too: the
display restarts and turns it off.

Plugins load when opened, never during start-up, so a bad plugin can't leave the board
restarting over and over: it's off after the first crash. The one exception is a trusted plugin
whose manifest says `"autoload": true`: it loads hidden a few seconds after the start screen is
gone, so it can ask to open by itself without the user opening it first. It loads under the same
watch, so a crash then turns it off too. A crash anywhere in the firmware while a plugin is
loaded is blamed on the plugin; that's deliberate, since the plugin can corrupt anything.
Installing a new package into a slot switches it back on.

Tested on a Waveshare 4.3B with `tests/plugins/crash` (a write to address 0: `StoreProhibited`,
restart, turned off) and `tests/plugins/hang` (UI stuck, restarted after 15 s, turned off).

## Writing a plugin

```c
#include "clawpal_plugin.h"

static lv_obj_t *label;

static void create(lv_obj_t *page)
{
    label = cp_text(page, cp_str("hello"), 20, 20, cp_screen_width() - 40, cp_font(24), cp_color(CP_COLOR_TEXT));
}

static cp_app_t app = {.create = create};
CLAWPAL_PLUGIN(app)
```

and a `plugin.json` beside it:

```json
{"id": "mine", "name": "Mine", "version": "1.0.0", "author": "You", "sources": ["mine.c"],
 "icon": {"boxes": [[20, 20, 60, 60, 12]], "lines": [[35, 50, 65, 50]]},
 "strings": {"en": {"description": "My first plugin", "hello": "Hello"},
             "pl": {"description": "Moja pierwsza wtyczka", "hello": "Cześć"}}}
```

- **Hooks** (`cp_app_t`): `create` builds the page once, the first time the user opens it;
  `show` says when it shows and hides; `theme` when the look, the language or one of its
  settings changes; `second` once
  a second and `update` on each PC telemetry frame; `status` for the Apps tile and Home row;
  `destroy` before the display unloads it; `wants_screen` to open by itself.
- **The page** fills the screen above the 44-pixel footer: 800 × 436, 480 × 436 or 320 × 196.
  Every board is an ESP32-S3, so one build runs everywhere; read `cp_screen_width()` and
  `cp_page_height()` and lay out for what you get. Hello shows how.
- **Looks**: take colours from `cp_color(CP_COLOR_*)`, corners from `cp_round()`, and apply
  `cp_theme_heading`/`cp_theme_numerals`/`cp_theme_type` like the built-in apps do. Re-colour in
  `theme`. The fonts from `cp_font()` have every letter both languages need.
- **Strings**: `cp_str("key")` gives the manifest's string in the display's language, English
  when Polish has none, or the key itself.
- **Storage**: `cp_store_set/get/erase` keep up to 8 values of up to 256 bytes each, in NVS,
  until the plugin is removed.
- **Settings**: up to six, declared in `plugin.json` (`switch`, `choice`, `number`, `text`). The
  PC app shows them under the plugin on Settings > Plugins and sends changes with Save
  (`POST /plugin-settings`). The display checks each value against the manifest and keeps it in
  the plugin's storage as text under the setting's key. It writes each default at install, and
  calls `theme` when a value changes. [API.md](../plugins/sdk/API.md#settings) has the types.
- **HTTP**: `cp_http_get(url, max_bytes, done, user)` fetches over the display's Wi-Fi (HTTPS
  checked against its certificate bundle), up to 16 KB, one request at a time, and calls `done`
  on the UI thread. `cp_json_number/text/bool/count` read values from the reply by a dotted
  path (API 1.1); cJSON is there too, on the display only.
- **The display's place and clock** (API 1.1): `cp_location` gives the place its Weather uses
  (name, latitude, longitude), or false when there is none; `cp_clock_24h` the 12/24-hour choice.
- **What it uses and where it connects**: `"permissions"` (`network`, `storage`, `settings`,
  `autoload`) and `"domains"` (`{"host", "why"}`) in `plugin.json` go into the package. The PC
  app shows them before installing and in the plugin's details on Settings > Plugins. They are
  the author's word, for people to judge; the display doesn't enforce them.
- **Timers and animations**: use LVGL's. The display tracks the timers and animations a plugin
  starts and stops them when it unloads the plugin; it also deletes the page. Anything else you
  make outside the page (objects on `lv_layer_top()`, memory from `malloc`) is yours to clean up
  in `destroy`.

Everything a plugin may call is listed in `plugins/sdk/clawpal_exports.h` and
[API.md](../plugins/sdk/API.md): the `cp_*` calls, about 150 LVGL functions, a little cJSON, the
common C library and `math.h` functions (including the ones the compiler calls by itself, such
as `strcpy` for `snprintf(buffer, n, "%s", "text")`) and the compiler's arithmetic helpers.
`plugin.py build` names any call that isn't there and stops. The display links each call by name when it loads the plugin. Nothing else resolves: no
FreeRTOS, no ESP-IDF drivers, no NVS. That's not a sandbox (native code can reach anything by
address), but it keeps the API small, stable and versioned.

## Building, installing and debugging

You need ESP-IDF 5.5.2's Xtensa compiler (`idf.py` users have it; otherwise set
`CLAWPAL_XTENSA_GCC`). The SDK zip carries LVGL's and cJSON's headers; in this source tree
`plugin.py` takes LVGL from `vendor/` and cJSON from `IDF_PATH`.

```powershell
python scripts/plugin.py new my_app --name "My app"
python scripts/plugin.py build plugins/examples/hello
python scripts/plugin.py run plugins/examples/hello
python scripts/plugin.py list
python scripts/plugin.py remove hello
```

`build` compiles the sources as a position-independent shared object (`-mlongcalls -fPIC
-shared -nostdlib`, entry `clawpal_plugin_main`), refuses a call the API doesn't export (or
needs a newer minor than the SDK's), checks the section layout the loader needs, and writes
`build/<id>.clawpal-plugin`. `run` builds, installs on the display the PC app is paired with and
opens it there. It reads the pairing from `%USERPROFILE%/.clawpal/config.json` and decrypts the
token with your Windows account, in memory only. The first time, tap **Trust** on the display;
with developer mode on, later builds of a trusted plugin run straight away.

`cp_log()` writes to the display's serial log, prefixed with the plugin's id:

```
I (21297) plugins: hello 1.0.0 loaded at 0x4241a154
I (23339) plugins: [hello] fetched 35 bytes
```

A crash prints the usual backtrace; addresses between the "loaded at" address and the end of
its code are the plugin's. In the simulator, the examples are compiled in (no ELF), which is the
quickest way to try a layout on every screen and look:

```powershell
python tests/simulator/build.py 0
.sim-output/0/clawpal_sim.exe frames crab - app p_hello
```

A plugin kept anywhere else builds in too, with its `simulator/scene.c` as the scene `p_<id>`:
`python tests/simulator/build.py 0 --plugin C:\path\to\my_plugin --out .sim-output/mine`. The
catalog's CI uses this. A scene can answer each URL differently, including failures
(`sim_plugin_http_route(url_prefix, status, body)`, where a negative status is a `CP_HTTP_*`
error), take the Wi-Fi away (`sim_plugin_wifi(false)`), and move the display's place or clock
(`sim_set_location`, `sim_set_clock_24h`); see `tests/simulator/sim_plugins.h` and
`sim_scene.h`.

## API versions

The API version is `CLAWPAL_API_MAJOR.CLAWPAL_API_MINOR` in `clawpal_plugin.h`. `plugin.py`
writes into each package the oldest version that has everything the plugin calls, and builds
the plugin for that version, so a plugin that needs nothing new runs on older displays too.
`"api"` in `plugin.json` may ask for a newer one. [API.md](../plugins/sdk/API.md) lists what each
version added.

- **Minor**: grows when exports are added (new lines at the end of `clawpal_exports.h`, each
  tagged with the minor that added it). A display refuses a plugin built for a newer minor than
  it has: "Needs a newer ClawPal". Older plugins keep working.
- **Major**: changes only when an export changes meaning or goes away, or LVGL's configuration
  changes (`plugins/sdk/include/sdkconfig.h`, the same on every board; regenerate it with
  `plugin.py sdk-config <build dir>` and compare). A display refuses any other major.
- The `cp_app_t` struct carries its own size, so later minors can add hooks; a display reads
  only the fields it knows.

The display checks the manifest's version when the first chunk arrives, before anything is
written, and again at start. If a plugin still imports something the display lacks, it refuses
to load it and names the function on the display and in `GET /plugins`.

## The catalog in the PC app

The Plugins page reads the catalog only when it opens (or on **Refresh**), from one fixed place:
`index.json` and `index.json.sig` on the `catalog` release of
[Kaayoos/clawpal-plugins](https://github.com/Kaayoos/clawpal-plugins). Nothing about the user or
the display is sent. `companion/PluginCatalogContract.cs` accepts the index only if its signature
checks out against the catalog key built into the PC app (the same key as `catalog_keys` below),
and only if its `serial` isn't lower than the highest one this PC has seen, so an old signed index
can't be replayed to hide a revocation. Entries pointing anywhere but that release are left out.

**Add** downloads the package, refuses it unless its size and SHA-256 match the signed index and
its id and version match the entry, and then installs it like a file: room first, then the
confirmation, then the upload, after which the display checks the package's own signature. A
plugin written for a newer API minor than the display's says *Needs a display update*; an older
installed version offers **Update**; a version the catalog has pulled is flagged on the installed
plugin. The tests are in `companion/tests/CatalogChecks.cs`.

## Verified plugins: the catalog signature

A verified plugin's package carries a 64-byte signature: ECDSA P-256 (raw r ‖ s) over the
SHA-256 of the manifest's exact bytes. The manifest names the ELF's SHA-256 and size, so the
signature covers the code. The display checks it at install against the catalog public keys
compiled into the firmware (`catalog_keys` in `firmware/main/plugins/buddy_plugin_esp.c`) and
stores the result in the slot. The catalog key is not the firmware signing key: losing or
rotating one never touches the other.

How the owner sets it up, offline:

1. Create the key on an offline machine and keep the private half off any server:
   `openssl ecparam -name prime256v1 -genkey -noout -out clawpal-plugin-catalog.pem`.
2. Put the public point (65 bytes, `04` ‖ X ‖ Y, from `openssl ec -in … -pubout -conv_form
   uncompressed -outform DER`, last 65 bytes) into `catalog_keys` and ship a firmware. Several
   keys may be listed, which is how a key gets rotated.
3. Review a plugin, then sign its package: `python plugins/sdk/plugin.py sign hello.clawpal-plugin
   --key clawpal-plugin-catalog.pem`.

Since 0.16.0, `catalog_keys` holds the catalog key created on 2026-11-30. The signature code is tested on the
build host against ESP-IDF's mbedTLS with a throwaway key
(`tests/firmware_host/signature/`). A package signed by a key the display doesn't know installs
as unverified; it isn't refused, so a newer catalog key doesn't break older displays.

## Updating and removing

Installing a package with an id that's already there replaces it: the new one goes into a free
slot (or the old one's, when all six are full) and the old one goes when the new one checks out.
Its trust doesn't carry over unless developer mode is on and the old one was trusted. Remove a
plugin from the PC (Settings > Plugins > Remove, or `plugin.py remove`) or on the display:
hold its tile in the Apps menu, then **Remove**. Removing deletes the slot, its trust,
its switch and its stored values.

## The package

```
"CLAWPLG1"            8 bytes
manifest length       4 bytes, little-endian, 2 to 4096
signature length      4 bytes, 0 or 64
ELF length            4 bytes, 52 to 253,888
manifest              JSON: format, id, name, version, author, api, size, sha256, autoload, icon, strings, settings,
                      permissions, domains
signature             the catalog's, or nothing
ELF
```

Manifest rules (`firmware/main/plugins/buddy_plugin_manifest.c`, tested and fuzzed in
`tests/firmware_host/test_plugins.c`): the id is 2 to 13 of `a-z 0-9 _` starting with a letter
(the app's key is `p_<id>`); name up to 24 bytes; version up to 16 of `0-9 a-z A-Z . - +`; `api`
is `major.minor`; `size` and `sha256` are the ELF's; the icon is up to 24 lines and 8 boxes on
the 100 × 100 grid that built-in icons use; `strings` has `en` and optionally `pl`, up to 24
strings each, of up to 160 bytes; `settings` up to six (keys of 1 to 15 of `a-z 0-9 _`, labels
in `en` and optionally `pl`, the rules per type in [API.md](../plugins/sdk/API.md#settings));
`permissions` up to eight words of `a-z 0-9 _`; `domains` up to eight host names (`a-z 0-9 . -`,
optionally starting `*.`) with a `why` of up to 160 bytes.
Every text must be something the display can draw. Unknown fields, languages and setting types
are ignored, so older firmware installs a plugin with settings and simply has none to show. [PROTOCOL.md](PROTOCOL.md#plugins) has the upload.

## How it fits together

Each of the six slots is an entry in the app list (`buddy_apps.c`), with ids 26 to 31, after the
built-in apps. An empty slot is never offered, so it adds nothing to the Apps menu or Home; with
no plugins installed, every simulator frame is byte-identical to a build without plugins. A filled
slot takes its plugin's key (`p_hello`), so the display's settings (`apps_off`, `home_order`)
can name it like any app and no settings schema change was needed. The PC app lists each
plugin's switch on its Plugins page and offers plugins in Home's editor, from the display's
plugin list. A plugin can't be the offline app. Every plugin's icon carries a small plug badge
in its top right corner, on the display and in the PC app, so it never passes for a built-in
app. The
app's name comes from its `title` hook, and a long press on its tile calls `held`; built-in apps
leave both empty.

The loader is Espressif's `elf_loader` 2.1.0 for ESP32-S3 with PSRAM, relocating straight from
flash (no copy of the file in RAM), with ClawPal's export list as its only symbol resolver.
Relocating Hello takes 6 ms. elf_loader 2.1.0 rounds `.text` up to 4 bytes when it maps
addresses, so a string starting right after unaligned code would be handed out at its
instruction-bus address and fault when read; `CLAWPAL_PLUGIN` keeps `.rodata` aligned and
`plugin.py` refuses a layout that would trip it.

## Licence of plugins

ClawPal is GPLv3, and so is the SDK every plugin compiles against. The
[plugin exception](../LICENSES/Plugin-exception.txt) adds a permission under GPLv3 section 7: a
plugin that uses ClawPal only through the published plugin API (the SDK's headers, its project
template and `plugin.py`) may be released under any licence its author chooses, open or closed.
ClawPal itself, its firmware and companion, and code copied from them beyond those headers and
the template stay GPLv3. Libraries a plugin uses, such as LVGL and cJSON, keep their own licences.
The [plugin catalog](https://github.com/Kaayoos/clawpal-plugins) accepts open-source plugins only;
that is the catalog's rule, not the licence's.

## Space per board

Firmware 0.15.0 with plugin API 1.1, built and signed for every board on 2026-11-30. "Image" is
the app before signing pads it; signing pads it to 2,691,072 bytes (2,756,608 on the Guition,
M5Stack and LCDwiki boards), and "left" is the smallest OTA slot less that, as
`scripts/check-image-space.py` prints it. API 1.1's C library and math exports added about 30 KB.
Every board's LVGL configuration is identical and matches `plugins/sdk/include/sdkconfig.h`.

| Board | Image | OTA slot | Left in the slot | Plugin storage |
| --- | --- | --- | --- | --- |
| Guition ESP32-4848S040C-I (`guition-esp32-4848s040c-i`) | 2,693,712 B | 0x3F0000 | 1,372,160 B | 6 × 256 KiB (16 MB layout) |
| LCDwiki ES3C28P (`lcdwiki-es3c28p`) | 2,696,976 B | 0x3F0000 | 1,372,160 B | 6 × 256 KiB (16 MB layout) |
| M5Stack CoreS3 (`m5stack-cores3`) | 2,694,468 B | 0x3F0000 | 1,372,160 B | 6 × 256 KiB (16 MB layout) |
| Waveshare 2.8C (`waveshare-esp32-s3-touch-lcd-2.8c`) | 2,686,976 B | 0x3F0000 | 1,437,696 B | 6 × 256 KiB (16 MB layout) |
| Waveshare 4.3B (`waveshare-esp32-s3-touch-lcd-4.3b`) | 2,679,296 B | 0x3F0000 | 1,437,696 B | 6 × 256 KiB (16 MB layout) |
| Waveshare 5 (`waveshare-esp32-s3-touch-lcd-5`) | 2,679,304 B | 0x3F0000 | 1,437,696 B | 6 × 256 KiB (16 MB layout) |
| Waveshare 7, 16 MB (`waveshare-esp32-s3-touch-lcd-7-16mb`) | 2,679,272 B | 0x3F0000 | 1,437,696 B | 6 × 256 KiB (16 MB layout) |
| Waveshare 7, 8 MB (`waveshare-esp32-s3-touch-lcd-7-8mb`) | 2,679,320 B | 0x300000 | 454,656 B | 6 × 256 KiB (8 MB layout) |
