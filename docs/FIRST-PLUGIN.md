# Your first ClawPal plugin

A plugin is a small C app that a ClawPal display loads from its own flash and runs beside the
built-in apps, with LVGL for its screen. It keeps running without the PC. This guide takes you
from nothing to a plugin on your display in about fifteen minutes. [PLUGINS.md](PLUGINS.md)
explains how it all works; [API.md](../plugins/sdk/API.md) lists what a plugin may call.

## 1. Get the tools

1. **The SDK.** Download `clawpal-plugin-sdk-<version>.zip` from a ClawPal release and unzip it,
   or use `plugins/sdk` in ClawPal's source tree. The version is the plugin API version.
2. **Python 3.10 or newer.**
3. **The ESP32-S3 compiler** from ESP-IDF 5.5.2. ESP-IDF's installer includes it, or install only
   the compiler with `python idf_tools.py install xtensa-esp-elf` from an ESP-IDF 5.5.2 checkout.
   `plugin.py` looks for `xtensa-esp32s3-elf-gcc` on `PATH`, in `IDF_TOOLS_PATH` and in
   `~/.espressif`. Set `CLAWPAL_XTENSA_GCC` to its full path if it is somewhere else.
4. **A ClawPal display paired with the ClawPal PC app** on the same Windows PC, to install and
   try your plugin.

## 2. Make a plugin

```
python plugin.py new my_counter --name "My counter"
```

This makes a `my_counter` folder with two files:

- `plugin.json`, the manifest. It holds the id (2 to 13 of a-z, 0-9 and _), name, version,
  author, the source files, the icon, the plugin's settings and its text in English and Polish.
- `main.c`, the app: a greeting, a counter and a button.

## 3. Build it and run it

```
python plugin.py build my_counter
python plugin.py run my_counter
```

`build` compiles `main.c`, checks that every function it calls is one the display exports for
this API version, and writes `my_counter/build/my_counter.clawpal-plugin`. `run` builds, sends
the package to your display over Wi-Fi and opens it.

The first time, the display asks **Trust 'My counter'?**. Tap **Trust**. Only a tap on the
display can trust a plugin, and trust is tied to that exact build. When you run a changed build,
the display asks again. While you work on a plugin, you can turn on **developer mode** on the
display: hold the plugin's tile to open its info, then tap **Developer mode**. A new build of a plugin
you already trusted then runs without asking. A DEV badge shows in the footer while it is on.

## 4. Change it

Open `main.c`. The parts that matter:

```c
static void create(lv_obj_t *page) { ... }   /* build the page, once */
static void theme(void) { ... }              /* look, language or a setting changed */
static cp_app_t app = {.create = create, .theme = theme, .status = status};
CLAWPAL_PLUGIN(app)
```

- **Lay out for the screen you're on.** Boards are 800 × 480, 480 × 480 or 320 × 240. Read
  `cp_screen_width()` and `cp_page_height()` instead of fixing sizes. One build runs on every
  board.
- **Use the look's colours.** `cp_color(CP_COLOR_TEXT)`, `CP_COLOR_ACCENT` and the other colour
  roles follow the look the user picked; `cp_round()` gives the look's corners and
  `cp_font(size)` the display's fonts. Recolour in `theme()`.
- **Text in two languages.** Put your strings in `plugin.json` under `strings.en` and
  `strings.pl` and read them with `cp_str("key")`.
- **Remember things.** `cp_store_set` and `cp_store_get` keep up to eight values of up to 256
  bytes until the plugin is removed.
- **Fetch from the web.** `cp_http_get(url, max_bytes, done, user)` makes one HTTPS request at a
  time and calls `done` on the UI thread. Read the reply with `cp_json_number(body, length,
  "main.temp", &value)` and its friends.
- **Know where and when.** `cp_location(&place)` gives the place the user set for Weather, and
  `cp_clock_24h()` says whether times should be 24-hour.
- **Write to the log.** `cp_log("...")` writes to the display's serial log, prefixed with your
  plugin's id.
- **Timers and animations.** Use LVGL's `lv_timer_create` and `lv_anim_start`. The display stops
  them when it unloads your plugin.

`plugin.py build` refuses a call the display doesn't export. That keeps a plugin from building
for something the display can't run.

## 5. Give it settings

Settings appear on the ClawPal PC app's **Plugins** page, under your plugin. Declare them in
`plugin.json`:

```json
"settings": [
  {"key": "greeting", "type": "text", "label": {"en": "Greeting", "pl": "Powitanie"}, "max_length": 24, "default": "Hello!"},
  {"key": "units", "type": "choice", "label": {"en": "Units"},
   "choices": [{"value": "metric", "label": {"en": "Metric"}}, {"value": "imperial", "label": {"en": "Imperial"}}],
   "default": "metric"}
]
```

There are four types: `switch`, `choice`, `number` and `text`. [API.md](../plugins/sdk/API.md)
has what each one takes. The display stores each value as text under its key. It writes the
default when your plugin is installed and calls your `theme()` when the user saves a change:

```c
char units[16] = "";
int n = cp_store_get("units", units, sizeof(units) - 1);
units[n > 0 ? n : 0] = 0;
```

Settings count towards the eight stored values. A display with older firmware ignores them, so
always have a fallback.

## 6. Say what it uses

Before installing, the PC app shows what your plugin says it does. Declare it in `plugin.json`:

```json
"permissions": ["network", "storage", "settings"],
"domains": [{"host": "api.open-meteo.com", "why": "Today's forecast for your place"}]
```

The words are `network`, `storage`, `settings` and `autoload`. List every host your plugin
connects to, with one honest line on why. The display doesn't enforce these; they're how people
decide whether to trust your plugin.

## 7. The icon

The icon is line art on a 100 × 100 grid, in `plugin.json`:

```json
"icon": {"boxes": [[18, 22, 64, 56, 12]], "lines": [[34, 42, 66, 42], [34, 56, 58, 56]]}
```

`boxes` are `x, y, width, height, corner radius` (up to 8) and `lines` are `x1, y1, x2, y2` (up to
24). The display draws a small plug badge in the top right corner of every plugin's icon, so
keep that corner (from x 72, up to y 28) clear.

## 8. Limits worth knowing

- A package is at most 252 KB, and a display holds six plugins.
- Plugins run with full access to the display, its Wi-Fi and your network. A plugin that crashes
  the display, or freezes its screen for 15 seconds, is turned off when the display restarts.
  The display then says so and offers **Turn back on** or **Remove**.
- The display refuses a plugin built for a newer API minor than its firmware has. `plugin.py`
  stamps the oldest version that has what your plugin calls, so it runs on as many displays as
  it can.

## 9. Share it

Send the `.clawpal-plugin` file. Others install it from the PC app (**Settings > Plugins >
Install plugin from file**) and tap Trust on their display. A plugin gallery with reviewed,
signed plugins is planned. Signed plugins install as **verified** and need no Trust tap.
