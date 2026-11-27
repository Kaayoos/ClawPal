using System.Text;
using System.Text.Json;
using ClawPal.Companion;

// Screen Pin on the PC without a screen: the selection, mixed-DPI monitor mapping, the size
// pictures go at, ids and names, the telemetry the display reads, the two controls it sends back
// and the shortcut. The PC's own list of pins is checked in the installer tests (SettingsChecks).
static class PinChecks
{
    static int passed;
    static void Check(bool condition, string name) { if (!condition) throw new Exception("FAIL: " + name); passed++; Console.WriteLine("PASS: " + name); }

    public static int Run()
    {
        Selection(); Monitors(); Sizes(); Ids(); Telemetry(); Controls(); Hotkeys();
        return passed;
    }

    static void Selection()
    {
        var desktop = new PinRect(-1920, 0, 4480, 1440);
        Check(PinContract.Selection(500, 400, 100, 100, desktop) == new PinRect(100, 100, 400, 300), "a drag from any corner gives the same rectangle");
        Check(PinContract.Selection(-2000, -50, -1800, 60, desktop) == new PinRect(-1920, 0, 120, 60), "a drag past the desktop's edge stops at it, left monitor included");
        Check(PinContract.Selection(10, 10, 10, 10, desktop).IsEmpty, "a click without a drag selects nothing");
        Check(PinContract.Pinnable(new PinRect(0, 0, 8, 8)) && !PinContract.Pinnable(new PinRect(0, 0, 7, 400)) && !PinContract.Pinnable(new PinRect(0, 0, 400, 3)),
              "letting go pins at once, but a drag thinner than 8 pixels is a click and cancels");
    }

    static void Monitors()
    {
        // A 150% laptop panel left of a 100% 1440p monitor, the left one above the primary's top.
        var left = new PinMonitor(new PinRect(-1920, -200, 1920, 1080), 144);
        var main = new PinMonitor(new PinRect(0, 0, 2560, 1440), 96);
        var list = new List<PinMonitor> { left, main };
        Check(PinContract.VirtualScreen(list) == PinRect.FromEdges(-1920, -200, 2560, 1440), "the overlay covers every monitor in physical pixels");
        Check(PinContract.MonitorAt(-5, 50, list) == 0 && PinContract.MonitorAt(5, 50, list) == 1, "the cursor's monitor is found by its pixel");
        Check(PinContract.MonitorAt(9000, 9000, list) == 0 && PinContract.MonitorAt(0, 0, new List<PinMonitor>()) == -1, "a point off every monitor falls back to the first");
        Check(PinContract.Scale(44, 144) == 66 && PinContract.Scale(44, 96) == 44 && PinContract.Scale(44, 192) == 88 && PinContract.Scale(10, 72) == 10,
              "the hint is scaled by each monitor's own DPI, never below 100%");
        Check(PinContract.ToOverlay(-1920, -200, PinContract.VirtualScreen(list)) == (0, 0) && PinContract.ToOverlay(0, 0, PinContract.VirtualScreen(list)) == (1920, 200),
              "screen points map into the overlay from its top-left corner");
    }

    static void Sizes()
    {
        Check(PinContract.SendSize(400, 300, 800, 480) == (400, 300), "a small area goes at its own size, so 1:1 is true to the screen");
        var (w, h) = PinContract.SendSize(1920, 1080, 800, 480);
        Check((long)w * h <= PinContract.MaxPixels && w <= 1600 && h <= 960 && Math.Abs((double)w / h - 16.0 / 9) < 0.01, "a 1080p area shrinks under the display's limit and keeps its shape");
        (w, h) = PinContract.SendSize(3840, 400, 800, 480);
        Check(w == 1600 && h == 166, "a wide strip is held to twice the display's width");
        (w, h) = PinContract.SendSize(1000, 1000, 320, 240);
        Check(w <= 640 && h <= 480 && w == h, "the smallest display gets at most twice its size");
        (w, h) = PinContract.SendSize(800, 820, 800, 480);
        Check((long)w * h <= PinContract.MaxPixels && h <= 960, "a large square area fits the pixel limit");
        Check(PinContract.SendSize(0, 10, 800, 480) == (0, 0), "nothing to send for an empty area");
    }

