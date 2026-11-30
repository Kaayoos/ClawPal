using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.Win32;

namespace ClawPal.Companion;

public sealed class Configuration
{
    public static string DirectoryPath => BuddyPaths.DataDirectory(WindowsFolders.Profile);
    public static string ConfigPath => Path.Combine(DirectoryPath, "config.json");
    public string DeviceId { get; set; } = "";
    public string BoardId { get; set; } = BoardCatalog.DefaultId;
    public string ProtectedToken { get; set; } = "";
    public string? LastAddress { get; set; }
    public bool Paused { get; set; }
    public bool TrackFps { get; set; }
    public bool ClaudeLiveUsage { get; set; }
    // Synced lyrics from LRCLIB in the display's Media app. Off unless the user turns it on,
    // because it sends the playing song's title and artist to lrclib.net.
    public bool SyncedLyrics { get; set; }
    // The display opens its Lyrics view by itself when a song has lyrics. Off by default.
    public bool LyricsAutoOpen { get; set; }
    // Positive shows each line earlier, negative later; ±LyricsContract.MaxOffsetMs.
    public int LyricsOffsetMs { get; set; }
    public string City { get; set; } = "";
    public double Latitude { get; set; }
    public double Longitude { get; set; }
    public string Timezone { get; set; } = "UTC0";
    // The single switch of older versions; AutoOpen replaces it and falls back to it when absent.
    public bool AutoOpenApps { get; set; }
    public AutoOpenChoice? AutoOpen { get; set; }
    [JsonIgnore] public AutoOpenChoice AutoOpening => AutoOpen ?? AutoOpenChoice.All(AutoOpenApps);
    public void SetAutoOpen(AutoOpenChoice choice) { AutoOpen = choice; AutoOpenApps = choice.Any; }
    // Screen Pin's shortcut; null keeps the default (Win+Alt+P), Key 0 turns the shortcut off.
    public PinHotkey? PinHotkey { get; set; }
    [JsonIgnore] public PinHotkey PinShortcut => PinHotkey ?? Companion.PinHotkey.Default;
    /* Choices of apps added since this file stopped growing a property per app, by app key and
       then by the app's own name for the choice (DisplayApp.Setting). Older PC apps ignore it. */
    public Dictionary<string, Dictionary<string, string>>? AppSettings { get; set; }
    public string UpdateNotificationKey { get; set; } = "";
    // The PC app version whose What's new list has been shown (WhatsNew.cs); empty before any was.
    public string SeenChangesVersion { get; set; } = "";
    /* The highest plugin catalog serial seen, so an older signed index is refused (docs/PLUGINS.md). */
    public long PluginCatalogSerial { get; set; }
    public bool AutoCheckUpdates { get; set; } = true;
    public DateTimeOffset? LastUpdateCheckUtc { get; set; }
    public string CompanionLanguage { get; set; } = "en";
    public bool SetupComplete { get; set; }
    public DeviceSettings? DisplaySettings { get; set; }
    // The Shortcuts deck lives on this PC; the display receives only how its tiles look.
    public ShortcutDeck? Shortcuts { get; set; }
    public void SetShortcuts(ShortcutDeck deck) { deck.Validate(); lock(gate) { Shortcuts=deck;Save(); } }
    public bool SettingsPending { get; set; }
    public void SetDisplaySettings(DeviceSettings settings) {
        settings.Validate(); lock(gate) { DisplaySettings=settings;SettingsPending=true;CopyLocation(settings);Save(); }
    }
    public void RememberDisplaySettings(DeviceSettings settings) {
        settings.Validate();lock(gate) { if(SettingsPending)return;DisplaySettings=settings;CopyLocation(settings);Save(); }
    }
    public bool ConfirmDisplaySettings(DeviceSettings settings) {
        lock(gate) { if(!ReferenceEquals(DisplaySettings,settings))return false;SettingsPending=false;Save();return true; }
    }
    private void CopyLocation(DeviceSettings settings) { City=settings.City;Latitude=settings.Latitude;Longitude=settings.Longitude;Timezone=settings.Timezone; }
    [JsonIgnore] public string Token { get; private set; } = "";

    /// <summary>Set when this process found config.json damaged and started over with setup.</summary>
    public static bool Recovered { get; private set; }

    // Hook processes pass recover: false, so only the tray app ever moves the file.
    public static Configuration Load(bool recover = true) => LoadFrom(ConfigPath, recover);

