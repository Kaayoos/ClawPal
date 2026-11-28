namespace ClawPal.Companion;

/* Shortcuts: a deck of this PC's actions on the display; the Shortcuts page edits it. */
internal sealed class ShortcutsApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "your_pc_at_a_tap");
    public override string Key => "shortcuts";
    public override int? LegacyId => 8;
    public override string Name => L.Text("shortcuts");
    public override string Description => L.Text("shortcuts_app_description");
    internal override bool DrawArt(Graphics g, Rectangle r, Color ink) { ShortcutArt.Draw(g, "grid", r, ink); return true; }
    internal override void Options(AppOptions o) => o.PageButton(L.Text("edit_shortcut_tiles"), SettingsForm.SettingsPage.Shortcuts, 230);
}
