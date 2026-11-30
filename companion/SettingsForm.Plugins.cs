using System.Diagnostics;
using System.Text.Json;

namespace ClawPal.Companion;

/* Settings > Plugins (docs/PLUGINS.md): apps other people made, which the display runs itself.
   What the display holds and how much room is left, each plugin with its switch, details, own
   settings and Remove, Install from a file, and the place the gallery will take. */
internal sealed partial class SettingsForm
{
    /* The reviewed plugin catalog (Kaayoos/clawpal-plugins): what it holds and how to install. */
    private const string PluginCatalogUrl = "https://github.com/Kaayoos/clawpal-plugins";
    private PluginList? plugins;
    /* The catalog as last read on this page; also says which installed versions it pulled. */
    private PluginCatalogIndex? catalogIndex;
    /* Each plugin's unsaved setting values by plugin id, sent to the display on Save. */
    private readonly Dictionary<string, Dictionary<string, string>> pluginValues = new();

    private void PluginsPage()
    {
        title.Text = L.Text("plugins_title"); subtitle.Text = L.Text("plugins_subtitle");
        var p = Stack(); p.Gap = 34;
        var storage = p.Add(new ClawSection(L.Text("plugins_storage_title")));
        var bar = storage.Add(new PluginStorageBar() { Height = 18 }, 10);
        var used = storage.Add(ClawTheme.Label("", 560, ClawTheme.Body, true, 24), 4);
        var developer = storage.Add(Note(""));
        var list = p.Add(new ClawStack() { Gap = 30 });
        var install = new ClawButton() { Text = L.Text("plugin_install_button"), Primary = true };
        var actions = p.Add(new ClawSection(L.Text("plugins_add_title"), L.Text("plugins_note")));
        actions.Add(Row(0, (install, 280)));
        /* The reviewed catalog, read from its signed index when this page opens. */
        var gallery = p.Add(new ClawCard(L.Text("plugins_gallery_title")));
        var galleryNote = gallery.Add(Note(L.Text("catalog_loading")), 14);
        var galleryList = gallery.Add(new ClawStack() { Gap = 26 }, 16);
        var refresh = new ClawButton() { Text = L.Text("catalog_refresh") };
        var browse = new ClawButton() { Text = L.Text("plugins_gallery_browse") };
        browse.Click += (_, _) => { if (!preview) Process.Start(new ProcessStartInfo(PluginCatalogUrl) { UseShellExecute = true }); };
        gallery.Add(Row(0, (refresh, 180), (browse, 300)));
        var client = new PluginClient(config);
        var catalog = new PluginCatalog(config);

        void ShowCatalog()
        {
            if (galleryList.IsDisposed) return;
            galleryList.SuspendLayout(); foreach (Control child in galleryList.Controls.Cast<Control>().ToArray()) child.Dispose();
            if (catalogIndex is not null)
            {
                galleryNote.Text = L.Text(catalogIndex.Plugins.Count == 0 ? "catalog_empty" : "catalog_note");
                foreach (var entry in catalogIndex.Plugins) galleryList.Add(CatalogItem(entry, InstallPackage));
            }
            galleryList.ResumeLayout();
        }

        async Task LoadCatalog(bool again)
        {
            if (preview) { catalogIndex = PreviewCatalog(); ShowCatalog(); return; }
            refresh.Enabled = false; galleryNote.Text = L.Text("catalog_loading");
            try
            {
                using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(20));
                catalogIndex = await catalog.LoadAsync(again, timeout.Token);
                Show(plugins, null);
            }
            catch (Exception e) when (e is IOException or OperationCanceledException)
            {
                if (!galleryNote.IsDisposed) galleryNote.Text = e is IOException ? e.Message : L.Text("catalog_unavailable");
            }
            finally { if (!refresh.IsDisposed) refresh.Enabled = true; }
        }
        refresh.Click += async (_, _) => await LoadCatalog(true);

        void Show(PluginList? display, string? problem)
        {
            if (list.IsDisposed) return;
            list.SuspendLayout(); foreach (Control child in list.Controls.Cast<Control>().ToArray()) child.Dispose();
            if (display is null)
            {
                bar.Set(0, 0); used.Text = problem ?? L.Text("plugin_display_offline"); developer.Text = "";
                list.ResumeLayout(); ShowCatalog(); return;
            }
            var s = display.Storage;
            bar.Set(s.Used, s.Slots);
            used.Text = L.Text("plugins_storage_used", s.Used, s.Slots, PluginContract.Kb(s.Bytes));
            developer.Text = L.Text(s.Developer ? "plugins_developer_on" : "plugins_developer_off");
            if (display.Plugins.Count == 0) list.Add(Note(L.Text("plugins_none")));
            foreach (var plugin in display.Plugins) list.Add(PluginItem(plugin, client, () => _ = Load()));
            list.ResumeLayout();
            ShowCatalog();
        }

