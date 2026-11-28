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
    public static DisplayApp? Find(string? key) => key == Home.Key ? Home : All.FirstOrDefault(a => a.Key == key);
    /* An app this PC app does not know (a newer display's) is shown by its key. */
    public static DisplayApp Get(string key) => Find(key) ?? new OtherApp(key);
    private sealed class OtherApp(string key) : DisplayApp
    {
        public override string Key => key;
        public override string Name => key;
        public override string Description => "";
    }
    /* The apps by the numbers settings used before schema 14. Frozen: apps added since have keys only. */
    public static readonly string[] LegacyKeys = ["pc_monitor", "clock", "music", "timer", "codex", "home", "weather", "claude", "shortcuts", "audio", "printer", "pins"];
    public static string LegacyKey(int id) => id >= 0 && id < LegacyKeys.Length ? LegacyKeys[id] : throw new ArgumentOutOfRangeException(nameof(id));
}
