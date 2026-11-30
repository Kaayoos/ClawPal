using System.Net;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Encodings.Web;

namespace ClawPal.Companion;

public static class Protocol
{
    public const int DiscoveryPort = 42170;
    public const int MonitorPort = 42171;
    // Display app IDs that a "focus" control may name.
    public const int CodexApp = 4, ClaudeApp = 7;
    // A "shortcut" control names a Shortcuts tile as (deck revision << 5) | slot.
    public const int ShortcutSlots = 16, ShortcutMaxRev = 0xFFFF;
    public static (int Rev, int Slot) ShortcutTarget(int value) => (value >> 5, value & 31);
    public static int ShortcutValue(int rev, int slot) => (rev << 5) | slot;
    // This JSON is carried as WebSocket data, never embedded in HTML. Keep Unicode
    // as UTF-8 so bounded media strings remain compact for the 4096-byte device limit.
    public static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
    public static string NewNonce() => Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
    public static byte[] DiscoveryRequest(string nonce) => Encoding.ASCII.GetBytes("BUDDYOS_DISCOVER_V1 " + nonce);

    public static string Proof(string token, string nonce, string id) =>
        Convert.ToHexString(HMACSHA256.HashData(Encoding.UTF8.GetBytes(token), Encoding.UTF8.GetBytes($"{nonce}|{id}|{MonitorPort}"))).ToLowerInvariant();
    // Protocol 2 hellos also carry a fresh challenge for signed requests; the proof covers it.
    public static string Proof(string token, string nonce, string id, string challenge) =>
        Convert.ToHexString(HMACSHA256.HashData(Encoding.UTF8.GetBytes(token), Encoding.UTF8.GetBytes($"{nonce}|{id}|{MonitorPort}|{challenge}"))).ToLowerInvariant();

    public static DeviceEndpoint? ValidateHello(ReadOnlySpan<byte> payload, IPAddress sender, string token, string nonce, string expectedId)
    {
        if (payload.Length > 1024 || !IsLanAddress(sender)) return null;
        try
        {
            using var doc = JsonDocument.Parse(payload.ToArray());
            var root = doc.RootElement;
            var id = root.GetProperty("id").GetString();
            var proof = root.GetProperty("proof").GetString();
            int version = root.GetProperty("v").GetInt32();
            string? challenge = version == 2 ? root.GetProperty("challenge").GetString() : null;
            if (root.GetProperty("type").GetString() != "buddy.hello" || version is not (1 or 2) || (version == 2 && !IsLowerHex(challenge, 32)) ||
                root.GetProperty("port").GetInt32() != MonitorPort || root.GetProperty("nonce").GetString() != nonce ||
                !IsLowerHex(id, 12) || (!string.IsNullOrEmpty(expectedId) && id != expectedId) || !IsLowerHex(proof, 64)) return null;
            var supplied = Convert.FromHexString(proof!);
            var actual = Convert.FromHexString(challenge is null ? Proof(token, nonce, id!) : Proof(token, nonce, id!, challenge));
            return CryptographicOperations.FixedTimeEquals(supplied, actual) ? new DeviceEndpoint(sender, id!, challenge) : null;
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException or KeyNotFoundException or FormatException or OverflowException) { return null; }
    }

