using System.Net;
using System.Net.Http.Headers;
using System.Text.Json;

namespace ClawPal.Companion;

/* Native plugins on the display (docs/PLUGINS.md): reading a .clawpal-plugin file, and listing,
 * installing and removing plugins over the signed protocol. The display checks everything again;
 * this side only refuses files that could never install and says what the user is about to do. */
internal sealed class PluginClient(Configuration config)
{
    private async Task<(HttpClient Client, Uri Address)> Open(CancellationToken token)
    {
        var endpoint = await Connection.DiscoverAsync(config, token) ?? throw new IOException(L.Text("plugin_display_offline"));
        var client = DeviceAuth.For(endpoint, config.Token).CreateClient(TimeSpan.FromSeconds(30));
        return (client, new Uri($"http://{endpoint.Address}:{Protocol.MonitorPort}/"));
    }

    public async Task<PluginList> ListAsync(CancellationToken token)
    {
        var (client, address) = await Open(token);
        using (client)
        using (var response = await client.GetAsync(new Uri(address, "plugins"), token))
        {
            if (response.StatusCode is HttpStatusCode.NotFound or HttpStatusCode.MethodNotAllowed) throw new NotSupportedException(L.Text("plugin_needs_firmware"));
            response.EnsureSuccessStatusCode();
            var list = PluginContract.Parse(await response.Content.ReadAsStringAsync(token));
            DisplayApps.SetPlugins(list.Plugins);
            return list;
        }
    }

    /* New values for some of a plugin's settings; the display checks each against the manifest. */
    public async Task SaveSettingsAsync(PluginInfo plugin, IReadOnlyDictionary<string, string> values, CancellationToken token)
    {
        var (client, address) = await Open(token);
        using (client)
        using (var body = new ByteArrayContent(System.Text.Encoding.UTF8.GetBytes(PluginContract.SettingsBody(plugin, values))))
        {
            /* ESP-IDF's HTTP server does not decode chunked request bodies, so the length is known. */
            body.Headers.ContentType = new MediaTypeHeaderValue("application/json");
            using var response = await client.PostAsync(new Uri(address, "plugin-settings"), body, token);
            if (response.StatusCode == HttpStatusCode.MethodNotAllowed) throw new NotSupportedException(L.Text("plugin_needs_firmware"));
            if (response.StatusCode == HttpStatusCode.NotFound) throw new IOException(L.Text("plugin_settings_gone", plugin.Name));
            if (!response.IsSuccessStatusCode) throw new IOException(ErrorText(await response.Content.ReadAsStringAsync(token), (int)response.StatusCode));
        }
    }

    /* The package in order, one signed chunk per request; the last one installs it. */
    public async Task<(bool Verified, bool Trusted)> InstallAsync(PluginPackage package, Action<int> progress, CancellationToken token)
    {
        var (client, address) = await Open(token);
        using (client)
        {
            for (int offset = 0; offset < package.Data.Length; offset += PluginContract.Chunk)
            {
                int length = Math.Min(PluginContract.Chunk, package.Data.Length - offset);
                using var body = new ByteArrayContent(package.Data, offset, length);
                body.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
                using var response = await client.PostAsync(new Uri(address, $"plugin?offset={offset}&total={package.Data.Length}"), body, token);
                if (response.StatusCode is HttpStatusCode.NotFound or HttpStatusCode.MethodNotAllowed) throw new NotSupportedException(L.Text("plugin_needs_firmware"));
                var text = await response.Content.ReadAsStringAsync(token);
                if (!response.IsSuccessStatusCode) throw new IOException(ErrorText(text, (int)response.StatusCode));
                progress((offset + length) * 100 / package.Data.Length);
                if (offset + length == package.Data.Length)
                {
                    using var json = JsonDocument.Parse(text);
                    bool Flag(string key) => json.RootElement.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.True;
                    return (Flag("verified"), Flag("trusted"));
                }
            }
        }
        throw new IOException(L.Text("plugin_not_a_package"));
    }

    public async Task RemoveAsync(string id, CancellationToken token)
    {
        var (client, address) = await Open(token);
        using (client)
        using (var body = DeviceSettingsClient.JsonBody(new { id }))
        using (var response = await client.PostAsync(new Uri(address, "plugin-remove"), body, token))
        {
            if (response.StatusCode == HttpStatusCode.NotFound) return; /* already gone */
            response.EnsureSuccessStatusCode();
        }
    }

    /* The display's reason for refusing a package, in the user's words. */
    internal static string ErrorText(string body, int status) =>
        PluginContract.ErrorKey(body) is { } key ? L.Text(key) : L.Text("display_http_error", status);

    /* A package file, or the reason it can never install, in the user's words. */
    internal static PluginPackage Read(byte[] data) =>
        PluginContract.Read(data, out var problem) ?? throw new InvalidDataException(L.Text(problem));

    /* What the author declares, as the user reads it: "The author says it uses the internet and
       keeps data on the display. Connects to api.example.com (why)." */
    internal static string Declarations(string[] permissions, PluginDomain[] domains)
    {
        string Permission(string word) => word switch
        {
            "network" => L.Text("plugin_permission_network"),
            "storage" => L.Text("plugin_permission_storage"),
            "settings" => L.Text("plugin_permission_settings"),
            "autoload" => L.Text("plugin_permission_autoload"),
            _ => L.Text("plugin_permission_other", word),
        };
        var parts = new List<string>();
        parts.Add(permissions.Length == 0 ? L.Text("plugin_declares_nothing") : L.Text("plugin_declares", string.Join(", ", permissions.Select(Permission))));
        if (domains.Length > 0)
            parts.Add(L.Text("plugin_connects_to", string.Join(", ", domains.Select(d => d.Why.Length > 0 ? L.Text("plugin_domain_why", d.Host, d.Why) : d.Host))));
        parts.Add(L.Text("plugin_declarations_note"));
        return string.Join(" ", parts);
    }

    internal static string StateText(PluginInfo plugin) => plugin.State switch
    {
        "running" => L.Text("plugin_state_running"),
        "untrusted" => L.Text("plugin_state_untrusted"),
        "off" => L.Text("plugin_state_off"),
        "refused" => plugin.Missing.Length > 0 ? L.Text("plugin_state_missing", plugin.Missing) : L.Text("plugin_state_refused"),
        _ => L.Text("plugin_state_ready"),
    };
}
