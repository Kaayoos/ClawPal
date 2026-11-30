using static LegacyApps;
using ClawPal.Companion;
using System.Drawing;
using System.Reflection;
using System.Windows.Forms;

internal static class UiChecks
{
    private static IEnumerable<Control> Descendants(Control parent) { foreach (Control child in parent.Controls) { yield return child; foreach (var nested in Descendants(child)) yield return nested; } }
    private static T Field<T>(object owner, string name) => (T)owner.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(owner)!;
    internal static int Run()
    {
        int passed = 0; Exception? failure = null;
        var thread = new Thread(() =>
        {
            try
            {
                void Check(bool ok, string name) { if (!ok) throw new Exception(name); passed++; Console.WriteLine("PASS: " + name); }
                using var connection = new Connection(new Configuration());

                using (var setup = new SetupForm(new Configuration(), connection, true) { ShowInTaskbar = false })
                {
                    setup.Show(); Application.DoEvents();
                    var poster = Descendants(setup).OfType<WelcomePoster>().Single(); var steps = Descendants(setup).OfType<StepList>().Single();
                    var version = Descendants(setup).OfType<Label>().Single(l => l.Parent == steps.Parent && l.Text.StartsWith("ClawPal 0", StringComparison.Ordinal));
                    Check(poster.Visible && !steps.Parent!.Visible, "Setup opens on the welcome poster, without the rail of steps");
                    var strip = Descendants(poster).Where(c => c is ChoiceBox or ClawButton).ToArray();
                    Check(strip.OfType<ChoiceBox>().Count(c => c.Items.Any(i => i is LanguageChoice)) == 2 && strip.OfType<ClawButton>().Count(b => b.Primary) == 1, "The welcome strip offers both languages and one way in");
                    foreach (var size in new[] { new Size(960, 700), new Size(1080, 760), new Size(1500, 960) })
                    {
                        setup.ClientSize = size; Application.DoEvents();
                        Check(!poster.Crab.Visible || (poster.Crab.Top >= poster.SentenceBounds.Bottom && poster.Crab.Bottom <= poster.Seam + poster.Crab.Height / 4), $"The welcome crab stands under the words, on the strip, at {size.Width}x{size.Height}");
                        Check(strip.All(c => c.Top >= poster.Seam && c.Bottom <= poster.Height && !c.Bounds.IntersectsWith(poster.PhotoArea)), $"The strip's fields and button sit on the strip, clear of the picture, at {size.Width}x{size.Height}");
                        Check(!poster.HeadlineBounds.IntersectsWith(poster.PhotoArea) && poster.HeadlineBounds.Height <= poster.HeadlineBounds.Width, $"The welcome headline stays clear of the picture at {size.Width}x{size.Height}");
                    }

                    var stepField = typeof(SetupForm).GetField("step", BindingFlags.NonPublic | BindingFlags.Instance)!;
                    void Go(int index) { stepField.SetValue(setup, Enum.ToObject(stepField.FieldType, index)); typeof(SetupForm).GetMethod("ShowStep", BindingFlags.NonPublic | BindingFlags.Instance)!.Invoke(setup, null); Application.DoEvents(); }
                    Go(1);
                    var back = Field<ClawButton>(setup, "back"); var next = Field<ClawButton>(setup, "next"); var status = Field<Label>(setup, "status");
                    Check(back.Visible && !back.Bounds.IntersectsWith(status.Bounds) && !back.Bounds.IntersectsWith(next.Bounds), "Back stays visible and clear of the status line on later steps");
                    Check(steps.Parent!.Visible && !poster.Visible, "Later steps show the rail of steps beside the screen");
                    var crab = Descendants(setup).OfType<CrabView>().Single(c => c.Parent != poster); var title = Descendants(setup).OfType<ClawHeading>().Single();
                    foreach (var size in new[] { new Size(960, 700), new Size(1080, 760), new Size(1500, 960) })
                    {
                        setup.ClientSize = size; Application.DoEvents();
                        Check(!crab.Bounds.IntersectsWith(title.Bounds) && !version.Bounds.IntersectsWith(steps.Bounds) && version.Bottom <= steps.Parent.ClientSize.Height, $"The page's crab, the steps and the version keep clear of each other at {size.Width}x{size.Height}");
                    }
                    Go(3);
                    var lookPicker = Descendants(setup).OfType<LookPicker>().Single();
                    Descendants(lookPicker).OfType<ThemeCard>().Single(c => c.ThemeId == "studio").PerformClick(); Application.DoEvents();
                    Check(lookPicker.Theme == "studio" && setup.BackColor == ClawTheme.Case && steps.Parent.BackColor == ClawTheme.Case && Descendants(setup).OfType<ClawHeading>().Single().ForeColor == ClawTheme.Ink, "Choosing Studio for the display leaves this app's own look as it is");
                    // Four looks, two to a row: every card whole, none overlapping, the accent title below them all.
                    var cards = Descendants(lookPicker).OfType<ThemeCard>().ToArray();
                    Check(cards.Length == Themes.Ids.Count && cards.All(c => c.Visible && c.Right <= lookPicker.ClientSize.Width && c.Bottom <= lookPicker.Height)
                        && cards.SelectMany((a, i) => cards.Skip(i + 1).Select(b => (a, b))).All(p => !p.a.Bounds.IntersectsWith(p.b.Bounds)), "Every look has a whole card of its own, two to a row");
                    Descendants(lookPicker).OfType<ThemeCard>().Single(c => c.ThemeId == "crastudio").PerformClick(); Application.DoEvents();
                    Check(lookPicker.Theme == "crastudio" && L.Variant == "studio" && setup.BackColor == ClawTheme.Case, "Choosing Crastudio uses the crab-free wording and leaves this app's own look as it is");
                    L.SetVariant(Themes.Default); Application.DoEvents();

                    Go(2);
                    var picker = Descendants(setup).OfType<WifiPicker>().Single(); var ssid = Field<ClawTextField>(setup, "ssid");
                    Check(picker.Networks.Items.Count == 3 && ssid.Text == "Home Wi-Fi", "The Wi-Fi list fills the name with the network this PC uses");
                    picker.Networks.SelectedIndex = picker.Networks.Items.Cast<WifiNetwork>().ToList().FindIndex(n => !n.Has24GHz); Application.DoEvents();
                    Check(ssid.Text == "Home Wi-Fi 5G" && Descendants(picker).OfType<Label>().Any(l => l.ForeColor == ClawTheme.Warning), "Picking a 5 GHz-only network fills its name and warns that the display can't join it");
                    Check(new WifiNetwork("Cafe", 50, true, false, false).ToString().Contains(L.Text("wifi_open")) && new WifiNetwork("Office", 90, false, true, false).ToString().Contains(L.Text("wifi_5ghz_only")), "Network entries say when one is open or 5 GHz only");
                    ssid.Text = "Typed by hand"; picker.Networks.Items.Clear(); Check(ssid.Text == "Typed by hand", "A typed network name stays when the list changes");
                    setup.Close();
                }

                var settings = new DeviceSettings() with { HomeOrder=K(0) };
                using (var form = new SettingsForm(new Configuration { DisplaySettings = settings }, connection, true) { ShowInTaskbar = false })
                {
                    form.Show(); Application.DoEvents();
                    void Page(string name) { Descendants(form).OfType<ClawButton>().Single(c => c.Text == name && c.Parent?.Dock == DockStyle.Left).PerformClick(); Application.DoEvents(); }
                    Page("Home");
                    var chips = Descendants(form).OfType<AppChip>().ToArray();
                    Check(chips.Length > 0 && chips.All(c => c.Enabled) && chips.All(c => c.App.Key != Key(0)), "Add to Home offers every enabled app that isn't on Home yet");
                    chips.First(c => c.App.Key == Key(2)).PerformClick(); Application.DoEvents();
                    var draft = Field<DeviceSettings>(form, "draft");
                    Check(draft.HomeOrder.SequenceEqual(K( 0, 2 )) && !Descendants(form).OfType<AppChip>().Any(c => c.App.Key == Key(2)), "Clicking an app adds it to Home and removes it from the choices");
                    foreach (int id in new[] { 1, 3, 4 }) { Descendants(form).OfType<AppChip>().First(c => c.App.Key == Key(id)).PerformClick(); Application.DoEvents(); }
                    Check(Field<DeviceSettings>(form, "draft").HomeOrder.Length == 5 && Descendants(form).OfType<AppChip>().All(c => !c.Enabled), "A full Home turns the remaining choices off");
                    Page("Apps");
                    var switches = Descendants(form).OfType<ClawSwitch>().Select(s => s.Text).ToArray();
                    Check(switches.Contains(L.Text("track_game_fps_in_pc_monitor")) && switches.Contains(L.Text("claude_live_limits")) && switches.Contains(DisplayApps.Get(Key(2)).Name) && switches.Contains(DisplayApps.Get(Key(4)).Name) && switches.Contains(DisplayApps.Get(Key(7)).Name), "App options live with their apps on the Apps page");
                    Check(Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("claude_link_button")), "The Claude Code connection is under Claude Code in Apps");
                    Page("PC app");
                    Check(Descendants(form).OfType<ClawSwitch>().Any(s => s.Text == L.Text("start_clawpal_with_windows")) && !Descendants(form).OfType<ClawSwitch>().Any(s => s.Text == L.Text("claude_live_limits")), "The PC app page keeps only settings for the PC app itself");
                    Page("Connection");
                    Check(Descendants(form).OfType<WifiPicker>().Single().Networks.Items.Count == 3, "Changing Wi-Fi also offers nearby networks");
                    // Plugins have a page of their own; the preview shows the example plugin.
                    Check(!Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("plugin_install_button")), "Install plugin from file is not on the other pages");
                    Page("Apps");
                    Check(!Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("plugin_install_button")) && !Descendants(form).OfType<ClawSwitch>().Any(s => s.AccessibleName == "Hello"),
                          "Plugins are not listed on the Apps page");
                    Page("Plugins");
                    var labels = Descendants(form).OfType<Label>().Select(l => l.Text).ToArray();
                    Check(labels.Contains(L.Text("plugins_storage_used", 1, 6, 8)) && labels.Contains(L.Text("plugins_developer_off")), "Plugins says how many slots are used, how much room they take, and developer mode");
                    Check(Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("plugin_install_button")) && labels.Contains(L.Text("catalog_note")),
                          "Install from file is on the Plugins page, beside the catalog");
                    Check(labels.Contains("ISS Tracker") && Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("catalog_needs_display_update") && !b.Enabled) &&
                          Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("plugins_gallery_browse")),
                          "The catalog lists its plugins, and one for a newer plugin API than the display's can't be added");
                    Check(labels.Any(l => l.Contains(L.Text("plugin_version", "1.0.0")) && l.Contains(L.Text("plugin_unverified")) && l.Contains(L.Text("plugin_size", 8))) &&
                          Descendants(form).OfType<ClawButton>().Any(b => b.Text == L.Text("plugin_remove_button")), "Each plugin shows its version, whether it is verified, its size and Remove");
                    Check(labels.Contains(PluginClient.Declarations(["network", "storage", "settings"], [new("api.github.com", "One line of GitHub's zen when you ask for it")])) &&
                          labels.Any(l => l.Contains("api.github.com")), "Each plugin shows what its author declares it uses and connects to");
                    var wave = Descendants(form).OfType<ChoiceBox>().Single(c => c.Text == "Gentle wave");
                    Check(Descendants(form).OfType<ClawSwitch>().Any(s => s.Text == "Fetch a line when the app opens" && s.Checked) && Descendants(form).OfType<ClawSwitch>().Any(s => s.AccessibleName == "Hello"),
                          "Each plugin has its switch and its own settings from its manifest");
                    wave.SelectedIndex = 2; Application.DoEvents();
                    var pending = Field<Dictionary<string, Dictionary<string, string>>>(form, "pluginValues");
                    Check(pending.TryGetValue("hello", out var values) && values["wave"] == "lively", "Changing a plugin's setting waits for Save");
                    wave.SelectedIndex = 1; Application.DoEvents();
                    Check(!pending.ContainsKey("hello"), "Changing it back leaves nothing to save");
                    Page("Home");
                    Check(Descendants(form).OfType<AppChip>().Any(c => c.App.Key == "p_hello" && c.App is PluginApp), "Home's editor offers installed plugins too");
                    typeof(SettingsForm).GetMethod("ShowPage", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.Invoke(form, [SettingsForm.SettingsPage.About]);
                    Application.DoEvents();
                    Check(Descendants(form).OfType<Label>().Any(l => l.Text == L.Text("about_firmware_space", FirmwareSpace.Megabytes(2_691_072), FirmwareSpace.Megabytes(4_128_768))),
                          "About says how much of the update space the firmware takes");
                    Check(!FirmwareSpace.Low(2_691_072, 4_128_768) && !FirmwareSpace.Low(3_145_728 - 262_144, 3_145_728) && FirmwareSpace.Low(3_145_728 - 262_143, 3_145_728) && !FirmwareSpace.Low(100, 0),
                          "Under 256 KB of update space left counts as low");
                    form.Close();
                }
            }
            catch (Exception e) { failure = e; }
        });
        thread.SetApartmentState(ApartmentState.STA); thread.Start();
        if (!thread.Join(TimeSpan.FromSeconds(60))) throw new Exception("UI checks timed out");
        if (failure is not null) throw new Exception("UI checks failed", failure);
        return passed;
    }
}
