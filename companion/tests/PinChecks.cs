using System.Text;
using System.Text.Json;
using ClawPal.Companion;

// Screen Pin on the PC without a screen: the selection, crop and offset arithmetic, mixed-DPI
// monitor mapping, the size pictures go at, change detection and pacing, ids, the telemetry the
// display reads and the two controls it sends back.
static class PinChecks
{
    static int passed;
    static void Check(bool condition, string name) { if (!condition) throw new Exception("FAIL: " + name); passed++; Console.WriteLine("PASS: " + name); }

    public static int Run()
    {
        Selection(); Monitors(); Crops(); Sizes(); Changes(); Ids(); Telemetry(); Controls(); Hotkeys();
        return passed;
    }

    static void Selection()
    {
        var desktop = new PinRect(-1920, 0, 4480, 1440);
        Check(PinContract.Selection(500, 400, 100, 100, desktop) == new PinRect(100, 100, 400, 300), "a drag from any corner gives the same rectangle");
        Check(PinContract.Selection(-2000, -50, -1800, 60, desktop) == new PinRect(-1920, 0, 120, 60), "a drag past the desktop's edge stops at it, left monitor included");
        Check(PinContract.Selection(10, 10, 10, 10, desktop).IsEmpty, "a click without a drag selects nothing");
    }

    static void Monitors()
    {
        // A 150% laptop panel left of a 100% 1440p monitor, the left one above the primary's top.
        var left = new PinMonitor(new PinRect(-1920, -200, 1920, 1080), 144);
        var main = new PinMonitor(new PinRect(0, 0, 2560, 1440), 96);
        var list = new List<PinMonitor> { left, main };
        Check(PinContract.VirtualScreen(list) == PinRect.FromEdges(-1920, -200, 2560, 1440), "the overlay covers every monitor in physical pixels");
        Check(PinContract.MonitorFor(new PinRect(-300, 100, 400, 200), list) == 0 && PinContract.MonitorFor(new PinRect(-100, 100, 400, 200), list) == 1,
              "a screen area belongs to the monitor holding most of it");
        Check(PinContract.MonitorFor(new PinRect(5000, 5000, 10, 10), list) == -1, "an area on no monitor has none");
        Check(PinContract.MonitorAt(-5, 50, list) == 0 && PinContract.MonitorAt(5, 50, list) == 1, "the cursor's monitor is found by its pixel");
        Check(PinContract.Scale(44, 144) == 66 && PinContract.Scale(44, 96) == 44 && PinContract.Scale(44, 192) == 88 && PinContract.Scale(10, 72) == 10,
              "toolbars are scaled by each monitor's own DPI, never below 100%");
        Check(PinContract.ToOverlay(-1920, -200, PinContract.VirtualScreen(list)) == (0, 0) && PinContract.ToOverlay(0, 0, PinContract.VirtualScreen(list)) == (1920, 200),
              "screen points map into the overlay from its top-left corner");
    }

    static void Crops()
    {
        // A window whose frame starts at (100, 50) with an 8 px invisible border and a 31 px title bar.
        var frame = new PinRect(100, 50, 1200, 800);
        int clientX = 108, clientY = 81;
        var selection = new PinRect(300, 200, 400, 300);
        var inClient = PinContract.ToClient(selection, clientX, clientY);
        Check(inClient == new PinRect(192, 119, 400, 300), "a window pin remembers its area relative to the client area");
        Check(PinContract.CropInWindowFrame(inClient, clientX, clientY, frame, 1200, 800) == new PinRect(200, 150, 400, 300),
              "the crop in a captured frame is the client offset plus the client's place in the frame");
        // The window moved to another monitor: the crop in its frame is unchanged.
        Check(PinContract.CropInWindowFrame(inClient, clientX + 2000, clientY + 300, frame.Offset(2000, 300), 1200, 800) == new PinRect(200, 150, 400, 300),
              "moving the window, even to another monitor, keeps the same part");
        // The window shrank: what is left of the area is kept, none of it means nothing.
        Check(PinContract.CropInWindowFrame(inClient, clientX, clientY, frame, 500, 400) == new PinRect(200, 150, 300, 250), "a smaller window keeps what is left of the area");
        Check(PinContract.CropInWindowFrame(inClient, clientX, clientY, frame, 150, 100).IsEmpty, "a window smaller than the offset leaves nothing to show");
        // Including the title bar is allowed: the area reaches above the client.
        Check(PinContract.CropInWindowFrame(PinContract.ToClient(new PinRect(110, 55, 50, 50), clientX, clientY), clientX, clientY, frame, 1200, 800) == new PinRect(10, 5, 50, 50),
              "an area over the title bar lands above the client in the frame");
        var monitor = new PinRect(-1920, -200, 1920, 1080);
        Check(PinContract.CropInMonitorFrame(new PinRect(-1000, 0, 300, 100), monitor, 1920, 1080) == new PinRect(920, 200, 300, 100), "a screen area becomes the same pixels of its monitor's frame");
        Check(PinContract.CropInMonitorFrame(new PinRect(-100, 0, 300, 100), monitor, 1920, 1080) == new PinRect(1820, 200, 100, 100), "a screen area spilling onto the next monitor is cut at the edge");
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

    static byte[] Image(int width, int height, Func<int, int, byte> shade)
    {
        var bgra = new byte[width * height * 4];
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) { int i = (y * width + x) * 4; byte v = shade(x, y); bgra[i] = bgra[i + 1] = bgra[i + 2] = v; bgra[i + 3] = 255; }
        return bgra;
    }

