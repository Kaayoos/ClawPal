using System.Runtime.InteropServices;

namespace ClawPal.Companion;

/* Screen Pin on the PC: the pins the user made and, for live ones, the captures that keep them
   fresh. Pictures live here as the JPEGs POST /pin carries; Connection sends each one the display
   hasn't had on this connection. A live pin captures only while the display shows it (pin_view),
   or until it has a first picture, and sends at most two frames a second, only when they change.
   Nothing survives a restart of the PC app; the display forgets its pins on restart too.

   Capture goes through Windows' own APIs only (see the rule at the top of ScreenCapture.cs). */
public sealed class ScreenPins : IDisposable
{
    internal sealed class Pin
    {
        public int Id;
        public string Name = "";
        public bool Live, FollowWindow;
        public PinState State;
        public PinWindow? Window;
        public PinRect Selection;      // screen pixels; for a window pin, as it was when pinned
        public PinRect ClientSelection; // window pins: relative to the window's client area
        public IntPtr Monitor;
        public PinRect MonitorBounds;
        public byte[]? Jpeg;
        public int Frame;
        public LiveCapture? Capture;
        public readonly PinPacer Pacer = new();
        public long RetryAt, IdleSince;
        public int BlackFrames;
    }

    private readonly object gate = new();
    private readonly List<Pin> pins = new();
    // Pins removed while their capture may be in use; the capture thread lets them go.
    private readonly List<Pin> retired = new();
    private int lastId = Random.Shared.Next(1, 256);
    private volatile int viewed;
    private readonly AutoResetEvent wake = new(false);
    private readonly CancellationTokenSource stop = new();
    private Thread? worker;
    // Raised (on any thread) when a pin was added, removed, changed state or has a new picture.
    public event Action? Changed;
    public Func<bool> Enabled { get; init; } = () => true;
    // The display's size, for how large a picture may go.
    public Func<(int Width, int Height)> DisplaySize { get; init; } = () => (800, 480);

    public int Count { get { lock (gate) return pins.Count; } }
    // The shortcut as the display should write it: empty while it is off or another app owns it,
    // so the display points at the tray menu instead of a shortcut that does nothing.
    public string Hotkey { get; set; } = "";
    public bool HotkeyTaken { get; set; }

    internal int Add(PinChoice choice)
    {
        if (!Enabled()) return 0;
        var (displayW, displayH) = DisplaySize();
        byte[] jpeg = PinEncoder.Encode(choice.Picture, displayW, displayH);
        var pin = new Pin
        {
            Live = choice.Live, FollowWindow = choice.FollowWindow, Window = choice.Window, Selection = choice.Selection,
            // A window's pin carries its title; a screen area says so.
            Name = choice.Live && !choice.FollowWindow ? PinContract.Name(null, null, L.Text("pin_screen_area")) :
                PinContract.Name(choice.Window?.Title, choice.Window?.Process, L.Text("pin_snapshot")),
            Jpeg = jpeg, Frame = 1, State = PinState.Ok,
        };
        if (pin.Live && pin.FollowWindow && pin.Window is not null && ScreenInfo.Geometry(pin.Window.Handle, out _, out int cx, out int cy))
            pin.ClientSelection = PinContract.ToClient(choice.Selection, cx, cy);
        if (pin.Live && !pin.FollowWindow)
        {
            var monitors = ScreenInfo.Monitors();
            int index = PinContract.MonitorFor(choice.Selection, monitors.Select(m => m.Monitor).ToList());
            if (index >= 0) { pin.Monitor = monitors[index].Handle; pin.MonitorBounds = monitors[index].Monitor.Bounds; }
        }
        lock (gate)
        {
            // Eight at most: the oldest makes room.
            if (pins.Count >= PinContract.MaxPins) { retired.Add(pins[0]); pins.RemoveAt(0); }
            pin.Id = lastId = PinContract.NextId(lastId, pins.Select(p => p.Id).ToHashSet());
            pins.Add(pin);
        }
        Log.Write($"Pin {pin.Id} added: {(pin.Live ? pin.FollowWindow ? "live window" : "live screen area" : "snapshot")}, {choice.Selection.Width}x{choice.Selection.Height}.");
        StartWorker();
        wake.Set();
        Changed?.Invoke();
        return pin.Id;
    }

