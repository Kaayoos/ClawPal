using System.Runtime.InteropServices;

namespace ClawPal.Companion;

/* Screen Pin's shortcut, registered with RegisterHotKey on a message-only window of ClawPal's own.
   Windows delivers WM_HOTKEY to that window; nothing watches the keyboard, and no hook is
   installed (SetWindowsHookEx is never used, see ScreenCapture.cs). */
internal sealed class GlobalHotkey : NativeWindow, IDisposable
{
    private const int Id = 0x5C1A, WmHotkey = 0x0312;
    private bool registered;
    public event Action? Pressed;
    public PinHotkey Current { get; private set; }

    public GlobalHotkey() => CreateHandle(new CreateParams { Parent = new IntPtr(-3) /* HWND_MESSAGE */ });

    // False when another app already owns the shortcut; then the tray menu still starts a pin.
    public bool Register(PinHotkey hotkey)
    {
        Unregister();
        Current = hotkey;
        if (hotkey.IsNone || !hotkey.IsValid) return hotkey.IsNone;
        registered = RegisterHotKey(Handle, Id, (uint)(hotkey.Modifiers | PinHotkey.NoRepeat), (uint)hotkey.Key);
        if (!registered) Log.Write($"Pin shortcut {hotkey.Text()} is taken by another app.");
        return registered;
    }

    public bool Registered => registered;

    private void Unregister()
    {
        if (registered) UnregisterHotKey(Handle, Id);
        registered = false;
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == WmHotkey && (int)m.WParam == Id) { Pressed?.Invoke(); return; }
        base.WndProc(ref m);
    }

    public void Dispose() { Unregister(); DestroyHandle(); }

    // Whether a shortcut can be registered right now, for the settings page to warn before saving.
    public static bool Available(PinHotkey hotkey, PinHotkey current)
    {
        if (hotkey.IsNone || hotkey == current) return true;
        using var probe = new GlobalHotkey();
        return probe.Register(hotkey);
    }

    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool RegisterHotKey(IntPtr hwnd, int id, uint modifiers, uint key);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool UnregisterHotKey(IntPtr hwnd, int id);
}
