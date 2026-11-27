using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Runtime.InteropServices;

namespace ClawPal.Companion;

// What the user pinned: the area, the window it was taken from (for its name) and its picture.
internal sealed record PinChoice(PinRect Selection, PinWindow? Window, Bitmap Picture);

/* The selection overlay: ClawPal's own borderless, topmost window over every monitor, showing the
   desktop as it was when the shortcut was pressed, dimmed, with the dragged area left clear.
   Letting go pins at once, like Windows' own Win+Shift+S; a click, Esc or a right-click cancels.

   It runs per-monitor DPI aware (created inside a DpiScope), so the mouse, the frozen desktop and
   every rectangle are physical pixels on every monitor; the hint and the size readout are sized
   from the DPI of the monitor they sit on, so they look the same size on a 100% and a 200% screen. */
internal sealed class PinOverlay : Form
{
    private readonly Bitmap desktop;
    private readonly PinRect virtualScreen;
    private readonly IReadOnlyList<PinMonitor> monitors;
    private readonly Bitmap crab;
    private Point anchor, cursor;
    private bool dragging;
    private PinRect selection;
    public event Action<PinChoice>? Chosen;

    // The dim over everything but the selection: the desktop stays legible, the choice stands out.
    private static readonly Color Dim = Color.FromArgb(140, 8, 7, 6);

