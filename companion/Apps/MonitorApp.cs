namespace ClawPal.Companion;

/* PC Monitor: live readings from this PC, and the frame rate of the game in front. */
internal sealed class MonitorApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "live_pc_readings");
    public override string Key => "pc_monitor";
    public override int? LegacyId => 0;
    public override string Name => L.Text("pc_monitor");
    public override string Description => L.Text("live_pc_readings_and_optional_game_fps");
    public override string Mascot => "working";
    public override bool ShownOffline => true;
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        g.DrawRectangle(pen, x + w * .12f, y + h * .16f, w * .76f, h * .52f); g.DrawLine(pen, x + w * .5f, y + h * .68f, x + w * .5f, y + h * .84f); g.DrawLine(pen, x + w * .3f, y + h * .86f, x + w * .7f, y + h * .86f);
    }
    internal override void Options(AppOptions o)
    {
        o.Add(AppOptions.Switch(L.Text("track_game_fps_in_pc_monitor"), o.Value("monitor.fps", o.Config.TrackFps), value => o.Change("monitor.fps", value, (c, v) => c.TrackFps = v)), 2);
        o.Add(AppOptions.Note(L.Text("uses_windows_frame_events_through_presentmon_game_files_stay")));
    }
}
