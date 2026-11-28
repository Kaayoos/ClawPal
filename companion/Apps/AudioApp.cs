namespace ClawPal.Companion;

/* Audio: every app's volume on this PC, as faders on the display. */
internal sealed class AudioApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "every_app_s_volume");
    public override string Key => "audio";
    public override int? LegacyId => 9;
    public override string Name => L.Text("audio");
    public override string Description => L.Text("audio_app_description");
    public override string Mascot => "music";
    /* Three faders at different levels, the display's own Audio mark. */
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        using var knob = new SolidBrush(ink);
        foreach (var (cx, ky) in new[] { (.26f, .54f), (.5f, .24f), (.74f, .64f) })
        {
            g.DrawLine(pen, x + w * cx, y + h * .14f, x + w * cx, y + h * .86f);
            using var cap = ClawTheme.Round(new RectangleF(x + w * (cx - .1f), y + h * ky, w * .2f, h * .14f), w * .06f); g.FillPath(knob, cap);
        }
    }
    internal override void Options(AppOptions o) => o.Add(AppOptions.Note(L.Text("audio_app_note")));
}