    static void Ids()
    {
        Check(PinContract.NextId(41, new HashSet<int>()) == 42 && PinContract.NextId(255, new HashSet<int>()) == 1, "ids count up from the last one and wrap within 1-255");
        Check(PinContract.NextId(41, new HashSet<int> { 42, 43 }) == 44, "ids in use are skipped");
        Check(PinContract.NextId(1, Enumerable.Range(1, 255).ToHashSet()) == 0, "no id when every one is taken");
        Check(PinContract.Name("  Discord ", "Discord", "Desktop") == "Discord" && PinContract.Name("", "obs64", "Desktop") == "obs64" && PinContract.Name(null, null, "Desktop") == "Desktop",
              "a pin is named by its window, then its app, then Desktop");
        var longName = PinContract.Name(new string('ą', 40), null, "x");
        Check(Encoding.UTF8.GetByteCount(longName) <= PinContract.MaxNameBytes && longName.Length == 23, "names fit the display's 47 bytes without splitting a letter");
        Check(PinContract.Name("a\u0007b", null, "x") == "a b", "control characters never reach the display");
    }

    static void Telemetry()
    {
        var sample = new PcStats("pc.stats", 1, 2, "PC", 123, new(50, null, "CPU"), new(null, null, null, null, "GPU"), new(8, 16, 50), new(20, 40), 100);
        using (var none = JsonDocument.Parse(JsonSerializer.Serialize(sample, Protocol.Json)))
            Check(!none.RootElement.TryGetProperty("pins", out _), "telemetry has no pins object while the Pins app is off");
        var pins = new PinStats("Win+Alt+P", [new(41, "Harbor CI"), new(42, "Team Chat")]);
        using var json = JsonDocument.Parse(JsonSerializer.Serialize(sample with { Pins = pins, AutoOpen = new(true, true, true, true, true) }, Protocol.Json));
        var root = json.RootElement.GetProperty("pins");
        var items = root.GetProperty("items");
        Check(root.GetProperty("hotkey").GetString() == "Win+Alt+P" && items.GetArrayLength() == 2, "pins name the shortcut and list every pin");
        Check(items[0].GetProperty("id").GetInt32() == 41 && items[0].GetProperty("name").GetString() == "Harbor CI" && items[0].EnumerateObject().Count() == 2,
              "a pin is just an id and a name");
        Check(json.RootElement.GetProperty("auto_open").GetProperty("pins").GetBoolean(), "auto_open carries the Pins choice");
        Check(!new AutoOpenChoice(false, false, false, false, true).Any, "only Pins opening by themselves never asks older firmware to open every app");
        Check(new AutoOpenChoice(true, true, true).Pins && AutoOpenChoice.All(false).Pins, "a new pin opens the Pins app unless switched off");
        var restored = JsonSerializer.Deserialize<AutoOpenChoice>("{\"Music\":true,\"Codex\":false,\"Claude\":true,\"Printer\":false}");
        Check(restored is { Pins: true, Printer: false }, "settings saved before Pins keep their choices and open new pins");
    }

    static void Controls()
    {
        DeviceControl? Parse(string text) => Protocol.ParseControl(Encoding.UTF8.GetBytes(text));
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":7,\"action\":\"pin_remove\",\"value\":42}") is { Action: "pin_remove", Value: 42 }, "the display removes a pin by id");
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_clear\"}") is { Action: "pin_clear" }, "the display removes every pin at once");
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":9,\"action\":\"pin_remove\",\"value\":0}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":9,\"action\":\"pin_remove\",\"value\":256}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":9,\"action\":\"pin_remove\"}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":9,\"action\":\"pin_clear\",\"value\":1}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":9,\"action\":\"pin_view\",\"value\":1}") is null,
              "pin ids are 1-255, Remove all carries nothing, and no other pin action is accepted");
    }

    static void Hotkeys()
    {
        Check(PinHotkey.Default.Text() == "Win+Alt+P" && PinHotkey.Default.IsValid, "the default shortcut is Win+Alt+P");
        Check(new PinHotkey(PinHotkey.Control | PinHotkey.Alt, 0x70).Text() == "Ctrl+Alt+F1", "shortcuts read the way Windows writes them");
        Check(!new PinHotkey(PinHotkey.Shift, 'P').IsValid && !new PinHotkey(0, 'P').IsValid, "Shift alone or no modifier would start a pin while typing");
        Check(new PinHotkey(0, 0).IsNone && new PinHotkey(0, 0).IsValid && new PinHotkey(0, 0).Text() == "", "no key turns the shortcut off");
        var saved = JsonSerializer.Deserialize<PinHotkey>(JsonSerializer.Serialize(new PinHotkey(PinHotkey.Win | PinHotkey.Alt, 'S')));
        Check(saved == new PinHotkey(PinHotkey.Win | PinHotkey.Alt, 'S'), "a chosen shortcut round-trips through the settings file");
    }
}
