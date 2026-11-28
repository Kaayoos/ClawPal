using System.Text.Json;

namespace ClawPal.Companion;

/* Plugin packages and the display's plugin list (docs/PLUGINS.md), kept free of Windows APIs and
   strings so the protocol tests can run them. Plugins.cs talks to the display. */
internal sealed record PluginPackage(string Id, string Name, string Version, string Author, string Api, bool Signed, byte[] Data);

internal sealed record PluginInfo(string Id, string Name, string Version, string State, bool Verified, string Error, string Missing);

internal static class PluginContract
{
    internal const int HeaderSize = 20, ManifestMax = 4096, SignatureSize = 64, ElfMin = 52;
    /* A slot is 256 KiB, less its 4 KiB header sector. */
    internal const int PackageMax = 0x40000 - 0x1000;
    /* The display takes at most this much per request. */
    internal const int Chunk = 32768;
    private static readonly byte[] Magic = "CLAWPLG1"u8.ToArray();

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
            return new(Text("id"), Text("name"), Text("version"), Text("author"), Text("api"), signature == SignatureSize, data);
        }
        catch (JsonException) { return null; }
    }

    /* GET /plugins. */
    internal static IReadOnlyList<PluginInfo> ParseList(string json)
    {
        using var document = JsonDocument.Parse(json);
        var list = new List<PluginInfo>();
        if (document.RootElement.ValueKind != JsonValueKind.Object || !document.RootElement.TryGetProperty("plugins", out var plugins) ||
            plugins.ValueKind != JsonValueKind.Array) return list;
        foreach (var p in plugins.EnumerateArray())
        {
            if (p.ValueKind != JsonValueKind.Object) continue;
            string Text(string key) => p.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
            if (!Protocol.IsPluginId(Text("id"))) continue;
            list.Add(new(Text("id"), Text("name"), Text("version"), Text("state"),
                p.TryGetProperty("verified", out var verified) && verified.ValueKind == JsonValueKind.True, Text("error"), Text("missing")));
        }
        return list;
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
            _ => null,
        };
    }
}
