namespace ClawPal.Companion;

/* Screen Pin on the PC: the pins the user made, each kept as the JPEG POST /pin carries.
   Connection sends every picture the display hasn't had on this connection. Nothing survives a
   restart of the PC app; the display forgets its pins on restart too. */
public sealed class ScreenPins
{
    private sealed record Pin(int Id, string Name, byte[] Jpeg);

    private readonly object gate = new();
    private readonly List<Pin> pins = new();
    private int lastId = Random.Shared.Next(1, 256);
    // Raised (on any thread) when a pin was added or removed, so the display hears at once.
    public event Action? Changed;
    public Func<bool> Enabled { get; init; } = () => true;
    // The display's size, for how large a picture may go.
    public Func<(int Width, int Height)> DisplaySize { get; init; } = () => (800, 480);
    // The shortcut as the display should write it: empty while it is off or another app owns it,
    // so the display points at the tray menu instead of a shortcut that does nothing.
    public string Hotkey { get; set; } = "";
    public bool HotkeyTaken { get; set; }

    public int Count { get { lock (gate) return pins.Count; } }

    // A new pin from the overlay; its picture is encoded here, once.
    internal int Add(Bitmap picture, PinWindow? window)
    {
        if (!Enabled()) return 0;
        var (displayW, displayH) = DisplaySize();
        byte[] jpeg = PinEncoder.Encode(picture, displayW, displayH);
        string name = PinContract.Name(window?.Title, window?.Process, L.Text("pin_desktop"));
        int id;
        lock (gate)
        {
            // Eight at most: the oldest makes room.
            if (pins.Count >= PinContract.MaxPins) pins.RemoveAt(0);
            id = lastId = PinContract.NextId(lastId, pins.Select(p => p.Id).ToHashSet());
            pins.Add(new Pin(id, name, jpeg));
        }
        Log.Write($"Pin {id} added: {picture.Width}x{picture.Height}, {jpeg.Length} bytes.");
        Changed?.Invoke();
        return id;
    }

    public bool Remove(int id)
    {
        lock (gate) if (pins.RemoveAll(p => p.Id == id) == 0) return false;
        Log.Write($"Pin {id} removed.");
        Changed?.Invoke();
        return true;
    }

    public void Clear()
    {
        int count;
        lock (gate) { count = pins.Count; pins.Clear(); }
        if (count == 0) return;
        Log.Write($"All {count} pins removed.");
        Changed?.Invoke();
    }

    // A pin action from the display: pin_remove names one, pin_clear removes them all.
    public MusicControlResult Execute(DeviceControl command)
    {
        if (command.Action == "pin_remove") { bool removed = Remove(command.Value); return new(command.Id, removed, removed ? "" : "unavailable"); }
        if (command.Action == "pin_clear") { Clear(); return new(command.Id, true, ""); }
        return new(command.Id, false, "unsupported");
    }

    public PinStats? Snapshot()
    {
        if (!Enabled()) return null;
        lock (gate)
            return new PinStats(MusicContract.LimitText(Hotkey, PinContract.MaxHotkeyBytes), pins.Select(p => new PinItem(p.Id, p.Name)).ToList());
    }

    // The next picture the display hasn't had on this connection, newest pin first so a pin the
    // user has just made shows at once.
    public (int Id, byte[] Jpeg)? NextUpload(IReadOnlySet<int> sent)
    {
        lock (gate)
            for (int i = pins.Count - 1; i >= 0; --i)
                if (!sent.Contains(pins[i].Id)) return (pins[i].Id, pins[i].Jpeg);
        return null;
    }
}

/* ClawPal.Companion.exe --display-snapshot FILE.png: what the paired display shows now, from its
   signed GET /snapshot (raw RGB565). For checking a pin on the real display. */
internal static class DisplaySnapshot
{
    public static int Save(string path)
    {
        var config = Configuration.Load(recover: false);
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        var endpoint = Connection.DiscoverAsync(config, timeout.Token).GetAwaiter().GetResult();
        if (endpoint is null) return 2;
        using var http = DeviceAuth.For(endpoint, config.Token).CreateClient(TimeSpan.FromSeconds(15));
        using var response = http.GetAsync($"http://{endpoint.Address}:{Protocol.MonitorPort}/snapshot", timeout.Token).GetAwaiter().GetResult();
        if (!response.IsSuccessStatusCode) return 3;
        int width = int.Parse(response.Headers.GetValues("X-Width").First()), height = int.Parse(response.Headers.GetValues("X-Height").First());
        var data = response.Content.ReadAsByteArrayAsync(timeout.Token).GetAwaiter().GetResult();
        using var bitmap = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                int i = (y * width + x) * 2; if (i + 1 >= data.Length) break;
                int c = data[i] | data[i + 1] << 8;
                bitmap.SetPixel(x, y, Color.FromArgb((c >> 11 & 31) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31));
            }
        bitmap.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        return 0;
    }
}