    public static bool IsLowerHex(string? value, int length) => value?.Length == length && value.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f');
    /* A plugin id (docs/PLUGINS.md): 2 to 13 of a-z, 0-9 and _, starting with a letter. Its app key is "p_" + id. */
    public static bool IsPluginId(string? value) => value is { Length: >= 2 and <= 13 } && value[0] is >= 'a' and <= 'z' &&
        value.All(c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '_');
    public static long? ParseAcknowledgement(ReadOnlySpan<byte> payload)
    {
        if (payload.Length > 4096) return null;
        try
        {
            using var document = JsonDocument.Parse(payload.ToArray());
            var root = document.RootElement;
            if (root.GetProperty("type").GetString() != "buddy.ack" || root.GetProperty("v").GetInt32() != 1 ||
                !root.GetProperty("seq").TryGetInt64(out var sequence) || sequence < 0) return null;
            return sequence;
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException or KeyNotFoundException or FormatException or OverflowException) { return null; }
    }
    public static DeviceControl? ParseControl(ReadOnlySpan<byte> payload)
    {
        if (payload.Length > 512) return null;
        try
        {
            using var document = JsonDocument.Parse(payload.ToArray());
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return null;
            var fields = new HashSet<string>(StringComparer.Ordinal);
            foreach (var field in root.EnumerateObject())
                if (field.Name is not ("type" or "v" or "id" or "action" or "value") || !fields.Add(field.Name)) return null;
            bool valued = fields.Contains("value");
            if (fields.Count != (valued ? 5 : 4) || root.GetProperty("type").GetString() != "buddy.control" ||
                root.GetProperty("v").GetInt32() != 1 || !root.GetProperty("id").TryGetInt32(out var id) || id <= 0) return null;
            var action = root.GetProperty("action").GetString();
            // Seek (seconds), volume (percent), focus (app ID), shortcut (deck and tile), the mixer
            // actions (channel and level, or channel and mute) and pin_remove (pin ID) carry a value;
            // toggles and pin_clear never do.
            if (valued != (action is "seek" or "volume" or "focus" or "shortcut" or "mixer_volume" or "mixer_mute" or "pin_remove")) return null;
            int value = 0;
            if (valued && (!root.GetProperty("value").TryGetInt32(out value) || value < 0 ||
                value > (action == "volume" ? 100 : action == "shortcut" ? ShortcutValue(ShortcutMaxRev, ShortcutSlots - 1) :
                    action == "mixer_volume" ? MixerContract.VolumeValue(MixerContract.MaxId, 100) :
                    action == "mixer_mute" ? MixerContract.MuteValue(MixerContract.MaxId, true) :
                    action == "pin_remove" ? 255 : 604800))) return null;
            if (action == "focus" && value is not (CodexApp or ClaudeApp)) return null;
            if (action == "shortcut" && (ShortcutTarget(value).Rev < 1 || ShortcutTarget(value).Slot >= ShortcutSlots)) return null;
            if (action == "mixer_volume" && !MixerContract.ValidVolume(value)) return null;
            // pin_remove names one pin; pin_clear removes them all.
            if (action == "pin_remove" && !PinContract.ValidRemove(value)) return null;
            return action is "play_pause" or "next" or "previous" or "shuffle" or "repeat" or "mute" or "seek" or "volume" or "focus" or "shortcut" or "mixer_volume" or "mixer_mute" or "pin_remove" or "pin_clear" ?
                new DeviceControl(id, action, value) : null;
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException or KeyNotFoundException or FormatException or OverflowException) { return null; }
    }
    // GET /clock answers {"ms":<the display's milliseconds since start, 0..2^32-1>}.
    public static uint? ParseClock(ReadOnlySpan<byte> payload)
    {
        if (payload.Length > 256) return null;
        try
        {
            using var document = JsonDocument.Parse(payload.ToArray());
            return document.RootElement.ValueKind == JsonValueKind.Object && document.RootElement.TryGetProperty("ms", out var ms) &&
                ms.TryGetUInt32(out var value) ? value : null;
        }
        catch (JsonException) { return null; }
    }
    public static bool IsLanAddress(IPAddress address)
    {
        var b = address.GetAddressBytes();
        return b.Length == 4 && (b[0] == 10 || (b[0] == 172 && b[1] is >= 16 and <= 31) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254));
    }
}

public sealed class Acknowledgements
{
    private readonly object gate = new();
    private readonly HashSet<long> sent = new();
    private long lastAcknowledged = -1;
    public void RecordSent(long sequence) { lock (gate) sent.Add(sequence); }
    public bool Accept(ReadOnlySpan<byte> payload)
    {
        var parsed = Protocol.ParseAcknowledgement(payload);
        if (parsed is not { } sequence) return false;
        lock (gate)
        {
            if (sequence <= lastAcknowledged || !sent.Contains(sequence)) return false;
            lastAcknowledged = sequence;
            sent.RemoveWhere(value => value <= sequence);
            return true;
        }
    }
}