        async Task Load()
        {
            if (preview) { plugins = PreviewPlugins(); Show(plugins, null); return; }
            try
            {
                using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
                plugins = await client.ListAsync(timeout.Token);
                RefreshAddApps(); Show(plugins, null);
            }
            catch (Exception e) when (e is IOException or HttpRequestException or NotSupportedException or OperationCanceledException or JsonException)
            {
                Show(null, e is NotSupportedException ? e.Message : null);
            }
        }

        /* Installs a package from a file or the catalog: room first, then what it is, then the upload. */
        async Task InstallPackage(PluginPackage package)
        {
            try
            {
                /* Room first, from the display's own count, before anything is sent. */
                using (var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15))) plugins = await client.ListAsync(timeout.Token);
                var fit = PluginContract.Fit(package, plugins);
                if (!fit.Fits) { status.Text = L.Text("plugin_no_space", package.Name, fit.NeedKb, fit.FreeKb); SetMoment("error"); return; }
                /* A catalog signature still has to check out on the display; until then this is the
                 * honest description of what installing does. */
                var declared = PluginClient.Declarations(package.Permissions, package.Domains);
                var question = package.Signed ? L.Text("plugin_signed_confirm", package.Name, package.Version, package.Author, declared)
                                              : L.Text("plugin_unverified_warning", package.Name, package.Version, package.Author, declared);
                if (MessageBox.Show(this, question, L.Text("plugins_nav"), MessageBoxButtons.YesNo, package.Signed ? MessageBoxIcon.Question : MessageBoxIcon.Warning,
                        MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
                SetMoment("working");
                using var upload = new CancellationTokenSource(TimeSpan.FromSeconds(120));
                var (_, trusted) = await client.InstallAsync(package, percent => status.Text = L.Text("plugin_installing", percent), upload.Token);
                status.Text = trusted ? L.Text("plugin_installed", package.Name) : L.Text("plugin_installed_trust_on_display", package.Name);
                SetMoment("happy");
            }
            catch (Exception e) when (e is IOException or HttpRequestException or NotSupportedException or OperationCanceledException or JsonException) { status.Text = e.Message; SetMoment("error"); }
            await Load();
        }

