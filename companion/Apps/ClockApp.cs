namespace ClawPal.Companion;

/* Clock: a quieter view of the time, with the day's weather under it. */
internal sealed class ClockApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "local_time");
    public override string Key => "clock";
    public override int? LegacyId => 1;
    public override string Name => L.Text("clock");
    public override string Description => L.Text("local_time_with_an_optional_little_forecast");
    public override string Mascot => "sleeping";
    public override bool ShownOffline => true;
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink) => Face(g, r, pen);
    /* A clock face with its hands; the Timer adds a crown. */
    internal static void Face(Graphics g, RectangleF r, Pen pen)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        g.DrawEllipse(pen, x + w * .16f, y + h * .16f, w * .68f, h * .68f); g.DrawLine(pen, x + w * .5f, y + h * .5f, x + w * .5f, y + h * .3f); g.DrawLine(pen, x + w * .5f, y + h * .5f, x + w * .68f, y + h * .6f);
    }
    internal override void Options(AppOptions o) => o.PageButton(L.Text("clock_weather_settings"), SettingsForm.SettingsPage.Clock, 260);
}