public sealed class TextMessageBuffer
{
    private readonly MemoryStream contents = new();
    public byte[]? AddFrame(ReadOnlySpan<byte> payload, WebSocketMessageType type, bool endOfMessage)
    {
        if (type == WebSocketMessageType.Close) throw new IOException("Buddy closed its connection before acknowledging telemetry.");
        if (type != WebSocketMessageType.Text) throw new IOException("Buddy sent a non-text acknowledgement.");
        if (contents.Length + payload.Length > 4096) throw new IOException("Buddy sent an oversized acknowledgement.");
        contents.Write(payload);
        if (!endOfMessage) return null;
        var message = contents.ToArray();
        contents.SetLength(0);
        return message;
    }
}

// Challenge is set for displays that accept signed requests (see DeviceAuth).
public sealed record DeviceEndpoint(IPAddress Address, string Id, string? Challenge = null);
public sealed record CpuStats(double? Usage, double? Temperature, string Name);
public sealed record GpuStats(double? Usage, double? Temperature, double? VramUsedMb, double? VramTotalMb, string Name);
public sealed record MemoryStats(double UsedMb, double TotalMb, double Usage);
public sealed record NetworkStats(double RxBps, double TxBps);
public sealed record PcStats(string Type, int V, long Seq, string Hostname, long Timestamp, CpuStats Cpu, GpuStats Gpu, MemoryStats Memory, NetworkStats Network, long UptimeS,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] MusicStats? Music = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] CodexStats? Codex = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] CodexStats? Claude = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] GameStats? Game = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] bool? AutoOpenApps = null,
    // Locked or about to sleep; omitted otherwise. The display then naps instead of reporting offline.
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] bool? Away = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ShortcutStats? Shortcuts = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] MixerStats? Mixer = null,
    // The Printer app's 3D printers (PrinterContract.cs); omitted while that app is off.
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] PrinterStats? Printer = null,
    // Which apps open themselves on the display; auto_open_apps says whether any does, for older firmware.
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] AutoOpenChoice? AutoOpen = null,
    // Screen Pin's pins (ScreenPinContract.cs); omitted while the Pins app is off.
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] PinStats? Pins = null)
{
    /* Sections from app modules (DisplayApp.Telemetry), each under its app's key after the fields
       above. A display that doesn't know an app ignores its section. */
    [JsonExtensionData] public Dictionary<string, JsonElement>? Sections { get; init; }
}
/* The apps that open on the display by themselves, one choice per app key (telemetry's auto_open).
   Each app's switch lives in its module (Apps/); an app never chosen for opens by itself, as the
   Printer and Pins apps always have. Pins open for a pin the user has just made. */
