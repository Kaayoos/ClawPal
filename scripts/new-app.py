"""Make a new display app that builds and passes its checks straight away. Python 3.10+, stdlib only.

    python scripts/new-app.py hello                  # adds the app "hello"
    python scripts/new-app.py hello --name "Hello"   # the same, with the name shown in the apps
    python scripts/new-app.py --remove hello         # takes it all out again

The example app shows a line and a number the PC sends under the app's key: "Hello from DESK"
and how many minutes the PC has been on. It has a layout for every screen size and look, a
switch on the PC's Settings > Apps, English and Polish strings, a simulator scene and host
checks. docs/ADDING-AN-APP.md walks through every file this writes; change them from there.
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT / "firmware" / "main"
# Keys pc.stats already uses for itself or for an app, which a new app's section cannot take.
TAKEN = {"type", "v", "seq", "hostname", "timestamp", "cpu", "gpu", "memory", "network", "uptime_s",
         "auto_open", "auto_open_apps", "away", "music", "codex", "claude", "game", "shortcuts", "mixer",
         "printer", "printers", "pins", "sections", "home", "apps"}


def files(key):
    """Every file the app owns, relative to the repository."""
    return [f"firmware/main/apps/{key}/buddy_{key}_app.c", f"firmware/main/apps/{key}/buddy_{key}_telemetry.c",
            f"companion/Apps/{pascal(key)}App.cs", f"tests/simulator/scenes/{key}.c", f"tests/firmware_host/apps/{key}.c"]


def pascal(key):
    return "".join(part.capitalize() for part in key.split("_"))


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def write(path, text):
    target = ROOT / path
    target.parent.mkdir(parents=True, exist_ok=True)
    with open(target, "w", encoding="utf-8", newline="\n") as out:
        out.write(text)


def insert_before(path, marker, text):
    source = read(path)
    if marker not in source:
        sys.exit(f"{path}: the line '{marker.strip()}' is missing; add the app by hand (docs/ADDING-AN-APP.md)")
    write(path, source.replace(marker, text + marker, 1))


def drop_lines(path, needle):
    source = read(path)
    write(path, "".join(line for line in source.splitlines(keepends=True) if needle not in line))


def free_id():
    """The display's apps keep a number below 32 (ui/buddy_app.h); built-in ones use 0 to 11 and
    the plugin slots 26 to 31 (plugins/buddy_plugin_host.h)."""
    used = set(range(12)) | set(range(26, 32))
    for source in MAIN.glob("apps/*/*.c"):
        used |= {int(n) for n in re.findall(r"\.id\s*=\s*(\d+)", source.read_text(encoding="utf-8"))}
    for number in range(32):
        if number not in used:
            return number
    sys.exit("the display has room for 26 built-in apps and every number is taken")


def strings(key, name):
    upper = key.upper()
    return {
        "en": {"display": {f"app_{key}_name": name, f"app_{key}_description": "A line and a number from your PC",
                           f"app_{key}_waiting": "Waiting for your PC", f"app_{key}_caption": "minutes your PC has been on",
                           f"app_{key}_greeting": "Hello"},
               "companion": {f"app_{key}_name": name, f"app_{key}_description": "An example app: a line and a number from this PC.",
                             f"app_{key}_option": "Say this PC's name"}},
        "pl": {"display": {f"app_{key}_name": name, f"app_{key}_description": "Tekst i liczba z komputera",
                           f"app_{key}_waiting": "Czekam na komputer", f"app_{key}_caption": "minut od włączenia komputera",
                           f"app_{key}_greeting": "Cześć"},
               "companion": {f"app_{key}_name": name, f"app_{key}_description": "Przykładowa aplikacja: tekst i liczba z tego komputera.",
                             f"app_{key}_option": "Podawaj nazwę tego komputera"}},
    }, upper


def edit_languages(key, name, add):
    catalog, _ = strings(key, name)
    for code, sections in catalog.items():
        path = ROOT / "languages" / f"{code}.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        for section, values in sections.items():
            for k, v in values.items():
                if add: data[section][k] = v
                else: data[section].pop(k, None)
        with open(path, "w", encoding="utf-8", newline="\n") as out:
            out.write(json.dumps(data, indent=2, ensure_ascii=False) + "\n")
    subprocess.run([sys.executable, str(ROOT / "scripts" / "generate_languages.py")], check=True, stdout=subprocess.DEVNULL)


def fill(template, key, name, number):
    return (template.replace("@KEY@", key).replace("@KEYU@", key.upper()).replace("@NAME@", name)
            .replace("@CLASS@", pascal(key)).replace("@ID@", str(number)))


APP_C = r'''/* @NAME@: a line and a number from the PC, made by scripts/new-app.py. The PC's module is
 * companion/Apps/@CLASS@App.cs; it sends {"@KEY@":{"text":...,"count":...}} with every frame and
 * buddy_@KEY@_telemetry.c reads it into stats->@KEY@. docs/ADDING-AN-APP.md explains each part. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "board.h"
#include <stdio.h>
#include <string.h>

static struct {
    lv_obj_t *page, *heading, *count, *caption, *line;
    bool connected;
} app;

/* Built for the wide 800 x 480 screen first; layout() fits the smaller ones. */
static lv_obj_t *create(lv_obj_t *screen)
{
    app.page = kit_box(screen, 0, 0, 800, 440);
    lv_obj_set_style_bg_color(app.page, kit_color(BUDDY_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(app.page, LV_OPA_COVER, 0);
    app.heading = kit_text(app.page, BT(BT_APP_@KEYU@_NAME), 40, 32, 720, &buddy_language_font_24, BUDDY_COLOR_TEXT);
    app.count = kit_text(app.page, "--", 40, 140, 720, &buddy_language_font_48, BUDDY_COLOR_ACCENT);
    lv_obj_set_style_text_align(app.count, LV_TEXT_ALIGN_CENTER, 0);
    app.caption = kit_text(app.page, BT(BT_APP_@KEYU@_CAPTION), 40, 236, 720, &buddy_language_font_20, BUDDY_COLOR_MUTED);
    lv_obj_set_style_text_align(app.caption, LV_TEXT_ALIGN_CENTER, 0);
    app.line = kit_text(app.page, BT(BT_APP_@KEYU@_WAITING), 40, 320, 720, &buddy_language_font_32, BUDDY_COLOR_TEXT);
    lv_obj_set_style_text_align(app.line, LV_TEXT_ALIGN_CENTER, 0);
    return app.page;
}

/* The 480 x 480 and 320 x 240 screens; the wide one keeps create()'s places. */
static void layout(void)
{
    if (BOARD_DISPLAY_WIDTH >= 800) return;
    int w = BOARD_DISPLAY_WIDTH, body = BOARD_DISPLAY_HEIGHT - 44;
    kit_place(app.page, 0, 0, w, body);
    if (BOARD_DISPLAY_HEIGHT < 400) {
        kit_small_text(app.heading, 12, 10, w - 24, 24, &buddy_language_font_16);
        kit_small_text(app.count, 12, 50, w - 24, 40, &buddy_language_font_32);
        kit_small_text(app.caption, 12, 98, w - 24, 20, &buddy_language_font_14);
        kit_small_text(app.line, 12, 134, w - 24, 28, &buddy_language_font_20);
    } else {
        kit_small_text(app.heading, 20, 24, w - 40, 30, &buddy_language_font_20);
        kit_small_text(app.count, 20, 150, w - 40, 60, &buddy_language_font_48);
        kit_small_text(app.caption, 20, 218, w - 40, 24, &buddy_language_font_16);
        kit_small_text(app.line, 20, 290, w - 40, 36, &buddy_language_font_24);
    }
}

/* The look: its heading voice, light numerals where the look has them, heavy display type. */
static void theme(void)
{
    buddy_theme_heading(app.heading);
    buddy_theme_numerals(app.count);
    buddy_theme_type(app.page);
}

static void show(bool shown) { kit_visible(app.page, shown); }

static void refresh(void)
{
    const buddy_stats_t *stats = buddy_ui_env()->stats;
    const buddy_@KEY@_t *data = &stats->@KEY@;
    bool live = app.connected && data->present;
    char number[16];
    snprintf(number, sizeof(number), "%lu", (unsigned long)data->count);
    kit_set_label(app.count, live ? number : "--");
    kit_set_label(app.line, live && data->text[0] ? data->text : BT(BT_APP_@KEYU@_WAITING));
}

static void update(const buddy_stats_t *stats) { (void)stats; refresh(); }
static void connection(buddy_connection_state_t state) { app.connected = state == BUDDY_PC_CONNECTED; refresh(); }

/* The Apps tile and Home row show the PC's line once there is one. */
static const char *status(char *buffer, size_t size, bool home)
{
    (void)home;
    const buddy_@KEY@_t *data = &buddy_ui_env()->stats->@KEY@;
    if (!app.connected || !data->present || !data->text[0]) return BT(BT_APP_@KEYU@_DESCRIPTION);
    snprintf(buffer, size, "%s", data->text);
    return buffer;
}

/* A speech bubble on the icons' 100 x 100 grid. */
static void icon(buddy_icon_pen_t *pen)
{
    buddy_icon_box(pen, 14, 18, 72, 50, 14);
    buddy_icon_line(pen, 34, 68, 28, 86);
    buddy_icon_line(pen, 28, 86, 50, 68);
}

const buddy_app_def_t buddy_@KEY@_app = {
    .id = @ID@, .key = "@KEY@",
    .name = BT_APP_@KEYU@_NAME, .short_name = BT_APP_@KEYU@_NAME, .description = BT_APP_@KEYU@_DESCRIPTION,
    .sizes = BUDDY_APP_SIZE_ALL,
    .icon = icon,
    .create = create, .layout = layout, .theme = theme, .show = show,
    .update = update, .connection = connection, .refresh = refresh,
    .status = status,
};
'''

TELEMETRY_C = r'''/* The @NAME@ app's part of pc.stats: {"@KEY@":{"text":"Hello from DESK","count":184}}. The display
 * calls it through network/buddy_telemetry_sections.c, with NULL when the PC left it out. */
#include "buddy_telemetry_parse.h"

#include <string.h>

bool buddy_@KEY@_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_@KEY@_t *data = &stats->@KEY@;
    memset(data, 0, sizeof(*data));
    if (!value || cJSON_IsNull(value)) return true;
    data->present = true;
    return cJSON_IsObject(value) &&
           buddy_json_text(value, "text", data->text, sizeof(data->text)) &&
           buddy_json_uint32(value, "count", 1000000000, &data->count);
}
'''

MODEL_TYPE = r'''/* What the @NAME@ app gets from the PC (apps/@KEY@/buddy_@KEY@_telemetry.c). */
typedef struct {
    bool present;
    char text[48];
    uint32_t count;
} buddy_@KEY@_t;

'''

MODULE_CS = r'''namespace ClawPal.Companion;

/* @NAME@: a line and a number from this PC, made by scripts/new-app.py. Telemetry sends them under
   the app's key; the display's apps/@KEY@/ shows them. docs/ADDING-AN-APP.md explains each part. */
internal sealed class @CLASS@App : DisplayApp
{
    public override string Key => "@KEY@";
    public override string Name => L.Text("app_@KEY@_name");
    public override string Description => L.Text("app_@KEY@_description");
    internal override string PreviewTitle => Name;
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "app_@KEY@_description");
    /* A speech bubble, like the display's icon. */
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        using (var bubble = ClawTheme.Round(new RectangleF(x + w * .14f, y + h * .18f, w * .72f, h * .5f), w * .14f)) g.DrawPath(pen, bubble);
        g.DrawLines(pen, [new PointF(x + w * .34f, y + h * .68f), new PointF(x + w * .28f, y + h * .86f), new PointF(x + w * .5f, y + h * .68f)]);
    }

    private sealed record Section(string Text, long Count);
    /* Sent about once a second while the app is on: the greeting in the display's language and
       the minutes since Windows started. */
    internal override object? Telemetry(Configuration config)
    {
        string greeting = L.DisplayText(config.DisplaySettings?.Language ?? "en", "app_@KEY@_greeting");
        string text = SaysName(config) ? $"{greeting} from {Environment.MachineName}" : greeting;
        return new Section(text.Length > 40 ? text[..40] : text, Environment.TickCount64 / 60000);
    }

    private bool SaysName(Configuration config) => Setting(config, "name", "on") == "on";
    /* Settings > Apps: one switch under the app's own, saved with the rest when the user saves. */
    internal override void Options(AppOptions o)
    {
        bool on = o.Value("@KEY@.name", SaysName(o.Config));
        o.Add(AppOptions.Switch(L.Text("app_@KEY@_option"), on, value => o.Change("@KEY@.name", value, (c, v) => SetSetting(c, "name", v ? "on" : "off"))));
    }
}
'''

SCENE_C = r'''/* The @NAME@ app in the simulator: it waits for the PC, then shows the PC's line and number.
 * Run it with `clawpal_sim.exe <dir> <look> - app @KEY@` (sim_scene.h). */
#include "sim_scene.h"
#include <stdio.h>
#include <string.h>

int sim_scene_@KEY@(void)
{
    buddy_stats_t *stats = sim_stats();
    memset(&stats->@KEY@, 0, sizeof(stats->@KEY@));
    sim_send();
    if (!sim_open("@KEY@")) return 80;
    if (!sim_shows(BT(BT_APP_@KEYU@_WAITING))) return 81;
    sim_save("@KEY@-waiting");
    stats->@KEY@.present = true;
    snprintf(stats->@KEY@.text, sizeof(stats->@KEY@.text), "Hello from DESK");
    stats->@KEY@.count = 184;
    sim_send();
    sim_live(600);
    if (!sim_shows("Hello from DESK") || !sim_shows("184")) return 82;
    sim_save("@KEY@");
    printf("PASS %d wide: @KEY@ waits for the PC, then shows its line and number\n", sim_width());
    return 0;
}
'''

HOST_TEST_C = r'''/* Host checks for the @NAME@ app's telemetry section (apps/@KEY@/buddy_@KEY@_telemetry.c). run.py
 * finds this file by name and calls @KEY@_checks(). */

/* The full test frame with the app's section added at the end. */
static bool @KEY@_frame(const char *section, buddy_stats_t *out)
{
    static char frame[sizeof(telemetry_full) + 512];
    snprintf(frame, sizeof(frame), "%.*s,\"@KEY@\":%s}", (int)strlen(telemetry_full) - 1, telemetry_full, section);
    return telemetry(frame, out);
}

static void @KEY@_checks(void)
{
    buddy_stats_t parsed;
    check(@KEY@_frame("{\"text\":\"Hello from DESK\",\"count\":184}", &parsed) && parsed.@KEY@.present &&
          !strcmp(parsed.@KEY@.text, "Hello from DESK") && parsed.@KEY@.count == 184, "@KEY@: the PC's line and number are read");
    check(telemetry(telemetry_full, &parsed) && !parsed.@KEY@.present, "@KEY@: a PC app without the section offers nothing");
    check(@KEY@_frame("null", &parsed) && !parsed.@KEY@.present, "@KEY@: a null section offers nothing");
    check(@KEY@_frame("{}", &parsed) && parsed.@KEY@.present && !parsed.@KEY@.text[0], "@KEY@: missing fields read as empty");
    check(!@KEY@_frame("[]", NULL) && !@KEY@_frame("{\"count\":-1}", NULL) && !@KEY@_frame("{\"count\":1.5}", NULL) &&
          !@KEY@_frame("{\"text\":7}", NULL), "@KEY@: a section of the wrong shape refuses the frame");
    check(!@KEY@_frame("{\"text\":\"0123456789012345678901234567890123456789012345678\"}", NULL), "@KEY@: a line too long for the display is refused");
    check(!@KEY@_frame("{\"text\":\"tab\\there\"}", NULL), "@KEY@: control characters are refused");
}
'''


def add(key, name):
    if not re.fullmatch(r"[a-z][a-z0-9_]{1,14}", key):
        sys.exit("an app's key is 2 to 15 lower-case letters, digits or underscores, starting with a letter")
    if key.startswith("p_"):
        sys.exit("keys starting with p_ belong to plugins (docs/PLUGINS.md)")
    model = read("firmware/main/include/buddy_model.h")
    if key in TAKEN or (MAIN / "apps" / key).exists() or re.search(rf"\b{key}\b", model.split("} buddy_stats_t;")[0][-3000:]) or \
            f'"{key}"' in read("companion/Apps/DisplayApps.cs") + "".join(p.read_text(encoding="utf-8") for p in (ROOT / "companion" / "Apps").glob("*.cs")):
        sys.exit(f"'{key}' is taken already; pick another key")
    number = free_id()
    for path, template in zip(files(key), [APP_C, TELEMETRY_C, MODULE_CS, SCENE_C, HOST_TEST_C]):
        write(path, fill(template, key, name, number))
    insert_before("firmware/main/include/buddy_model.h", "/* new-app.py adds app data types above this line */", fill(MODEL_TYPE, key, name, number))
    insert_before("firmware/main/include/buddy_model.h", "    /* new-app.py adds app data above this line */", f"    buddy_{key}_t {key};\n")
    insert_before("firmware/main/ui/buddy_apps.c", "static const buddy_app_def_t *const builtin[]", f"extern const buddy_app_def_t buddy_{key}_app;\n")
    insert_before("firmware/main/ui/buddy_apps.c", "    /* new-app.py adds apps above this line */", f"    &buddy_{key}_app,\n")
    insert_before("firmware/main/network/buddy_telemetry_sections.c", "/* new-app.py adds parsers above this line */",
                  f"bool buddy_{key}_telemetry(const cJSON *section, buddy_stats_t *stats);\n")
    insert_before("firmware/main/network/buddy_telemetry_sections.c", "    /* new-app.py adds sections above this line */",
                  f'    {{ "{key}", buddy_{key}_telemetry }}, /* apps/{key} */\n')
    insert_before("companion/Apps/DisplayApps.cs", "    /* new-app.py adds apps above this line, and to the end of All. */",
                  f"    public static readonly DisplayApp {pascal(key)} = new {pascal(key)}App();\n")
    apps = read("companion/Apps/DisplayApps.cs")
    write("companion/Apps/DisplayApps.cs", re.sub(r"(public static DisplayApp\[\] All => \[[^\]]*)\];", rf"\1, {pascal(key)}];", apps, count=1))
    edit_languages(key, name, True)
    # The firmware build finds app folders when it configures; touching its list makes it look again.
    (MAIN / "CMakeLists.txt").touch()
    print(f"Added the app '{key}' (number {number}). Files of its own:")
    for path in files(key): print("  " + path)
    print("Next: build the simulator and run its scene, then the host checks (docs/ADDING-AN-APP.md).")


def remove(key):
    for path in files(key):
        target = ROOT / path
        if target.exists(): target.unlink()
    folder = MAIN / "apps" / key
    if folder.exists() and not any(folder.iterdir()): folder.rmdir()
    elif folder.exists(): print(f"kept {folder.relative_to(ROOT)}: it holds files new-app.py did not write")
    model = read("firmware/main/include/buddy_model.h")
    model = re.sub(rf"/\* What the [^\n]* app gets from the PC \(apps/{key}/[^\n]*\n.*?\}} buddy_{key}_t;\n\n", "", model, flags=re.S)
    write("firmware/main/include/buddy_model.h", model)
    drop_lines("firmware/main/include/buddy_model.h", f"    buddy_{key}_t {key};")
    drop_lines("firmware/main/ui/buddy_apps.c", f"buddy_{key}_app")
    drop_lines("firmware/main/network/buddy_telemetry_sections.c", f"buddy_{key}_telemetry")
    drop_lines("companion/Apps/DisplayApps.cs", f"new {pascal(key)}App()")
    write("companion/Apps/DisplayApps.cs", read("companion/Apps/DisplayApps.cs").replace(f", {pascal(key)}];", "];"))
    edit_languages(key, "", False)
    (MAIN / "CMakeLists.txt").touch()
    print(f"Removed the app '{key}'.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("key", help="the app's key: settings, telemetry and the PC app name it by this")
    parser.add_argument("--name", help="the app's name on the display and the PC (default: from the key)")
    parser.add_argument("--remove", action="store_true", help="take the app out again")
    args = parser.parse_args()
    if args.remove: remove(args.key)
    else: add(args.key, args.name or args.key.replace("_", " ").capitalize())


if __name__ == "__main__":
    main()
