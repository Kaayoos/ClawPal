using System.Globalization;
using System.Security.Cryptography;
using System.Text.Json;

namespace ClawPal.Companion;

/* The reviewed plugin catalog (github.com/Kaayoos/clawpal-plugins, docs/PLUGINS.md): its signed
   index.json, checked here before anything in it is shown or installed. Kept free of Windows APIs
   and strings so the protocol tests can run it. PluginCatalog.cs downloads it. */
internal sealed record CatalogEntry(string Id, string Name, string Version, string Author, string License, string Api,
    long Size, string Sha256, string ElfSha256, Uri Url, PluginText Description)
{
    public string[] Permissions { get; init; } = [];
    public PluginDomain[] Domains { get; init; } = [];
}

internal sealed record CatalogRevocation(string Id, string Version, string ElfSha256, string Reason);

internal sealed record PluginCatalogIndex(long Serial, IReadOnlyList<CatalogEntry> Plugins, IReadOnlyList<CatalogRevocation> Revoked);

/* What a catalog plugin's button offers, given what the display has. */
internal enum CatalogAction { Add, Update, Installed, NeedsDisplayUpdate, Revoked }

internal static class PluginCatalogContract
{
    /* Everything the catalog publishes lives on this one release; nothing else is downloaded. */
    internal const string ReleaseBase = "https://github.com/Kaayoos/clawpal-plugins/releases/download/catalog/";
    internal static readonly Uri IndexUrl = new(ReleaseBase + "index.json"), SignatureUrl = new(ReleaseBase + "index.json.sig");
    internal const int IndexMax = 1 << 20;

    /* The catalog key's public point (04 || X || Y), the same one the display firmware holds in
       catalog_keys. A new key is added here and there; the old one stays until it's retired. */
    internal static readonly byte[][] Keys =
    [
        Convert.FromHexString("043963aa3347030b5d8f627501ca7e31853e7bcfd2ee677fd221ba84d612890b3c225b31d6a6a582d47f1a34502f444a5102730ccc02b46918bd5acab26e4374f6"),
    ];

    /* ECDSA P-256 over SHA-256 of the index's exact bytes, raw r || s, by any known key. */
    internal static bool SignatureValid(byte[] index, byte[] signature, IReadOnlyList<byte[]>? keys = null)
    {
        if (signature.Length != 64) return false;
        foreach (var point in keys ?? Keys)
        {
            if (point.Length != 65 || point[0] != 4) continue;
            using var ecdsa = ECDsa.Create(new ECParameters { Curve = ECCurve.NamedCurves.nistP256, Q = new ECPoint { X = point[1..33], Y = point[33..] } });
            if (ecdsa.VerifyData(index, signature, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation)) return true;
        }
        return false;
    }

