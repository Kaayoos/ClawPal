using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Runtime.InteropServices;

namespace ClawPal.Companion;

// What the user chose: the area, Snapshot or Live, and for Live whether it follows the window.
internal sealed record PinChoice(PinRect Selection, bool Live, bool FollowWindow, PinWindow? Window, Bitmap Picture);

/* The selection overlay: ClawPal's own borderless, topmost window over every monitor, showing the
   desktop as it was when the shortcut was pressed, dimmed, with the dragged area left clear.

   It runs per-monitor DPI aware (created inside a DpiScope), so the mouse, the frozen desktop and
   every rectangle are physical pixels on every monitor; text and controls are sized from the DPI of
   the monitor they sit on, so they look the same size on a 100% and a 200% screen. */
internal sealed class PinOverlay : Form
{
    private readonly Bitmap desktop;
    private readonly PinRect virtualScreen;
    private readonly IReadOnlyList<PinMonitor> monitors;
    private readonly Bitmap crab;
    private Point anchor, cursor;
    private bool dragging, chosen, followWindow;
    private PinRect selection;
    private PinWindow? window;
    private PinRect windowFrame;
    private Hit hover = Hit.None, pressed = Hit.None;
    private readonly Dictionary<Hit, Rectangle> hits = new();
    public event Action<PinChoice>? Chosen;

    private enum Hit { None, Snapshot, Window, Area, Live, Cancel }

    // The dim over everything but the selection: the desktop stays legible, the choice stands out.
    private static readonly Color Dim = Color.FromArgb(140, 8, 7, 6);

