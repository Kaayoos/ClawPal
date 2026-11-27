using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;

namespace ClawPal.Companion;

/* ============================================================================================
   SCREEN PIN NEVER INJECTS ANYTHING INTO ANOTHER PROCESS.

   - A pin is a copy of the desktop taken with GDI (BitBlt from the screen's device context), the
     way a screenshot tool does, the moment the shortcut is pressed. The selection overlay is
     ClawPal's own window, drawn over that copy.
   - A pin's name comes from GetWindowText and the process's image name from
     QueryFullProcessImageName, which read what Windows already knows about the window.

   Never add any of these, for any reason: DLL injection, SetWindowsHookEx (keyboard, mouse or any
   other hook), CreateRemoteThread, reading or writing another process's memory, DirectX/Vulkan/
   OpenGL present hooks or overlays ("game capture"), or driver tricks. Anti-cheat software bans
   for exactly those, and users must never risk a game account for a pin.

   A window that excludes itself from capture (SetWindowDisplayAffinity) or plays DRM video shows
   black in the copy. ClawPal pins it as it is and never works around it.
   ============================================================================================ */

internal static class CaptureNative
{
    internal static readonly IntPtr PerMonitorV2 = new(-4);
    [DllImport("user32.dll")] internal static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsWindow(IntPtr hwnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] internal static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll")] internal static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] internal static extern int GetWindowLong(IntPtr hwnd, int index);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool EnumWindows(EnumWindowsProc callback, IntPtr data);
    internal delegate bool EnumWindowsProc(IntPtr hwnd, IntPtr data);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, MonitorEnumProc callback, IntPtr data);
    internal delegate bool MonitorEnumProc(IntPtr monitor, IntPtr dc, ref RECT rect, IntPtr data);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool GetMonitorInfo(IntPtr monitor, ref MONITORINFOEX info);
    [DllImport("shcore.dll")] internal static extern int GetDpiForMonitor(IntPtr monitor, int type, out uint dpiX, out uint dpiY);
    [DllImport("dwmapi.dll")] internal static extern int DwmGetWindowAttribute(IntPtr hwnd, int attribute, out RECT value, int size);
    [DllImport("dwmapi.dll")] internal static extern int DwmGetWindowAttribute(IntPtr hwnd, int attribute, out int value, int size);
    [DllImport("kernel32.dll")] internal static extern IntPtr OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint id);
    [DllImport("kernel32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool QueryFullProcessImageName(IntPtr process, int flags, StringBuilder name, ref int size);
    [DllImport("user32.dll")] internal static extern IntPtr GetDC(IntPtr hwnd);
    [DllImport("user32.dll")] internal static extern int ReleaseDC(IntPtr hwnd, IntPtr dc);
    [DllImport("gdi32.dll")] internal static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] internal static extern IntPtr CreateCompatibleBitmap(IntPtr dc, int width, int height);
    [DllImport("gdi32.dll")] internal static extern IntPtr SelectObject(IntPtr dc, IntPtr gdiObject);
    [DllImport("gdi32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool BitBlt(IntPtr dest, int x, int y, int w, int h, IntPtr source, int sx, int sy, int rop);
    [DllImport("gdi32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool DeleteObject(IntPtr gdiObject);
    [DllImport("gdi32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool DeleteDC(IntPtr dc);
    [StructLayout(LayoutKind.Sequential)] internal struct RECT { public int Left, Top, Right, Bottom; public PinRect Rect => PinRect.FromEdges(Left, Top, Right, Bottom); }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] internal struct MONITORINFOEX
    {
        public int Size; public RECT Monitor, Work; public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Device;
    }
    internal const int DwmExtendedFrameBounds = 9, DwmCloaked = 14, GwlExStyle = -20, WsExToolWindow = 0x80, WsExNoActivate = 0x08000000;
    internal const uint ProcessQueryLimited = 0x1000;
}

/* Runs the calling thread per-monitor DPI aware until disposed, so window, monitor and cursor
   coordinates are physical pixels on every screen whatever the rest of the app uses. */
internal readonly struct DpiScope : IDisposable
{
    private readonly IntPtr previous;
    private DpiScope(IntPtr previous) => this.previous = previous;
    public static DpiScope PerMonitor() => new(CaptureNative.SetThreadDpiAwarenessContext(CaptureNative.PerMonitorV2));
    public void Dispose() { if (previous != IntPtr.Zero) CaptureNative.SetThreadDpiAwarenessContext(previous); }
}

// The window a pin was taken from, for its name.
internal sealed record PinWindow(IntPtr Handle, string Title, string Process);

internal static class ScreenInfo
{
    public static List<PinMonitor> Monitors()
    {
        using var dpi = DpiScope.PerMonitor();
        var list = new List<PinMonitor>();
        CaptureNative.EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr monitor, IntPtr dc, ref CaptureNative.RECT rect, IntPtr data) =>
        {
            var info = new CaptureNative.MONITORINFOEX { Size = Marshal.SizeOf<CaptureNative.MONITORINFOEX>() };
            if (!CaptureNative.GetMonitorInfo(monitor, ref info)) return true;
            int dpiX = CaptureNative.GetDpiForMonitor(monitor, 0, out uint x, out _) == 0 ? (int)x : 96;
            list.Add(new PinMonitor(info.Monitor.Rect, dpiX));
            return true;
        }, IntPtr.Zero);
        return list;
    }

    // The whole desktop as it looks now, in physical pixels, from the screen's device context.
    public static Bitmap? Desktop(PinRect area)
    {
        using var dpi = DpiScope.PerMonitor();
        if (area.IsEmpty) return null;
        IntPtr screen = CaptureNative.GetDC(IntPtr.Zero), memory = IntPtr.Zero, bitmap = IntPtr.Zero, old = IntPtr.Zero;
        try
        {
            memory = CaptureNative.CreateCompatibleDC(screen);
            bitmap = CaptureNative.CreateCompatibleBitmap(screen, area.Width, area.Height);
            if (memory == IntPtr.Zero || bitmap == IntPtr.Zero) return null;
            old = CaptureNative.SelectObject(memory, bitmap);
            const int SrcCopy = 0x00CC0020, CaptureBlt = 0x40000000;
            if (!CaptureNative.BitBlt(memory, 0, 0, area.Width, area.Height, screen, area.X, area.Y, SrcCopy | CaptureBlt)) return null;
            CaptureNative.SelectObject(memory, old); old = IntPtr.Zero;
            return Image.FromHbitmap(bitmap);
        }
        finally
        {
            if (old != IntPtr.Zero) CaptureNative.SelectObject(memory, old);
            if (bitmap != IntPtr.Zero) CaptureNative.DeleteObject(bitmap);
            if (memory != IntPtr.Zero) CaptureNative.DeleteDC(memory);
            CaptureNative.ReleaseDC(IntPtr.Zero, screen);
        }
    }

    public static PinWindow? Describe(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero || !CaptureNative.IsWindow(hwnd)) return null;
        var title = new StringBuilder(256); CaptureNative.GetWindowText(hwnd, title, title.Capacity);
        return new PinWindow(hwnd, title.ToString(), ProcessName(hwnd));
    }

    public static string ProcessName(IntPtr hwnd)
    {
        CaptureNative.GetWindowThreadProcessId(hwnd, out uint id);
        IntPtr process = CaptureNative.OpenProcess(CaptureNative.ProcessQueryLimited, false, id);
        if (process == IntPtr.Zero) return "";
        try
        {
            var name = new StringBuilder(1024); int size = name.Capacity;
            return CaptureNative.QueryFullProcessImageName(process, 0, name, ref size) ? Path.GetFileNameWithoutExtension(name.ToString()) : "";
        }
        finally { CaptureNative.CloseHandle(process); }
    }

    // The visible top-level window at a point, topmost first, skipping ClawPal's own windows and
    // windows Windows hides (cloaked UWP frames, other virtual desktops).
    public static IntPtr WindowAt(int x, int y, ICollection<IntPtr> skip)
    {
        using var dpi = DpiScope.PerMonitor();
        IntPtr found = IntPtr.Zero, shell = CaptureNative.GetShellWindow();
        CaptureNative.EnumWindows((hwnd, _) =>
        {
            if (skip.Contains(hwnd) || hwnd == shell || !Pickable(hwnd)) return true;
            if (CaptureNative.DwmGetWindowAttribute(hwnd, CaptureNative.DwmExtendedFrameBounds, out CaptureNative.RECT rect, Marshal.SizeOf<CaptureNative.RECT>()) != 0) return true;
            if (!rect.Rect.Contains(x, y)) return true;
            found = hwnd;
            return false;
        }, IntPtr.Zero);
        return found;
    }

    private static bool Pickable(IntPtr hwnd)
    {
        if (!CaptureNative.IsWindowVisible(hwnd) || CaptureNative.IsIconic(hwnd)) return false;
        if (CaptureNative.DwmGetWindowAttribute(hwnd, CaptureNative.DwmCloaked, out int cloaked, sizeof(int)) == 0 && cloaked != 0) return false;
        int style = CaptureNative.GetWindowLong(hwnd, CaptureNative.GwlExStyle);
        return (style & CaptureNative.WsExToolWindow) == 0 || (style & CaptureNative.WsExNoActivate) == 0;
    }
}

/* Turns a pinned area into what POST /pin carries: a baseline JPEG, scaled to fit the display's
   limits (PinContract.SendSize) and under PinContract.MaxJpegBytes. */
internal static class PinEncoder
{
    private static readonly ImageCodecInfo Jpeg = ImageCodecInfo.GetImageEncoders().First(codec => codec.MimeType == "image/jpeg");

    public static byte[] Encode(Bitmap source, int displayWidth, int displayHeight)
    {
        var (w, h) = PinContract.SendSize(source.Width, source.Height, displayWidth, displayHeight);
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            using var scaled = new Bitmap(w, h, PixelFormat.Format24bppRgb);
            using (var g = Graphics.FromImage(scaled))
            {
                g.InterpolationMode = w == source.Width && h == source.Height ? System.Drawing.Drawing2D.InterpolationMode.NearestNeighbor : System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
                g.PixelOffsetMode = System.Drawing.Drawing2D.PixelOffsetMode.Half;
                using var attributes = new ImageAttributes();
                attributes.SetWrapMode(System.Drawing.Drawing2D.WrapMode.TileFlipXY);
                g.DrawImage(source, new Rectangle(0, 0, w, h), 0, 0, source.Width, source.Height, GraphicsUnit.Pixel, attributes);
            }
            long quality = attempt switch { 0 => 85, 1 => 75, 2 => 65, _ => 55 };
            using var parameters = new EncoderParameters(1);
            parameters.Param[0] = new EncoderParameter(System.Drawing.Imaging.Encoder.Quality, quality);
            using var stream = new MemoryStream();
            scaled.Save(stream, Jpeg, parameters);
            if (stream.Length <= PinContract.MaxJpegBytes) return stream.ToArray();
            // Still too big for the display's store: smaller, then smaller again.
            if (attempt >= 2) { w = Math.Max(1, w * 4 / 5); h = Math.Max(1, h * 4 / 5); }
        }
        throw new InvalidOperationException("The picture could not be made small enough for the display.");
    }
}
