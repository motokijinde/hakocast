using System.Runtime.InteropServices;

namespace HakoCastServerWin.Bridge;

/// <summary>core_api.h の P/Invoke 定義。文字列はすべて UTF-8。</summary>
internal static class CoreApi
{
    private const string DllName = "hakocast_core.dll";

    [StructLayout(LayoutKind.Sequential)]
    internal struct HcConfig
    {
        public IntPtr DataDir;
        public IntPtr CacheDir;
        public IntPtr FfmpegPath;
        public IntPtr FfprobePath;
    }

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern IntPtr hc_create(ref HcConfig config, out IntPtr error);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_destroy(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int hc_start(IntPtr engine, int port);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_stop(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern long hc_add_folder(IntPtr engine, IntPtr path, out IntPtr error);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_remove_folder(IntPtr engine, long folderId);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_rescan(IntPtr engine, long folderId);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int hc_rotate_token(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern IntPtr hc_open_pairing(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_close_pairing(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern IntPtr hc_status_json(IntPtr engine);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void hc_free_string(IntPtr s);

    internal static IntPtr ToUtf8Ptr(string s) => Marshal.StringToCoTaskMemUTF8(s);

    internal static string? TakeString(IntPtr ptr)
    {
        if (ptr == IntPtr.Zero) return null;
        try
        {
            return Marshal.PtrToStringUTF8(ptr);
        }
        finally
        {
            hc_free_string(ptr);
        }
    }
}
