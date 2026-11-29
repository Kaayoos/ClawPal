# Hardware profiles and release design

The current profile is `payload/board.json`. It declares the chip, exact model, screen dimensions, flash capacity, firmware version, file offsets, and checksums. The installer refuses an unexpected chip or flash size. A MAC address binds each backup to its original board. Backup is on by default. When selected, it must complete and verify before settings generation or flashing; the user can explicitly disable it on the review page. Restorable metadata is created only after verification succeeds.

To add a board:

1. Add and test a board component for its display bus, touch controller, pins, backlight, flash, and PSRAM.
2. Add a dedicated firmware build configuration and partition map; generate independent firmware assets and hashes.
3. Introduce profile selection before probing. Only profiles with tested hardware belong in the picker. `BoardProfile` and `FirmwarePart` already separate flashing data from UI logic; extract the current NVS offset and partition size into the profile if they differ.
4. Add a screen layout for its resolution. Current LVGL coordinates are 800 × 480; smaller boards need a compact composition rather than automatic image scaling. The Windows installer itself does not depend on screen dimensions.
5. Exercise backup, interrupted-write recovery, clean install, touch, Wi-Fi, settings, and restore on the actual hardware.

## Configuration

First installation creates the ESP-IDF v2 NVS image in C#, using byte-based validation and the CRC/entry layout from ESP-IDF. SSID, Wi-Fi password, random pairing token, random setup key, weather coordinates/name, and POSIX timezone go into namespace `buddy`. That namespace and the authenticated `buddy.*` LAN protocol remain stable for compatibility; branding is ClawPal. [PROTOCOL.md](PROTOCOL.md) is the message-by-message reference.

The companion protects its pairing token with Windows DPAPI. Discovery uses a random nonce and HMAC proof. Since protocol 2 (discovery hello `v:2`) the reply also carries a fresh challenge, covered by the proof, and every HTTP and WebSocket request is signed instead of sending the token: `Authorization: ClawPal-HMAC c=<challenge>,n=<counter>,s=<HMAC-SHA256(token, "clawpal-auth-v2\n" method \n path \n challenge \n counter \n body-SHA-256)>` with the body hash in `X-ClawPal-Body-SHA256`. The display accepts each counter once per challenge (it must increase), keeps 16 challenges for ten minutes and forgets them on restart, so captured requests cannot be replayed. Handlers that read a body check it against the signed hash; a firmware upload is signed with its declared image SHA-256, which the update path already verifies. Protocol 2 firmware refuses the bearer token; the companion still sends it to protocol 1 firmware, whose hello cannot be forged without the token. `buddy_auth.c` and `DeviceAuth.cs` implement the two sides and share test vectors. Weather is fetched by the ESP over verified HTTPS independently of the PC. Credentials never go to the weather service. PC preferences are saved locally and take effect without a firmware write.

Firmware 0.7.0 exposes authenticated `GET /settings` and `POST /settings` using schema 6 (schemas 2–5 NVS records migrate on boot). Settings include dim behavior/delay/brightness, night enabled/start/end, offline app, and: `enabled_apps`, `home_order`, `use_24h`, `weather_enabled`, city, latitude, longitude, and POSIX timezone. IDs are Monitor 0, Clock 1, Spotify 2, Timer 3, Codex 4, Home 5, Weather 6, Claude Code 7, Shortcuts 8, Audio 9, Printer 10. Home's bit is mandatory. Schema 8 widens `enabled_apps` to nine bits; older records gain the Shortcuts bit when they migrate, and Shortcuts can never be the offline app. Schema 9 adds the Audio bit, which older records gain the same way, and a required `show_version` boolean: whether Home's footer names the firmware version. It defaults to off, including for older records; Audio can never be the offline app either. Schema 10 adds the cased looks. Schema 11 widens `enabled_apps` to eleven bits for the Printer app ([PRINTERS.md](PRINTERS.md)); older records gain its bit when they migrate, it may sit on Home, and it can never be the offline app. Schema 12 adds a required `hide_frame` boolean: Crab v2 and Crastudio leave off their orange case, both the frame and the bottom rail. It defaults to off, including for older records, and changing it on a cased look restarts the display like a new look. Schema 13 widens `enabled_apps` to twelve bits for the Pins app (Screen Pin, below); older records gain its bit when they migrate and keep their `hide_frame`, it may sit on Home, and it can never be the offline app. Schema 14 names apps by key instead of number: `apps_off` lists the keys of the apps switched off, and `home_order` and `offline_app` hold keys too. An app the record doesn't mention is on, so a new app needs no schema change; keys a display doesn't know are kept, so a newer PC app's choices survive. Records on schemas 2–13, in NVS or from an older PC app, still parse through a frozen table of the old numbers (Monitor `pc_monitor`, Spotify `music`, and the rest by name). Home order contains zero to five distinct enabled app IDs, excluding Home itself. The complete validated record is committed to one NVS string, `buddy/display_cfg`, before publishing the in-memory revision. Boot migrates the original location keys when no saved record exists. The UI applies revisions under its LVGL lock; weather invalidates its cache after a location change. No restart is required.

