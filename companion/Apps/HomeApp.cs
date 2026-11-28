namespace ClawPal.Companion;

/* Home: the display's own home base, always on; the Home page edits its shortcuts. */
internal sealed class HomeApp : DisplayApp
{
    public override string Key => "home";
    public override int? LegacyId => 5;
    public override string Name => L.Text("home");
    public override string Description => L.Text("home");
    public override bool ShownOffline => true;
}
