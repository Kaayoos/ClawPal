namespace ClawPal.Companion;

/* Claude Code: limits and session activity through the hooks ClawPal installs (docs/CLAUDE.md). */
internal sealed class ClaudeApp : DisplayApp
{
    public override string Key => "claude";
    public override int? LegacyId => 7;
    public override string Name => L.Text("claude_code");
    public override string Description => L.Text("claude_description");
    public override string Mascot => "typing";
    public override bool ShownOffline => true;
    public override bool OpensByItself => true;
    internal override string? Logo => "ClaudeLogo2.png";
    internal override void Options(AppOptions o)
    {
        o.Add(AppOptions.Caption(L.Text("claude_link_title")), 4);
        o.Add(AppOptions.Note(L.Text("claude_link_description")));
        var claudeLink = new ClawButton() { Text = L.Text("claude_link_button") };
        var claudeUnlink = new ClawButton() { Text = L.Text("claude_link_disconnect") };
        o.Add(AppOptions.Row(520, (claudeLink, 0), (claudeUnlink, 0)));
        var claudeStatus = o.Add(AppOptions.Note(o.Preview ? L.Text("claude_link_ready") : ClaudeBridge.Status), 16);
        var liveSwitch = o.Add(AppOptions.Switch(L.Text("claude_live_limits"), o.Value("claude.live", o.Config.ClaudeLiveUsage), value => o.Change("claude.live", value, (c, v) => c.ClaudeLiveUsage = v)), 2);
        o.Add(AppOptions.Note(L.Text("claude_live_description")));
        claudeLink.Click += (_, _) => { try { if (!o.Preview) ClaudeBridge.Install(); claudeStatus.Text = L.Text("claude_link_ready"); o.Moment("happy"); } catch (Exception error) { claudeStatus.Text = error.Message; o.Moment("error"); } };
        claudeUnlink.Click += (_, _) => { try { if (!o.Preview) { ClaudeBridge.Uninstall(); o.Config.ClaudeLiveUsage = false; o.Config.Save(); } liveSwitch.Checked = false; claudeStatus.Text = L.Text("claude_link_removed"); o.Moment(null); } catch (Exception error) { claudeStatus.Text = error.Message; o.Moment("error"); } };
    }
}
