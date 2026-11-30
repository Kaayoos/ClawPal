namespace ClawPal.Companion;

/* An installed plugin as one more display app (docs/PLUGINS.md): its key is "p_" and its id, so
   settings switch it on and off and place it on Home like any app. It comes from the display's
   plugin list, not from a file here, and draws the icon its manifest gives with the plugin badge
   the display adds. */
internal sealed class PluginApp(PluginInfo plugin) : DisplayApp
{
    internal PluginInfo Plugin { get; } = plugin;
    public override string Key => Plugin.Key;
    public override string Name => Plugin.DisplayName(L.Language);
    public override string Description => Plugin.Description.In(L.Language);
    internal override string PreviewTitle => Plugin.DisplayName("en");
    internal override string PreviewNote(DeviceSettings settings) => Plugin.Description.In(settings.Language);

    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        PointF At(int x, int y) => new(r.X + r.Width * x / 100f, r.Y + r.Height * y / 100f);
        void Box(int x, int y, int w, int h, int radius)
        {
            var rect = new RectangleF(At(x, y), new SizeF(r.Width * w / 100f, r.Height * h / 100f));
            float d = Math.Min(Math.Min(rect.Width, rect.Height), r.Width * radius * 2 / 100f);
            if (d <= 1) { g.DrawRectangle(pen, rect.X, rect.Y, rect.Width, rect.Height); return; }
            using var path = new System.Drawing.Drawing2D.GraphicsPath();
            path.AddArc(rect.X, rect.Y, d, d, 180, 90); path.AddArc(rect.Right - d, rect.Y, d, d, 270, 90);
            path.AddArc(rect.Right - d, rect.Bottom - d, d, d, 0, 90); path.AddArc(rect.X, rect.Bottom - d, d, d, 90, 90); path.CloseFigure();
            g.DrawPath(pen, path);
        }
        if (Plugin.Lines.Length == 0 && Plugin.Boxes.Length == 0)
        {
            /* No icon: the display draws a plain tile with a plug. */
            Box(22, 22, 56, 56, 12); g.DrawLine(pen, At(40, 36), At(40, 50)); g.DrawLine(pen, At(60, 36), At(60, 50)); g.DrawLine(pen, At(50, 58), At(50, 70));
            return;
        }
        foreach (var b in Plugin.Boxes) Box(b[0], b[1], b[2], b[3], b[4]);
        foreach (var l in Plugin.Lines) g.DrawLine(pen, At(l[0], l[1]), At(l[2], l[3]));
        /* The plugin badge, as on the display: a small plug in the top right corner. */
        using var thin = new Pen(pen.Color, Math.Max(1f, pen.Width * .7f)) { StartCap = pen.StartCap, EndCap = pen.EndCap };
        var badge = new RectangleF(At(74, 2), new SizeF(r.Width * .24f, r.Height * .24f));
        g.DrawRectangle(thin, badge.X, badge.Y, badge.Width, badge.Height);
        g.DrawLine(thin, At(81, 8), At(81, 13)); g.DrawLine(thin, At(91, 8), At(91, 13)); g.DrawLine(thin, At(86, 18), At(86, 21));
    }
}