    public bool Remove(int id)
    {
        Pin? removed;
        lock (gate)
        {
            removed = pins.FirstOrDefault(p => p.Id == id);
            if (removed is null) return false;
            pins.Remove(removed);
            retired.Add(removed);
            if (viewed == id) viewed = 0;
        }
        wake.Set();
        Log.Write($"Pin {id} removed.");
        Changed?.Invoke();
        return true;
    }

    public void Clear()
    {
        List<Pin> all;
        lock (gate) { all = pins.ToList(); retired.AddRange(all); pins.Clear(); viewed = 0; }
        wake.Set();
        if (all.Count > 0) Changed?.Invoke();
    }

    // The display says which pin it shows (0 for none); only that live pin keeps capturing.
    public void SetViewed(int id)
    {
        viewed = id;
        wake.Set();
    }

    // A pin action from the display: pin_view or pin_remove.
    public MusicControlResult Execute(DeviceControl command)
    {
        if (command.Action == "pin_view") { SetViewed(command.Value); return new(command.Id, true, ""); }
        if (command.Action == "pin_remove") { bool removed = Remove(command.Value); return new(command.Id, removed, removed ? "" : "unavailable"); }
        return new(command.Id, false, "unsupported");
    }

    public PinStats? Snapshot(string hotkey)
    {
        if (!Enabled()) return null;
        lock (gate)
            return new PinStats(MusicContract.LimitText(hotkey, PinContract.MaxHotkeyBytes),
                pins.Select(p => new PinItem(p.Id, p.Name, p.Live, PinContract.Wire(p.State))).ToList());
    }

    // The next picture the display hasn't had on this connection, newest state of each pin.
    public (int Id, int Frame, byte[] Jpeg)? NextUpload(IReadOnlyDictionary<int, int> sent)
    {
        lock (gate)
        {
            // The pin on screen first, so what someone is looking at updates soonest.
            foreach (var pin in pins.OrderByDescending(p => p.Id == viewed))
                if (pin.Jpeg is { } jpeg && (!sent.TryGetValue(pin.Id, out int frame) || frame != pin.Frame)) return (pin.Id, pin.Frame, jpeg);
        }
        return null;
    }

    private void StartWorker()
    {
        lock (gate)
        {
            if (worker is { IsAlive: true }) return;
            worker = new Thread(Run) { IsBackground = true, Name = "ClawPal screen pins" };
            worker.Start();
        }
    }

    // One thread, per-monitor DPI aware for its whole life, so geometry is always in physical pixels.
    private void Run()
    {
        using var dpi = DpiScope.PerMonitor();
        while (!stop.IsCancellationRequested)
        {
            List<Pin> live, gone;
            lock (gate) { live = pins.Where(p => p.Live).ToList(); gone = retired.ToList(); retired.Clear(); }
            foreach (var pin in gone) DisposeCapture(pin);
            foreach (var pin in live)
            {
                try { Step(pin); }
                catch (Exception error) when (error is COMException or InvalidOperationException or ArgumentException or UnauthorizedAccessException or ExternalException)
                {
                    Log.Write($"Pin {pin.Id} capture failed: {error.GetType().Name} 0x{error.HResult:X8}");
                    DisposeCapture(pin);
                    pin.RetryAt = Environment.TickCount64 + 3000;
                }
            }
            lock (gate) { if (!pins.Any(p => p.Live) && retired.Count == 0) { worker = null; return; } }
            // Twice a second is the most a live pin sends; checking a little faster keeps it on time.
            wake.WaitOne(TimeSpan.FromMilliseconds(250));
        }
    }