    private PinOverlay(Bitmap desktop, PinRect virtualScreen, IReadOnlyList<PinMonitor> monitors)
    {
        this.desktop = desktop; this.virtualScreen = virtualScreen; this.monitors = monitors;
        crab = Crab();
        FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; TopMost = true; StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None; KeyPreview = true; DoubleBuffered = true; Cursor = Cursors.Cross;
        BackColor = Color.Black; Text = L.Text("pin_to_display");
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint, true);
    }

    internal static Bitmap Crab()
    {
        using var stream = typeof(PinOverlay).Assembly.GetManifestResourceStream("ClawPal.Companion.CrabMark")!;
        return new Bitmap(stream);
    }

    /* Freezes the desktop, then covers it. Returns null when the desktop can't be read (a secure
       desktop such as the lock screen or a UAC prompt). */
    public static PinOverlay? Open()
    {
        var monitors = ScreenInfo.Monitors();
        var screen = PinContract.VirtualScreen(monitors);
        var desktop = ScreenInfo.Desktop(screen);
        if (desktop is null) return null;
        using var dpi = DpiScope.PerMonitor();
        var overlay = new PinOverlay(desktop, screen, monitors);
        overlay.CreateHandle();
        // Physical pixels, set after the handle exists so WinForms can't rescale them.
        SetWindowPos(overlay.Handle, new IntPtr(-1), screen.X, screen.Y, screen.Width, screen.Height, 0x0040 /* SWP_SHOWWINDOW */);
        // ClawPal's own overlay stays out of every capture.
        SetWindowDisplayAffinity(overlay.Handle, 0x11);
        overlay.Show();
        overlay.Activate();
        return overlay;
    }

    protected override CreateParams CreateParams
    {
        get { var p = base.CreateParams; p.ExStyle |= 0x80 /* WS_EX_TOOLWINDOW */ | 0x8 /* WS_EX_TOPMOST */; return p; }
    }

    protected override void WndProc(ref Message m)
    {
        // Windows suggests a new size when the overlay meets a monitor of another scale; it already
        // spans them all in physical pixels, so the suggestion is ignored.
        if (m.Msg == 0x02E0 /* WM_DPICHANGED */) { m.Result = IntPtr.Zero; return; }
        base.WndProc(ref m);
    }

    protected override void OnDeactivate(EventArgs e) { base.OnDeactivate(e); if (!IsDisposed && Visible) Cancel(); }

    private PinMonitor MonitorAt(int x, int y) => monitors.Count == 0 ? new(virtualScreen, 96) : monitors[Math.Max(0, PinContract.MonitorAt(x, y, monitors))];
    private Rectangle Client(PinRect r) => new(r.X - virtualScreen.X, r.Y - virtualScreen.Y, r.Width, r.Height);
    private (int X, int Y) Screen(Point p) => (p.X + virtualScreen.X, p.Y + virtualScreen.Y);

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button == MouseButtons.Right) { Cancel(); return; }
        if (e.Button != MouseButtons.Left) return;
        dragging = true; anchor = cursor = e.Location; selection = default;
        Invalidate();
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        var previous = cursor; cursor = e.Location;
        if (dragging)
        {
            var (ax, ay) = Screen(anchor); var (cx, cy) = Screen(cursor);
            selection = PinContract.Selection(ax, ay, cx, cy, virtualScreen);
            Invalidate();
        }
        // The hint follows the cursor from monitor to monitor.
        else if (MonitorAt(Screen(previous).X, Screen(previous).Y) != MonitorAt(Screen(cursor).X, Screen(cursor).Y)) Invalidate();
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        base.OnMouseUp(e);
        if (e.Button != MouseButtons.Left || !dragging) return;
        dragging = false;
        // A click without a real drag cancels, like Windows' own snipping.
        if (!PinContract.Pinnable(selection)) { Cancel(); return; }
        // The window under the middle of the selection names the pin.
        var window = ScreenInfo.Describe(ScreenInfo.WindowAt(selection.X + selection.Width / 2, selection.Y + selection.Height / 2, new[] { Handle }));
        var picture = desktop.Clone(Client(selection), PixelFormat.Format32bppRgb);
        var choice = new PinChoice(selection, window, picture);
        Hide();
        Chosen?.Invoke(choice);
        Close();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.KeyCode == Keys.Escape) Cancel();
    }

    private void Cancel() { if (IsDisposed) return; Hide(); Close(); }

    protected override void OnFormClosed(FormClosedEventArgs e) { base.OnFormClosed(e); desktop.Dispose(); crab.Dispose(); }

    // ---------- Drawing ----------

    private static Font Pixels(float size, bool semibold = false) => new(semibold ? "Segoe UI Semibold" : "Segoe UI", size, FontStyle.Regular, GraphicsUnit.Pixel);

    protected override void OnPaintBackground(PaintEventArgs e) { }

    protected override void OnPaint(PaintEventArgs e) => Render(e.Graphics, ClientSize);

    private void Render(Graphics g, Size client)
    {
        g.CompositingQuality = CompositingQuality.HighSpeed; g.InterpolationMode = InterpolationMode.NearestNeighbor;
        g.DrawImageUnscaled(desktop, 0, 0);
        var clear = selection.IsEmpty ? Rectangle.Empty : Client(selection);
        using (var dim = new SolidBrush(Dim))
        using (var region = new Region(new Rectangle(0, 0, client.Width, client.Height)))
        {
            if (!clear.IsEmpty) region.Exclude(clear);
            g.FillRegion(dim, region);
        }
        g.SmoothingMode = SmoothingMode.AntiAlias; g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;
        if (!clear.IsEmpty) { DrawSelection(g, clear); DrawSize(g, clear); }
        else DrawHint(g);
    }

    // A crisp two-pixel orange edge and square corner handles, drawn in whole pixels like the crab.
    private void DrawSelection(Graphics g, Rectangle r)
    {
        int dpi = MonitorAt(selection.X, selection.Y).Dpi, edge = PinContract.Scale(2, dpi), handle = PinContract.Scale(8, dpi);
        var mode = g.SmoothingMode; g.SmoothingMode = SmoothingMode.None;
        using var accent = new SolidBrush(ClawTheme.Accent);
        g.FillRectangle(accent, r.X - edge, r.Y - edge, r.Width + 2 * edge, edge);
        g.FillRectangle(accent, r.X - edge, r.Bottom, r.Width + 2 * edge, edge);
        g.FillRectangle(accent, r.X - edge, r.Y, edge, r.Height);
        g.FillRectangle(accent, r.Right, r.Y, edge, r.Height);
        using var ink = new SolidBrush(ClawTheme.Ink);
        foreach (var (x, y) in new[] { (r.X, r.Y), (r.Right, r.Y), (r.X, r.Bottom), (r.Right, r.Bottom) })
        {
            g.FillRectangle(accent, x - handle / 2 - edge / 2, y - handle / 2 - edge / 2, handle + edge, handle + edge);
            g.FillRectangle(ink, x - handle / 2 + edge / 2, y - handle / 2 + edge / 2, handle - edge, handle - edge);
        }
        g.SmoothingMode = mode;
    }

    // A soft shadow under a floating surface: offset down, spread in a few faint steps.
    private static void Shadow(Graphics g, Rectangle r, float radius, int dpi)
    {
        int offset = PinContract.Scale(4, dpi);
        for (int i = 4; i >= 1; --i)
        {
            int grow = PinContract.Scale(i * 3, dpi);
            ClawTheme.Fill(g, Color.FromArgb(18, 0, 0, 0), new RectangleF(r.X - grow, r.Y - grow + offset, r.Width + 2 * grow, r.Height + 2 * grow), radius + grow);
        }
    }

    private void DrawSize(Graphics g, Rectangle r)
    {
        var corner = Screen(new Point(r.Right, r.Bottom));
        var monitor = MonitorAt(corner.X - 1, corner.Y - 1);
        int dpi = monitor.Dpi;
        using var font = Pixels(PinContract.Scale(12, dpi), true);
        string text = $"{selection.Width} × {selection.Height}";
        var size = TextRenderer.MeasureText(g, text, font, Size.Empty, TextFormatFlags.NoPadding);
        int padX = PinContract.Scale(8, dpi), padY = PinContract.Scale(4, dpi), gap = PinContract.Scale(8, dpi);
        var chip = new Rectangle(r.Right - size.Width - 2 * padX, r.Bottom + gap, size.Width + 2 * padX, size.Height + 2 * padY);
        var bounds = Client(monitor.Bounds);
        // Inside the selection's corner when there's no room below it.
        if (chip.Bottom > bounds.Bottom) chip.Y = r.Bottom - chip.Height - gap;
        if (chip.X < bounds.X) chip.X = bounds.X + gap;
        ClawTheme.Fill(g, Color.FromArgb(235, ClawTheme.Surface), chip, chip.Height / 2f);
        TextRenderer.DrawText(g, text, font, chip, ClawTheme.Ink, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
    }

    // "Drag over anything to pin it to ClawPal · Esc to cancel" with the crab, top centre of the cursor's monitor.
    private void DrawHint(Graphics g)
    {
        var (sx, sy) = Screen(cursor);
        var monitor = MonitorAt(sx, sy); int dpi = monitor.Dpi;
        var bounds = Client(monitor.Bounds);
        using var strong = Pixels(PinContract.Scale(14, dpi), true);
        using var quiet = Pixels(PinContract.Scale(14, dpi));
        string lead = L.Text("pin_overlay_drag"), tail = L.Text("pin_overlay_escape"), dot = "  ·  ";
        var flags = TextFormatFlags.NoPadding | TextFormatFlags.SingleLine;
        int leadW = TextRenderer.MeasureText(g, lead, strong, Size.Empty, flags).Width;
        int dotW = TextRenderer.MeasureText(g, dot, quiet, Size.Empty, flags).Width;
        int tailW = TextRenderer.MeasureText(g, tail, quiet, Size.Empty, flags).Width;
        int mark = CrabSize(dpi);
        int height = PinContract.Scale(44, dpi), padLeft = PinContract.Scale(10, dpi), padRight = PinContract.Scale(18, dpi), gap = PinContract.Scale(8, dpi);
        int width = padLeft + mark + gap + leadW + dotW + tailW + padRight;
        var pill = new Rectangle(bounds.X + (bounds.Width - width) / 2, bounds.Y + PinContract.Scale(24, dpi), width, height);
        Shadow(g, pill, height / 2f, dpi);
        ClawTheme.Fill(g, ClawTheme.Surface, pill, height / 2f);
        using (var rim = new Pen(ClawTheme.Raised, Math.Max(1, PinContract.Scale(1, dpi))))
        using (var path = ClawTheme.Round(pill, height / 2f)) g.DrawPath(rim, path);
        DrawCrab(g, crab, new Rectangle(pill.X + padLeft, pill.Y + (height - mark) / 2, mark, mark));
        int x = pill.X + padLeft + mark + gap;
        var line = new Rectangle(x, pill.Y, leadW + dotW + tailW + 2, height);
        TextRenderer.DrawText(g, lead, strong, line with { Width = leadW + 1 }, ClawTheme.Ink, flags | TextFormatFlags.VerticalCenter);
        TextRenderer.DrawText(g, dot, quiet, line with { X = x + leadW, Width = dotW + 1 }, ClawTheme.Faint, flags | TextFormatFlags.VerticalCenter);
        TextRenderer.DrawText(g, tail, quiet, line with { X = x + leadW + dotW, Width = tailW + 1 }, ClawTheme.Muted, flags | TextFormatFlags.VerticalCenter);
    }

    // The crab is 16 pixel cells; it is drawn at a whole number of screen pixels a cell.
    internal static int CrabSize(int dpi) => 16 * Math.Max(1, (int)Math.Round(1.5 * dpi / 96.0));
    internal static void DrawCrab(Graphics g, Bitmap crab, Rectangle r)
    {
        var interpolation = g.InterpolationMode; var offset = g.PixelOffsetMode;
        g.InterpolationMode = InterpolationMode.NearestNeighbor; g.PixelOffsetMode = PixelOffsetMode.Half;
        g.DrawImage(crab, r);
        g.InterpolationMode = interpolation; g.PixelOffsetMode = offset;
    }

    /* Draws the overlay over a made-up desktop at 100% and 150%, and the toast, for reviewing their
       look without a real screen (ClawPal.Companion.exe --render-pin-overlay DIR). */
    internal static void RenderPreviews(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (var (width, height, dpi) in new[] { (1920, 1080, 96), (2880, 1620, 144) })
        {
            int S(int v) => PinContract.Scale(v, dpi);
            var app = new PinRect(S(380), S(150), S(1100), S(700));
            var screen = new PinRect(0, 0, width, height);
            void Shot(string name, Action<PinOverlay> setup)
            {
                using var overlay = new PinOverlay(FakeDesktop(width, height, app, dpi), screen, new List<PinMonitor> { new(screen, dpi) });
                setup(overlay);
                using var bitmap = new Bitmap(width, height);
                using (var g = Graphics.FromImage(bitmap)) overlay.Render(g, new Size(width, height));
                bitmap.Save(Path.Combine(directory, $"pin-overlay-{dpi}-{name}.png"), ImageFormat.Png);
                overlay.desktop.Dispose(); overlay.crab.Dispose();
            }
            Shot("hint", o => o.cursor = new Point(width / 2, height / 2));
            Shot("drag", o => { o.dragging = true; o.selection = new PinRect(app.X + S(40), app.Y + S(90), S(560), S(380)); });
            Shot("low", o => { o.dragging = true; o.selection = new PinRect(S(1300), height - S(260), S(420), S(260)); });
            foreach (bool online in new[] { true, false })
            {
                using var toast = PinToast.Picture(online, dpi);
                toast.Save(Path.Combine(directory, $"pin-toast-{dpi}-{(online ? "sent" : "offline")}.png"), ImageFormat.Png);
            }
        }
    }

    // A desktop for previews: a wallpaper, a window with a title bar and some content.
    private static Bitmap FakeDesktop(int width, int height, PinRect app, int dpi)
    {
        int S(int v) => PinContract.Scale(v, dpi);
        var bitmap = new Bitmap(width, height, PixelFormat.Format32bppRgb);
        using var g = Graphics.FromImage(bitmap);
        using (var sky = new LinearGradientBrush(new Rectangle(0, 0, width, height), Color.FromArgb(0x24, 0x3B, 0x55), Color.FromArgb(0x6A, 0x4C, 0x6E), 35f)) g.FillRectangle(sky, 0, 0, width, height);
        using (var window = new SolidBrush(Color.FromArgb(0xF4, 0xF1, 0xEC))) g.FillRectangle(window, app.X, app.Y, app.Width, app.Height);
        using (var bar = new SolidBrush(Color.FromArgb(0x2F, 0x5D, 0x50))) g.FillRectangle(bar, app.X, app.Y, app.Width, S(56));
        using var font = new Font("Segoe UI", S(15), GraphicsUnit.Pixel); using var head = new Font("Segoe UI Semibold", S(18), GraphicsUnit.Pixel);
        g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
        g.DrawString("#launch-room", head, Brushes.White, app.X + S(20), app.Y + S(16));
        string[] lines = { "Staging is green again.", "Nice. Shipping at 3?", "Yes, after the smoke test.", "I'll post the notes.", "Thanks!" };
        for (int i = 0; i < lines.Length; ++i)
        {
            bool mine = i % 2 == 1; int x = app.X + (mine ? S(420) : S(24)), y = app.Y + S(90) + i * S(110);
            using var bubble = new SolidBrush(mine ? Color.FromArgb(0x2F, 0x5D, 0x50) : Color.White);
            g.FillRectangle(bubble, x, y, S(560), S(80));
            g.DrawString(lines[i], font, mine ? Brushes.White : Brushes.Black, x + S(18), y + S(28));
        }
        return bitmap;
    }

    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool SetWindowDisplayAffinity(IntPtr hwnd, uint affinity);
}

