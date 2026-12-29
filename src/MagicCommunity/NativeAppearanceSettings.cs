using Microsoft.Win32;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// User-initiated only. No background polling or elevation.
internal static class NativeAppearanceSettings
{
    private const string Path = @"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize";
    private const string Apps = "AppsUseLightTheme", Shell = "SystemUsesLightTheme";
    private static int writing;

    internal static bool IsDark => ReadDark() ?? false;

    internal static bool? ReadDark()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(Path);
            return (key?.GetValue(Apps) ?? 1) switch { 0 => true, 1 => false, _ => null };
        }
        catch (Exception e) when (e is System.IO.IOException or UnauthorizedAccessException or System.Security.SecurityException)
        {
            return null;
        }
    }

    internal static void SetDark(bool dark, CancellationToken cancellation = default)
    {
        cancellation.ThrowIfCancellationRequested();
        if (Interlocked.CompareExchange(ref writing, 1, 0) != 0)
            throw new InvalidOperationException("Windows 正在写入主题设置。");
        try
        {
            using var key = Registry.CurrentUser.CreateSubKey(Path, true) ?? throw new InvalidOperationException("无法写入主题设置。");
            int value = dark ? 0 : 1;
            object? beforeApps = key.GetValue(Apps), beforeSystem = key.GetValue(Shell);
            bool wroteApps = false, wroteShell = false;
            try
            {
                cancellation.ThrowIfCancellationRequested();
                key.SetValue(Apps, value, RegistryValueKind.DWord);
                wroteApps = true;
                cancellation.ThrowIfCancellationRequested();
                key.SetValue(Shell, value, RegistryValueKind.DWord);
                wroteShell = true;
                if (!Equals(key.GetValue(Apps), value) || !Equals(key.GetValue(Shell), value))
                    throw new InvalidOperationException("Windows 未确认主题设置。");
                cancellation.ThrowIfCancellationRequested();
            }
            catch
            {
                if (wroteShell) Restore(key, Shell, value, beforeSystem);
                if (wroteApps) Restore(key, Apps, value, beforeApps);
                throw;
            }
        }
        finally { Volatile.Write(ref writing, 0); }

        // Windows applies the timeout per window. The UI has a separate total
        // deadline. No writes or rollbacks are allowed after the broadcast starts.
        if (SendMessageTimeout(new IntPtr(0xffff), 0x1a, 0, "ImmersiveColorSet", 2, 200, out _) == 0)
            throw new InvalidOperationException("Windows 未确认主题变更通知。");
        cancellation.ThrowIfCancellationRequested();
        using var actual = Registry.CurrentUser.OpenSubKey(Path);
        if (!Equals(actual?.GetValue(Shell), dark ? 0 : 1) || !Equals(actual?.GetValue(Apps), dark ? 0 : 1))
            throw new InvalidOperationException("Windows 主题状态已变化。");
    }

    private static void Restore(RegistryKey key, string name, int written, object? before)
    {
        try
        {
            if (!Equals(key.GetValue(name), written)) return;
            if (before is int n) key.SetValue(name, n, RegistryValueKind.DWord);
            else if (before is null) key.DeleteValue(name, false);
        }
        catch (Exception e) when (e is System.IO.IOException or UnauthorizedAccessException or System.Security.SecurityException) { }
    }

    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern IntPtr SendMessageTimeout(IntPtr window, int message, IntPtr w, string l, uint flags, uint timeout, out IntPtr result);
}