    private void Step(Pin pin)
    {
        lock (gate) if (!pins.Contains(pin)) return;
        long now = Environment.TickCount64;
        if (pin.FollowWindow) WindowState(pin, now);
        if (pin.State is PinState.Closed or PinState.Paused) { DisposeCapture(pin); return; }
        // Only the pin on the display's screen keeps capturing; the others keep their last picture.
        bool wanted = viewed == pin.Id;
        if (!wanted)
        {
            if (pin.Capture is not null && pin.IdleSince == 0) pin.IdleSince = now;
            if (pin.Capture is not null && now - pin.IdleSince > 15000) DisposeCapture(pin);
            return;
        }
        pin.IdleSince = 0;
        if (now < pin.RetryAt) return;
        if (pin.Capture is null)
        {
            if (!LiveCapture.Supported) { SetState(pin, PinState.Blocked); return; }
            pin.Capture = pin.FollowWindow ? LiveCapture.ForWindow(pin.Window!.Handle) : LiveCapture.ForMonitor(pin.Monitor);
            pin.Pacer.Reset();
        }
        if (pin.Capture.Closed) { DisposeCapture(pin); if (pin.FollowWindow) SetState(pin, PinState.Closed); else pin.RetryAt = now + 2000; return; }
        var pixels = pin.Capture.Grab((w, h) => Crop(pin, w, h), out var area);
        if (pixels is null || area.IsEmpty || pixels.Length == 0) return;
        var thumbnail = PinFrameHash.Thumbnail(pixels, area.Width, area.Height, area.Width * 4);
        // A window that blocks capture comes through black; say so and never work around it.
        if (pin.FollowWindow && PinFrameHash.AllBlack(thumbnail) && area.Width >= 32 && area.Height >= 32)
        {
            if (++pin.BlackFrames >= 3) SetState(pin, PinState.Blocked);
            return;
        }
        pin.BlackFrames = 0;
        if (pin.State == PinState.Blocked) SetState(pin, PinState.Ok);
        if (!pin.Pacer.Due(thumbnail, now)) return;
        var (displayW, displayH) = DisplaySize();
        using var bitmap = PinEncoder.FromBgra(pixels, area.Width, area.Height);
        byte[] jpeg = PinEncoder.Encode(bitmap, displayW, displayH);
        pin.Pacer.Sent(thumbnail, now);
        lock (gate) { pin.Jpeg = jpeg; ++pin.Frame; }
        Changed?.Invoke();
    }

    private static PinRect Crop(Pin pin, int frameWidth, int frameHeight)
    {
        if (!pin.FollowWindow) return PinContract.CropInMonitorFrame(pin.Selection, pin.MonitorBounds, frameWidth, frameHeight);
        return ScreenInfo.Geometry(pin.Window!.Handle, out var frame, out int cx, out int cy)
            ? PinContract.CropInWindowFrame(pin.ClientSelection, cx, cy, frame, frameWidth, frameHeight) : default;
    }

    // Minimized windows pause; closed ones wait to be found again; protected ones are reported.
    private void WindowState(Pin pin, long now)
    {
        var window = pin.Window!;
        if (!CaptureNative.IsWindow(window.Handle))
        {
            if (pin.State != PinState.Closed) { SetState(pin, PinState.Closed); DisposeCapture(pin); pin.RetryAt = now + 2000; }
            if (now < pin.RetryAt) return;
            pin.RetryAt = now + 2000;
            var again = ScreenInfo.Describe(ScreenInfo.FindAgain(window));
            if (again is null) return;
            Log.Write($"Pin {pin.Id} found its window again.");
            lock (gate) { pin.Window = again; pin.RetryAt = 0; }
            SetState(pin, PinState.Ok);
            return;
        }
        if (ScreenInfo.BlocksCapture(window.Handle)) { SetState(pin, PinState.Blocked); DisposeCapture(pin); return; }
        if (CaptureNative.IsIconic(window.Handle)) { SetState(pin, PinState.Paused); return; }
        if (pin.State is PinState.Paused or PinState.Closed || (pin.State == PinState.Blocked && pin.BlackFrames == 0)) SetState(pin, PinState.Ok);
    }