The PC persists unsent display preferences and retries them after reconnecting. JSON writes use buffered UTF-8 content with an explicit Content-Length: the ESP-IDF server does not decode chunked request bodies. Request rejection and pairing errors are reported separately from offline retries. It checks the device's schema before writing, requires a save acknowledgment, then reads the settings back. A reference check prevents an older completed request from clearing a newer pending edit. Display configuration also syncs while PC monitoring is paused. Disabled Spotify/Codex/Claude integrations stop discovery/collection; disabling Monitor stops optional FPS collection.

Authenticated `POST /wifi` validates and saves SSID/password, then restarts the device to reconnect. It is accepted only after a fresh on-screen approval (see below). Passwords are never returned by the API or saved by the configuration window. Settings traffic uses the existing authenticated local HTTP protocol; it is not TLS-encrypted, so use a trusted LAN.

Firmware 0.3.0 retains the original factory partition, NVS, PHY, and storage offsets. It adds OTA metadata at `0x800000`, `ota_0` at `0x810000` (0x3f0000 bytes), and `ota_1` at `0xc00000` (0x400000 bytes). A one-time USB migration updates the bootloader, partition table, factory image, and blank OTA metadata without writing NVS. It first saves and verifies the first 64 KiB, including existing boot and settings data, plus the companion pairing profile. This prefix backup is separate from the full-device backup/restore flow.

Authenticated `GET /firmware` advertises board, layout, version, running slot, capacity, and confirmed boot status. `POST /firmware` requires a fresh on-screen approval, Content-Length, board/layout headers, and an expected SHA-256. Images older than the running version are refused over Wi-Fi; they can still be installed over USB. It validates the ESP32-S3/ClawPal image header before writing the inactive slot, hashes streamed bytes, then runs ESP-IDF image validation. Only a complete valid image becomes the next boot target. Settings and storage partitions are never part of an OTA upload.

ESP-IDF boot rollback is enabled. After a pending image starts, a 45-second guard requests rollback unless the main loop confirms board, NVS, networking initialization, and ten seconds of responsive operation. Confirmation does not require internet or a connected PC. This detects startup failures; it is not a guarantee against every later firmware defect. The companion waits for the expected slot/version to report confirmed, then reads settings back before reporting success.

The PC downloads release metadata and images over HTTPS from the official Kaayoos/clawpal GitHub repository. Asset redirects are limited to GitHub's release CDN. The publisher's manifest pins version, board, layout, byte size, SHA-256, and minimum companion version. Ordinary updates affect only an application slot. New partition layouts require an explicit migration, not an OTA write. The display upload continues using pairing-authenticated LAN HTTP, with SHA-256 for transfer integrity; keep the device and PC on a trusted network.

