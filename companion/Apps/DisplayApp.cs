using System.Drawing.Drawing2D;

namespace ClawPal.Companion;

/* A display app as this PC app knows it, one file per app in Apps/. It holds what the PC side of
   the app needs: its key (the display's buddy_app_def_t.key), its names, its icon, whether it can
   open by itself (and the switch for that), what it may show while the PC is away, and its section
   on Settings > Apps. A new app adds its file here and one line in DisplayApps.cs
   (docs/ADDING-AN-APP.md). */
public abstract class DisplayApp
{
    /* The display's key for the app; settings, telemetry and the health report use it. Never rename. */
    public abstract string Key { get; }
    /* The number settings used for the app before schema 14; apps added since have none. */
    public virtual int? LegacyId => null;
    public abstract string Name { get; }
    public abstract string Description { get; }
    /* The crab's mood on the app's card in setup. */
    public virtual string Mascot => "happy";
    /* The app can be the one the display shows while the PC is away. */
    public virtual bool ShownOffline => false;
    /* The app can open on the display by itself; its switch sits under Apps > open by themselves and
       is sent as telemetry's auto_open.<key>. */
    public virtual bool OpensByItself => false;
    /* Line art for the app's icon in the colour given; Codex and Claude draw their logos instead. */
    internal virtual void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink) {
        g.DrawEllipse(pen, r.X + r.Width * .16f, r.Y + r.Height * .16f, r.Width * .68f, r.Height * .68f);
    }
    /* An icon drawn some other way entirely (Shortcuts draws its tile grid); true when done. */
    internal virtual bool DrawArt(Graphics g, Rectangle r, Color ink) => false;
    /* A logo picture for the icon, as an embedded resource's file name. */
    internal virtual string? Logo => null;
    /* The icon draws in Weather's own colour rather than the accent. */
    internal virtual bool WeatherInk => false;
    /* The app's title and line in the wide Home preview, in the display's language. */
    internal virtual string PreviewTitle => Key;
    internal virtual string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "account_limits");
    /* The app's section of the telemetry frame, sent under its key about once a second while the
       app is switched on; null sends nothing. Keep it small: the whole frame has 4096 bytes. The
       display's apps/<name>/buddy_<name>_telemetry.c reads it. The apps that came before this hook
       send their sections from Connection.cs under the names in docs/PROTOCOL.md. */
    internal virtual object? Telemetry(Configuration config) => null;
    /* One of the app's own saved choices (Configuration.AppSettings), or `fallback` when never set. */
    protected string Setting(Configuration config, string name, string fallback) =>
        config.AppSettings?.GetValueOrDefault(Key)?.GetValueOrDefault(name) ?? fallback;
    /* Saves one of the app's choices; AppOptions.Change calls it when the user saves. */
    protected void SetSetting(Configuration config, string name, string value) =>
        ((config.AppSettings ??= new()).TryGetValue(Key, out var values) ? values : config.AppSettings[Key] = new())[name] = value;
    /* What belongs to the app on Settings > Apps, under its switch. Nothing by default. */
    internal virtual void Options(AppOptions options) { }
    public override string ToString() => Name;
}

/* What an app's section on Settings > Apps can use. Changes wait for Save: Change(name, apply)
   marks the PC side changed and runs `apply` on the configuration when the user saves. */
internal sealed class AppOptions
{
    private readonly ClawStack stack;
    private readonly Func<string, object?> pending;
    private readonly Action<string, object, Action<Configuration>> change;
    private readonly Action<SettingsForm.SettingsPage> show;
    private readonly Action<string> status;
    private readonly Action<string?> moment;
    internal AppOptions(ClawStack stack, Configuration config, Connection connection, DeviceSettings draft, bool preview,
        Func<string, object?> pending, Action<string, object, Action<Configuration>> change, Action<SettingsForm.SettingsPage> show, Action<string> status, Action<string?> moment)
    { this.stack = stack; Config = config; Connection = connection; Draft = draft; Preview = preview; this.pending = pending; this.change = change; this.show = show; this.status = status; this.moment = moment; }
    /* The saved configuration; read it to show the current choice, change it only through Change. */
    public Configuration Config { get; }
    public Connection Connection { get; }
    /* The display settings as they stand in the form, saved or not. */
    public DeviceSettings Draft { get; }
    /* The settings window is a preview (setup and screenshots): nothing outside the form changes. */
    public bool Preview { get; }
    public T Add<T>(T control, int gap = -1) where T : Control => stack.Add(control, gap);
    /* A choice as the form shows it: the unsaved value if there is one, the saved one otherwise. */
    public T Value<T>(string name, T saved) => pending(name) is T value ? value : saved;
    /* Remembers a changed choice; `apply` writes it to the configuration when the user saves. */
    public void Change<T>(string name, T value, Action<Configuration, T> apply) where T : notnull => change(name, value, config => apply(config, value));
    public void Status(string text) => status(text);
    public void Moment(string? state) => moment(state);
    public static Label Caption(string text) => ClawTheme.Label(text, 400, ClawTheme.Body, true, 24);
    public static Label Note(string text) => ClawTheme.Label(text, 400, ClawTheme.Small, false, 20);
    public static ClawSwitch Switch(string text, bool value, Action<bool> changed)
    {
        var control = new ClawSwitch() { Text = text, Checked = value }; control.CheckedChanged += (_, _) => changed(control.Checked); return control;
    }
    public static ClawRow Row(int stackBelow = 0, params (Control control, int width)[] items)
    {
        var row = new ClawRow() { StackBelow = stackBelow }; foreach (var (control, width) in items) row.Add(control, width); return row;
    }
    public static ClawStack Column(params Control[] items) { var column = new ClawStack() { Gap = 8 }; foreach (var item in items) column.Add(item); return column; }
    /* A button that opens another settings page, such as Printers. */
    public void PageButton(string text, SettingsForm.SettingsPage page, int width)
    {
        var button = new ClawButton { Text = text };
        button.Click += (_, _) => show(page);
        Add(Row(0, (button, width)));
    }
}

internal static class AppArtwork
{
    private static readonly Dictionary<string,Bitmap> logos=new();
    private static Bitmap? Logo(string file)
    {
        if(logos.TryGetValue(file,out var cached))return cached;
        var assembly=typeof(AppArtwork).Assembly;
        var resource=assembly.GetManifestResourceNames().FirstOrDefault(s=>s.EndsWith(file));
        if(resource is null)return null;
        using var stream=assembly.GetManifestResourceStream(resource)!;using var bitmap=new Bitmap(stream);
        return logos[file]=new Bitmap(bitmap);
    }
    /* accent and weather: the display's colours when drawing a preview of it; this app's otherwise. */
    internal static void Draw(Graphics g,DisplayApp app,Rectangle r,Color? accent=null,Color? weather=null)
    {
        var ink=accent??ClawTheme.Accent;
        if(app.Logo is { } file && Logo(file) is { } image){var mode=g.InterpolationMode;g.InterpolationMode=InterpolationMode.HighQualityBicubic;g.DrawImage(image,r);g.InterpolationMode=mode;return;}
        if(app.DrawArt(g,r,ink))return;
        var smoothing=g.SmoothingMode;g.SmoothingMode=SmoothingMode.AntiAlias;
        using var pen=new Pen(app.WeatherInk?weather??ClawTheme.WeatherApp:ink,Math.Max(1.5f,r.Width/16f)){StartCap=LineCap.Round,EndCap=LineCap.Round,LineJoin=LineJoin.Round};
        app.DrawIcon(g,r,pen,ink);
        g.SmoothingMode=smoothing;
    }
}
