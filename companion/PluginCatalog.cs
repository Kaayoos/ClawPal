namespace ClawPal.Companion;

/* Downloads the reviewed plugin catalog (PluginCatalogContract checks it). Only when the Plugins
   page asks: nothing about the user or the display is sent, and nothing is fetched in the
   background. Files come only from the catalog's own GitHub release. */
internal sealed class PluginCatalog(Configuration config)
{
    private static PluginCatalogIndex? cached;
    private static DateTimeOffset cachedAt;

    internal async Task<PluginCatalogIndex> LoadAsync(bool refresh, CancellationToken token)
    {
        if (!refresh && cached is not null && DateTimeOffset.UtcNow - cachedAt < TimeSpan.FromMinutes(10)) return cached;
        byte[] index, signature;
        try
        {
            index = await GithubFirmware.Download(PluginCatalogContract.IndexUrl, PluginCatalogContract.IndexMax, token);
            signature = await GithubFirmware.Download(PluginCatalogContract.SignatureUrl, 64, token);
        }
        catch (IOException) when (!token.IsCancellationRequested) { throw new IOException(L.Text("catalog_unavailable")); }
        catch (HttpRequestException) { throw new IOException(L.Text("catalog_unavailable")); }
        var read = PluginCatalogContract.Read(index, signature, config.PluginCatalogSerial, out var problem)
                   ?? throw new IOException(L.Text(problem));
        if (read.Serial > config.PluginCatalogSerial) { config.PluginCatalogSerial = read.Serial; config.Save(); }
        cached = read; cachedAt = DateTimeOffset.UtcNow;
        return read;
    }

    /* The package, checked byte for byte against the signed index before anything else reads it. */
    internal static async Task<PluginPackage> DownloadAsync(CatalogEntry entry, CancellationToken token)
    {
        if (!PluginCatalogContract.OnRelease(entry.Url)) throw new IOException(L.Text("catalog_download_mismatch"));
        byte[] data;
        try { data = await GithubFirmware.Download(entry.Url, PluginContract.PackageMax, token); }
        catch (HttpRequestException) { throw new IOException(L.Text("catalog_unavailable")); }
        return PluginCatalogContract.Check(entry, data, out var problem) ?? throw new IOException(L.Text(problem));
    }
}