Signed requests stop replay, but the traffic is not encrypted, and a token copied from an older companion's traffic or from this PC would still sign valid requests. Firmware and Wi-Fi changes therefore also need someone at the display: the companion calls authenticated `POST /confirm` with `{"action":"firmware"}` or `{"action":"wifi"}`, the display shows an Allow/Deny prompt, and the call reports `pending`, `approved` or `denied`. An approval lasts two minutes and authorizes exactly one `POST /firmware` or `POST /wifi`; an unanswered prompt is denied after 60 seconds, with a bar counting down. The companion also sends `version` (firmware, `X.Y.Z`) or `network` (Wi-Fi, at most 32 bytes of displayable UTF-8) so the prompt can show what changes, next to the installed version and the paired PC's name from its telemetry. These fields only label the prompt and authorize nothing; invalid ones are left out. While an approved image streams in, the display shows an install screen whose carrying crab walks along a progress track, then the signature check, the restart, or a failure that keeps the current version and closes after 12 seconds. Firmware without `/confirm` answers 404 and the companion proceeds as before. Wi-Fi images must also be signed (ESP-IDF `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`, RSA-3072 Secure Boot V2 scheme). Without hardware secure boot the display trusts the key that signed its running app, so the first signed release installs normally from older firmware and later updates need the same key; `esp_ota_end` refuses anything else. The bootloader does not check signatures, so USB installs, including your own unsigned builds, are unaffected. This protects against remote replacement, not against someone with USB access.

## Apps

Every app on the display is one `buddy_app_def_t` entry in `firmware/main/ui/buddy_apps.c`; its code lives in `firmware/main/apps/<key>/`. The entry names the app, says which screen sizes it has a layout for and hands the shell hooks: build the page, fit it to the 480 × 480 and 320 × 240 screens, apply the look, update from telemetry, say what the Apps tile shows, ask for the screen, and so on (`ui/buddy_app.h` documents each). The shell in `ui/buddy_ui.c` builds the Apps menu, Home, the footer, auto-open and the offline app from that list and names only Home; shared widgets are in `ui/buddy_ui_kit.c`. Plugins take the same shape: six plugin slots follow the built-in apps in the list (ids 26 to 31), each offered only while it holds a plugin, which names itself through the `title` hook and offers Info and Remove through `held`.

Telemetry is split the same way. `network/buddy_telemetry_parse.c` reads the frame's own fields, then `network/buddy_telemetry_sections.c` hands each app its object, parsed by `apps/<key>/buddy_<key>_telemetry.c` into the app's part of `buddy_stats_t`. On the PC, each display app is one class in `companion/Apps/` (listed in `DisplayApps.cs`): its key, names, icon, whether it opens by itself or can be the offline app, its options on Settings > Apps and, for apps added since, its telemetry object (`DisplayApp.Telemetry`). Apps added since keep their PC choices in `Configuration.AppSettings` by key.

`scripts/new-app.py <key>` makes a working app across all of these, with strings, a simulator scene (`tests/simulator/scenes/<key>.c`) and host checks (`tests/firmware_host/apps/<key>.c`); [ADDING-AN-APP.md](ADDING-AN-APP.md) walks through it.

## Plugins

Native plugins ([PLUGINS.md](PLUGINS.md)) are ELF files that the display loads into PSRAM with Espressif's `elf_loader` 2.1.0 and links against a versioned export list (`plugins/sdk/clawpal_exports.h`, API 1.0). They live in six 256 KiB slots of the existing `storage` partition (0x610000 on 16 MB layouts, 0x620000 on `ota-8m-v1`), so the partition table is unchanged and Wi-Fi updates keep them. `firmware/main/plugins/` holds the package and manifest parser (host-tested and fuzzed), the host that turns slots into apps and asks for trust (shared with the simulator), and the display backend: flash, NVS (`plugins` namespace: trust pinned to each ELF's SHA-256, the off switch, developer mode; `pl0`–`pl5` for each plugin's own values), RTC-memory crash recovery with a UI-stall watchdog, loading and HTTP. The signed LAN protocol carries uploads and settings ([PROTOCOL.md](PROTOCOL.md#plugins)); trusting an unverified plugin needs a tap on the display. A manifest's settings are values in the plugin's own storage, so they need no settings schema change. On the PC, `companion/SettingsForm.Plugins.cs` is Settings > Plugins and `Apps/PluginApp.cs` makes each installed plugin an app for the switches and Home's editor. The SDK (`plugins/sdk`, with `plugin.py`) is packaged per API version by `scripts/package-plugin-sdk.py` and attached to each release; `scripts/check-image-space.py` keeps 256 KB of every board's OTA slot free.

