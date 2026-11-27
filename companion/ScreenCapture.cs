using System.Diagnostics;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
using Windows.Graphics.Capture;
using Windows.Graphics.DirectX;
using Windows.Graphics.DirectX.Direct3D11;
using WinRT;

namespace ClawPal.Companion;

/* ============================================================================================
   SCREEN PIN CAPTURES ONLY THROUGH WINDOWS' OWN SCREEN-CAPTURE APIS. NOTHING IS EVER INJECTED.

   - Live pins use Windows.Graphics.Capture, the API Teams, Discord and the Snipping Tool use for
     screen sharing. Windows composites the window and hands ClawPal a copy; ClawPal never touches
     the other process.
   - Snapshots copy the desktop with GDI (BitBlt from the screen's device context), the way a
     screenshot tool does.
   - Window names come from GetWindowText and the process's image name from
     QueryFullProcessImageName, which read what Windows already knows about the window.

   Never add any of these, for any reason: DLL injection, SetWindowsHookEx (keyboard, mouse or any
   other hook), CreateRemoteThread, reading or writing another process's memory, DirectX/Vulkan/
   OpenGL present hooks or overlays ("game capture"), or driver tricks. Anti-cheat software bans
   for exactly those, and users must never risk a game account for a pinned window.

   A window that excludes itself from capture (SetWindowDisplayAffinity) or plays DRM video shows
   black. ClawPal reports that as "This app doesn't allow capture" and never works around it.
   ============================================================================================ */

internal static class CaptureNative
{
    internal static readonly IntPtr PerMonitorV2 = new(-4);
    [DllImport("user32.dll")] internal static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsWindow(IntPtr hwnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool ClientToScreen(IntPtr hwnd, ref POINT point);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] internal static extern bool GetWindowDisplayAffinity(IntPtr hwnd, out uint affinity);
    [DllImport("user32.dll")] internal static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern int GetClassName(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll")] internal static extern IntPtr GetAncestor(IntPtr hwnd, uint flags);
    [DllImport("user32.dll")] internal static extern IntPtr GetWindow(IntPtr hwnd, uint command);
    [DllImport("user32.dll")] internal static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] internal static extern IntPtr GetDesktopWindow();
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
    [DllImport("d3d11.dll")] internal static extern int D3D11CreateDevice(IntPtr adapter, int driverType, IntPtr software, uint flags, IntPtr levels, uint levelCount, uint sdkVersion, out IntPtr device, out int level, out IntPtr context);
    [DllImport("d3d11.dll")] internal static extern int CreateDirect3D11DeviceFromDXGIDevice(IntPtr dxgiDevice, out IntPtr graphicsDevice);
    [StructLayout(LayoutKind.Sequential)] internal struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] internal struct RECT { public int Left, Top, Right, Bottom; public PinRect Rect => PinRect.FromEdges(Left, Top, Right, Bottom); }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] internal struct MONITORINFOEX
    {
        public int Size; public RECT Monitor, Work; public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Device;
    }
    internal const int DwmExtendedFrameBounds = 9, DwmCloaked = 14, GwlExStyle = -20, WsExToolWindow = 0x80, WsExNoActivate = 0x08000000;
    internal const uint GaRoot = 2, GwHwndNext = 2, ProcessQueryLimited = 0x1000;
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

// What a pin follows: a window (and enough about it to find it again) or an area of one monitor.
internal sealed record PinWindow(IntPtr Handle, string Title, string ClassName, string Process);