[JsonConverter(typeof(AutoOpenChoiceConverter))]
public sealed class AutoOpenChoice : IEquatable<AutoOpenChoice>
{
    // The apps older firmware's single auto_open_apps switch covers. Frozen: later apps are not in it.
    public static readonly string[] Original = ["music", "codex", "claude", "printer"];
    private readonly SortedDictionary<string, bool> choices = new(StringComparer.Ordinal);
    public AutoOpenChoice(IEnumerable<KeyValuePair<string, bool>> values) { foreach (var (key, on) in values) choices[key] = on; }
    public AutoOpenChoice(bool Music, bool Codex, bool Claude, bool Printer = true, bool Pins = true)
        : this(new Dictionary<string, bool> { ["music"] = Music, ["codex"] = Codex, ["claude"] = Claude, ["printer"] = Printer, ["pins"] = Pins }) { }
    public bool this[string key] => !choices.TryGetValue(key, out var on) || on;
    public IReadOnlyDictionary<string, bool> Choices => choices;
    public bool Music => this["music"];
    public bool Codex => this["codex"];
    public bool Claude => this["claude"];
    public bool Printer => this["printer"];
    public bool Pins => this["pins"];
    public AutoOpenChoice With(string key, bool on) => new(choices.Where(c => c.Key != key).Append(new(key, on)));
    /* Every app in `keys` gets a choice, its default for one never made. */
    public AutoOpenChoice Including(IEnumerable<string> keys) => new(choices.Concat(keys.Where(k => !choices.ContainsKey(k)).Select(k => new KeyValuePair<string, bool>(k, true))));
    public static AutoOpenChoice All(bool on) => new(on, on, on, on);
    // Older firmware reads only auto_open_apps and opens every app on it, so a new pin, which only
    // the Pins app understands, never turns it on; nor does any app added since.
    public bool Any => Original.Any(key => this[key]);
    public bool Equals(AutoOpenChoice? other) => other is not null && choices.Count == other.choices.Count && choices.All(c => other.choices.TryGetValue(c.Key, out var on) && on == c.Value);
    public override bool Equals(object? other) => Equals(other as AutoOpenChoice);
    public override int GetHashCode() => choices.Aggregate(0, (hash, c) => HashCode.Combine(hash, c.Key, c.Value));
    public static bool operator ==(AutoOpenChoice? a, AutoOpenChoice? b) => a is null ? b is null : a.Equals(b);
    public static bool operator !=(AutoOpenChoice? a, AutoOpenChoice? b) => !(a == b);
}
/* {"music":true,"codex":false,...} on the wire; {"Music":true,...} in the PC app's own settings, as
   earlier versions saved it. Reading starts from the original five, so a choice saved before the
   Printer or Pins app keeps them opening by themselves. */
internal sealed class AutoOpenChoiceConverter : JsonConverter<AutoOpenChoice>
{
    public override AutoOpenChoice Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        if (reader.TokenType != JsonTokenType.StartObject) throw new JsonException();
        var values = new Dictionary<string, bool> { ["music"] = false, ["codex"] = false, ["claude"] = false, ["printer"] = true, ["pins"] = true };
        while (reader.Read() && reader.TokenType != JsonTokenType.EndObject)
        {
            string key = (reader.GetString() ?? "").ToLowerInvariant();
            reader.Read();
            if (reader.TokenType is not (JsonTokenType.True or JsonTokenType.False)) throw new JsonException();
            values[key] = reader.GetBoolean();
        }
        return new AutoOpenChoice(values);
    }
    public override void Write(Utf8JsonWriter writer, AutoOpenChoice value, JsonSerializerOptions options)
    {
        writer.WriteStartObject();
        foreach (var (key, on) in value.Choices)
            writer.WriteBoolean(options.PropertyNamingPolicy is null ? char.ToUpperInvariant(key[0]) + key[1..] : key, on);
        writer.WriteEndObject();
    }
}
// The Audio app's channels: output first, then apps and Windows' sounds, then the microphone.
public sealed record MixerStats(IReadOnlyList<MixerChannel> Channels);
// Kind follows MixerContract; the display names the output, microphone and Windows' sounds itself.
// Color indexes Shortcuts' palette, 0 for the look's accent.
public sealed record MixerChannel(int Id, int Kind,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Name, int Volume,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool Muted = false,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] int Color = 0);
// The Shortcuts deck the display should hold (POST /shortcuts) and which toggle tiles are lit, one bit per slot.
public sealed record ShortcutStats(int Rev, int On);
// Repeat follows MediaPlaybackAutoRepeatMode: 0 off, 1 track, 2 list. ArtColor is
// 0xRRGGBB picked from the album cover, or 0 when the display should keep its accent.
// Source names the player; ArtId names the cover uploaded to POST /art, 0 when none.
public sealed record MusicStats(bool Running, bool Available, string Title, string Artist, string Album, bool Playing,
    long PositionS, long DurationS, bool CanPlayPause, bool CanNext, bool CanPrevious, int ControlId = 0, bool ControlOk = false, string ControlError = "",
    bool CanShuffle = false, bool Shuffle = false, bool CanRepeat = false, int Repeat = 0, bool CanSeek = false,
    bool CanVolume = false, int Volume = 0, bool Muted = false, int ArtColor = 0, string Source = "", int ArtId = 0,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] LyricsStats? Lyrics = null);
