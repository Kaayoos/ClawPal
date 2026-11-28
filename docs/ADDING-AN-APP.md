# Adding an app

This guide builds a small app called **Hello** from nothing to your desk. The PC sends it a line
of text and a number, and the display shows them: "Hello from DESK" and how many minutes the PC
has been on. It's small on purpose, but it touches every part a real app needs: a page for each
screen size and look, data from the PC, a setting, strings in two languages, a simulator scene,
tests and flashing.

You need the tools from [BUILDING.md](BUILDING.md). Python and the simulator are enough for most
of the way; ESP-IDF comes in at the end.

## 1. Make it

```powershell
python scripts/new-app.py hello --name Hello
```

The key, `hello`, is how settings, telemetry and the PC app name the app. Pick it carefully:
once an app is released, its key never changes. It's 2 to 15 lower-case letters, digits or
underscores.

The script writes five files of the app's own:

| File | What it is |
| --- | --- |
| `firmware/main/apps/hello/buddy_hello_app.c` | The display app: its page, layouts and entry |
| `firmware/main/apps/hello/buddy_hello_telemetry.c` | Reads the app's part of each telemetry frame |
| `companion/Apps/HelloApp.cs` | The PC side: name, icon, setting and what it sends |
| `tests/simulator/scenes/hello.c` | A simulator scene that checks the page and saves pictures |
| `tests/firmware_host/apps/hello.c` | Host checks for the telemetry reader |

And it adds one line or block in each shared list:

| File | What it adds |
| --- | --- |
| `firmware/main/ui/buddy_apps.c` | The app in the display's app list |
| `firmware/main/network/buddy_telemetry_sections.c` | Its telemetry object and reader |
| `firmware/main/include/buddy_model.h` | `buddy_hello_t`, its data, in every frame's `buddy_stats_t` |
| `companion/Apps/DisplayApps.cs` | The app in the PC app's list |
| `languages/en.json`, `languages/pl.json` | Its strings; the display's catalog is regenerated |

That's the whole app. It builds and passes its checks as it is, so try it before changing anything
(step 7), then make it yours. To take it all out again:

```powershell
python scripts/new-app.py --remove hello
```

## 2. The display app

An app is one `buddy_app_def_t` (see `firmware/main/ui/buddy_app.h`, which explains every field):

```c
const buddy_app_def_t buddy_hello_app = {
    .id = 12, .key = "hello",
    .name = BT_APP_HELLO_NAME, .short_name = BT_APP_HELLO_NAME, .description = BT_APP_HELLO_DESCRIPTION,
    .sizes = BUDDY_APP_SIZE_ALL,
    .icon = icon,
    .create = create, .layout = layout, .theme = theme, .show = show,
    .update = update, .connection = connection, .refresh = refresh,
    .status = status,
};
```

The shell builds the Apps menu, Home, the footer and the offline screen from the app list, so the
app gets all of those without asking. It only fills in the hooks it needs:

- `create` builds the page once at start, hidden.
- `show` shows or hides it.
- `update` gets every telemetry frame; `connection` hears when the PC comes and goes; `refresh`
  redraws when settings or the connection change.
- `status` is the short line on the app's Apps tile and Home row.
- `icon` draws line art on a 100 × 100 grid with `buddy_icon_line` and `buddy_icon_box`.

`id` is a number below 32 that the script picked; the shell uses it to index its tables. Leave it.

Other hooks are there when you need them: `second` for countdowns, `wants_screen` and
`auto_open` to open by itself, `footer` for a note in the footer, `mascot` to set the crab's mood.
`flags` can add `BUDDY_APP_OFFLINE` so the app can be the one shown while the PC is away. Look
at the built-in apps in `firmware/main/apps/` for each of them; Audio
(`apps/audio/buddy_audio_app.c`) is the shortest.

### Every screen size

ClawPal runs on 800 × 480, 480 × 480 and 320 × 240 screens; the footer takes the bottom 44 pixels.
`create` lays the page out for the wide screen, and `layout` moves things for the other two:

```c
static void layout(void)
{
    if (BOARD_DISPLAY_WIDTH >= 800) return;
    int w = BOARD_DISPLAY_WIDTH, body = BOARD_DISPLAY_HEIGHT - 44;
    kit_place(app.page, 0, 0, w, body);
    if (BOARD_DISPLAY_HEIGHT < 400) { /* 320 x 240 */ }
    else { /* 480 x 480 */ }
}
```

