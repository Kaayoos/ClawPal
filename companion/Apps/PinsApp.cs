namespace ClawPal.Companion;

/* Pins: parts of this PC's screen pinned to the display (ScreenPins.cs); a shortcut starts a pin. */
internal sealed class PinsApp : DisplayApp
{
    internal override string PreviewNote(DeviceSettings settings) => L.DisplayText(settings.Language, "pins_description");
    public override string Key => "pins";
    public override int? LegacyId => 11;
    public override string Name => L.Text("pins");
    public override string Description => L.Text("pins_app_description");
    public override bool OpensByItself => true;
    /* Pins: a screen with a selection's corners on it, like the display's mark. */
    internal override void DrawIcon(Graphics g, RectangleF r, Pen pen, Color ink)
    {
        float x = r.X, y = r.Y, w = r.Width, h = r.Height;
        using (var frame = ClawTheme.Round(new RectangleF(x + w * .1f, y + h * .18f, w * .8f, h * .6f), w * .08f)) g.DrawPath(pen, frame);
        g.DrawLine(pen, x + w * .36f, y + h * .88f, x + w * .64f, y + h * .88f);
        foreach (var (cx, cy, dx, dy) in new[] { (.3f, .36f, 1f, 1f), (.7f, .36f, -1f, 1f), (.3f, .62f, 1f, -1f), (.7f, .62f, -1f, -1f) })
        {
            g.DrawLine(pen, x + w * cx, y + h * cy, x + w * (cx + dx * .1f), y + h * cy); g.DrawLine(pen, x + w * cx, y + h * cy, x + w * cx, y + h * (cy + dy * .08f));
        }
    }
    /* The shortcut that starts a pin, recorded by pressing it, and how capture works. */
    internal override void Options(AppOptions o)
    {
        var shortcut = o.Value("pins.shortcut", o.Config.PinShortcut);
        var field = new ClawTextField { PlaceholderText = L.Text("pin_shortcut_off") };
        field.Editor.ReadOnly = true; field.Editor.ShortcutsEnabled = false;
        field.AccessibleName = L.Text("pin_shortcut");
        void Choose(PinHotkey chosen) { shortcut = chosen; field.Text = shortcut.Text(); o.Change("pins.shortcut", chosen, (c, v) => c.PinHotkey = v == PinHotkey.Default ? null : v); }
        field.Text = shortcut.Text();
        field.Editor.KeyDown += (_, e) =>
        {
            e.SuppressKeyPress = true; e.Handled = true;
            if (e.KeyCode is Keys.ShiftKey or Keys.ControlKey or Keys.Menu or Keys.LWin or Keys.RWin or Keys.Tab) { e.SuppressKeyPress = e.KeyCode != Keys.Tab; return; }
            bool win = (GetKeyState(0x5B) & 0x8000) != 0 || (GetKeyState(0x5C) & 0x8000) != 0;
            int modifiers = (e.Control ? PinHotkey.Control : 0) | (e.Alt ? PinHotkey.Alt : 0) | (e.Shift ? PinHotkey.Shift : 0) | (win ? PinHotkey.Win : 0);
            if (modifiers == 0 && e.KeyCode is Keys.Back or Keys.Delete) { Choose(new PinHotkey(0, 0)); return; }
            var chosen = new PinHotkey(modifiers, (int)e.KeyCode);
            // A shortcut needs Ctrl, Alt or Win, so typing never starts a pin.
            if (!chosen.IsValid) { o.Status(L.Text("pin_shortcut_needs_modifier")); return; }
            Choose(chosen);
        };
        var reset = new ClawButton { Text = L.Text("pin_shortcut_reset") };
        reset.Click += (_, _) => Choose(PinHotkey.Default);
        o.Add(AppOptions.Caption(L.Text("pin_shortcut")));
        o.Add(AppOptions.Row(0, (field, 260), (reset, 160)));
        o.Add(AppOptions.Note(L.Text("pin_shortcut_note")));
        // Said here too, not only after a save: the shortcut may have been taken since ClawPal started.
        if (o.Connection.Pins.HotkeyTaken && shortcut == o.Config.PinShortcut)
        {
            var taken = AppOptions.Note(L.Text("pin_shortcut_in_use", shortcut.Text())); taken.ForeColor = ClawTheme.Warning; o.Add(taken);
        }
    }
    [System.Runtime.InteropServices.DllImport("user32.dll")] private static extern short GetKeyState(int key);
}