internal static class ScreenInfo
{
    public static List<(IntPtr Handle, PinMonitor Monitor)> Monitors()
    {
        using var dpi = DpiScope.PerMonitor();
        var list = new List<(IntPtr, PinMonitor)>();
        CaptureNative.EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr monitor, IntPtr dc, ref CaptureNative.RECT rect, IntPtr data) =>
        {
            var info = new CaptureNative.MONITORINFOEX { Size = Marshal.SizeOf<CaptureNative.MONITORINFOEX>() };
            if (!CaptureNative.GetMonitorInfo(monitor, ref info)) return true;
            int dpiX = CaptureNative.GetDpiForMonitor(monitor, 0, out uint x, out _) == 0 ? (int)x : 96;
            list.Add((monitor, new PinMonitor(info.Monitor.Rect, dpiX)));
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
        var type = new StringBuilder(256); CaptureNative.GetClassName(hwnd, type, type.Capacity);
        return new PinWindow(hwnd, title.ToString(), type.ToString(), ProcessName(hwnd));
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

    // A window's frame as Windows.Graphics.Capture shows it, and its client area's top-left corner.
    public static bool Geometry(IntPtr hwnd, out PinRect frame, out int clientX, out int clientY)
    {
        using var dpi = DpiScope.PerMonitor();
        frame = default; clientX = clientY = 0;
        if (CaptureNative.DwmGetWindowAttribute(hwnd, CaptureNative.DwmExtendedFrameBounds, out CaptureNative.RECT rect, Marshal.SizeOf<CaptureNative.RECT>()) != 0) return false;
        var origin = new CaptureNative.POINT();
        if (!CaptureNative.ClientToScreen(hwnd, ref origin)) return false;
        frame = rect.Rect; clientX = origin.X; clientY = origin.Y;
        return !frame.IsEmpty;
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

    public static bool Pickable(IntPtr hwnd)
    {
        if (!CaptureNative.IsWindowVisible(hwnd) || CaptureNative.IsIconic(hwnd)) return false;
        if (CaptureNative.DwmGetWindowAttribute(hwnd, CaptureNative.DwmCloaked, out int cloaked, sizeof(int)) == 0 && cloaked != 0) return false;
        int style = CaptureNative.GetWindowLong(hwnd, CaptureNative.GwlExStyle);
        return (style & CaptureNative.WsExToolWindow) == 0 || (style & CaptureNative.WsExNoActivate) == 0;
    }

    // A window that has come back after closing: the same program with the same kind of window,
    // the same title preferred.
    public static IntPtr FindAgain(PinWindow window)
    {
        if (window.Process.Length == 0) return IntPtr.Zero;
        IntPtr best = IntPtr.Zero; bool sameTitle = false;
        CaptureNative.EnumWindows((hwnd, _) =>
        {
            if (!CaptureNative.IsWindowVisible(hwnd) || CaptureNative.GetAncestor(hwnd, CaptureNative.GaRoot) != hwnd) return true;
            var type = new StringBuilder(256); CaptureNative.GetClassName(hwnd, type, type.Capacity);
            if (type.ToString() != window.ClassName) return true;
            if (!string.Equals(ProcessName(hwnd), window.Process, StringComparison.OrdinalIgnoreCase)) return true;
            var title = new StringBuilder(256); CaptureNative.GetWindowText(hwnd, title, title.Capacity);
            bool same = title.ToString() == window.Title;
            if (best == IntPtr.Zero || (same && !sameTitle)) { best = hwnd; sameTitle = same; }
            return !same;
        }, IntPtr.Zero);
        return best;
    }

    // Whether a window asks Windows to keep it out of captures (WDA_MONITOR or WDA_EXCLUDEFROMCAPTURE).
    public static bool BlocksCapture(IntPtr hwnd) => CaptureNative.GetWindowDisplayAffinity(hwnd, out uint affinity) && affinity != 0;
}

/* One live capture: a window or a monitor through Windows.Graphics.Capture, with its own Direct3D
   device. Grab copies one rectangle of the newest frame out of the GPU, and only when Windows has
   delivered a new frame (it does so only when the content changes). Not thread-safe: one worker
   owns it. */
internal sealed class LiveCapture : IDisposable
{
    private static readonly Guid GraphicsCaptureItemId = new("79C3F95B-31F7-4EC2-A464-632EF5D30760");
    private static readonly Guid InteropId = new("3628E81B-3CAC-4C60-B7F4-23CE0E0C3356");
    private static readonly Guid DxgiDeviceId = new("54EC77FA-1377-44E6-8C32-88FD5F44C84C");
    private static readonly Guid DxgiAccessId = new("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1");
    private static readonly Guid Texture2DId = new("6F15AAF2-D208-4E89-9AB4-489535D34F9C");
    private static readonly Guid Session3Id = new("F2CDD966-22AE-5EA1-9596-3A289344C3BE");

    private IntPtr device, context, staging;
    private int stagingWidth, stagingHeight;
    private readonly IDirect3DDevice graphics;
    private readonly GraphicsCaptureItem item;
    private readonly Direct3D11CaptureFramePool pool;
    private readonly GraphicsCaptureSession session;
    private Windows.Graphics.SizeInt32 poolSize;
    private volatile bool closed;
    public bool Closed => closed;
    public int FrameWidth { get; private set; }
    public int FrameHeight { get; private set; }

    public static bool Supported => GraphicsCaptureSession.IsSupported();

    private LiveCapture(GraphicsCaptureItem item)
    {
        this.item = item;
        item.Closed += (_, _) => closed = true;
        const int Hardware = 1; const uint BgraSupport = 0x20, SdkVersion = 7;
        Check(CaptureNative.D3D11CreateDevice(IntPtr.Zero, Hardware, IntPtr.Zero, BgraSupport, IntPtr.Zero, 0, SdkVersion, out device, out _, out context));
        IntPtr dxgi = Query(device, DxgiDeviceId);
        try { Check(CaptureNative.CreateDirect3D11DeviceFromDXGIDevice(dxgi, out IntPtr inspectable)); graphics = MarshalInterface<IDirect3DDevice>.FromAbi(inspectable); Marshal.Release(inspectable); }
        finally { Marshal.Release(dxgi); }
        poolSize = item.Size;
        pool = Direct3D11CaptureFramePool.CreateFreeThreaded(graphics, DirectXPixelFormat.B8G8R8A8UIntNormalized, 2, poolSize);
        session = pool.CreateCaptureSession(item);
        // The cursor is never part of a pin.
        session.IsCursorCaptureEnabled = false;
        HideBorder(session);
        session.StartCapture();
    }

    public static LiveCapture ForWindow(IntPtr hwnd) => new(CreateItem(hwnd, true));
    public static LiveCapture ForMonitor(IntPtr monitor) => new(CreateItem(monitor, false));

    // Windows 11 lets a capture leave off its yellow border; Windows 10 always draws it, and then
    // the border simply stays (IGraphicsCaptureSession3 doesn't exist there).
    private static void HideBorder(GraphicsCaptureSession session)
    {
        try
        {
            IntPtr unknown = ((IWinRTObject)session).NativeObject.ThisPtr;
            if (Marshal.QueryInterface(unknown, in Session3Id, out IntPtr session3) != 0) return;
            try { unsafe { ((delegate* unmanaged[Stdcall]<IntPtr, byte, int>)(*(IntPtr**)session3)[7])(session3, 0); } }
            finally { Marshal.Release(session3); }
        }
        catch (Exception error) when (error is COMException or InvalidCastException) { }
    }

    private static GraphicsCaptureItem CreateItem(IntPtr handle, bool window)
    {
        using var factory = ActivationFactory.Get("Windows.Graphics.Capture.GraphicsCaptureItem");
        IntPtr interop = Query(factory.ThisPtr, InteropId);
        try
        {
            IntPtr pointer; Guid id = GraphicsCaptureItemId;
            unsafe { Check(((delegate* unmanaged[Stdcall]<IntPtr, IntPtr, Guid*, IntPtr*, int>)(*(IntPtr**)interop)[window ? 3 : 4])(interop, handle, &id, &pointer)); }
            try { return GraphicsCaptureItem.FromAbi(pointer); }
            finally { Marshal.Release(pointer); }
        }
        finally { Marshal.Release(interop); }
    }

    // Copies `crop` (in frame pixels) of the newest frame into BGRA, or returns null when no new
    // frame came since the last call. FrameWidth and FrameHeight give the frame's size.
    public byte[]? Grab(Func<int, int, PinRect> crop, out PinRect area)
    {
        area = default;
        Direct3D11CaptureFrame? newest = null;
        for (var frame = pool.TryGetNextFrame(); frame is not null; frame = pool.TryGetNextFrame()) { newest?.Dispose(); newest = frame; }
        if (newest is null) return null;
        using (newest)
        {
            var size = newest.ContentSize;
            if (size.Width != poolSize.Width || size.Height != poolSize.Height)
            {
                // The window changed size: frames from now on come at the new size.
                poolSize = size;
                pool.Recreate(graphics, DirectXPixelFormat.B8G8R8A8UIntNormalized, 2, size);
            }
            FrameWidth = size.Width; FrameHeight = size.Height;
            area = crop(size.Width, size.Height);
            if (area.IsEmpty) return Array.Empty<byte>();
            IntPtr surface = MarshalInterface<IDirect3DSurface>.FromManaged(newest.Surface);
            IntPtr access = IntPtr.Zero, texture = IntPtr.Zero;
            try
            {
                access = Query(surface, DxgiAccessId);
                Guid id = Texture2DId;
                unsafe { Check(((delegate* unmanaged[Stdcall]<IntPtr, Guid*, IntPtr*, int>)(*(IntPtr**)access)[3])(access, &id, &texture)); }
                return Copy(texture, area);
            }
            finally
            {
                if (texture != IntPtr.Zero) Marshal.Release(texture);
                if (access != IntPtr.Zero) Marshal.Release(access);
                Marshal.Release(surface);
            }
        }
    }

    [StructLayout(LayoutKind.Sequential)] private struct TextureDesc { public uint Width, Height, MipLevels, ArraySize, Format, SampleCount, SampleQuality, Usage, BindFlags, CpuAccessFlags, MiscFlags; }
    [StructLayout(LayoutKind.Sequential)] private struct Box { public uint Left, Top, Front, Right, Bottom, Back; }
    [StructLayout(LayoutKind.Sequential)] private struct Mapped { public IntPtr Data; public uint RowPitch, DepthPitch; }

    private unsafe byte[] Copy(IntPtr texture, PinRect area)
    {
        if (staging == IntPtr.Zero || stagingWidth != area.Width || stagingHeight != area.Height)
        {
            if (staging != IntPtr.Zero) { Marshal.Release(staging); staging = IntPtr.Zero; }
            // B8G8R8A8_UNORM, read back by the CPU.
            var desc = new TextureDesc { Width = (uint)area.Width, Height = (uint)area.Height, MipLevels = 1, ArraySize = 1, Format = 87, SampleCount = 1, Usage = 3, CpuAccessFlags = 0x20000 };
            IntPtr created;
            Check(((delegate* unmanaged[Stdcall]<IntPtr, TextureDesc*, IntPtr, IntPtr*, int>)(*(IntPtr**)device)[5])(device, &desc, IntPtr.Zero, &created));
            staging = created; stagingWidth = area.Width; stagingHeight = area.Height;
        }
        var box = new Box { Left = (uint)area.X, Top = (uint)area.Y, Front = 0, Right = (uint)area.Right, Bottom = (uint)area.Bottom, Back = 1 };
        // ID3D11DeviceContext::CopySubresourceRegion (slot 46), Map (14), Unmap (15).
        ((delegate* unmanaged[Stdcall]<IntPtr, IntPtr, uint, uint, uint, uint, IntPtr, uint, Box*, void>)(*(IntPtr**)context)[46])(context, staging, 0, 0, 0, 0, texture, 0, &box);
        Mapped mapped;
        Check(((delegate* unmanaged[Stdcall]<IntPtr, IntPtr, uint, uint, uint, Mapped*, int>)(*(IntPtr**)context)[14])(context, staging, 0, 1, 0, &mapped));
        try
        {
            int row = area.Width * 4;
            var pixels = new byte[row * area.Height];
            for (int y = 0; y < area.Height; ++y) Marshal.Copy(mapped.Data + (int)(y * mapped.RowPitch), pixels, y * row, row);
            return pixels;
        }
        finally { ((delegate* unmanaged[Stdcall]<IntPtr, IntPtr, uint, void>)(*(IntPtr**)context)[15])(context, staging, 0); }
    }

    private static IntPtr Query(IntPtr unknown, Guid id)
    {
        Check(Marshal.QueryInterface(unknown, in id, out IntPtr result));
        return result;
    }

    private static void Check(int hresult) { if (hresult < 0) Marshal.ThrowExceptionForHR(hresult); }

    public void Dispose()
    {
        try { session.Dispose(); } catch (Exception error) when (error is COMException or ObjectDisposedException) { }
        try { pool.Dispose(); } catch (Exception error) when (error is COMException or ObjectDisposedException) { }
        if (staging != IntPtr.Zero) { Marshal.Release(staging); staging = IntPtr.Zero; }
        if (context != IntPtr.Zero) { Marshal.Release(context); context = IntPtr.Zero; }
        if (device != IntPtr.Zero) { Marshal.Release(device); device = IntPtr.Zero; }
        (graphics as IDisposable)?.Dispose();
    }
}

/* Turns a captured rectangle into what POST /pin carries: a baseline JPEG, scaled to fit the
   display's limits (PinContract.SendSize) and under PinContract.MaxJpegBytes. */
internal static class PinEncoder
{
    private static readonly ImageCodecInfo Jpeg = ImageCodecInfo.GetImageEncoders().First(codec => codec.MimeType == "image/jpeg");

    public static Bitmap FromBgra(byte[] bgra, int width, int height)
    {
        var bitmap = new Bitmap(width, height, PixelFormat.Format32bppRgb);
        var data = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, PixelFormat.Format32bppRgb);
        try { for (int y = 0; y < height; ++y) Marshal.Copy(bgra, y * width * 4, data.Scan0 + y * data.Stride, width * 4); }
        finally { bitmap.UnlockBits(data); }
        return bitmap;
    }

    public static byte[] Bgra(Bitmap bitmap, out int stride)
    {
        var data = bitmap.LockBits(new Rectangle(0, 0, bitmap.Width, bitmap.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
        try
        {
            stride = bitmap.Width * 4;
            var pixels = new byte[stride * bitmap.Height];
            for (int y = 0; y < bitmap.Height; ++y) Marshal.Copy(data.Scan0 + y * data.Stride, pixels, y * stride, stride);
            return pixels;
        }
        finally { bitmap.UnlockBits(data); }
    }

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
