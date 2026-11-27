using System.Text.Json.Serialization;

namespace ClawPal.Companion;

/* Screen Pin's wire shape and its arithmetic, kept free of Windows APIs so the protocol tests can
   run it anywhere. Capture itself lives in ScreenCapture.cs.

   Every rectangle here is in physical pixels: the selection overlay and the capture code run
   per-monitor DPI aware, so a pixel means a screen pixel on every monitor, whatever its scale. */

// The Pins app in telemetry: what the user pinned, in their order, and the shortcut that makes a
// new pin, as the display should write it. The pictures go separately over POST /pin.
public sealed record PinStats(
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] string Hotkey,
    IReadOnlyList<PinItem> Items);
// State is one of PinContract's wire names. Live is left out for snapshots.
public sealed record PinItem(int Id, string Name,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool Live,
    string State);

public enum PinState { Ok, Waiting, Paused, Closed, Blocked }

// A rectangle in physical screen pixels (or in a captured frame's pixels).
public readonly record struct PinRect(int X, int Y, int Width, int Height)
{
    public int Right => X + Width;
    public int Bottom => Y + Height;
    public bool IsEmpty => Width <= 0 || Height <= 0;
    public static PinRect FromEdges(int left, int top, int right, int bottom) => new(left, top, right - left, bottom - top);
    public PinRect Intersect(PinRect other)
    {
        int left = Math.Max(X, other.X), top = Math.Max(Y, other.Y), right = Math.Min(Right, other.Right), bottom = Math.Min(Bottom, other.Bottom);
        return right > left && bottom > top ? FromEdges(left, top, right, bottom) : default;
    }
    public PinRect Offset(int dx, int dy) => this with { X = X + dx, Y = Y + dy };
    public bool Contains(int x, int y) => x >= X && x < Right && y >= Y && y < Bottom;
    public long Area => IsEmpty ? 0 : (long)Width * Height;
}

// A monitor as Windows reports it to a per-monitor-aware process: its bounds in physical pixels and its DPI.
public readonly record struct PinMonitor(PinRect Bounds, int Dpi);

public static class PinContract
{
    public const int MaxPins = 8, MaxNameBytes = 47, MaxHotkeyBytes = 31, MinSelection = 8;
    // The display keeps one decoded picture of at most this many pixels (BUDDY_PIN_MAX_PIXELS) and
    // stores each pin as at most this much JPEG (BUDDY_PIN_BODY_MAX).
    public const int MaxPixels = 655360, MaxJpegBytes = 196608;
    // A live pin sends at most two pictures a second, and only when what it shows has changed.
    public const int MinFrameIntervalMs = 500;

    public static string Wire(PinState state) => state switch
    {
        PinState.Waiting => "waiting", PinState.Paused => "paused", PinState.Closed => "closed", PinState.Blocked => "blocked", _ => "ok",
    };

    // The rectangle the user dragged, from any two corners, kept inside the desktop.
    public static PinRect Selection(int x1, int y1, int x2, int y2, PinRect desktop) =>
        PinRect.FromEdges(Math.Min(x1, x2), Math.Min(y1, y2), Math.Max(x1, x2), Math.Max(y1, y2)).Intersect(desktop);

    // The bounding box of every monitor: what the overlay covers.
    public static PinRect VirtualScreen(IEnumerable<PinMonitor> monitors)
    {
        var list = monitors.ToList();
        if (list.Count == 0) return default;
        return PinRect.FromEdges(list.Min(m => m.Bounds.X), list.Min(m => m.Bounds.Y), list.Max(m => m.Bounds.Right), list.Max(m => m.Bounds.Bottom));
    }

    // The monitor holding most of a rectangle; a screen-area pin captures that monitor.
    public static int MonitorFor(PinRect area, IReadOnlyList<PinMonitor> monitors)
    {
        int best = -1; long most = 0;
        for (int i = 0; i < monitors.Count; ++i)
        {
            long overlap = monitors[i].Bounds.Intersect(area).Area;
            if (overlap > most) { most = overlap; best = i; }
        }
        return best;
    }

    // The monitor under a point (the cursor), for sizing the overlay's text on that screen.
    public static int MonitorAt(int x, int y, IReadOnlyList<PinMonitor> monitors)
    {
        for (int i = 0; i < monitors.Count; ++i) if (monitors[i].Bounds.Contains(x, y)) return i;
        return monitors.Count > 0 ? 0 : -1;
    }

