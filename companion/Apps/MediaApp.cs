namespace ClawPal.Companion;

/* Media: what Windows is playing, its controls and cover, and synced lyrics when asked for. */
internal sealed class MediaApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "spotify_playback");
    public override string Key => "music";
    public override int? LegacyId => 2;
    public override string Name => L.Text("media");
    public override string Description => L.Text("playback_track_names_and_music_controls");
    public override string Mascot => "music";
    public override bool ShownOffline => true;
    public override bool OpensByItself => true;
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        using var frame = ClawTheme.Round(new RectangleF(x + w * .13f, y + h * .17f, w * .74f, h * .66f), w * .16f); g.DrawPath(pen, frame);
        g.DrawPolygon(pen, new[] { new PointF(x + w * .43f, y + h * .36f), new PointF(x + w * .64f, y + h * .5f), new PointF(x + w * .43f, y + h * .64f) });
    }
    /* Synced lyrics: off until asked for, with what it sends and to whom said beside the switch. */
    internal override void Options(AppOptions o)
    {
        bool on = o.Value("music.lyrics", o.Config.SyncedLyrics);
        var timing = new ClawSlider
        {
            Minimum = -LyricsContract.MaxOffsetMs / 10, Maximum = LyricsContract.MaxOffsetMs / 10,
            Format = value => (value / 100.0).ToString("+0.00;-0.00;0.00", System.Globalization.CultureInfo.CurrentCulture) + " s",
            AccessibleName = L.Text("lyrics_timing_value"), Enabled = on,
        };
        timing.Value = Math.Clamp(o.Value("music.lyrics_offset", o.Config.LyricsOffsetMs), -LyricsContract.MaxOffsetMs, LyricsContract.MaxOffsetMs) / 10;
        timing.ValueChanged += (_, _) => o.Change("music.lyrics_offset", timing.Value * 10, (c, v) => c.LyricsOffsetMs = v);
        var automatic = AppOptions.Switch(L.Text("lyrics_auto_open"), o.Value("music.lyrics_auto", o.Config.LyricsAutoOpen), value => o.Change("music.lyrics_auto", value, (c, v) => c.LyricsAutoOpen = v));
        automatic.Enabled = on;
        o.Add(AppOptions.Switch(L.Text("synced_lyrics"), on, value => { timing.Enabled = automatic.Enabled = value; o.Change("music.lyrics", value, (c, v) => c.SyncedLyrics = v); }), 2);
        o.Add(AppOptions.Note(L.Text("synced_lyrics_description")), 14);
        o.Add(automatic, 2);
        o.Add(AppOptions.Note(L.Text("lyrics_auto_open_note")), 14);
        o.Add(AppOptions.Column(AppOptions.Caption(L.Text("lyrics_timing")), timing, AppOptions.Note(L.Text("lyrics_timing_note"))));
    }
}
