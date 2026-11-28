namespace ClawPal.Companion;

/* Printer: this PC's 3D printers and their prints (docs/PRINTERS.md); the Printers page adds them. */
internal sealed class PrinterApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "your_prints_at_a_glance");
    public override string Key => "printer";
    public override int? LegacyId => 10;
    public override string Name => L.Text("printer");
    public override string Description => L.Text("printer_app_description");
    public override string Mascot => "working";
    public override bool OpensByItself => true;
    /* A printer: the frame, the gantry with its nozzle and a part on the bed, like the display's mark. */
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        using (var frame = ClawTheme.Round(new RectangleF(x + w * .12f, y + h * .1f, w * .76f, h * .8f), w * .08f)) g.DrawPath(pen, frame);
        g.DrawLine(pen, x + w * .12f, y + h * .3f, x + w * .88f, y + h * .3f);
        g.DrawPolygon(pen, new[] { new PointF(x + w * .44f, y + h * .3f), new PointF(x + w * .56f, y + h * .3f), new PointF(x + w * .5f, y + h * .5f) });
        g.DrawLine(pen, x + w * .26f, y + h * .78f, x + w * .74f, y + h * .78f);
        using var part = new SolidBrush(ink); g.FillRectangle(part, x + w * .4f, y + h * .64f, w * .2f, h * .14f);
    }
    internal override void Options(AppOptions o) => o.PageButton(L.Text("manage_printers"), SettingsForm.SettingsPage.Printers, 230);
}