    // Logical (96 DPI) sizes on a monitor of the given DPI, so toolbars look the same size on each screen.
    public static int Scale(int logical, int dpi) => (int)Math.Round(logical * Math.Max(dpi, 96) / 96.0);

    // A screen point in an overlay that starts at the virtual screen's corner.
    public static (int X, int Y) ToOverlay(int screenX, int screenY, PinRect virtualScreen) => (screenX - virtualScreen.X, screenY - virtualScreen.Y);

    // Window mode keeps the selection relative to the window's client area, so it follows the
    // window when it moves. Returned in client pixels; it may reach outside the client (title bar).
    public static PinRect ToClient(PinRect selection, int clientScreenX, int clientScreenY) => selection.Offset(-clientScreenX, -clientScreenY);

    // Where that selection lies in a captured window frame now. Windows.Graphics.Capture frames
    // show the window's extended frame bounds, so the client origin sits inside the frame at
    // (client - frame). Clamped to the frame; empty when none of it is left (a shrunken window).
    public static PinRect CropInWindowFrame(PinRect clientSelection, int clientScreenX, int clientScreenY, PinRect frameBounds, int frameWidth, int frameHeight)
    {
        var inFrame = clientSelection.Offset(clientScreenX - frameBounds.X, clientScreenY - frameBounds.Y);
        return inFrame.Intersect(new PinRect(0, 0, frameWidth, frameHeight));
    }

    // Where a screen area lies in a captured monitor frame.
    public static PinRect CropInMonitorFrame(PinRect selection, PinRect monitor, int frameWidth, int frameHeight) =>
        selection.Offset(-monitor.X, -monitor.Y).Intersect(new PinRect(0, 0, frameWidth, frameHeight));

    // The size a picture goes to the display at: never larger than the selection itself (1:1 stays
    // true to the screen), at most twice the display each way and at most MaxPixels, keeping its shape.
    public static (int Width, int Height) SendSize(int width, int height, int displayWidth, int displayHeight)
    {
        if (width <= 0 || height <= 0) return (0, 0);
        double scale = Math.Min(1.0, Math.Min(2.0 * displayWidth / width, 2.0 * displayHeight / height));
        scale = Math.Min(scale, Math.Sqrt((double)MaxPixels / ((double)width * height)));
        int w = Math.Max(1, (int)Math.Floor(width * scale)), h = Math.Max(1, (int)Math.Floor(height * scale));
        while ((long)w * h > MaxPixels) { if (w >= h) --w; else --h; }
        return (Math.Min(w, 2 * displayWidth), Math.Min(h, 2 * displayHeight));
    }

    // A pin's name as the display shows it: the window's title, or its app's name, never empty.
    public static string Name(string? title, string? app, string fallback)
    {
        string name = MusicContract.LimitText(title, MaxNameBytes);
        if (name.Length == 0) name = MusicContract.LimitText(app, MaxNameBytes);
        return name.Length > 0 ? name : MusicContract.LimitText(fallback, MaxNameBytes);
    }

    // The next free id after the last one given, wrapping within 1..255. The PC starts from a random
    // id, so a restarted PC app is unlikely to reuse an id the display still remembers.
    public static int NextId(int last, IReadOnlyCollection<int> used)
    {
        for (int step = 1; step <= 255; ++step)
        {
            int id = (last + step - 1) % 255 + 1;
            if (!used.Contains(id)) return id;
        }
        return 0;
    }

    public static bool ValidView(int value) => value is >= 0 and <= 255;
    public static bool ValidRemove(int value) => value is >= 1 and <= 255;
}

// A small greyscale thumbnail of every frame, so a live pin sends only when the picture changed.
// Tiny changes (a blinking caret's few pixels, video noise) can still count: the threshold is low,
// because a missed change is worse than an extra frame at two frames a second.
public static class PinFrameHash
{
    public const int Columns = 32, Rows = 18;