/* The moment after a pin: a small square card with the crab at the foot of the monitor it was
   taken on, saying it went to ClawPal (or that it will once the display connects). It never takes
   focus or clicks, and leaves by itself. Square like the rest of the app's pixel-drawn surfaces. */
internal sealed class PinToast : Form
{
    private readonly Bitmap picture;
    private readonly System.Windows.Forms.Timer timer = new() { Interval = 30 };
    private int ticks;

    private PinToast(Bitmap picture)
    {
        this.picture = picture;
        FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; TopMost = true; StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None; DoubleBuffered = true; BackColor = ClawTheme.Surface;
        timer.Tick += (_, _) =>
        {
            // About 1.6 seconds in full, then a short fade.
            if (++ticks > 54) Opacity = Math.Max(0, 1 - (ticks - 54) / 8.0);
            if (ticks >= 62) Close();
        };
    }

    protected override bool ShowWithoutActivation => true;
    protected override CreateParams CreateParams
    {
        // Tool window, topmost, never activated, and clicks pass through to whatever is under it.
        get { var p = base.CreateParams; p.ExStyle |= 0x80 | 0x8 | 0x08000000 | 0x20; return p; }
    }

    protected override void OnPaint(PaintEventArgs e) => e.Graphics.DrawImageUnscaled(picture, 0, 0);
    protected override void OnFormClosed(FormClosedEventArgs e) { timer.Dispose(); picture.Dispose(); base.OnFormClosed(e); }