## Windows lifetime

Manual launch opens setup only for an unpaired or incomplete installation. A completed pairing opens `SettingsForm` on its Home preview, including when the display is offline. Legacy paired configurations migrate as completed. Installation marks setup incomplete before replacing pairing and complete only after firmware verification. The Connection page explicitly opens USB maintenance. Windows startup creates only the tray companion.

A session mutex prevents duplicate companions, and a named event brings up the existing window. Closing configuration hides it and retains unsaved edits; closing setup leaves the tray running. Tray actions are Open, status/version, and Exit. While a USB operation is in progress, closing the window or using tray Exit is blocked. External termination/power loss remains recoverable through the previously saved backup.

`ClawWindow` supplies dark titlebar controls and resizing; shared buttons, switches, dropdowns, and scrollbars use the same palette. Motion follows Windows' menu-animation preference. `HomeOrderList` supports mouse dragging and keyboard ordering. Preview rendering is isolated behind explicit diagnostic arguments and does not load or change pairing.

The single release EXE contains the desktop runtime, firmware, flash helper, and PresentMon. It copies itself into the per-user application directory after the optional backup stage. No machine-wide installer or administrator account is needed for ordinary setup; system driver restrictions may need user intervention.

## USB discovery and progress

Only present USB serial ports are listed, using Windows SERIALCOMM plus USB enumeration metadata. Legacy motherboard COM ports are excluded. A unique Espressif VID 303A candidate is automatically selected; other serial bridges and multiple Espressif candidates require selection. The read-only esptool flash_id check confirms ESP32-S3, flash capacity, and MAC before continuing. These facts cannot identify the LCD wiring, so physical board-model confirmation remains required. Installation probes again immediately before the backup/write flow. Hotplug changes invalidate stale device selections.

esptool 4.11 read_flash emits backspace-delimited progress. The companion decodes stdout/stderr in chunks rather than waiting for a newline, throttles UI updates, and logs coarse progress. A read with no output for 60 seconds stops before any write. Device probes have a 25-second limit; backup/write/verify operations have a 20-minute upper bound. Ordinary full backups can take several minutes at the conservative 460800 baud setting.

Claude uses the same bounded usage/activity wire shape in an independent `claude` object.
Native Windows Claude supplies documented status-line and hook events. An optional
live reader uses the signed-in Desktop or CLI account to request usage from the
fixed Anthropic HTTPS endpoint. It is off by default, keeps credentials only in
memory, and sends no prompts. See [CLAUDE.md](CLAUDE.md) for account selection,
refresh intervals, cached fallback, and privacy details.
Firmware 0.7.0 accepts up to 6144 telemetry bytes. Older firmware receives the original
4096-byte payload without Claude, until upgraded.

The `music` object also reports optional controls: `can_shuffle`/`shuffle`,
`can_repeat`/`repeat` (0 off, 1 track, 2 list), `can_seek`, `can_volume`/`volume`/`muted`
for Spotify's Windows mixer entry, and `art_color`, an accent picked on the PC from the
album cover (0 when the cover is grey or missing). The display shows each control only
while its `can_` flag is true, so older companions keep the original three buttons and
older firmware ignores the new fields. `buddy.control` accepts `shuffle`, `repeat` and
`mute` toggles, plus `seek` and `volume` with an integer `value` (seconds, or 0–100).
One command is in flight at a time; a slider moved meanwhile sends its newest value
once the previous command is answered.