    private void SetState(Pin pin, PinState state)
    {
        if (pin.State == state) return;
        lock (gate) pin.State = state;
        Log.Write($"Pin {pin.Id} is now {PinContract.Wire(state)}.");
        Changed?.Invoke();
    }

    private static void DisposeCapture(Pin pin)
    {
        var capture = Interlocked.Exchange(ref pin.Capture, null);
        pin.IdleSince = 0;
        try { capture?.Dispose(); } catch (COMException) { }
    }

    public void Dispose()
    {
        Clear();
        stop.Cancel(); wake.Set();
        // The capture thread lets its captures go as it stops; a thread that already left leaves none.
        if (worker is { } thread && thread != Thread.CurrentThread) thread.Join(2000);
        lock (gate) { foreach (var pin in retired) DisposeCapture(pin); retired.Clear(); }
    }
}

/* ClawPal.Companion.exe --pin-capture-test "<part of a window title>" --out DIR: captures that window
   once through Windows.Graphics.Capture, as a live window pin would, and writes what it got. For
   checking capture on a real PC; it touches nothing but the window's captured frame. */
internal static class PinDiagnostics
{
    public static int CaptureWindow(string title, string directory)
    {
        Directory.CreateDirectory(directory);
        var report = new System.Text.StringBuilder();
        void Say(string line) { report.AppendLine(line); File.WriteAllText(Path.Combine(directory, "pin-capture.txt"), report.ToString()); }
        using var dpi = DpiScope.PerMonitor();
        IntPtr found = IntPtr.Zero;
        CaptureNative.EnumWindows((hwnd, _) =>
        {
            if (!ScreenInfo.Pickable(hwnd) && !CaptureNative.IsIconic(hwnd)) return true;
            var window = ScreenInfo.Describe(hwnd);
            if (window is null || !window.Title.Contains(title, StringComparison.OrdinalIgnoreCase)) return true;
            found = hwnd; return false;
        }, IntPtr.Zero);
        var described = ScreenInfo.Describe(found);
        if (described is null) { Say("No window title contains: " + title); return 2; }
        Say($"Window: \"{described.Title}\" class {described.ClassName} process {described.Process}");
        Say($"Supported: {LiveCapture.Supported}, blocks capture: {ScreenInfo.BlocksCapture(found)}, minimized: {CaptureNative.IsIconic(found)}");
        if (ScreenInfo.Geometry(found, out var frame, out int cx, out int cy)) Say($"Frame {frame}, client origin ({cx}, {cy})");
        using var capture = LiveCapture.ForWindow(found);
        for (int attempt = 0; attempt < 50; ++attempt)
        {
            var pixels = capture.Grab((w, h) => new PinRect(0, 0, w, h), out var area);
            if (pixels is { Length: > 0 })
            {
                var cells = PinFrameHash.Thumbnail(pixels, area.Width, area.Height, area.Width * 4);
                using var bitmap = PinEncoder.FromBgra(pixels, area.Width, area.Height);
                bitmap.Save(Path.Combine(directory, "pin-capture.png"), System.Drawing.Imaging.ImageFormat.Png);
                var jpeg = PinEncoder.Encode(bitmap, 800, 480);
                File.WriteAllBytes(Path.Combine(directory, "pin-capture.jpg"), jpeg);
                Say($"Captured {capture.FrameWidth}x{capture.FrameHeight}, JPEG {jpeg.Length} bytes, all black: {PinFrameHash.AllBlack(cells)}");
                return 0;
            }
            Thread.Sleep(100);
        }
        Say("No frame arrived in five seconds.");
        return 3;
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
