using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace MagicCommunity;

// Explorer COM can stall; isolate this one user gesture in a bounded STA helper.
internal static class WindowsRunDialogCommand
{
    internal static async Task Open(CancellationToken cancellation)
    {
        var start = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardInput = true, RedirectStandardError = true, StandardErrorEncoding = Encoding.UTF8 };
        if (Path.GetFileNameWithoutExtension(start.FileName).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            start.ArgumentList.Add(Assembly.GetExecutingAssembly().Location);
        start.ArgumentList.Add("--windows-run-dialog");
        using var child = Process.Start(start) ?? throw new IOException("Windows 运行窗口未启动。");
        var error = child.StandardError.ReadToEndAsync(cancellation);
        AllowSetForegroundWindow((uint)child.Id);
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        deadline.CancelAfter(TimeSpan.FromSeconds(8));
        try
        {
            await child.StandardInput.WriteLineAsync("confirm".AsMemory(), deadline.Token);
            child.StandardInput.Close();
            await child.WaitForExitAsync(deadline.Token);
            string detail = (await error).Trim();
            if (child.ExitCode != 0) throw new IOException(detail.Length is > 0 and <= 2048 ? detail : "Windows 未打开运行窗口。");
        }
        catch
        {
            // This is our own helper, never Explorer or a user process.
            try { if (!child.HasExited) child.Kill(); } catch (InvalidOperationException) when (child.HasExited) { }
            await child.WaitForExitAsync();
            throw;
        }
    }
    internal static int Run() => RecycleBinCommand.Run(() =>
    {
        object? shell = null;
        try { shell = Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application")!); ((dynamic)shell!).FileRun(); }
        finally { if (shell is not null && Marshal.IsComObject(shell)) Marshal.ReleaseComObject(shell); }
    }, @"Local\MagicCommunity.RunDialog");
    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(uint pid);
}