    // A thumbnail of a BGRA image (stride in bytes), each cell the average luma of its block.
    public static byte[] Thumbnail(ReadOnlySpan<byte> bgra, int width, int height, int stride)
    {
        var cells = new byte[Columns * Rows];
        if (width <= 0 || height <= 0) return cells;
        for (int row = 0; row < Rows; ++row)
        {
            int y0 = row * height / Rows, y1 = Math.Max(y0 + 1, (row + 1) * height / Rows);
            for (int column = 0; column < Columns; ++column)
            {
                int x0 = column * width / Columns, x1 = Math.Max(x0 + 1, (column + 1) * width / Columns);
                long sum = 0; int count = 0;
                // Every other pixel each way is plenty for a change check and keeps it quick.
                for (int y = y0; y < y1 && y < height; y += 2)
                    for (int x = x0; x < x1 && x < width; x += 2)
                    {
                        int i = y * stride + x * 4;
                        sum += (bgra[i] * 29 + bgra[i + 1] * 150 + bgra[i + 2] * 77) >> 8;
                        ++count;
                    }
                cells[row * Columns + column] = (byte)(count > 0 ? sum / count : 0);
            }
        }
        return cells;
    }

    public static bool Changed(byte[]? previous, byte[] next, int threshold = 2)
    {
        if (previous is null || previous.Length != next.Length) return true;
        for (int i = 0; i < next.Length; ++i) if (Math.Abs(previous[i] - next[i]) >= threshold) return true;
        return false;
    }

    // Every cell exactly black: what Windows hands over for a window that blocks capture.
    public static bool AllBlack(byte[] cells) => cells.All(c => c == 0);
}

// When a live pin may send its next picture: only if it changed, and no sooner than the interval.
public sealed class PinPacer(int intervalMs = PinContract.MinFrameIntervalMs)
{
    private byte[]? sent;
    private long sentAt = long.MinValue / 2;
    public bool Due(byte[] thumbnail, long nowMs) => nowMs - sentAt >= intervalMs && PinFrameHash.Changed(sent, thumbnail);
    public void Sent(byte[] thumbnail, long nowMs) { sent = thumbnail; sentAt = nowMs; }
    // A new connection holds nothing, so the next frame goes out whatever it shows.
    public void Reset() { sent = null; sentAt = long.MinValue / 2; }
}

// The shortcut that starts a pin, as RegisterHotKey wants it and as people read it.
public readonly record struct PinHotkey(int Modifiers, int Key)
{
    public const int Alt = 1, Control = 2, Shift = 4, Win = 8, NoRepeat = 0x4000;
    // Win+Alt+P: Win+Shift+P and Win+Ctrl+P are often taken already, Ctrl+Alt doubles as AltGr on many
    // keyboards, and Xbox Game Bar's Win+Alt shortcuts leave P free.
    public static readonly PinHotkey Default = new(Win | Alt, 'P');
    [JsonIgnore] public bool IsNone => Key == 0;
    // A shortcut needs a modifier other than Shift alone, so ordinary typing never starts a pin.
    [JsonIgnore] public bool IsValid => IsNone || ((Modifiers & (Alt | Control | Win)) != 0 && Key is >= 0x08 and <= 0xFE && (Modifiers & ~(Alt | Control | Shift | Win)) == 0);
    public string Text(Func<int, string>? keyName = null)
    {
        if (IsNone) return "";
        var parts = new List<string>();
        if ((Modifiers & Control) != 0) parts.Add("Ctrl");
        if ((Modifiers & Alt) != 0) parts.Add("Alt");
        if ((Modifiers & Shift) != 0) parts.Add("Shift");
        if ((Modifiers & Win) != 0) parts.Insert(0, "Win");
        parts.Add(keyName?.Invoke(Key) ?? KeyName(Key));
        return string.Join("+", parts);
    }
    public static string KeyName(int key) => key switch
    {
        >= 'A' and <= 'Z' or >= '0' and <= '9' => ((char)key).ToString(),
        >= 0x70 and <= 0x87 => "F" + (key - 0x6F),
        0x20 => "Space", 0x2C => "PrtScn", 0x13 => "Pause", 0x91 => "ScrLk", 0x2D => "Ins", 0x2E => "Del", 0x24 => "Home", 0x23 => "End",
        0x21 => "PgUp", 0x22 => "PgDn", 0x25 => "Left", 0x26 => "Up", 0x27 => "Right", 0x28 => "Down",
        >= 0x60 and <= 0x69 => "Num" + (key - 0x60),
        0xBA => ";", 0xBB => "=", 0xBC => ",", 0xBD => "-", 0xBE => ".", 0xBF => "/", 0xC0 => "`", 0xDB => "[", 0xDC => "\\", 0xDD => "]", 0xDE => "'",
        _ => "0x" + key.ToString("X2"),
    };
}