Any player with a Windows media session can fill the page. `music.source` names it
(at most 31 UTF-8 bytes) and `music.art_id` names its cover. The companion uploads the
cover to authenticated `POST /art` as a square RGB565 little-endian image (16–160 pixels,
`X-ClawPal-Art-Id` and `X-ClawPal-Art-Size` headers, body hash signed like any request) after
a fresh discovery, once per track and again after a reconnect. The display keeps one cover
in PSRAM and shows it only while telemetry names the same ID, so a stale or missing upload
falls back to the crab. Firmware without `/art` answers 404 and that connection stops
uploading. Volume is offered only for players that map to a process in the Windows mixer.

`away: true` is sent while the PC is locked and, without waiting for the next second, just
before it sleeps. The display then reports "PC away", naps the crab, dims as if offline and,
after the usual 30 seconds, opens the offline app; a frame without `away` brings it back.

When a Codex or Claude task's state is `waiting`, the display covers any app with an alert.
**Not now** hides it until that task stops waiting; **Show on PC** sends `buddy.control`
`focus` with `value` 7 (Claude Code) or 4 (Codex). The companion brings forward the window
of the newest waiting Claude session, walking up from the session's process to the
terminal, editor or Claude Desktop that owns a visible window, or the Codex app's window.
If Windows refuses the foreground change, the taskbar button flashes instead. A Claude
permission prompt stays `waiting` for up to 30 minutes, since no hook runs until it is answered.

Shortcuts (app 8) is a grid of 6, 8, 12 or 16 tiles that run things on the PC. The PC owns
the deck: `config.json` keeps each tile's action and target (an app path, a web address, a
folder or a key combination), and the display only ever learns how a tile looks. After every
connection, and whenever the deck changes, the companion sends authenticated
`POST /shortcuts` with `{rev, size, tiles:[{slot, label, label_on, icon, color, toggle,
locked_ok, app_icon, repeat}]}` (at most 4096 bytes). Icons and colours are ids from
`shortcuts/shortcuts.json`, which both sides compile from; labels are at most 48 UTF-8
bytes that the display fonts cover. Tiles with `app_icon` then get the app's own 48 × 48
icon from authenticated `POST /shortcut-icon` (RGB565 little-endian plus an alpha byte per
pixel, `X-ClawPal-Shortcut-Rev` and `X-ClawPal-Shortcut-Slot` headers). The display keeps
the deck and icons in RAM and drops icons whose revision is no longer current. `rev`
(1–65535) is a hash of everything the display shows and every target, so any edit is a new
deck. Firmware without `/shortcuts` answers 404 and that connection stops sending it.

Each telemetry frame carries `shortcuts: {rev, on}`: the deck the PC means and a bitmask of
the toggle tiles that are lit (microphone or sound muted, read from Windows each second).
The display enables its tiles only while that revision matches the deck it holds. A tap
sends `buddy.control` `shortcut` with `value` = `rev << 5 | slot`, through the same single
in-flight slot, three-second expiry and `control_id` reply as Media. The companion answers
`changed` when the revision or slot no longer matches, `locked` when the PC is locked and
the tile is not safe to run then (only sound, media, lock and screens-off tiles are), and
`failed` when Windows refused. The display shows the reply in its header and flashes the
tile. Older companions never advertise `shortcuts`, so older firmware and companions never
see an action they do not know.

Audio (app 9) is a mixer: a fader and a mute button for the PC's default output, each app
with an entry in the Windows volume mixer, Windows' own sounds and the default microphone.
Each telemetry frame carries `mixer: {channels:[{id, kind, name, volume, muted, color}]}`,
at most ten channels in display order: the output first, then apps in the order the PC first
saw them (apps playing sound win a place when there are too many), Windows' sounds, and the
microphone last. `kind` is 0 output, 1 microphone, 2 Windows' sounds or 3 app; only apps
carry a `name` (at most 31 UTF-8 bytes the display fonts cover). `id` is 0, 1 and 2 for the
fixed channels; apps get IDs from 3 to 255 that stay put while the companion runs. `color`
is a Shortcuts palette index picked from the app's icon (0 follows the look's accent);
`muted` and `color` are left out when false or 0. If a frame would exceed the display's
limit, apps drop off the mixer first. Each app channel's 48 × 48 icon goes once per
connection to authenticated `POST /mixer-icon` (the Shortcuts icon format, with an
`X-ClawPal-Mixer-Id` header); the display keeps up to twelve in RAM and evicts icons of
channels it no longer shows. Firmware without `/mixer-icon` answers 404 and that connection
stops sending icons.