`kit_place` and `kit_small_text` (in `ui/buddy_ui_kit.h`) move an object and change a label's
font. Don't scale pictures; give the small screens their own composition, even if that means
leaving something out. `.sizes` says which screens the app has a layout for; on a board it
doesn't fit, the app simply isn't offered.

### Every look

ClawPal has four looks: Crab, Studio, Crab v2 and Crastudio. Colours come from the look, so use
the `BUDDY_COLOR_*` roles in `ui/buddy_theme.h`, never fixed colours. Then let the look adjust
the type in `theme`, which runs once every page exists:

```c
static void theme(void)
{
    buddy_theme_heading(app.heading);  /* the look's heading voice */
    buddy_theme_numerals(app.count);   /* light numerals in looks that have them */
    buddy_theme_type(app.page);        /* heavy display type in looks that use it */
}
```

Two more: `buddy_theme_round(radius)` gives square looks their square corners, and
`buddy_theme_has_mascot()` says whether the crab may appear (Studio and Crastudio have none, and
the simulator fails any frame that shows one). The cased looks' orange frame is drawn by the
shell around every page, so the app needn't do anything for it.

## 3. Data from the PC

Once a second the PC app sends a telemetry frame (`pc.stats` in [PROTOCOL.md](PROTOCOL.md)). Each
app has its own object in it, under its key:

```json
{"type":"pc.stats", "...": "...", "hello":{"text":"Hello from DESK","count":184}}
```

**On the PC**, `HelloApp.Telemetry` builds it. Whatever it returns is sent under the app's key,
with its property names in snake_case; `null` sends nothing. It's only called while the app is
switched on.

```csharp
private sealed record Section(string Text, long Count);
internal override object? Telemetry(Configuration config) =>
    new Section(SaysName(config) ? $"{greeting} from {Environment.MachineName}" : greeting, Environment.TickCount64 / 60000);
```

**On the display**, `buddy_hello_telemetry.c` reads it into `stats->hello`:

```c
bool buddy_hello_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_hello_t *data = &stats->hello;
    memset(data, 0, sizeof(*data));
    if (!value || cJSON_IsNull(value)) return true;   /* this PC app doesn't send it */
    data->present = true;
    return cJSON_IsObject(value) &&
           buddy_json_text(value, "text", data->text, sizeof(data->text)) &&
           buddy_json_uint32(value, "count", 1000000000, &data->count);
}
```

The `buddy_json_*` helpers in `network/buddy_telemetry_parse.h` check every value: text must fit
and be something the display can show, numbers must be in range. Returning false refuses the
whole frame, so do it only for data that can't be trusted, and treat anything missing as empty.
The app then sees the data in `update` and in `buddy_ui_env()->stats`.

Rules for the object, so every PC app works with every display:

- **Missing means "not offered".** An older PC app won't send it; show a waiting state, as Hello
  does, rather than an error.
- **Unknown fields are ignored**, so you can add fields later. Never change what an existing field
  means; add a new one instead.
