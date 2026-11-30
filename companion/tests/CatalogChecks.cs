using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ClawPal.Companion;

/* The plugin catalog's signed index (companion/PluginCatalogContract.cs, docs/PLUGINS.md). */
static class CatalogChecks
{
    static int passed;
    static void Check(bool condition, string name) { if (!condition) throw new Exception("FAIL: " + name); passed++; Console.WriteLine("PASS: " + name); }

    static byte[] Package(string id, string version, string api)
    {
        var m = Encoding.UTF8.GetBytes($"{{\"format\":1,\"id\":\"{id}\",\"name\":\"Test\",\"version\":\"{version}\",\"author\":\"Tests\",\"api\":\"{api}\"}}");
        var data = new byte[20 + m.Length + 64 + 64];
        "CLAWPLG1"u8.CopyTo(data);
        BitConverter.GetBytes((uint)m.Length).CopyTo(data, 8);
        BitConverter.GetBytes(64u).CopyTo(data, 12);
        BitConverter.GetBytes(64u).CopyTo(data, 16);
        m.CopyTo(data, 20);
        return data;
    }

    static string Sha(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    static object Entry(string id, string version, string api, byte[] package, string? url = null) => new
    {
        id, name = "Test " + id, version, author = "Tests", license = "MIT", api, size = package.Length, sha256 = Sha(package), elf_sha256 = new string('a', 64),
        url = url ?? PluginCatalogContract.ReleaseBase + $"{id}-{version}.clawpal-plugin", icon = PluginCatalogContract.ReleaseBase + $"{id}.png",
        description = new { en = "A test plugin", pl = "Wtyczka testowa" }, permissions = new[] { "network" },
        domains = new[] { new { host = "example.com", why = "Tests" } }, source = $"plugins/{id}",
    };

    static byte[] Index(long serial, object[] plugins, object[]? revoked = null) =>
        JsonSerializer.SerializeToUtf8Bytes(new { format = 1, serial, generated = "2026-11-30T00:00:00Z", key = "test", plugins, revoked = revoked ?? [] });

    static PluginList Display(string api, params (string Id, string Version)[] installed) =>
        new(new PluginStorage(6, installed.Length, 0, 6 * PluginContract.PackageMax, PluginContract.PackageMax, false, api),
            installed.Select(p => new PluginInfo(p.Id, p.Id, p.Version, "ok", true, "ok", "")).ToList());

    internal static int Run()
    {
        using var key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        var q = key.ExportParameters(false).Q;
        byte[][] keys = [[4, .. q.X!, .. q.Y!]];
        byte[] Sign(byte[] data) => key.SignData(data, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation);

        var iss = Package("iss_tracker", "1.1.0", "1.1");
        var index = Index(3, [Entry("iss_tracker", "1.1.0", "1.1", iss)]);
        var read = PluginCatalogContract.Read(index, Sign(index), 0, out var problem, keys);
        Check(read is { Serial: 3 } && read.Plugins.Count == 1 && read.Plugins[0] is { Id: "iss_tracker", Version: "1.1.0", Api: "1.1" } && problem == "",
              "catalog: a signed index is read");
        Check(read!.Plugins[0].Description.In("pl") == "Wtyczka testowa" && read.Plugins[0].Domains[0].Host == "example.com",
              "catalog: descriptions and declared domains come through");

        var tampered = (byte[])index.Clone(); tampered[^5] ^= 1;
        Check(PluginCatalogContract.Read(tampered, Sign(index), 0, out problem, keys) is null && problem == "catalog_bad_signature",
              "catalog: a changed index is refused");
        using (var other = ECDsa.Create(ECCurve.NamedCurves.nistP256))
            Check(PluginCatalogContract.Read(index, other.SignData(index, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation), 0, out problem, keys) is null &&
                  problem == "catalog_bad_signature", "catalog: an index signed by another key is refused");
        Check(PluginCatalogContract.Read(index, Sign(index)[..63], 0, out _, keys) is null, "catalog: a short signature is refused");
        Check(PluginCatalogContract.Read(index, Sign(index), 4, out problem, keys) is null && problem == "catalog_old",
              "catalog: an index older than one already seen is refused, so a revocation can't be hidden");
        Check(PluginCatalogContract.Read(index, Sign(index), 3, out _, keys) is not null, "catalog: the same serial is still accepted");
        Check(PluginCatalogContract.Read(index, Sign(index), 0, out _) is null, "catalog: the built-in key doesn't accept a test key's index");
        Check(PluginCatalogContract.Keys.All(k => k.Length == 65 && k[0] == 4), "catalog: the built-in key is an uncompressed P-256 point");

        var foreign = Index(1, [Entry("iss_tracker", "1.1.0", "1.1", iss, "https://example.com/iss.clawpal-plugin"),
                                Entry("hello", "1.0.0", "1.0", iss, PluginCatalogContract.ReleaseBase + "sub/hello.clawpal-plugin"),
                                Entry("http_one", "1.0.0", "1.0", iss, "http://github.com/Kaayoos/clawpal-plugins/releases/download/catalog/x.clawpal-plugin"),
                                Entry("Bad-Id", "1.0.0", "1.0", iss), Entry("noversion", "1.0", "1.0", iss)]);
        Check(PluginCatalogContract.Read(foreign, Sign(foreign), 0, out _, keys)?.Plugins.Count == 0,
              "catalog: entries pointing outside the catalog release, or with a bad id or version, are left out");

        var entry = read.Plugins[0];
        Check(PluginCatalogContract.Check(entry, iss, out _) is { Id: "iss_tracker", Version: "1.1.0" }, "catalog: a package matching its index entry is accepted");
        var changed = (byte[])iss.Clone(); changed[^1] ^= 1;
        Check(PluginCatalogContract.Check(entry, changed, out problem) is null && problem == "catalog_download_mismatch", "catalog: a download that differs from the index is refused");
        Check(PluginCatalogContract.Check(entry, Package("hello", "1.1.0", "1.1"), out _) is null, "catalog: a package for another plugin is refused");

        Check(PluginCatalogContract.ActionFor(entry, Display("1.1")) == CatalogAction.Add, "catalog: a plugin the display lacks can be added");
        Check(PluginCatalogContract.ActionFor(entry, Display("1.1", ("iss_tracker", "1.0.0"))) == CatalogAction.Update, "catalog: an older installed version can be updated");
        Check(PluginCatalogContract.ActionFor(entry, Display("1.1", ("iss_tracker", "1.1.0"))) == CatalogAction.Installed, "catalog: the same version shows as installed");
        Check(PluginCatalogContract.ActionFor(entry, Display("1.1", ("iss_tracker", "1.10.0"))) == CatalogAction.Installed, "catalog: versions compare by number, not as text");
        Check(PluginCatalogContract.ActionFor(entry, Display("1.0")) == CatalogAction.NeedsDisplayUpdate, "catalog: a plugin for a newer API minor needs a display update");
        Check(PluginCatalogContract.ActionFor(entry, Display("2.0")) == CatalogAction.NeedsDisplayUpdate, "catalog: a plugin for another API major can't be added");

        var pulled = Index(5, [], [new { id = "iss_tracker", version = "1.0.0", elf_sha256 = new string('b', 64), reason = "Tests" }]);
        var revoked = PluginCatalogContract.Read(pulled, Sign(pulled), 0, out _, keys)!;
        Check(PluginCatalogContract.IsRevoked(revoked, "iss_tracker", "1.0.0") && !PluginCatalogContract.IsRevoked(revoked, "iss_tracker", "1.1.0"),
              "catalog: a pulled version is recognised on the display");

        Check(PluginCatalogContract.OnRelease(new Uri(PluginCatalogContract.ReleaseBase + "a.clawpal-plugin")) &&
              !PluginCatalogContract.OnRelease(new Uri(PluginCatalogContract.ReleaseBase + "a.clawpal-plugin?x=1")) &&
              !PluginCatalogContract.OnRelease(new Uri("https://github.com/Kaayoos/clawpal-plugins/releases/download/catalog2/a.clawpal-plugin")),
              "catalog: only files on the catalog's own release are downloaded");
        Check(PluginCatalogContract.Read([], [], 0, out _, keys) is null && PluginCatalogContract.Read(new byte[PluginCatalogContract.IndexMax + 1], new byte[64], 0, out _, keys) is null,
              "catalog: an empty or oversized index is refused");
        return passed;
    }
}