A fader sends `buddy.control` `mixer_volume` with `value` = `id << 7 | percent`, and the mute
button `mixer_mute` with `value` = `id << 1 | muted`, asking for a state rather than toggling.
While dragging, the display sends the newest level at most every 80 ms without waiting for a
reply, and shows its own value for two seconds after the last move so an older frame cannot
pull the fader back. The companion applies a level to every session of that app on every
active output (or to the default endpoint for the output and microphone) and unmutes on any
level above zero. Its answer is `unavailable` when the channel has gone. The display offers
the mixer only while telemetry carries `mixer`.

Authenticated `GET /health` includes a `system` object: reset reason, uptime, free and
minimum-free internal and PSRAM heap, the largest internal block, stack low-water marks for
the main and HTTP tasks, and `core_dump` (`present`, `none`, `invalid` or `no_partition`)
with the crashed task and program counter. `GET /coredump` returns the raw ELF core dump for
`idf.py coredump-info`. Core dumps go to a 256 KiB `coredump` partition carved from the end
of the unused `storage` area; displays keep their old table, and report `no_partition`, until a
USB install writes the new one. Wi-Fi updates never change the partition table.

## Screen Pin

The user pins any part of the PC's screen to the display's Pins app (app 11), as a snapshot.

- **Selection.** `RegisterHotKey` (Win+Alt+P by default, changeable in Settings → Apps → Pins) or the tray's
  **Pin to display** opens `PinOverlay`: ClawPal's own borderless, topmost window over the whole virtual screen,
  showing the desktop as it was when the shortcut was pressed (a GDI copy), dimmed outside the drag. The overlay
  runs per-monitor DPI aware (`DpiScope`), so every rectangle is in physical pixels on every monitor, and its
  hint and size readout are sized from the DPI of the monitor they sit on. The selection is always a free
  rectangle.
- **Instant.** Letting go of the mouse pins at once, like Windows' own Win+Shift+S: the overlay closes, the area
  of the frozen copy becomes the pin, and a small toast (`PinToast`) says it went to ClawPal, or that it will once
  the display connects. A click without a drag, Esc or a right-click cancels. The window under the selection's
  middle only names the pin.
- **Sending.** A picture goes as a baseline JPEG no larger than the selection, at most twice the display each way
  and 655,360 pixels, at most 192 KB (`PinContract.SendSize`, `PinEncoder`), encoded once when the pin is made.
  Uploads go one at a time on one kept-alive signed connection, never beside another upload, newest pin first. See
  [PROTOCOL.md](PROTOCOL.md#screen-pin).
- **On the display.** `buddy_pins_page` keeps every pin's JPEG in PSRAM and decodes only the one on screen, with
  LVGL's bundled TJpgDec: scaled to fit its well, or pixel for pixel after a tap, where a drag pans it. Arrows and
  swipes move between pins; a pin and Remove all each ask once, and the PC forgets them too. The PC app's tray
  has Remove all pins as well. Nothing survives a restart; the PC sends every picture again on each connection.

**No injection, ever.** Screen Pin takes its pictures with a GDI copy of the desktop, the way a screenshot tool
does. It never injects a DLL, installs a `SetWindowsHookEx` hook, reads or writes another process's memory, or
hooks DirectX, Vulkan or OpenGL like a game-capture overlay. Anti-cheat software bans for exactly those, and nobody
should risk a game account for a pin. The rule is repeated at the top of `companion/ScreenCapture.cs`.