    static void Changes()
    {
        var a = PinFrameHash.Thumbnail(Image(320, 180, (x, y) => (byte)(x / 2)), 320, 180, 320 * 4);
        var same = PinFrameHash.Thumbnail(Image(320, 180, (x, y) => (byte)(x / 2)), 320, 180, 320 * 4);
        var moved = PinFrameHash.Thumbnail(Image(320, 180, (x, y) => x is > 100 and < 140 && y is > 60 and < 100 ? (byte)255 : (byte)(x / 2)), 320, 180, 320 * 4);
        Check(a.Length == PinFrameHash.Columns * PinFrameHash.Rows && !PinFrameHash.Changed(a, same), "an unchanged frame isn't sent again");
        Check(PinFrameHash.Changed(a, moved), "a new block of content counts as a change");
        Check(PinFrameHash.Changed(null, a), "the first frame always goes");
        var noisy = PinFrameHash.Thumbnail(Image(320, 180, (x, y) => (byte)(x / 2 + ((x + y) % 7 == 0 ? 1 : 0))), 320, 180, 320 * 4);
        Check(!PinFrameHash.Changed(a, noisy), "single-level noise doesn't count as a change");
        // A stride wider than the row (GPU readback padding) reads the same picture.
        int stride = 320 * 4 + 64; var padded = new byte[stride * 180]; var plain = Image(320, 180, (x, y) => (byte)(x / 2));
        for (int y = 0; y < 180; ++y) Buffer.BlockCopy(plain, y * 320 * 4, padded, y * stride, 320 * 4);
        Check(!PinFrameHash.Changed(a, PinFrameHash.Thumbnail(padded, 320, 180, stride)), "row padding doesn't change the thumbnail");
        Check(PinFrameHash.AllBlack(PinFrameHash.Thumbnail(Image(64, 64, (_, _) => 0), 64, 64, 256)) && !PinFrameHash.AllBlack(a), "an all-black frame, what a protected window gives, is recognised");
        Check(PinFrameHash.Thumbnail(Image(3, 2, (_, _) => 9), 3, 2, 12).All(c => c == 9), "an area smaller than the thumbnail still reads");

        var pacer = new PinPacer();
        Check(pacer.Due(a, 0), "a live pin sends its first frame at once");
        pacer.Sent(a, 0);
        Check(!pacer.Due(moved, 200), "no more than two frames a second, even when it changes");
        Check(pacer.Due(moved, 500) && !pacer.Due(same, 900), "a changed frame goes after half a second; an unchanged one never");
        pacer.Reset();
        Check(pacer.Due(a, 1), "a new connection sends the next frame whatever it shows");
    }

    static void Ids()
    {
        Check(PinContract.NextId(41, new HashSet<int>()) == 42 && PinContract.NextId(255, new HashSet<int>()) == 1, "ids count up from the last one and wrap within 1-255");
        Check(PinContract.NextId(41, new HashSet<int> { 42, 43 }) == 44, "ids in use are skipped");
        Check(PinContract.NextId(1, Enumerable.Range(1, 255).ToHashSet()) == 0, "no id when every one is taken");
        Check(PinContract.Name("  Discord ", "Discord", "Snapshot") == "Discord" && PinContract.Name("", "obs64", "Snapshot") == "obs64" && PinContract.Name(null, null, "Screen area") == "Screen area",
              "a pin is named by its window, then its app, then what it is");
        var longName = PinContract.Name(new string('ą', 40), null, "x");
        Check(Encoding.UTF8.GetByteCount(longName) <= PinContract.MaxNameBytes && longName.Length == 23, "names fit the display's 47 bytes without splitting a letter");
        Check(PinContract.Name("a\u0007b", null, "x") == "a b", "control characters never reach the display");
    }

