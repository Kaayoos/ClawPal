namespace ClawPal.Companion;

/* Timer: an adjustable countdown, kept entirely on the display. */
internal sealed class TimerApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "a_countdown_for_anything");
    public override string Key => "timer";
    public override int? LegacyId => 3;
    public override string Name => L.Text("timer");
    public override string Description => L.Text("an_adjustable_countdown_for_anything");
    public override string Mascot => "thinking";
    public override bool ShownOffline => true;
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        ClockApp.Face(g, r, pen);
        g.DrawLine(pen, r.X + r.Width * .4f, r.Y + r.Height * .05f, r.X + r.Width * .6f, r.Y + r.Height * .05f);
    }
}