- **Keep it small.** The whole frame has 4096 bytes (6144 with Claude Code's object), shared with
  every app.
- **Never take a key the frame already uses.** The script and the tests refuse them.

An older display just ignores an object it doesn't know, so a new PC app is safe with old
firmware too.

## 4. Settings

The app's on/off switch on Settings > Apps comes free. The display keeps the keys of the apps
switched *off*, so a new app starts on, and no settings schema change is needed.

For a choice of its own, a PC app draws it in `Options` and keeps it with `Setting`/`SetSetting`,
which store it in the PC app's configuration under the app's key. Hello has one switch:

```csharp
internal override void Options(AppOptions o)
{
    bool on = o.Value("hello.name", SaysName(o.Config));
    o.Add(AppOptions.Switch(L.Text("app_hello_option"), on,
        value => o.Change("hello.name", value, (c, v) => SetSetting(c, "name", v ? "on" : "off"))));
}
```

`o.Change` waits for the user to press Save, like every other setting. Choices that only shape
what the PC sends need nothing on the display. A setting the display itself must remember
across restarts means a new field in the display's settings and a schema change; see
[the settings rules](#rules) before you go there.

## 5. Strings

Every word the user sees comes from `languages/en.json` and `languages/pl.json`. The display's
strings are in `display` and become `BT_` keys (`BT(BT_APP_HELLO_WAITING)`); the PC's are in
`companion` and are read with `L.Text("app_hello_option")`. After editing either file, run:

```powershell
python scripts/generate_languages.py
```

It checks that both languages have every key and the same placeholders, and regenerates the
display's catalog in `firmware/main/language/`. Commit those generated files too. Keep display
text short: an Apps tile has room for about 30 characters, and the 320 × 240 screen less. Polish
and other Latin letters are in the display's fonts already; other scripts need new fonts
([languages/README.md](../languages/README.md)).

## 6. The simulator

The simulator renders the real display code on your PC, for each screen size:

```powershell
python tests/simulator/build.py 0      # 800 x 480; 4 is 480 x 480, 6 is 320 x 240
.sim-output/0/clawpal_sim.exe frames crab - app hello
```

That runs `tests/simulator/scenes/hello.c` in the Crab look and saves `hello-waiting.ppm` and
`hello.ppm` in `frames`. Use `studio`, `crabv2` or `crastudio` for the other looks. A scene feeds
the app through `sim_stats()` and `sim_send()`, opens it with `sim_open("hello")`, checks what's
on screen with `sim_shows(...)` and saves pictures with `sim_save(...)`; `sim_scene.h` lists the
rest. Return 0 when everything is as expected, or a number that says what wasn't. Look at the
pictures for every size and look before you go on.

Adding an app adds a tile to the Apps menu, so the other apps' frames from
`scripts/test-ui.ps1` change there, and only there. Everything else must stay the same pixel for
pixel; in particular, the Crab and Studio looks must not change for anything but your app.

## 7. Tests

```powershell
python tests/firmware_host/run.py --cjson $env:IDF_PATH/components/json/cJSON
dotnet run --project companion/tests/ClawPal.Protocol.Tests.csproj
dotnet run --project tests/ClawPal.Installer.Tests.csproj
```

The first runs every display parser check, including `tests/firmware_host/apps/hello.c`, and
fuzzes the telemetry parser with 200,000 broken frames; your reader must survive all of them.
Add a check for each field you add. The PC tests check, among other things, that no app key
collides with the frame's own fields and that settings keep apps a PC app doesn't know yet. The
installer suite needs `companion/Payload.zip`, which `scripts/build.ps1` makes after a firmware
build.

## 8. On the display

Build the firmware for your board in an ESP-IDF 5.5.2 shell:

```powershell
./scripts/build-firmware.ps1 -Board waveshare-esp32-s3-touch-lcd-4.3b
git checkout -- payload/board.json
```

The build rewrites `payload/board.json` for a release; put it back unless you're making one.
Build every board once before you share the app (`-All`), so it fits every screen.

Firmware must be signed to start at all, even over USB, so build with `CLAWPAL_SIGNING_KEY` set
to your key ([BUILDING.md](BUILDING.md#rebuilding-and-installing-modified-versions) shows how to
make one). A display accepts a Wi-Fi update signed with the key of the firmware it runs; to move
between your key and the official one, install over USB. Settings survive either way: the app
starts switched on next to everything the user had.

Then install the PC app you built (`scripts/build.ps1`), so its module sends the app's data.

## Rules

- **Never rename a key.** Settings, telemetry and the PC app all name the app by it.
- **Settings never reset on update.** A new app needs no schema change. If you ever change the
  display's settings, the new firmware must still read every older schema, and the PC app must
  read and write the new one; bump `min_companion` in `scripts/package-release.ps1`.
- **Old and new keep working together.** Any PC app with any firmware: a missing object means
  "not offered", unknown ones are ignored.
- **Other apps look the same.** Don't change shared code (the kit, the theme, the shell) in a way
  that moves pixels in other apps; Crab and Studio especially must stay identical.
- **Every size, every look.** If a screen size can't hold the app, leave it out of `.sizes`
  rather than squeezing it.
- **Keep the display honest.** Show what the PC says, mark data as waiting while it isn't there,
  and never act on the PC's behalf without the user touching the screen.
