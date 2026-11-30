using System.Globalization;
using System.Text;
using System.Text.Json;

namespace ClawPal.Companion;

/* Plugin packages and the display's plugin list (docs/PLUGINS.md), kept free of Windows APIs and
   strings so the protocol tests can run them. Plugins.cs talks to the display. */
internal sealed record PluginPackage(string Id, string Name, string Version, string Author, string Api, bool Signed, byte[] Data)
{
    /* What the author declares; nothing enforces it (docs/PLUGINS.md). */
    public string[] Permissions { get; init; } = [];
    public PluginDomain[] Domains { get; init; } = [];
}

/* A host a plugin says it connects to, and why. */
internal sealed record PluginDomain(string Host, string Why);

/* Text in the two languages the display has; English stands in for a missing Polish. */
internal sealed record PluginText(string En, string Pl)
{
    internal static readonly PluginText Empty = new("", "");
    internal string In(string language) => language == "pl" && Pl.Length > 0 ? Pl : En;
}

internal sealed record PluginChoice(string Value, PluginText Label);

/* One of a plugin's settings, from its manifest, with the value the display keeps for it now.
   Values are text as the display stores them: a switch is "1" or "0", a number is decimal. */
internal sealed record PluginSetting(string Key, string Type, PluginText Label, string Value, string Default)
{
    public PluginChoice[] Choices { get; init; } = [];
    public long Min { get; init; }
    public long Max { get; init; }
    public int MaxLength { get; init; } = 32;
}

internal sealed record PluginInfo(string Id, string Name, string Version, string State, bool Verified, string Error, string Missing)
{
    /* How settings and the display's shell name the app: "p_" and the id. */
    public string Key => "p_" + Id;
    public PluginText Names { get; init; } = PluginText.Empty;
    public PluginText Description { get; init; } = PluginText.Empty;
    public string Author { get; init; } = "";
    public bool Trusted { get; init; }
    /* The ELF's and the whole package's bytes on the display. */
    public long Size { get; init; }
    public long Package { get; init; }
    /* Line art on the 100 x 100 icon grid: lines x1 y1 x2 y2, boxes x y w h radius. */
    public int[][] Lines { get; init; } = [];
    public int[][] Boxes { get; init; } = [];
    public PluginSetting[] Settings { get; init; } = [];
    public string[] Permissions { get; init; } = [];
    public PluginDomain[] Domains { get; init; } = [];
    public string DisplayName(string language) => Names.In(language) is { Length: > 0 } name ? name : Name;
}

/* What the display's plugin storage holds: slots and the bytes their packages take. Older
   firmware doesn't report the bytes; they are then added up from the list. */
internal sealed record PluginStorage(int Slots, int Used, long Bytes, long Capacity, long MaxPackage, bool Developer, string Api)
{
    internal static readonly PluginStorage None = new(0, 0, 0, 0, PluginContract.PackageMax, false, "");
    public int Free => Math.Max(0, Slots - Used);
}

internal sealed record PluginList(PluginStorage Storage, IReadOnlyList<PluginInfo> Plugins);

/* Whether a package fits before anything is sent: room for it in KB, and what is free. */
internal sealed record PluginFit(bool Fits, long NeedKb, long FreeKb);

internal static class PluginContract
{
    internal const int HeaderSize = 20, ManifestMax = 4096, SignatureSize = 64, ElfMin = 52;
    /* A slot is 256 KiB, less its 4 KiB header sector. */
    internal const int PackageMax = 0x40000 - 0x1000;
    /* The display takes at most this much per request. */
    internal const int Chunk = 32768;
    internal const int TextMax = 64;
    private static readonly byte[] Magic = "CLAWPLG1"u8.ToArray();
    /* Setting keys are storage keys on the display: 1 to 15 of a-z, 0-9 and _. */
    private static bool SettingKey(string key) => key.Length is >= 1 and <= 15 && key.All(c => c is (>= 'a' and <= 'z') or (>= '0' and <= '9') or '_');

    /* The package, or null with `problem` naming the string key of why it can never install. The
       display checks everything again, including the ELF's hash and any signature. */
    internal static PluginPackage? Read(byte[] data, out string problem)
    {
        problem = "plugin_not_a_package";
        if (data.Length < HeaderSize || !data.AsSpan(0, 8).SequenceEqual(Magic)) return null;
        if (data.Length > PackageMax) { problem = "plugin_too_large"; return null; }
        uint manifest = BitConverter.ToUInt32(data, 8), signature = BitConverter.ToUInt32(data, 12), elf = BitConverter.ToUInt32(data, 16);
        if (manifest is < 2 or > ManifestMax || signature is not (0 or SignatureSize) || elf < ElfMin ||
            (long)HeaderSize + manifest + signature + elf != data.Length) return null;
        try
        {
            using var json = JsonDocument.Parse(data.AsMemory(HeaderSize, (int)manifest));
            var root = json.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return null;
            string Text(string key) => root.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
            if (!Protocol.IsPluginId(Text("id")) || Text("name").Length == 0 || Text("version").Length == 0) return null;
            problem = "";
            return new(Text("id"), Text("name"), Text("version"), Text("author"), Text("api"), signature == SignatureSize, data)
            {
                Permissions = Words(root, "permissions"), Domains = Hosts(root, "domains"),
            };
        }
        catch (JsonException) { return null; }
    }

