using System.Text;
using ClawPal.Companion;

/* Plugin packages and the display's plugin list (companion/PluginContract.cs, docs/PLUGINS.md). */
static class PluginChecks
{
    static int passed;
    static void Check(bool condition, string name) { if (!condition) throw new Exception("FAIL: " + name); passed++; Console.WriteLine("PASS: " + name); }

    static byte[] Package(string manifest, int signature = 0, int elf = 64, uint? manifestLength = null)
    {
        var m = Encoding.UTF8.GetBytes(manifest);
        var data = new byte[20 + m.Length + signature + elf];
        "CLAWPLG1"u8.CopyTo(data);
        BitConverter.GetBytes(manifestLength ?? (uint)m.Length).CopyTo(data, 8);
        BitConverter.GetBytes((uint)signature).CopyTo(data, 12);
        BitConverter.GetBytes((uint)elf).CopyTo(data, 16);
        m.CopyTo(data, 20);
        return data;
    }

    const string Hello = "{\"format\":1,\"id\":\"hello\",\"name\":\"Hello\",\"version\":\"1.0.0\",\"author\":\"ClawPal examples\",\"api\":\"1.0\"}";

    internal static int Run()
    {
        var package = PluginContract.Read(Package(Hello), out var problem);
        Check(package is { Id: "hello", Name: "Hello", Version: "1.0.0", Author: "ClawPal examples", Api: "1.0", Signed: false } && problem == "",
              "plugins: a package's manifest is read");
        Check(PluginContract.Read(Package(Hello, 64), out _)?.Signed == true, "plugins: a 64-byte signature marks a signed package");
        Check(PluginContract.Read(Package(Hello, 63), out problem) is null && problem == "plugin_not_a_package", "plugins: a signature is 0 or 64 bytes");
        Check(PluginContract.Read(Package(Hello, 0, 40), out _) is null, "plugins: an ELF shorter than its header is refused");
        Check(PluginContract.Read(Package(Hello, manifestLength: 9999), out _) is null, "plugins: lengths must add up");
        Check(PluginContract.Read(Package(Hello, 0, PluginContract.PackageMax), out problem) is null && problem == "plugin_too_large",
              "plugins: a package larger than a slot is refused before upload");
        var bad = Package(Hello); bad[0] = (byte)'X';
        Check(PluginContract.Read(bad, out _) is null, "plugins: the magic is checked");
        Check(PluginContract.Read(Package(Hello.Replace("\"hello\"", "\"Hello\"")), out _) is null &&
              PluginContract.Read(Package(Hello.Replace("\"hello\"", "\"abcdefghijklmn\"")), out _) is null &&
              PluginContract.Read(Package("[1,2]"), out _) is null && PluginContract.Read(Package("{oops"), out _) is null,
              "plugins: bad ids and manifests are refused");
        Check(Protocol.IsPluginId("hello") && Protocol.IsPluginId("a1_b") && !Protocol.IsPluginId("h") && !Protocol.IsPluginId("1a") &&
              !Protocol.IsPluginId("p-x") && !Protocol.IsPluginId(null), "plugins: ids are 2 to 13 of a-z, 0-9 and _");

        var list = PluginContract.ParseList("{\"api\":\"1.0\",\"slots\":6,\"plugins\":[" +
            "{\"id\":\"hello\",\"name\":\"Hello\",\"version\":\"1.0.0\",\"state\":\"untrusted\",\"verified\":false,\"error\":\"ok\",\"missing\":\"\",\"future\":1}," +
            "{\"id\":\"BAD\",\"name\":\"x\"},7]}");
        Check(list.Count == 1 && list[0] is { Id: "hello", State: "untrusted", Verified: false }, "plugins: the display's list, skipping entries it can't name");
        Check(PluginContract.ParseList("{}").Count == 0 && PluginContract.ParseList("[]").Count == 0, "plugins: an empty or odd list reads as none");
        Check(PluginContract.ErrorKey("{\"error\":\"api_newer\"}") == "plugin_error_api" && PluginContract.ErrorKey("{\"error\":\"hash_mismatch\"}") == "plugin_error_hash" &&
              PluginContract.ErrorKey("{\"error\":\"no_free_slot\"}") == "plugin_error_full" && PluginContract.ErrorKey("nonsense") is null &&
              PluginContract.ErrorKey("{\"error\":\"something_new\"}") is null, "plugins: the display's refusals have the user's words");
        Check(PluginContract.Chunk == 32768 && PluginContract.PackageMax == 258048, "plugins: chunk and size limits match the firmware");
        return passed;
    }
}