    public static void Show(PinRect near, bool online)
    {
        var monitors = ScreenInfo.Monitors();
        int index = PinContract.MonitorAt(near.X + near.Width / 2, near.Y + near.Height / 2, monitors);
        var monitor = index >= 0 ? monitors[index] : new PinMonitor(new PinRect(0, 0, 1920, 1080), 96);
        using var dpi = DpiScope.PerMonitor();
        var toast = new PinToast(Picture(online, monitor.Dpi));
        toast.CreateHandle();
        int w = toast.picture.Width, h = toast.picture.Height;
        int x = monitor.Bounds.X + (monitor.Bounds.Width - w) / 2, y = monitor.Bounds.Bottom - h - PinContract.Scale(96, monitor.Dpi);
        PinOverlay.SetWindowPos(toast.Handle, new IntPtr(-1), x, y, w, h, 0x0040 | 0x0010 /* SWP_SHOWWINDOW | SWP_NOACTIVATE */);
        toast.Show();
        toast.timer.Start();
    }

    // The card itself, drawn once: crab, then one line in the app's ink, on its surface with a hairline edge.
    internal static Bitmap Picture(bool online, int dpi)
    {
        int S(int v) => PinContract.Scale(v, dpi);
        string text = L.Text(online ? "pin_sent" : "pin_sent_offline");
        using var font = new Font("Segoe UI Semibold", S(14), FontStyle.Regular, GraphicsUnit.Pixel);
        var flags = TextFormatFlags.NoPadding | TextFormatFlags.SingleLine;
        int textW = TextRenderer.MeasureText(text, font, Size.Empty, flags).Width;
        int mark = PinOverlay.CrabSize(dpi), pad = S(14), gap = S(10), height = S(52);
        var bitmap = new Bitmap(pad + mark + gap + textW + pad + S(6), height, PixelFormat.Format32bppRgb);
        using var g = Graphics.FromImage(bitmap);
        g.Clear(ClawTheme.Surface);
        ClawTheme.Frame(g, ClawTheme.Raised, new Rectangle(0, 0, bitmap.Width, bitmap.Height), Math.Max(1, S(1)));
        // The case's orange along the top edge, the one accent.
        using (var accent = new SolidBrush(ClawTheme.Accent)) g.FillRectangle(accent, 0, 0, bitmap.Width, Math.Max(2, S(3)));
        using (var crab = PinOverlay.Crab()) PinOverlay.DrawCrab(g, crab, new Rectangle(pad, (height - mark) / 2 + S(1), mark, mark));
        TextRenderer.DrawText(g, text, font, new Rectangle(pad + mark + gap, S(2), textW + S(4), height), online ? ClawTheme.Ink : ClawTheme.Muted, flags | TextFormatFlags.VerticalCenter);
        return bitmap;
    }
}