    private static string Text(JsonElement e, string key) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
    private static long Number(JsonElement e, string key) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetInt64(out long n) ? n : 0;
    private static bool Flag(JsonElement e, string key) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.True;
    private static PluginText Languages(JsonElement e, string key) =>
        e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.Object ? new(Text(v, "en"), Text(v, "pl")) : PluginText.Empty;
    private static string[] Words(JsonElement e, string key) =>
        e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var list) && list.ValueKind == JsonValueKind.Array
            ? list.EnumerateArray().Where(w => w.ValueKind == JsonValueKind.String).Select(w => w.GetString() ?? "").Where(SettingKey).Distinct().Take(8).ToArray() : [];
    private static PluginDomain[] Hosts(JsonElement e, string key) =>
        e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var list) && list.ValueKind == JsonValueKind.Array
            ? list.EnumerateArray().Select(d => new PluginDomain(Text(d, "host"), Text(d, "why")))
                  .Where(d => d.Host.Length is > 0 and <= 63 && d.Host.All(c => c is (>= 'a' and <= 'z') or (>= '0' and <= '9') or '.' or '-' or '*')).Take(8).ToArray() : [];
    private static int[][] Shapes(JsonElement icon, string key, int width)
    {
        if (icon.ValueKind != JsonValueKind.Object || !icon.TryGetProperty(key, out var list) || list.ValueKind != JsonValueKind.Array) return [];
        var shapes = new List<int[]>();
        foreach (var row in list.EnumerateArray())
        {
            if (row.ValueKind != JsonValueKind.Array || row.GetArrayLength() != width) continue;
            var values = row.EnumerateArray().Select(v => v.ValueKind == JsonValueKind.Number && v.TryGetInt32(out int n) && n is >= 0 and <= 100 ? n : -1).ToArray();
            if (values.All(v => v >= 0)) shapes.Add(values);
        }
        return shapes.ToArray();
    }

    /* The value as the display stores it, from the JSON it reports. */
    private static string Stored(JsonElement e, string key, string type)
    {
        if (e.ValueKind != JsonValueKind.Object || !e.TryGetProperty(key, out var v)) return "";
        return type switch
        {
            "switch" => v.ValueKind == JsonValueKind.True ? "1" : "0",
            "number" => v.ValueKind == JsonValueKind.Number && v.TryGetInt64(out long n) ? n.ToString(CultureInfo.InvariantCulture) : "",
            _ => v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "",
        };
    }

    private static PluginSetting[] Settings(JsonElement p)
    {
        if (!p.TryGetProperty("settings", out var list) || list.ValueKind != JsonValueKind.Array) return [];
        var settings = new List<PluginSetting>();
        foreach (var s in list.EnumerateArray())
        {
            string key = Text(s, "key"), type = Text(s, "type");
            /* A kind of setting this PC app doesn't know is left for a newer one. */
            if (!SettingKey(key) || type is not ("switch" or "choice" or "number" or "text") || settings.Any(x => x.Key == key)) continue;
            var choices = s.TryGetProperty("choices", out var c) && c.ValueKind == JsonValueKind.Array
                ? c.EnumerateArray().Where(x => Text(x, "value").Length > 0).Select(x => new PluginChoice(Text(x, "value"), Languages(x, "label"))).ToArray() : [];
            if (type == "choice" && choices.Length < 2) continue;
            settings.Add(new(key, type, Languages(s, "label"), Stored(s, "value", type), Stored(s, "default", type))
            {
                Choices = choices, Min = Number(s, "min"), Max = Number(s, "max"),
                MaxLength = (int)Math.Clamp(Number(s, "max_length") is > 0 and var m ? m : 32, 1, TextMax),
            });
        }
        return settings.ToArray();
    }

    /* GET /plugins. */
    internal static PluginList Parse(string json)
    {
        using var document = JsonDocument.Parse(json);
        var root = document.RootElement;
        var list = new List<PluginInfo>();
        if (root.ValueKind != JsonValueKind.Object) return new(PluginStorage.None, list);
        if (root.TryGetProperty("plugins", out var plugins) && plugins.ValueKind == JsonValueKind.Array)
            foreach (var p in plugins.EnumerateArray())
            {
                if (p.ValueKind != JsonValueKind.Object || !Protocol.IsPluginId(Text(p, "id"))) continue;
                var icon = p.TryGetProperty("icon", out var i) ? i : default;
                list.Add(new(Text(p, "id"), Text(p, "name"), Text(p, "version"), Text(p, "state"), Flag(p, "verified"), Text(p, "error"), Text(p, "missing"))
                {
                    Names = Languages(p, "names"), Description = Languages(p, "description"), Author = Text(p, "author"), Trusted = Flag(p, "trusted"),
                    Size = Number(p, "size"), Package = Number(p, "package") is > 0 and var package ? package : Number(p, "size"),
                    Lines = Shapes(icon, "lines", 4), Boxes = Shapes(icon, "boxes", 5), Settings = Settings(p),
                    Permissions = Words(p, "permissions"), Domains = Hosts(p, "domains"),
                });
            }
        int slots = (int)Math.Clamp(Number(root, "slots"), 0, 64);
        long maxPackage = Number(root, "max_package") is > 0 and var max ? max : PackageMax;
        var storage = new PluginStorage(slots, root.TryGetProperty("used", out _) ? (int)Number(root, "used") : list.Count,
            root.TryGetProperty("bytes", out _) ? Number(root, "bytes") : list.Sum(p => p.Package),
            Number(root, "capacity") is > 0 and var capacity ? capacity : slots * maxPackage, maxPackage, Flag(root, "developer"), Text(root, "api"));
        return new(storage, list);
    }

    internal static IReadOnlyList<PluginInfo> ParseList(string json) => Parse(json).Plugins;

    internal static long Kb(long bytes) => (bytes + 1023) / 1024;

    /* A package fits when a slot is free, or when it replaces the installed plugin with its id.
       Free space is whole free slots: a plugin always takes one slot of its own. */
    internal static PluginFit Fit(PluginPackage package, PluginList display)
    {
        long free = display.Storage.Free * display.Storage.MaxPackage;
        bool replaces = display.Plugins.Any(p => p.Id == package.Id);
        return new(package.Data.Length <= display.Storage.MaxPackage && (replaces || display.Storage.Free > 0), Kb(package.Data.Length), free / 1024);
    }

    /* A new value for a setting, from what the user typed or picked: the stored text, or null with
       the reason (a string key) when the display would refuse it. */
    internal static string? Normalize(PluginSetting setting, string input, out string problem)
    {
        problem = "";
        switch (setting.Type)
        {
            case "switch": return input is "1" or "true" ? "1" : input is "0" or "false" ? "0" : Refuse("plugin_setting_invalid", out problem);
            case "choice": return setting.Choices.Any(c => c.Value == input) ? input : Refuse("plugin_setting_invalid", out problem);
            case "number":
                return long.TryParse(input.Trim(), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out long n) && n >= setting.Min && n <= setting.Max
                    ? n.ToString(CultureInfo.InvariantCulture) : Refuse("plugin_setting_number", out problem);
            default:
                return Encoding.UTF8.GetByteCount(input) <= setting.MaxLength && !input.Any(char.IsControl) ? input : Refuse("plugin_setting_text", out problem);
        }
        static string? Refuse(string key, out string problem) { problem = key; return null; }
    }

    /* POST /plugin-settings: {"id":..., "values":{key: value}}, each value typed as the display reads it. */
    internal static string SettingsBody(PluginInfo plugin, IReadOnlyDictionary<string, string> values)
    {
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream))
        {
            writer.WriteStartObject();
            writer.WriteString("id", plugin.Id);
            writer.WriteStartObject("values");
            foreach (var (key, value) in values)
            {
                var setting = plugin.Settings.FirstOrDefault(s => s.Key == key) ?? throw new ArgumentException(key);
                switch (setting.Type)
                {
                    case "switch": writer.WriteBoolean(key, value == "1"); break;
                    case "number": writer.WriteNumber(key, long.Parse(value, CultureInfo.InvariantCulture)); break;
                    default: writer.WriteString(key, value); break;
                }
            }
            writer.WriteEndObject();
            writer.WriteEndObject();
        }
        return Encoding.UTF8.GetString(stream.ToArray());
    }

    /* The string key for the display's reason in a 409 body, or null for one it doesn't name. */
    internal static string? ErrorKey(string body)
    {
        string error = "";
        try { using var json = JsonDocument.Parse(body); if (json.RootElement.ValueKind == JsonValueKind.Object && json.RootElement.TryGetProperty("error", out var e) && e.ValueKind == JsonValueKind.String) error = e.GetString() ?? ""; }
        catch (JsonException) { }
        return error switch
        {
            "api_newer" or "api_major" => "plugin_error_api",
            "hash_mismatch" => "plugin_error_hash",
            "too_large" => "plugin_too_large",
            "no_free_slot" => "plugin_error_full",
            "bad_manifest" or "not_a_package" => "plugin_not_a_package",
            "bad_settings" => "plugin_error_settings",
            _ => null,
        };
    }
}