// Synced lyrics, present only while they are switched on in the PC app. Id names the document
// uploaded to POST /lyrics (0 while there is none). State is a LyricsContract.Wire name. The
// reference point says the track was at PosMs when the display's own clock (GET /clock) read
// AtMs; the display counts on from there while Playing. Anchor rises with each new point, and
// is 0 until the PC has measured the display's clock. AutoOpen asks the display to open its
// Lyrics view by itself when a new song has lyrics; it is left out while off.
public sealed record LyricsStats(int Id, string State, int Anchor, long PosMs, uint AtMs, bool Playing,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool AutoOpen = false);
public sealed record DeviceControl(int Id, string Action, int Value = 0);
public sealed record MusicControlResult(int Id, bool Ok, string Error);

// The display's Audio app, seen from the PC: the default output, Windows' own sounds, every app
// with an entry in the Windows volume mixer and the default microphone. Each channel gets an ID
// that stays put while its app runs, so a fader on the display names one channel. The display
// only ever sends an ID with a level or a mute; it never names a process.
public static class MixerContract
{
    public const int Output = 0, Mic = 1, System = 2, App = 3;
    // IDs 0-2 are the fixed channels; apps count up from FirstApp.
    public const int OutputId = 0, MicId = 1, SystemId = 2, FirstApp = 3, MaxId = 255;
    public const int MaxChannels = 10, MaxNameBytes = 31;
    // Shortcuts' palette (shortcuts/shortcuts.json): 0 follows the look's accent.
    public const int Accent = 0, Teal = 5, Grey = 9;
    internal static readonly (int Index, double Hue)[] Palette = [(1, 0), (2, 29), (3, 43), (4, 142), (5, 174), (6, 212), (7, 255), (8, 335)];

    public static (int Id, int Percent) Volume(int value) => (value >> 7, value & 127);
    public static (int Id, bool Muted) Mute(int value) => (value >> 1, (value & 1) != 0);
    public static int VolumeValue(int id, int percent) => (id << 7) | percent;
    public static int MuteValue(int id, bool muted) => (id << 1) | (muted ? 1 : 0);
    public static bool ValidVolume(int value) => value >= 0 && Volume(value).Id <= MaxId && Volume(value).Percent <= 100;
    public static bool ValidMute(int value) => value >= 0 && Mute(value).Id <= MaxId;

    // An app without an icon still gets a steady colour of its own.
    public static int ColorFor(string name)
    {
        uint hash = 2166136261;
        foreach (char c in name.ToLowerInvariant()) hash = (hash ^ c) * 16777619;
        return Palette[hash % (uint)Palette.Length].Index;
    }

    public static int Nearest(double hue)
    {
        static double Distance(double a, double b) { double d = Math.Abs(a - b) % 360; return Math.Min(d, 360 - d); }
        return Palette.MinBy(p => Distance(p.Hue, hue)).Index;
    }

    // Keeps the output, the microphone and as many apps as fit; apps playing now come first.
    public static List<MixerChannel> Limit(IEnumerable<MixerChannel> channels, ISet<int> active)
    {
        var all = channels.ToList();
        var output = all.Where(c => c.Kind == Output).Take(1).ToList();
        var mic = all.Where(c => c.Kind == Mic).Take(1).ToList();
        int room = MaxChannels - output.Count - mic.Count;
        var others = all.Where(c => c.Kind is System or App)
            .OrderByDescending(c => active.Contains(c.Id)).ThenBy(c => c.Kind == System).ThenBy(c => c.Id)
            .Take(room).OrderBy(c => c.Kind == System).ThenBy(c => c.Id);
        return [.. output, .. others, .. mic];
    }
}

public sealed class ControlSequence
{
    private int lastId;
    public bool Accept(DeviceControl command)
    {
        if (command.Id <= lastId) return false;
        lastId = command.Id;
        return true;
    }
}

