namespace ClawPal.Companion;

/* Weather: current conditions from Open-Meteo, fetched by the display itself. */
internal sealed class WeatherApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => settings.City;
    public override string Key => "weather";
    public override int? LegacyId => 6;
    public override string Name => L.Text("weather");
    public override string Description => L.Text("current_conditions_and_a_crab_dressed_for_the_weather");
    public override string Mascot => "sunny";
    public override bool ShownOffline => true;
    internal override bool WeatherInk => true;
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        g.DrawEllipse(pen, x + w * .14f, y + h * .08f, w * .38f, h * .38f); g.DrawArc(pen, x + w * .18f, y + h * .4f, w * .32f, h * .34f, 90, 180); g.DrawArc(pen, x + w * .35f, y + h * .3f, w * .4f, h * .4f, 180, 180); g.DrawArc(pen, x + w * .64f, y + h * .47f, w * .25f, h * .27f, 270, 180); g.DrawLine(pen, x + w * .34f, y + h * .74f, x + w * .77f, y + h * .74f);
    }
    internal override void Options(AppOptions o) => o.PageButton(L.Text("clock_weather_settings"), SettingsForm.SettingsPage.Clock, 260);
}
