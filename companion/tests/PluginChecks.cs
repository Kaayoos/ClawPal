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

        /* The display's fuller list: storage, settings, icons. */
        const string Display = "{\"api\":\"1.0\",\"slots\":6,\"used\":2,\"bytes\":421888,\"capacity\":1548288,\"max_package\":258048,\"developer\":true,\"plugins\":[" +
            "{\"id\":\"hello\",\"key\":\"p_hello\",\"name\":\"Hello\",\"names\":{\"en\":\"Hello\",\"pl\":\"Cześć\"},\"description\":{\"en\":\"An example\",\"pl\":\"\"}," +
            "\"author\":\"ClawPal examples\",\"version\":\"1.0.0\",\"size\":6968,\"package\":8086,\"verified\":false,\"trusted\":true,\"state\":\"ready\",\"error\":\"ok\",\"missing\":\"\"," +
            "\"icon\":{\"lines\":[[30,40,30,60],[1,2,3]],\"boxes\":[[16,26,68,48,10],[0,0,101,1,1]]},\"settings\":[" +
            "{\"key\":\"wave\",\"type\":\"choice\",\"label\":{\"en\":\"Wave\",\"pl\":\"Fala\"},\"choices\":[{\"value\":\"still\",\"label\":{\"en\":\"Still\",\"pl\":\"\"}},{\"value\":\"gentle\",\"label\":{\"en\":\"Gentle\",\"pl\":\"Łagodna\"}}],\"default\":\"gentle\",\"value\":\"still\"}," +
            "{\"key\":\"fetch\",\"type\":\"switch\",\"label\":{\"en\":\"Fetch\",\"pl\":\"\"},\"default\":true,\"value\":false}," +
            "{\"key\":\"count\",\"type\":\"number\",\"label\":{\"en\":\"Count\",\"pl\":\"\"},\"min\":1,\"max\":10,\"default\":3,\"value\":7}," +
            "{\"key\":\"word\",\"type\":\"text\",\"label\":{\"en\":\"Word\",\"pl\":\"\"},\"max_length\":5,\"default\":\"Hi\",\"value\":\"Yo\"}," +
            "{\"key\":\"tint\",\"type\":\"colour\",\"label\":{\"en\":\"Tint\"}}]}," +
            "{\"id\":\"iss\",\"name\":\"ISS\",\"version\":\"0.1.0\",\"size\":400000,\"package\":413802,\"verified\":true,\"state\":\"running\",\"error\":\"ok\",\"missing\":\"\"}]}";
        var display = PluginContract.Parse(Display);
        var hello = display.Plugins[0];
        Check(display.Storage is { Slots: 6, Used: 2, Bytes: 421888, Free: 4, Developer: true, MaxPackage: 258048 }, "plugins: the display's slots, the bytes they take and developer mode");
        Check(hello is { Key: "p_hello", Author: "ClawPal examples", Trusted: true, Size: 6968, Package: 8086 } && hello.DisplayName("pl") == "Cześć" &&
              hello.Description.In("pl") == "An example", "plugins: names, description and sizes, with English for a missing Polish");
        Check(hello.Lines.Length == 1 && hello.Boxes.Length == 1, "plugins: icon shapes off the grid or of the wrong width are left out");
        Check(hello.Settings.Length == 4 && hello.Settings[0] is { Type: "choice", Value: "still", Default: "gentle" } && hello.Settings[0].Choices[1].Label.In("pl") == "Łagodna" &&
              hello.Settings[1] is { Type: "switch", Value: "0", Default: "1" } && hello.Settings[2] is { Min: 1, Max: 10, Value: "7" } && hello.Settings[3] is { MaxLength: 5, Value: "Yo" },
              "plugins: each setting with its kind, value and default; a kind this app doesn't know is left out");
        var older = PluginContract.Parse("{\"slots\":6,\"plugins\":[{\"id\":\"hello\",\"name\":\"Hello\",\"version\":\"1\",\"size\":7000}]}");
        Check(older.Storage is { Used: 1, Bytes: 7000, Capacity: 6 * 258048 } && older.Plugins[0].Package == 7000, "plugins: a display without storage figures has them added up from its list");

        /* Room is checked before anything is sent. */
        PluginPackage Sized(string id, int bytes) => new(id, id, "1", "", "1.0", false, new byte[bytes]);
        var full = PluginContract.Parse(Display.Replace("\"used\":2", "\"used\":6"));
        Check(PluginContract.Fit(Sized("new", 8086), display) is { Fits: true, NeedKb: 8, FreeKb: 1008 }, "plugins: a package fits while a slot is free");
        Check(PluginContract.Fit(Sized("new", 8086), full) is { Fits: false, NeedKb: 8, FreeKb: 0 }, "plugins: with every slot taken there is no room, and the numbers say so");
        Check(PluginContract.Fit(Sized("hello", 8086), full).Fits, "plugins: a new version takes its old version's place");
        Check(!PluginContract.Fit(Sized("new", 258049), display).Fits, "plugins: nothing larger than a slot fits");

        /* Values as the display stores them, and the body that sends them. */
        var s = hello.Settings;
        Check(PluginContract.Normalize(s[0], "gentle", out _) == "gentle" && PluginContract.Normalize(s[0], "lively", out var why) is null && why == "plugin_setting_invalid" &&
              PluginContract.Normalize(s[1], "true", out _) == "1" && PluginContract.Normalize(s[1], "0", out _) == "0" &&
              PluginContract.Normalize(s[2], " 10 ", out _) == "10" && PluginContract.Normalize(s[2], "11", out why) is null && why == "plugin_setting_number" && PluginContract.Normalize(s[2], "2.5", out _) is null &&
              PluginContract.Normalize(s[3], "Hello", out _) == "Hello" && PluginContract.Normalize(s[3], "Hello!", out why) is null && why == "plugin_setting_text" &&
              PluginContract.Normalize(s[3], "a	b", out _) is null && PluginContract.Normalize(s[3], "żół", out _) is null,
              "plugins: a setting's value is checked as the display will (text by its bytes)");
        Check(PluginContract.SettingsBody(hello, new Dictionary<string, string> { ["wave"] = "gentle", ["fetch"] = "1", ["count"] = "4", ["word"] = "Hey" }) ==
              "{\"id\":\"hello\",\"values\":{\"wave\":\"gentle\",\"fetch\":true,\"count\":4,\"word\":\"Hey\"}}", "plugins: each value goes to the display typed by its kind");
        Check(PluginContract.ErrorKey("{\"error\":\"bad_settings\"}") == "plugin_error_settings", "plugins: a refused setting has the user's words");

        /* What the author declares travels in the package and in the display's list. */
        var declared = PluginContract.Read(Package(Hello.Replace("}", ",\"permissions\":[\"network\",\"Bad\",\"storage\"],\"domains\":[{\"host\":\"api.example.com\",\"why\":\"Data\"},{\"host\":\"bad/host\"}]}")), out _);
        Check(declared is not null && declared.Permissions.SequenceEqual(["network", "storage"]) && declared.Domains.Length == 1 &&
              declared.Domains[0] == new PluginDomain("api.example.com", "Data"), "plugins: a package's permissions and domains, skipping malformed ones");
        var listed = PluginContract.Parse("{\"slots\":6,\"plugins\":[{\"id\":\"iss\",\"name\":\"ISS\",\"version\":\"1\",\"permissions\":[\"autoload\"],\"domains\":[{\"host\":\"api.wheretheiss.at\",\"why\":\"\"}]}]}");
        Check(listed.Plugins[0].Permissions.SequenceEqual(["autoload"]) && listed.Plugins[0].Domains[0].Host == "api.wheretheiss.at", "plugins: the display reports them too");
        return passed;
    }
}
