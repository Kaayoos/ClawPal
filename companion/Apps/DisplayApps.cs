namespace ClawPal.Companion;

/* Every display app the PC app knows, in the order Settings lists them. Home is apart: it is
   always on and is not listed. */
public static class DisplayApps
{
    public static readonly DisplayApp Home = new HomeApp(), Monitor = new MonitorApp(), Clock = new ClockApp(), Media = new MediaApp(),
        Timer = new TimerApp(), Codex = new CodexApp(), Claude = new ClaudeApp(), Weather = new WeatherApp(), Shortcuts = new ShortcutsApp(),
        Audio = new AudioApp(), Printer = new PrinterApp(), Pins = new PinsApp();
    /* new-app.py adds apps above this line, and to the end of All. */
    public static DisplayApp[] All => [Monitor, Clock, Media, Timer, Codex, Claude, Weather, Shortcuts, Audio, Printer, Pins];
    /* The display's installed plugins, as the last plugin list from it named them (PluginApp.cs).
       They are apps too, but are listed on Settings > Plugins rather than Apps. */
    private static PluginApp[] plugins = [];
    public static DisplayApp[] Plugins => plugins;
    internal static void SetPlugins(IEnumerable<PluginInfo> list) => plugins = list.Select(p => new PluginApp(p)).ToArray();
    /* Every app Home can hold: the built-in ones, then the plugins. */
    public static DisplayApp[] WithPlugins => [.. All, .. plugins];
    public static DisplayApp? Find(string? key) => key == Home.Key ? Home : All.FirstOrDefault(a => a.Key == key) ?? plugins.FirstOrDefault(a => a.Key == key);
    /* An app this PC app does not know (a newer display's, or a plugin while the display is away)
       is shown by its key; a plugin's key without its "p_". */
    public static DisplayApp Get(string key) => Find(key) ?? new OtherApp(key);
    private sealed class OtherApp(string key) : DisplayApp
    {
        public override string Key => key;
        public override string Name => key.StartsWith("p_", StringComparison.Ordinal) && key.Length > 2 ? key[2..] : key;
        public override string Description => "";
    }
    /* The apps by the numbers settings used before schema 14. Frozen: apps added since have keys only. */
    public static readonly string[] LegacyKeys = ["pc_monitor", "clock", "music", "timer", "codex", "home", "weather", "claude", "shortcuts", "audio", "printer", "pins"];
    public static string LegacyKey(int id) => id >= 0 && id < LegacyKeys.Length ? LegacyKeys[id] : throw new ArgumentOutOfRangeException(nameof(id));
}
