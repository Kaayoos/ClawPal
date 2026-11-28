namespace ClawPal.Companion;

/* Codex: the account's limits and recorded task activity. */
internal sealed class CodexApp : DisplayApp
{
    public override string Key => "codex";
    public override int? LegacyId => 4;
    public override string Name => L.Text("codex");
    public override string Description => L.Text("account_limits_and_recorded_task_activity");
    public override string Mascot => "typing";
    public override bool ShownOffline => true;
    public override bool OpensByItself => true;
    internal override string? Logo => "CodexLogo.png";
}