public static class MusicContract
{
    public static bool IsSpotifySession(string? appId) =>
        string.Equals(appId, "Spotify.exe", StringComparison.OrdinalIgnoreCase) ||
        (appId?.StartsWith("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!", StringComparison.OrdinalIgnoreCase) == true && appId.Length > "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!".Length);

    // Windows media sessions identify players by AppUserModelID; these are the common ones.
    private static readonly (string Id, string Name)[] KnownPlayers =
    [
        ("AppleInc.AppleMusicWin_", "Apple Music"), ("AppleInc.iTunes_", "iTunes"), ("Microsoft.ZuneMusic_", "Media Player"),
        ("Microsoft.ZuneVideo_", "Films & TV"), ("308046B0AF4A39CB", "Firefox"), ("MSEdge", "Edge"),
        ("chrome.exe", "Chrome"), ("msedge.exe", "Edge"), ("firefox.exe", "Firefox"), ("brave.exe", "Brave"), ("opera.exe", "Opera"),
        ("vivaldi.exe", "Vivaldi"), ("TIDAL.exe", "TIDAL"), ("Deezer.exe", "Deezer"), ("Amazon Music.exe", "Amazon Music"),
        ("iTunes.exe", "iTunes"), ("vlc.exe", "VLC"), ("foobar2000.exe", "foobar2000"), ("MusicBee.exe", "MusicBee"),
        ("AIMP.exe", "AIMP"), ("Winamp.exe", "Winamp"), ("YouTube Music.exe", "YouTube Music"),
    ];

    public static string SourceName(string? appId)
    {
        if (string.IsNullOrWhiteSpace(appId)) return "";
        if (IsSpotifySession(appId)) return "Spotify";
        string id = appId.Trim();
        foreach (var (known, player) in KnownPlayers)
            if (known.EndsWith(".exe") ? id.Equals(known, StringComparison.OrdinalIgnoreCase) || id.EndsWith("\\" + known, StringComparison.OrdinalIgnoreCase)
                : id.StartsWith(known, StringComparison.OrdinalIgnoreCase)) return player;
        // Win32 players report their executable; packaged ones "Publisher.Name_hash!Entry".
        string name = Path.GetFileName(id.Replace('/', '\\'));
        if (name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) name = name[..^4];
        else if (name.IndexOf('_') is > 0 and var end) name = name[..end].Split('.').Last();
        return LimitText(name, 31);
    }

    // The volume mixer lists Win32 players by process; packaged and browser-tab identities are not mapped.
    public static string? ProcessName(string? appId)
    {
        if (IsSpotifySession(appId)) return "Spotify";
        if (string.IsNullOrWhiteSpace(appId) || !appId.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) return null;
        string name = Path.GetFileNameWithoutExtension(appId.Replace('/', '\\'));
        return name.Length > 0 ? name : null;
    }

    public static string LimitText(string? text, int maxUtf8Bytes)
    {
        if (string.IsNullOrEmpty(text)) return "";
        var result = new StringBuilder();
        int bytes = 0;
        foreach (var raw in text.EnumerateRunes())
        {
            var rune = Rune.IsControl(raw) || raw.Value is 0x2028 or 0x2029 ? new Rune(' ') : raw;
            if (bytes + rune.Utf8SequenceLength > maxUtf8Bytes) break;
            result.Append(rune.ToString());
            bytes += rune.Utf8SequenceLength;
        }
        return result.ToString().Trim();
    }

    public static long Seconds(double value) => double.IsFinite(value) ? (long)Math.Clamp(Math.Floor(value), 0, 604800) : 0;