    internal static Configuration LoadFrom(string path, bool recover = true)
    {
        if (!File.Exists(path)) return Prepare(new(), null);
        string text = File.ReadAllText(path);
        try { return Prepare(JsonSerializer.Deserialize<Configuration>(text) ?? new(), text); }
        catch (Exception error) when (recover && error is JsonException or ArgumentException or FormatException or InvalidOperationException or NotSupportedException)
        {
            // A damaged file must not stop ClawPal from starting. Keep it for inspection, then pair again.
            string aside = path + ".damaged-" + DateTime.Now.ToString("yyyyMMdd-HHmmss");
            File.Move(path, aside, true);
            Recovered = true;
            Log.Write($"Configuration was unreadable ({error.GetType().Name}); moved it to {Path.GetFileName(aside)} and returned to setup.");
            return Prepare(new(), null);
        }
    }

    private static Configuration Prepare(Configuration config, string? saved)
    {
        // A restored backup from another Windows account or PC cannot be decrypted here; treat it as unpaired so setup can re-pair.
        if (config.ProtectedToken.Length > 0)
            try { config.Token = SecretProtection.Unprotect(config.ProtectedToken); }
            catch (Exception e) when (e is System.ComponentModel.Win32Exception or FormatException) { config.Token = ""; config.SetupComplete = false; Log.Write("Saved pairing could not be decrypted on this account; setup is required."); }
        if(saved is not null) {
            using var document=JsonDocument.Parse(saved);
            if(!document.RootElement.TryGetProperty(nameof(SetupComplete),out _) && config.Token.Length==64) config.SetupComplete=true;
        }
        config.DisplaySettings = (config.DisplaySettings ?? DeviceSettings.FromConfiguration(config)).Upgrade();
        config.CompanionLanguage=L.Normalize(config.CompanionLanguage);
        config.DisplaySettings=config.DisplaySettings with {Language=L.Normalize(config.DisplaySettings.Language)};
        // Everyone starts with the starter deck; one that no longer validates is replaced rather than sent.
        try { config.Shortcuts?.Validate(); }
        catch (Exception error) when (error is ArgumentException or NullReferenceException) { Log.Write("Shortcuts were invalid and were reset: " + error.GetType().Name); config.Shortcuts=null; }
        config.Shortcuts ??= ShortcutDeck.Starter(config.DisplaySettings.Language);
        return config;
    }

    public void Pair(string tokenFile, string deviceId) => PairValue(File.ReadAllText(tokenFile).Trim(), deviceId);
    public void PairValue(string token, string deviceId)
    {
        if (!Protocol.IsLowerHex(token, 64)) throw new ArgumentException(L.Text("the_pairing_token_must_be_64_lowercase_hexadecimal_characters"));
        if (!Protocol.IsLowerHex(deviceId, 12)) throw new ArgumentException(L.Text("the_device_id_must_be_12_lowercase_hexadecimal_characters"));
        Token = token;
        ProtectedToken = SecretProtection.Protect(token);
        DeviceId = deviceId;
        LastAddress = null;
        Save();
    }

    private readonly object gate = new();
    public void Save()
    {
        lock (gate)
        {
            Directory.CreateDirectory(DirectoryPath);
            var temporary = ConfigPath + ".tmp";
            File.WriteAllText(temporary, JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true }));
            File.Move(temporary, ConfigPath, true);
        }
    }
}

internal static class SecretProtection
{
    [StructLayout(LayoutKind.Sequential)] private struct Blob { public int Length; public IntPtr Data; }
    [DllImport("crypt32.dll", SetLastError = true, CharSet = CharSet.Unicode)] private static extern bool CryptProtectData(ref Blob input, string? description, IntPtr entropy, IntPtr reserved, IntPtr prompt, int flags, out Blob output);
    [DllImport("crypt32.dll", SetLastError = true, CharSet = CharSet.Unicode)] private static extern bool CryptUnprotectData(ref Blob input, IntPtr description, IntPtr entropy, IntPtr reserved, IntPtr prompt, int flags, out Blob output);
    [DllImport("kernel32.dll")] private static extern IntPtr LocalFree(IntPtr pointer);
    public static string Protect(string text) => Convert.ToBase64String(Transform(Encoding.UTF8.GetBytes(text), true));
    public static string Unprotect(string text) => Encoding.UTF8.GetString(Transform(Convert.FromBase64String(text), false));
    internal static byte[] UnprotectBytes(byte[] bytes) => Transform(bytes, false);
    private static byte[] Transform(byte[] bytes, bool protect)
    {
        var input = new Blob { Length = bytes.Length, Data = Marshal.AllocHGlobal(bytes.Length) };
        Blob output = default;
        try
        {
            Marshal.Copy(bytes, 0, input.Data, bytes.Length);
            bool ok = protect ? CryptProtectData(ref input, "ClawPal pairing", IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 1, out output) : CryptUnprotectData(ref input, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 1, out output);
            if (!ok) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            var result = new byte[output.Length]; Marshal.Copy(output.Data, result, 0, result.Length); return result;
        }
        finally { Marshal.FreeHGlobal(input.Data); if (output.Data != IntPtr.Zero) LocalFree(output.Data); }
    }
}