    /* The index, only if it's signed by a known key and not older than one already seen (an old,
       validly signed index can't be replayed to hide a revocation). Null with a reason otherwise. */
    internal static PluginCatalogIndex? Read(byte[] index, byte[] signature, long seenSerial, out string problem, IReadOnlyList<byte[]>? keys = null)
    {
        problem = "catalog_bad";
        if (index.Length == 0 || index.Length > IndexMax) return null;
        if (!SignatureValid(index, signature, keys)) { problem = "catalog_bad_signature"; return null; }
        try
        {
            using var json = JsonDocument.Parse(index);
            var root = json.RootElement;
            if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("format", out var format) || format.GetInt32() != 1) return null;
            long serial = root.GetProperty("serial").GetInt64();
            if (serial < seenSerial) { problem = "catalog_old"; return null; }
            var entries = new List<CatalogEntry>();
            foreach (var p in root.GetProperty("plugins").EnumerateArray())
                if (Entry(p) is { } entry && entries.All(e => e.Id != entry.Id)) entries.Add(entry);
            var revoked = new List<CatalogRevocation>();
            if (root.TryGetProperty("revoked", out var list) && list.ValueKind == JsonValueKind.Array)
                foreach (var r in list.EnumerateArray())
                    if (r.ValueKind == JsonValueKind.Object)
                        revoked.Add(new(Text(r, "id"), Text(r, "version"), Text(r, "elf_sha256"), Text(r, "reason")));
            problem = "";
            return new(serial, entries, revoked);
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or KeyNotFoundException or FormatException) { return null; }
    }

    private static string Text(JsonElement e, string key) =>
        e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";

    /* One plugin, or null when anything about it is off: such an entry is left out, never shown. */
    private static CatalogEntry? Entry(JsonElement p)
    {
        if (p.ValueKind != JsonValueKind.Object) return null;
        string id = Text(p, "id"), name = Text(p, "name"), version = Text(p, "version"), api = Text(p, "api"), sha = Text(p, "sha256"), url = Text(p, "url");
        if (!Protocol.IsPluginId(id) || name.Length is 0 or > PluginContract.TextMax || !ValidVersion(version) || ApiParts(api) is null) return null;
        if (!IsHex(sha) || !p.TryGetProperty("size", out var size) || !size.TryGetInt64(out long bytes) || bytes <= 0 || bytes > PluginContract.PackageMax) return null;
        if (!Uri.TryCreate(url, UriKind.Absolute, out var uri) || !OnRelease(uri)) return null;
        var description = PluginText.Empty;
        if (p.TryGetProperty("description", out var d) && d.ValueKind == JsonValueKind.Object)
            description = new(Text(d, "en"), Text(d, "pl"));
        var permissions = p.TryGetProperty("permissions", out var perms) && perms.ValueKind == JsonValueKind.Array
            ? perms.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.String).Select(x => x.GetString()!).ToArray() : [];
        var domains = p.TryGetProperty("domains", out var doms) && doms.ValueKind == JsonValueKind.Array
            ? doms.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.Object && Text(x, "host").Length > 0).Select(x => new PluginDomain(Text(x, "host"), Text(x, "why"))).ToArray() : [];
        return new(id, name, version, Text(p, "author"), Text(p, "license"), api, bytes, sha, Text(p, "elf_sha256"), uri, description) { Permissions = permissions, Domains = domains };
    }

    /* Only files on the catalog's own release, over HTTPS. */
    internal static bool OnRelease(Uri uri) =>
        uri.Scheme == Uri.UriSchemeHttps && uri.UserInfo.Length == 0 && uri.IsDefaultPort && uri.Query.Length == 0 && uri.Fragment.Length == 0 &&
        uri.AbsoluteUri.StartsWith(ReleaseBase, StringComparison.Ordinal) && !uri.AbsoluteUri[ReleaseBase.Length..].Contains('/');

    internal static bool IsHex(string s) => s.Length == 64 && s.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f');

    internal static bool ValidVersion(string v) => ParseVersion(v) is not null;

    internal static Version? ParseVersion(string v)
    {
        var parts = v.Split('.');
        if (parts.Length != 3) return null;
        var n = new int[3];
        for (int i = 0; i < 3; ++i) if (!int.TryParse(parts[i], NumberStyles.None, CultureInfo.InvariantCulture, out n[i])) return null;
        return new(n[0], n[1], n[2]);
    }

    internal static (int Major, int Minor)? ApiParts(string api)
    {
        var parts = api.Split('.');
        return parts.Length == 2 && int.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out int major) &&
               int.TryParse(parts[1], NumberStyles.None, CultureInfo.InvariantCulture, out int minor) ? (major, minor) : null;
    }

    /* A display runs a plugin written for its API major and the same or an older minor. */
    internal static bool ApiFits(string plugin, string display) =>
        ApiParts(plugin) is { } p && ApiParts(display) is { } d && p.Major == d.Major && p.Minor <= d.Minor;

    internal static bool IsRevoked(PluginCatalogIndex index, string id, string version) =>
        index.Revoked.Any(r => r.Id == id && r.Version == version);

    /* What the button offers for a catalog plugin on this display. */
    internal static CatalogAction ActionFor(CatalogEntry entry, PluginList display)
    {
        var installed = display.Plugins.FirstOrDefault(p => p.Id == entry.Id);
        if (installed is not null && ParseVersion(installed.Version) is { } have && ParseVersion(entry.Version) is { } offered && have >= offered)
            return CatalogAction.Installed;
        if (!ApiFits(entry.Api, display.Storage.Api)) return CatalogAction.NeedsDisplayUpdate;
        return installed is null ? CatalogAction.Add : CatalogAction.Update;
    }

    /* The downloaded package matches the index exactly: size, hash, id and version. */
    internal static PluginPackage? Check(CatalogEntry entry, byte[] data, out string problem)
    {
        problem = "catalog_download_mismatch";
        if (data.Length != entry.Size || Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant() != entry.Sha256) return null;
        var package = PluginContract.Read(data, out var readProblem);
        if (package is null) { problem = readProblem; return null; }
        if (package.Id != entry.Id || package.Version != entry.Version) return null;
        problem = "";
        return package;
    }
}