    static void Telemetry()
    {
        var sample = new PcStats("pc.stats", 1, 2, "PC", 123, new(50, null, "CPU"), new(null, null, null, null, "GPU"), new(8, 16, 50), new(20, 40), 100);
        using (var none = JsonDocument.Parse(JsonSerializer.Serialize(sample, Protocol.Json)))
            Check(!none.RootElement.TryGetProperty("pins", out _), "telemetry has no pins object while the Pins app is off");
        var pins = new PinStats("Win+Shift+P", [new(41, "Harbor CI", false, PinContract.Wire(PinState.Ok)), new(42, "Team Chat", true, PinContract.Wire(PinState.Paused))]);
        using var json = JsonDocument.Parse(JsonSerializer.Serialize(sample with { Pins = pins, AutoOpen = new(true, true, true, true, true) }, Protocol.Json));
        var root = json.RootElement.GetProperty("pins");
        var items = root.GetProperty("items");
        Check(root.GetProperty("hotkey").GetString() == "Win+Shift+P" && items.GetArrayLength() == 2, "pins name the shortcut and list every pin");
        Check(items[0].GetProperty("id").GetInt32() == 41 && items[0].GetProperty("name").GetString() == "Harbor CI" && !items[0].TryGetProperty("live", out _) &&
              items[0].GetProperty("state").GetString() == "ok", "a snapshot is an id, a name and a state");
        Check(items[1].GetProperty("live").GetBoolean() && items[1].GetProperty("state").GetString() == "paused", "a live pin says so and says how it is");
        Check(json.RootElement.GetProperty("auto_open").GetProperty("pins").GetBoolean(), "auto_open carries the Pins choice");
        Check(new[] { PinState.Ok, PinState.Waiting, PinState.Paused, PinState.Closed, PinState.Blocked }.Select(PinContract.Wire).SequenceEqual(new[] { "ok", "waiting", "paused", "closed", "blocked" }),
              "every pin state has the display's name for it");
        Check(!new AutoOpenChoice(false, false, false, false, true).Any, "only Pins opening by themselves never asks older firmware to open every app");
        Check(new AutoOpenChoice(true, true, true).Pins && AutoOpenChoice.All(false).Pins, "a new pin opens the Pins app unless switched off");
        var restored = JsonSerializer.Deserialize<AutoOpenChoice>("{\"Music\":true,\"Codex\":false,\"Claude\":true,\"Printer\":false}");
        Check(restored is { Pins: true, Printer: false }, "settings saved before Pins keep their choices and open new pins");
    }

    static void Controls()
    {
        DeviceControl? Parse(string text) => Protocol.ParseControl(Encoding.UTF8.GetBytes(text));
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":5,\"action\":\"pin_view\",\"value\":42}") is { Action: "pin_view", Value: 42 }, "the display names the pin on its screen");
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":6,\"action\":\"pin_view\",\"value\":0}") is { Action: "pin_view", Value: 0 }, "0 means no pin is on screen");
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":7,\"action\":\"pin_remove\",\"value\":42}") is { Action: "pin_remove", Value: 42 }, "the display removes a pin by id");
        Check(Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_remove\",\"value\":0}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_view\",\"value\":256}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_view\"}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_view\",\"value\":-1}") is null &&
              Parse("{\"type\":\"buddy.control\",\"v\":1,\"id\":8,\"action\":\"pin_move\",\"value\":1}") is null,
              "pin ids are 1-255, a view may be 0, and nothing else is accepted");
    }

    static void Hotkeys()
    {
        Check(PinHotkey.Default.Text() == "Win+Shift+P" && PinHotkey.Default.IsValid, "the default shortcut is Win+Shift+P");
        Check(new PinHotkey(PinHotkey.Control | PinHotkey.Alt, 0x70).Text() == "Ctrl+Alt+F1", "shortcuts read the way Windows writes them");
        Check(!new PinHotkey(PinHotkey.Shift, 'P').IsValid && !new PinHotkey(0, 'P').IsValid, "Shift alone or no modifier would start a pin while typing");
        Check(new PinHotkey(0, 0).IsNone && new PinHotkey(0, 0).IsValid && new PinHotkey(0, 0).Text() == "", "no key turns the shortcut off");
        var saved = JsonSerializer.Deserialize<PinHotkey>(JsonSerializer.Serialize(new PinHotkey(PinHotkey.Win | PinHotkey.Alt, 'S')));
        Check(saved == new PinHotkey(PinHotkey.Win | PinHotkey.Alt, 'S'), "a chosen shortcut round-trips through the settings file");
    }
}