public static class Startup
{
    private const string RegistryPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
    public static string InstalledPath => BuddyPaths.InstalledExecutable(WindowsFolders.Profile);
    public static string ShortcutPath => Path.Combine(WindowsFolders.Startup, "ClawPal.lnk");
    public static string StartMenuPath => Path.Combine(WindowsFolders.Programs, "ClawPal.lnk");
    private const string SetAsidePrefix = "app.old-";
    // A deleted file that another process still holds stays listed but cannot run until that
    // handle closes, which can be hours. Moving its folder aside lets setup install a fresh copy.
    internal static bool SetAsideBrokenInstall()
    {
        string app = Path.GetDirectoryName(InstalledPath)!;
        try { Directory.Move(app, Path.Combine(Path.GetDirectoryName(app)!, SetAsidePrefix + DateTime.Now.ToString("yyyyMMdd-HHmmss"))); return true; }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return false; }
    }
    internal static void DeleteSetAsideInstalls()
    {
        string data = Path.GetDirectoryName(Path.GetDirectoryName(InstalledPath)!)!;
        if (!Directory.Exists(data)) return;
        foreach (var folder in Directory.GetDirectories(data, SetAsidePrefix + "*"))
            try { Directory.Delete(folder, true); } catch (IOException) { } catch (UnauthorizedAccessException) { }
    }
    public static bool Enabled
    {
        get
        {
            if (!File.Exists(InstalledPath) || !File.Exists(ShortcutPath)) return false;
            object? shell = null, shortcut = null;
            try
            {
                shell = CreateShell();
                shortcut = ((dynamic)shell).CreateShortcut(ShortcutPath);
                return StartupContract.ValidStartupLink((string)((dynamic)shortcut).TargetPath, (string)((dynamic)shortcut).Arguments, InstalledPath, true);
            }
            catch (Exception error) when (error is COMException or IOException or UnauthorizedAccessException or System.Security.SecurityException) { return false; }
            finally { Release(shortcut); Release(shell); }
        }
    }
    public static void Set(bool enabled)
    {
        // Save the replacement before removing our legacy Run entry. Do not touch
        // Windows StartupApproved settings or other applications' registration.
        if (enabled) CreateShortcut(ShortcutPath, StartupContract.StartupArgument);
        else if (File.Exists(ShortcutPath)) File.Delete(ShortcutPath);
        using var key = Registry.CurrentUser.OpenSubKey(RegistryPath, writable: true);
        key?.DeleteValue("ClawPal", false);
        Log.Write(enabled ? "Windows startup shortcut enabled." : "Windows startup shortcut disabled.");
    }
    public static void CreateStartMenuShortcut() => CreateShortcut(StartMenuPath, "");

    private static object CreateShell() => Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", throwOnError: true)!)
        ?? throw new COMException(L.Text("windows_shortcut_service_unavailable"));
    private static void CreateShortcut(string path, string arguments)
    {
        if (!File.Exists(InstalledPath)) throw new FileNotFoundException(L.Text("install_clawpal_before_creating_its_shortcuts"), InstalledPath);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        object? shell = null, shortcut = null;
        try
        {
            // WScript.Shell shortcut properties are documented by Microsoft:
            // learn.microsoft.com/troubleshoot/windows-client/admin-development/create-desktop-shortcut-with-wsh
            shell = CreateShell();
            shortcut = ((dynamic)shell).CreateShortcut(path);
            dynamic link = shortcut;
            link.TargetPath = InstalledPath;
            link.WorkingDirectory = Path.GetDirectoryName(InstalledPath)!;
            link.Arguments = arguments;
            link.WindowStyle = 7;
            link.Description = L.Text("clawpal_tray_companion");
            link.IconLocation = InstalledPath + ",0";
            link.Save();
            if (!File.Exists(path)) throw new IOException(L.Text("windows_did_not_create_the_clawpal_shortcut"));
        }
        finally { Release(shortcut); Release(shell); }
    }
    private static void Release(object? value) { if (value is not null && Marshal.IsComObject(value)) Marshal.FinalReleaseComObject(value); }
}

public static class Log
{
    private static readonly object Gate = new();
    public static string PathName => Path.Combine(Configuration.DirectoryPath, "companion.log");
    public static void Write(string message)
    {
        try
        {
            lock (Gate)
            {
                Directory.CreateDirectory(Configuration.DirectoryPath);
                if (File.Exists(PathName) && new FileInfo(PathName).Length > 1_000_000) File.Move(PathName, PathName + ".old", true);
                File.AppendAllText(PathName, $"{DateTimeOffset.Now:O} {message}{Environment.NewLine}");
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