    // Picks the dominant vivid hue of a small BGRA cover thumbnail and lifts it into a
    // range that reads on the display's dark background. Grey covers return 0.
    public static int AccentColor(ReadOnlySpan<byte> bgra)
    {
        int pixels = bgra.Length / 4;
        if (pixels == 0) return 0;
        Span<double> bins = stackalloc double[12 * 4];
        double total = 0;
        for (int i = 0; i < pixels * 4; i += 4)
        {
            double b = bgra[i] / 255.0, g = bgra[i + 1] / 255.0, r = bgra[i + 2] / 255.0, alpha = bgra[i + 3] / 255.0;
            double max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b)), chroma = max - min;
            // Vivid mid-tones count most; highlights, shadows and greys barely register.
            double weight = chroma * chroma * (1 - Math.Abs(max + min - 1)) * alpha;
            if (weight <= 0) continue;
            int bin = (int)(Hue(r, g, b, max, chroma) * 2) % 12;
            bins[bin * 4] += weight; bins[bin * 4 + 1] += r * weight; bins[bin * 4 + 2] += g * weight; bins[bin * 4 + 3] += b * weight;
            total += weight;
        }
        if (total < pixels * 0.004) return 0;
        int best = 0;
        for (int bin = 1; bin < 12; ++bin) if (bins[bin * 4] > bins[best * 4]) best = bin;
        double weightSum = bins[best * 4], red = bins[best * 4 + 1] / weightSum, green = bins[best * 4 + 2] / weightSum, blue = bins[best * 4 + 3] / weightSum;
        double high = Math.Max(red, Math.Max(green, blue)), low = Math.Min(red, Math.Min(green, blue)), lightness = (high + low) / 2;
        double saturation = high == low ? 0 : (high - low) / (1 - Math.Abs(2 * lightness - 1));
        double hue = Hue(red, green, blue, high, high - low);
        return Rgb(hue, Math.Clamp(saturation, 0.5, 0.85), Math.Clamp(lightness, 0.58, 0.7));
    }

    // BGRA8 to RGB565 little-endian, the display's native pixel format.
    public static byte[] Rgb565(ReadOnlySpan<byte> bgra)
    {
        var result = new byte[bgra.Length / 4 * 2];
        for (int i = 0, o = 0; i + 3 < bgra.Length; i += 4, o += 2)
        {
            int value = (bgra[i + 2] >> 3) << 11 | (bgra[i + 1] >> 2) << 5 | bgra[i] >> 3;
            result[o] = (byte)value;
            result[o + 1] = (byte)(value >> 8);
        }
        return result;
    }

    // A stable positive ID for a cover's pixels, so the display only redraws a new cover.
    public static int CoverId(ReadOnlySpan<byte> pixels)
    {
        int id = BitConverter.ToInt32(SHA256.HashData(pixels)) & int.MaxValue;
        return id == 0 ? 1 : id;
    }

    private static double Hue(double r, double g, double b, double max, double chroma)
    {
        if (chroma <= 0) return 0;
        double hue = max == r ? (g - b) / chroma : max == g ? (b - r) / chroma + 2 : (r - g) / chroma + 4;
        return hue < 0 ? hue + 6 : hue;
    }

    private static int Rgb(double hue, double saturation, double lightness)
    {
        double chroma = (1 - Math.Abs(2 * lightness - 1)) * saturation, x = chroma * (1 - Math.Abs(hue % 2 - 1)), m = lightness - chroma / 2;
        (double r, double g, double b) = (int)hue switch { 0 => (chroma, x, 0.0), 1 => (x, chroma, 0.0), 2 => (0.0, chroma, x), 3 => (0.0, x, chroma), 4 => (x, 0.0, chroma), _ => (chroma, 0.0, x) };
        int Channel(double value) => (int)Math.Round(Math.Clamp(value + m, 0, 1) * 255);
        return Channel(r) << 16 | Channel(g) << 8 | Channel(b);
    }
}

public static class CounterMath
{
    public static double? CpuUsage(ulong previousIdle, ulong previousKernel, ulong previousUser, ulong idle, ulong kernel, ulong user)
    {
        if (idle < previousIdle || kernel < previousKernel || user < previousUser) return null;
        var total = (double)(kernel - previousKernel) + (user - previousUser);
        return total <= 0 ? null : Math.Round(Math.Clamp((total - (idle - previousIdle)) / total * 100, 0, 100), 1);
    }

    public static double BytesPerSecond(long previous, long current, double elapsed) =>
        current < previous || previous < 0 || elapsed <= 0 || !double.IsFinite(elapsed) ? 0 : Math.Round((current - previous) / elapsed, 1);
}