        install.Click += async (_, _) =>
        {
            using var dialog = new OpenFileDialog { Title = L.Text("plugin_choose_title"), Filter = L.Text("plugin_filter") };
            if (dialog.ShowDialog(this) != DialogResult.OK) return;
            PluginPackage package;
            try { package = PluginClient.Read(File.ReadAllBytes(dialog.FileName)); }
            catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException) { status.Text = e.Message; SetMoment("error"); return; }
            install.Enabled = false;
            try { await InstallPackage(package); }
            finally { if (!install.IsDisposed) install.Enabled = true; }
        };
        Show(plugins, null);
        _ = Load();
        _ = LoadCatalog(false);
    }

    /* One installed plugin: its switch, what it is, its own settings and Remove. */
    private ClawStack PluginItem(PluginInfo plugin, PluginClient client, Action reload)
    {
        var app = new PluginApp(plugin);
        var item = new ClawStack() { Gap = 10 };
        var header = new AppHeader(app, draft.Enabled(app)); header.Toggled += on => SetDraft(draft.SetEnabled(app.Key, on)); item.Add(header);
        var body = new ClawStack() { Gap = 10, Padding = new Padding(AppHeader.TextLeft, 0, 0, 0) };
        var facts = new List<string> { L.Text("plugin_version", plugin.Version), L.Text(plugin.Verified ? "plugin_verified" : "plugin_unverified"),
                                       L.Text("plugin_size", PluginContract.Kb(plugin.Package)) };
        if (plugin.Author.Length > 0) facts.Insert(1, L.Text("plugin_by", plugin.Author));
        body.Add(Note(string.Join(" · ", facts)));
        body.Add(Note(PluginClient.StateText(plugin)));
        if (catalogIndex is not null && PluginCatalogContract.IsRevoked(catalogIndex, plugin.Id, plugin.Version)) body.Add(Note(L.Text("plugin_revoked")));
        body.Add(ClawTheme.Label(PluginClient.Declarations(plugin.Permissions, plugin.Domains), 560, ClawTheme.Small, false, 20), 14);
        foreach (var setting in plugin.Settings) body.Add(SettingControl(plugin, setting));
        var remove = new ClawButton() { Text = L.Text("plugin_remove_button") };
        body.Add(Row(0, (remove, 160)));
        remove.Click += async (_, _) =>
        {
            if (preview) return;
            if (MessageBox.Show(this, L.Text("plugin_remove_confirm", plugin.Name), L.Text("plugins_nav"), MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            remove.Enabled = false;
            try { using var t = new CancellationTokenSource(TimeSpan.FromSeconds(20)); await client.RemoveAsync(plugin.Id, t.Token); pluginValues.Remove(plugin.Id); status.Text = L.Text("plugin_removed", plugin.Name); }
            catch (Exception e) when (e is IOException or HttpRequestException or OperationCanceledException) { status.Text = e.Message; SetMoment("error"); }
            reload();
        };
        item.Add(body);
        return item;
    }

    /* One catalog plugin: what it is, what it says it uses, and Add, Update or Installed. */
    private ClawStack CatalogItem(CatalogEntry entry, Func<PluginPackage, Task> install)
    {
        var item = new ClawStack() { Gap = 6 };
        item.Add(ClawTheme.Label(entry.Name, 560, ClawTheme.Body, true, 26));
        var facts = new List<string> { L.Text("plugin_version", entry.Version) };
        if (entry.Author.Length > 0) facts.Add(L.Text("plugin_by", entry.Author));
        facts.Add(L.Text("plugin_size", PluginContract.Kb(entry.Size)));
        facts.Add(L.Text("catalog_verified"));
        item.Add(Note(string.Join(" · ", facts)));
        var description = entry.Description.In(L.Language);
        if (description.Length > 0) item.Add(Note(description));
        item.Add(ClawTheme.Label(PluginClient.Declarations(entry.Permissions, entry.Domains), 560, ClawTheme.Small, false, 20), 10);
        var action = plugins is null ? CatalogAction.Add : PluginCatalogContract.ActionFor(entry, plugins);
        var button = new ClawButton()
        {
            Primary = action is CatalogAction.Add or CatalogAction.Update,
            Text = action switch
            {
                CatalogAction.Update => L.Text("catalog_update", entry.Version),
                CatalogAction.Installed => L.Text("catalog_installed"),
                CatalogAction.NeedsDisplayUpdate => L.Text("catalog_needs_display_update"),
                _ => L.Text("catalog_add"),
            },
        };
        /* Nothing can be added while the display isn't answering: room and API come from it. */
        button.Enabled = plugins is not null && action is CatalogAction.Add or CatalogAction.Update;
        button.Click += async (_, _) =>
        {
            if (preview) return;
            button.Enabled = false; SetMoment("working"); status.Text = L.Text("catalog_downloading", entry.Name);
            PluginPackage package;
            try
            {
                using var download = new CancellationTokenSource(TimeSpan.FromSeconds(60));
                package = await PluginCatalog.DownloadAsync(entry, download.Token);
            }
            catch (Exception e) when (e is IOException or OperationCanceledException)
            {
                status.Text = e is IOException ? e.Message : L.Text("catalog_unavailable"); SetMoment("error");
                if (!button.IsDisposed) button.Enabled = true;
                return;
            }
            await install(package);
        };
        item.Add(Row(0, (button, 260)));
        return item;
    }

    /* What the catalog shows in setup previews and screenshots. */
    private static PluginCatalogIndex PreviewCatalog() => new(1,
    [
        new CatalogEntry("iss_tracker", "ISS Tracker", "1.1.0", "ClawPal plugins", "MIT", "1.1", 45134, new string('0', 64), new string('0', 64),
            new Uri(PluginCatalogContract.ReleaseBase + "iss_tracker-1.1.0.clawpal-plugin"),
            new("The space station live on a pixel map, and when it next flies over you", "Stacja kosmiczna na żywo na mapie z pikseli i kiedy znów nad tobą przeleci"))
        {
            Permissions = ["network", "storage", "settings", "autoload"],
            Domains = [new("api.wheretheiss.at", "The ISS's position while the app is on screen")],
        },
    ], []);

    private sealed record ChoiceItem(string Value, string Label) { public override string ToString() => Label; }

    /* A setting as the form shows it: the unsaved value if there is one, else the display's. */
    private string SettingValue(PluginInfo plugin, PluginSetting setting) =>
        pluginValues.TryGetValue(plugin.Id, out var values) && values.TryGetValue(setting.Key, out var value) ? value : setting.Value;

    private void ChangeSetting(PluginInfo plugin, PluginSetting setting, string value)
    {
        if (!pluginValues.TryGetValue(plugin.Id, out var values)) pluginValues[plugin.Id] = values = new();
        if (value == setting.Value) values.Remove(setting.Key); else values[setting.Key] = value;
        if (values.Count == 0) pluginValues.Remove(plugin.Id);
        Dirty(false);
    }

    private Control SettingControl(PluginInfo plugin, PluginSetting setting)
    {
        string label = setting.Label.In(L.Language), value = SettingValue(plugin, setting);
        switch (setting.Type)
        {
            case "switch":
                return Switch(label, value == "1", on => ChangeSetting(plugin, setting, on ? "1" : "0"));
            case "choice":
            {
                var box = new ChoiceBox();
                foreach (var choice in setting.Choices) box.Items.Add(new ChoiceItem(choice.Value, choice.Label.In(L.Language)));
                box.SelectedIndex = Array.FindIndex(setting.Choices, c => c.Value == value);
                box.SelectedIndexChanged += (_, _) => { if (box.SelectedItem is ChoiceItem item) ChangeSetting(plugin, setting, item.Value); };
                return Row(0, (Column(Caption(label), box), 360));
            }
            default:
            {
                var field = new ClawTextField() { Text = value };
                var hint = Note(setting.Type == "number" ? L.Text("plugin_setting_number", label, setting.Min, setting.Max) : L.Text("plugin_setting_text", label, setting.MaxLength));
                hint.Visible = false;
                field.TextChanged += (_, _) =>
                {
                    var stored = PluginContract.Normalize(setting, field.Text, out _);
                    hint.Visible = stored is null;
                    if (stored is not null) ChangeSetting(plugin, setting, stored);
                };
                return Row(0, (Column(Caption(label), field, hint), 360));
            }
        }
    }

    /* Plugin settings on Save: each changed plugin's values in one request. */
    private async Task SavePluginSettings()
    {
        if (pluginValues.Count == 0 || plugins is null) return;
        var client = new PluginClient(config);
        foreach (var (id, values) in pluginValues.ToArray())
        {
            var plugin = plugins.Plugins.FirstOrDefault(p => p.Id == id);
            if (plugin is null) { pluginValues.Remove(id); continue; }
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            await client.SaveSettingsAsync(plugin, values, timeout.Token);
            pluginValues.Remove(id);
        }
        using (var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15))) plugins = await client.ListAsync(timeout.Token);
    }

    /* The display's plugins for Home's editor and the app switches, read once the window opens. */
    private async Task LoadPlugins()
    {
        if (preview) { DisplayApps.SetPlugins(PreviewPlugins().Plugins); return; }
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(12));
            plugins = await new PluginClient(config).ListAsync(timeout.Token);
            if (!IsDisposed) RefreshAddApps();
        }
        catch (Exception e) when (e is IOException or HttpRequestException or NotSupportedException or OperationCanceledException or JsonException) { }
    }

    /* What the Plugins page shows in setup previews and screenshots: the example plugin. */
    private static PluginList PreviewPlugins() => new(new PluginStorage(6, 1, 8192, 6 * PluginContract.PackageMax, PluginContract.PackageMax, false, "1.0"),
    [
        new PluginInfo("hello", "Hello", "1.0.0", "untrusted", false, "ok", "")
        {
            Names = new("Hello", ""), Description = new("An example plugin: pixels, a counter and a line from the web", "Przykładowa wtyczka: piksele, licznik i zdanie z sieci"),
            Author = "ClawPal examples", Size = 7000, Package = 8192, Permissions = ["network", "storage", "settings"],
            Domains = [new("api.github.com", "One line of GitHub's zen when you ask for it")],
            Boxes = [[16, 26, 68, 48, 10]], Lines = [[30, 40, 30, 60], [44, 40, 44, 60], [30, 50, 44, 50], [56, 40, 56, 60], [56, 60, 70, 60], [36, 74, 64, 74]],
            Settings =
            [
                new("wave", "choice", new("How the letters move", "Ruch liter"), "gentle", "gentle")
                {
                    Choices = [new("still", new("Still", "Bez ruchu")), new("gentle", new("Gentle wave", "Łagodna fala")), new("lively", new("Lively wave", "Żywa fala"))],
                },
                new("fetch_on_open", "switch", new("Fetch a line when the app opens", "Pobieraj zdanie po otwarciu"), "1", "1"),
            ],
        },
    ]);

    /* Slots as a row of cells: filled ones in the accent. */
    private sealed class PluginStorageBar : Control
    {
        private int used, slots;
        internal PluginStorageBar() { SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint, true); AccessibleRole = AccessibleRole.ProgressBar; }
        internal void Set(int used, int slots) { this.used = used; this.slots = slots; AccessibleName = L.Text("plugins_storage_used_short", used, slots); Invalidate(); }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics; g.Clear(Parent?.BackColor ?? ClawTheme.Screen);
            if (slots <= 0) { ClawTheme.Fill(g, ClawTheme.Raised, new Rectangle(0, 0, Width, Height)); return; }
            int gap = LogicalToDeviceUnits(6);
            float cell = (Width - gap * (slots - 1)) / (float)slots;
            for (int i = 0; i < slots; ++i)
                ClawTheme.Fill(g, i < used ? ClawTheme.Accent : ClawTheme.Raised, new RectangleF(i * (cell + gap), 0, cell, Height));
        }
    }
}