    private PinOverlay(Bitmap desktop, PinRect virtualScreen, IReadOnlyList<PinMonitor> monitors, bool followWindow)
    {
        this.desktop = desktop; this.virtualScreen = virtualScreen; this.monitors = monitors; this.followWindow = followWindow;
        using (var stream = typeof(PinOverlay).Assembly.GetManifestResourceStream("ClawPal.Companion.CrabMark")!) crab = new Bitmap(stream);
        FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; TopMost = true; StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None; KeyPreview = true; DoubleBuffered = true; Cursor = Cursors.Cross;
        BackColor = Color.Black; Text = L.Text("pin_to_display");
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint, true);
    }

    /* Freezes the desktop, then covers it. Returns null when the desktop can't be read (a secure
       desktop such as the lock screen or a UAC prompt). */
    public static PinOverlay? Open(bool followWindow)
    {
        var list = ScreenInfo.Monitors();
        var monitors = list.Select(m => m.Monitor).ToList();
        var screen = PinContract.VirtualScreen(monitors);
        var desktop = ScreenInfo.Desktop(screen);
        if (desktop is null) return null;
        using var dpi = DpiScope.PerMonitor();
        var overlay = new PinOverlay(desktop, screen, monitors, followWindow);
        overlay.CreateHandle();
        // Physical pixels, set after the handle exists so WinForms can't rescale them.
        SetWindowPos(overlay.Handle, new IntPtr(-1), screen.X, screen.Y, screen.Width, screen.Height, 0x0040 /* SWP_SHOWWINDOW */);
        // ClawPal's own overlay stays out of every capture, including a pin's.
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

    private int MonitorDpi(int x, int y) => monitors.Count == 0 ? 96 : monitors[Math.Max(0, PinContract.MonitorAt(x, y, monitors))].Dpi;
    private PinRect MonitorBounds(int x, int y) => monitors.Count == 0 ? virtualScreen : monitors[Math.Max(0, PinContract.MonitorAt(x, y, monitors))].Bounds;
    // Screen pixels to the overlay's client pixels and back.
    private Point Client(int x, int y) => new(x - virtualScreen.X, y - virtualScreen.Y);
    private Rectangle Client(PinRect r) => new(r.X - virtualScreen.X, r.Y - virtualScreen.Y, r.Width, r.Height);
    private (int X, int Y) Screen(Point p) => (p.X + virtualScreen.X, p.Y + virtualScreen.Y);

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button == MouseButtons.Right) { Cancel(); return; }
        if (e.Button != MouseButtons.Left) return;
        var hit = HitAt(e.Location);
        if (hit != Hit.None) { pressed = hit; Invalidate(); return; }
        // A new drag anywhere else starts over.
        dragging = true; chosen = false; anchor = cursor = e.Location; selection = default; window = null;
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
            return;
        }
        var hit = HitAt(e.Location);
        if (hit != hover) { hover = hit; Cursor = hit == Hit.None ? Cursors.Cross : Cursors.Hand; Invalidate(); }
        // The hint follows the cursor from monitor to monitor.
        else if (!chosen && MonitorBounds(Screen(previous).X, Screen(previous).Y) != MonitorBounds(Screen(cursor).X, Screen(cursor).Y)) Invalidate();
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        base.OnMouseUp(e);
        if (e.Button != MouseButtons.Left) return;
        if (pressed != Hit.None)
        {
            var hit = HitAt(e.Location); var was = pressed; pressed = Hit.None; Invalidate();
            if (hit == was) Act(hit);
            return;
        }
        if (!dragging) return;
        dragging = false;
        if (selection.Width < PinContract.MinSelection || selection.Height < PinContract.MinSelection) { selection = default; Invalidate(); return; }
        chosen = true;
        // The window under the middle of the selection is what a Window pin follows.
        var handle = ScreenInfo.WindowAt(selection.X + selection.Width / 2, selection.Y + selection.Height / 2, new[] { Handle });
        window = ScreenInfo.Describe(handle);
        windowFrame = window is not null && ScreenInfo.Geometry(window.Handle, out var frame, out _, out _) ? frame : default;
        Invalidate();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.KeyCode == Keys.Escape) { Cancel(); return; }
        if (!chosen) return;
        if (e.KeyCode == Keys.S) Act(Hit.Snapshot);
        else if (e.KeyCode is Keys.L or Keys.Enter) Act(Hit.Live);
        else if (e.KeyCode == Keys.W && window is not null) { followWindow = true; Invalidate(); }
        else if (e.KeyCode == Keys.A) { followWindow = false; Invalidate(); }
        else if (e.KeyCode == Keys.Tab && window is not null) { followWindow = !followWindow; Invalidate(); }
    }

    private void Act(Hit hit)
    {
        switch (hit)
        {
            case Hit.Cancel: Cancel(); break;
            case Hit.Window: if (window is not null) { followWindow = true; Invalidate(); } break;
            case Hit.Area: followWindow = false; Invalidate(); break;
            case Hit.Snapshot: Finish(false); break;
            case Hit.Live: Finish(true); break;
        }
    }

    private void Finish(bool live)
    {
        if (!chosen || selection.IsEmpty) return;
        var area = Client(selection);
        var picture = desktop.Clone(area, PixelFormat.Format32bppRgb);
        var choice = new PinChoice(selection, live, live && followWindow && window is not null, window, picture);
        Hide();
        Chosen?.Invoke(choice);
        Close();
    }

    private void Cancel() { if (IsDisposed) return; Hide(); Close(); }

    protected override void OnFormClosed(FormClosedEventArgs e) { base.OnFormClosed(e); desktop.Dispose(); crab.Dispose(); }

    private Hit HitAt(Point p)
    {
        if (!chosen) return Hit.None;
        foreach (var (hit, rect) in hits) if (rect.Contains(p)) return hit;
        return Hit.None;
    }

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
        hits.Clear();
        if (!clear.IsEmpty)
        {
            // The window a live pin would follow, outlined faintly, so the choice is visible.
            if (chosen && followWindow && window is not null && !windowFrame.IsEmpty) DrawWindowOutline(g, Client(windowFrame));
            DrawSelection(g, clear);
            if (dragging) DrawSize(g, clear);
            else if (chosen) DrawToolbar(g, clear);
        }
        if (!chosen) DrawHint(g);
    }

    private void DrawWindowOutline(Graphics g, Rectangle frame)
    {
        int dpi = MonitorDpi(selection.X, selection.Y);
        using var pen = new Pen(Color.FromArgb(150, ClawTheme.Peach), PinContract.Scale(1, dpi)) { DashStyle = DashStyle.Dash };
        var mode = g.SmoothingMode; g.SmoothingMode = SmoothingMode.None;
        g.DrawRectangle(pen, frame.X, frame.Y, frame.Width - 1, frame.Height - 1);
        g.SmoothingMode = mode;
    }

    // A crisp two-pixel orange edge and square corner handles, drawn in whole pixels like the crab.
    private void DrawSelection(Graphics g, Rectangle r)
    {
        int dpi = MonitorDpi(selection.X, selection.Y), edge = PinContract.Scale(2, dpi), handle = PinContract.Scale(8, dpi);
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
            using var brush = new SolidBrush(Color.FromArgb(18, 0, 0, 0));
            ClawTheme.Fill(g, Color.FromArgb(18, 0, 0, 0), new RectangleF(r.X - grow, r.Y - grow + offset, r.Width + 2 * grow, r.Height + 2 * grow), radius + grow);
        }
    }

    private void DrawSize(Graphics g, Rectangle r)
    {
        var corner = Screen(new Point(r.Right, r.Bottom));
        int dpi = MonitorDpi(corner.X - 1, corner.Y - 1);
        using var font = Pixels(PinContract.Scale(12, dpi), true);
        string text = $"{selection.Width} × {selection.Height}";
        var size = TextRenderer.MeasureText(g, text, font, Size.Empty, TextFormatFlags.NoPadding);
        int padX = PinContract.Scale(8, dpi), padY = PinContract.Scale(4, dpi), gap = PinContract.Scale(8, dpi);
        var chip = new Rectangle(r.Right - size.Width - 2 * padX, r.Bottom + gap, size.Width + 2 * padX, size.Height + 2 * padY);
        var monitor = Client(MonitorBounds(corner.X - 1, corner.Y - 1));
        // Inside the selection's corner when there's no room below it.
        if (chip.Bottom > monitor.Bottom) chip.Y = r.Bottom - chip.Height - gap;
        if (chip.X < monitor.X) chip.X = monitor.X + gap;
        ClawTheme.Fill(g, Color.FromArgb(235, ClawTheme.Surface), chip, chip.Height / 2f);
        TextRenderer.DrawText(g, text, font, chip, ClawTheme.Ink, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
    }

    // "Drag over anything to pin it · Esc to cancel" with the crab, top centre of the cursor's monitor.
    private void DrawHint(Graphics g)
    {
        var (sx, sy) = Screen(cursor);
        var bounds = MonitorBounds(sx, sy); int dpi = MonitorDpi(sx, sy);
        var monitor = Client(bounds);
        using var strong = Pixels(PinContract.Scale(14, dpi), true);
        using var quiet = Pixels(PinContract.Scale(14, dpi));
        string lead = L.Text("pin_overlay_drag"), tail = L.Text("pin_overlay_escape"), dot = "  ·  ";
        var flags = TextFormatFlags.NoPadding | TextFormatFlags.SingleLine;
        int leadW = TextRenderer.MeasureText(g, lead, strong, Size.Empty, flags).Width;
        int dotW = TextRenderer.MeasureText(g, dot, quiet, Size.Empty, flags).Width;
        int tailW = TextRenderer.MeasureText(g, tail, quiet, Size.Empty, flags).Width;
        // The crab is 16 pixel cells; it is drawn at a whole number of screen pixels a cell.
        int cell = Math.Max(1, (int)Math.Round(1.5 * dpi / 96.0)), mark = 16 * cell;
        int height = PinContract.Scale(44, dpi), padLeft = PinContract.Scale(10, dpi), padRight = PinContract.Scale(18, dpi), gap = PinContract.Scale(8, dpi);
        int width = padLeft + mark + gap + leadW + dotW + tailW + padRight;
        var pill = new Rectangle(monitor.X + (monitor.Width - width) / 2, monitor.Y + PinContract.Scale(24, dpi), width, height);
        Shadow(g, pill, height / 2f, dpi);
        ClawTheme.Fill(g, ClawTheme.Surface, pill, height / 2f);
        using (var rim = new Pen(ClawTheme.Raised, Math.Max(1, PinContract.Scale(1, dpi))))
        using (var path = ClawTheme.Round(pill, height / 2f)) g.DrawPath(rim, path);
        var interpolation = g.InterpolationMode; var offset = g.PixelOffsetMode;
        g.InterpolationMode = InterpolationMode.NearestNeighbor; g.PixelOffsetMode = PixelOffsetMode.Half;
        g.DrawImage(crab, new Rectangle(pill.X + padLeft, pill.Y + (height - mark) / 2, mark, mark));
        g.InterpolationMode = interpolation; g.PixelOffsetMode = offset;
        int x = pill.X + padLeft + mark + gap;
        var line = new Rectangle(x, pill.Y, leadW + dotW + tailW + 2, height);
        TextRenderer.DrawText(g, lead, strong, line with { Width = leadW + 1 }, ClawTheme.Ink, flags | TextFormatFlags.VerticalCenter);
        TextRenderer.DrawText(g, dot, quiet, line with { X = x + leadW, Width = dotW + 1 }, ClawTheme.Faint, flags | TextFormatFlags.VerticalCenter);
        TextRenderer.DrawText(g, tail, quiet, line with { X = x + leadW + dotW, Width = tailW + 1 }, ClawTheme.Muted, flags | TextFormatFlags.VerticalCenter);
    }

    /* After the drag: Snapshot, then the Window / Screen area choice and Live, then cancel, in one
       bar beside the selection, with a line under it saying what Live will follow. */
    private void DrawToolbar(Graphics g, Rectangle r)
    {
        var anchorScreen = Screen(new Point(r.Right - 1, r.Bottom - 1));
        var bounds = MonitorBounds(anchorScreen.X, anchorScreen.Y); int dpi = MonitorDpi(anchorScreen.X, anchorScreen.Y);
        var monitor = Client(bounds);
        int S(int v) => PinContract.Scale(v, dpi);
        using var label = Pixels(S(13), true);
        using var note = Pixels(S(12));
        var flags = TextFormatFlags.NoPadding | TextFormatFlags.SingleLine;
        int Measure(string text, Font font) => TextRenderer.MeasureText(g, text, font, Size.Empty, flags).Width;
        bool canFollow = window is not null;
        bool follow = followWindow && canFollow;
        string snapshot = L.Text("pin_snapshot"), live = L.Text("pin_live"), windowText = L.Text("pin_window"), areaText = L.Text("pin_screen_area");
        int height = S(48), pad = S(6), button = S(36), icon = S(14), inner = S(14);
        int snapshotW = inner + icon + S(8) + Measure(snapshot, label) + inner;
        int liveW = inner + S(8) + S(8) + Measure(live, label) + inner;
        int segW = Math.Max(Measure(windowText, label), Measure(areaText, label)) + 2 * S(12);
        int trackW = 2 * segW + 2 * S(3);
        int cancelW = button, divider = S(13);
        int width = pad + snapshotW + divider + trackW + S(6) + liveW + divider + cancelW + pad;
        string caption = follow ? L.Text("pin_follows_window", PinContract.Name(window!.Title, window.Process, windowText)) : L.Text("pin_follows_area");
        int captionH = S(28), captionW = Math.Min(Measure(caption, note) + 2 * S(12), monitor.Width - 2 * S(8));
        int gap = S(10), total = height + S(6) + captionH;
        var bar = new Rectangle(r.Right - width, r.Bottom + gap, width, height);
        // Below the selection; above it when that runs off the monitor; inside it as a last resort.
        if (bar.Y + total > monitor.Bottom) bar.Y = r.Y - gap - total;
        if (bar.Y < monitor.Y) bar.Y = r.Bottom - gap - total;
        bar.X = Math.Clamp(bar.X, monitor.X + S(8), Math.Max(monitor.X + S(8), monitor.Right - S(8) - width));
        Shadow(g, bar, S(12), dpi);
        ClawTheme.Fill(g, ClawTheme.Surface, bar, S(12));
        using (var rim = new Pen(ClawTheme.Raised, Math.Max(1, S(1))))
        using (var path = ClawTheme.Round(bar, S(12))) g.DrawPath(rim, path);

        int x = bar.X + pad, y = bar.Y + (height - button) / 2;
        // Snapshot: a quiet raised button with a little frame mark.
        var snapRect = new Rectangle(x, y, snapshotW, button);
        hits[Hit.Snapshot] = snapRect;
        ClawTheme.Fill(g, Shade(Hit.Snapshot, ClawTheme.Raised, ClawTheme.Pressed), snapRect, S(9));
        DrawFrameMark(g, new Rectangle(snapRect.X + inner, snapRect.Y + (button - icon) / 2, icon, icon), ClawTheme.Ink, S(2));
        TextRenderer.DrawText(g, snapshot, label, new Rectangle(snapRect.X + inner + icon + S(8), snapRect.Y, snapshotW, button), ClawTheme.Ink, flags | TextFormatFlags.VerticalCenter);
        x += snapshotW;
        DrawDivider(g, x + divider / 2, bar.Y + S(12), bar.Bottom - S(12), dpi); x += divider;

        // Window / Screen area: a segmented track sunk into the bar, the chosen side raised.
        var track = new Rectangle(x, y, trackW, button);
        ClawTheme.Fill(g, ClawTheme.Screen, track, S(9));
        var windowRect = new Rectangle(track.X + S(3), track.Y + S(3), segW, button - S(6));
        var areaRect = windowRect with { X = windowRect.Right };
        if (canFollow) hits[Hit.Window] = windowRect;
        hits[Hit.Area] = areaRect;
        ClawTheme.Fill(g, follow ? ClawTheme.Raised : hover == Hit.Window && canFollow ? Color.FromArgb(120, ClawTheme.Raised) : Color.Transparent, windowRect, S(7));
        ClawTheme.Fill(g, !follow ? ClawTheme.Raised : hover == Hit.Area ? Color.FromArgb(120, ClawTheme.Raised) : Color.Transparent, areaRect, S(7));
        TextRenderer.DrawText(g, windowText, label, windowRect, !canFollow ? ClawTheme.Faint : follow ? ClawTheme.Ink : ClawTheme.Muted, flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        TextRenderer.DrawText(g, areaText, label, areaRect, !follow ? ClawTheme.Ink : ClawTheme.Muted, flags | TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        x += trackW + S(6);

        // Live: the one orange action, with the live dot.
        var liveRect = new Rectangle(x, y, liveW, button);
        hits[Hit.Live] = liveRect;
        ClawTheme.Fill(g, Shade(Hit.Live, ClawTheme.Accent, ClawTheme.AccentHover, ClawTheme.AccentPressed), liveRect, S(9));
        using (var dotBrush = new SolidBrush(ClawTheme.CaseInk))
            g.FillEllipse(dotBrush, liveRect.X + inner, liveRect.Y + (button - S(8)) / 2, S(8), S(8));
        TextRenderer.DrawText(g, live, label, new Rectangle(liveRect.X + inner + S(16), liveRect.Y, liveW, button), ClawTheme.CaseInk, flags | TextFormatFlags.VerticalCenter);
        x += liveW;
        DrawDivider(g, x + divider / 2, bar.Y + S(12), bar.Bottom - S(12), dpi); x += divider;

        // Cancel: a drawn cross, no fill until hovered.
        var cancelRect = new Rectangle(x, y, cancelW, button);
        hits[Hit.Cancel] = cancelRect;
        if (hover == Hit.Cancel || pressed == Hit.Cancel) ClawTheme.Fill(g, pressed == Hit.Cancel ? ClawTheme.Pressed : ClawTheme.Raised, cancelRect, S(9));
        using (var cross = new Pen(hover == Hit.Cancel ? ClawTheme.Ink : ClawTheme.Muted, S(2)) { StartCap = LineCap.Round, EndCap = LineCap.Round })
        {
            int c = S(6), cx = cancelRect.X + cancelW / 2, cy = cancelRect.Y + button / 2;
            g.DrawLine(cross, cx - c, cy - c, cx + c, cy + c); g.DrawLine(cross, cx - c, cy + c, cx + c, cy - c);
        }

        // What Live follows, in a quiet line under the bar.
        var captionRect = new Rectangle(bar.Right - captionW, bar.Bottom + S(6), captionW, captionH);
        captionRect.X = Math.Max(monitor.X + S(8), captionRect.X);
        ClawTheme.Fill(g, Color.FromArgb(235, ClawTheme.Surface), captionRect, captionH / 2f);
        TextRenderer.DrawText(g, caption, note, Rectangle.Inflate(captionRect, -S(12), 0), ClawTheme.Muted, flags | TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.EndEllipsis);
    }

    private Color Shade(Hit hit, Color normal, Color over, Color? down = null) =>
        pressed == hit ? down ?? ClawTheme.Mix(over, Color.White, 0.06f) : hover == hit ? over : normal;

    private static void DrawDivider(Graphics g, int x, int top, int bottom, int dpi)
    {
        using var brush = new SolidBrush(ClawTheme.Raised);
        g.FillRectangle(brush, x, top, Math.Max(1, PinContract.Scale(1, dpi)), bottom - top);
    }

    // Snapshot's mark: the corners of a frame, the same gesture as the selection itself.
    private static void DrawFrameMark(Graphics g, Rectangle r, Color color, int stroke)
    {
        using var brush = new SolidBrush(color);
        int arm = r.Width * 2 / 5;
        var mode = g.SmoothingMode; g.SmoothingMode = SmoothingMode.None;
        foreach (var (x, y, dx, dy) in new[] { (r.X, r.Y, 1, 1), (r.Right, r.Y, -1, 1), (r.X, r.Bottom, 1, -1), (r.Right, r.Bottom, -1, -1) })
        {
            g.FillRectangle(brush, dx > 0 ? x : x - arm, dy > 0 ? y : y - stroke, arm, stroke);
            g.FillRectangle(brush, dx > 0 ? x : x - stroke, dy > 0 ? y : y - arm, stroke, arm);
        }
        g.SmoothingMode = mode;
    }

    /* Draws the overlay's states over a made-up desktop, at 100% and 150%, for reviewing its look
       without a real screen (ClawPal.Companion.exe --render-pin-overlay DIR). */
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
                using var overlay = new PinOverlay(FakeDesktop(width, height, app, dpi), screen, new List<PinMonitor> { new(screen, dpi) }, true);
                setup(overlay);
                using var bitmap = new Bitmap(width, height);
                using (var g = Graphics.FromImage(bitmap)) overlay.Render(g, new Size(width, height));
                bitmap.Save(Path.Combine(directory, $"pin-overlay-{dpi}-{name}.png"), ImageFormat.Png);
                overlay.desktop.Dispose(); overlay.crab.Dispose();
            }
            var picked = new PinRect(app.X + S(40), app.Y + S(90), S(560), S(380));
            Shot("hint", o => o.cursor = new Point(width / 2, height / 2));
            Shot("drag", o => { o.dragging = true; o.selection = picked; o.cursor = new Point(picked.Right, picked.Bottom); });
            Shot("window", o => { o.chosen = true; o.selection = picked; o.window = new PinWindow(IntPtr.Zero, "#launch-room - Team Chat", "Chrome_WidgetWin_1", "chrome"); o.windowFrame = app; o.hover = Hit.Live; });
            Shot("area", o => { o.chosen = true; o.selection = picked; o.followWindow = false; o.window = new PinWindow(IntPtr.Zero, "#launch-room - Team Chat", "Chrome_WidgetWin_1", "chrome"); o.windowFrame = app; o.hover = Hit.Snapshot; });
            Shot("low", o => { o.chosen = true; o.selection = new PinRect(S(1300), height - S(260), S(420), S(220)); o.window = null; });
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

    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool SetWindowDisplayAffinity(IntPtr hwnd, uint affinity);
}
