using System.ComponentModel;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// The OS assigns the job at process creation. Even an owner crash closes only this child.
// Explicit handle inheritance keeps unrelated handles and the product's credentials out of the CLI.
internal static class HiShareProcess
{
    internal static async Task<int> Run(string image, IReadOnlyList<string> args, string profile,
        Action<bool, string> line, CancellationToken token)
    {
        using var identity = WindowsIdentity.GetCurrent();
        if (new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator))
            throw new HiShareProblem("请以普通用户身份运行社区版后再使用华为分享。");
        token.ThrowIfCancellationRequested();
        Directory.CreateDirectory(profile);
        using var job = CreateJobObject(0, null);
        if (job.IsInvalid) throw new Win32Exception();
        var limits = new ExtendedLimits { Basic = new() { Flags = 0x2000 | 8, Active = 1 } };
        if (!SetLimits(job, 9, ref limits, (uint)Marshal.SizeOf<ExtendedLimits>())) throw new Win32Exception();
        uint noClipboard = 2 | 4;
        if (!SetUi(job, 4, ref noClipboard, sizeof(uint))) throw new Win32Exception();

        using var stdout = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
        using var stderr = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
        using var stdin = new AnonymousPipeServerStream(PipeDirection.Out, HandleInheritability.Inheritable);
        nint[] handles = [stdin.ClientSafePipeHandle.DangerousGetHandle(), stdout.ClientSafePipeHandle.DangerousGetHandle(),
            stderr.ClientSafePipeHandle.DangerousGetHandle()];
        using var attributes = new Attributes(handles, job.DangerousGetHandle());
        var startup = new StartupEx { Startup = new() { Size = Marshal.SizeOf<StartupEx>(), Flags = 0x100,
            Input = handles[0], Output = handles[1], Error = handles[2] }, Attributes = attributes.List };
        string windows = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        string temp = Path.Combine(profile, "temp");
        Directory.CreateDirectory(temp);
        string[] env = [$"APPDATA={profile}", "COMPUTERNAME=Magic-PC", "HISHARE_CONFIRM=1", $"LOCALAPPDATA={profile}",
            $"PATH={Environment.SystemDirectory}", $"SystemRoot={windows}", $"TEMP={temp}", $"TMP={temp}", $"USERPROFILE={profile}", $"WINDIR={windows}"];
        string environment = string.Join('\0', env) + "\0\0";
        var command = new StringBuilder(string.Join(' ', new[] { image }.Concat(args).Select(Quote)));
        token.ThrowIfCancellationRequested();
        // EXTENDED_STARTUPINFO_PRESENT, CREATE_UNICODE_ENVIRONMENT, CREATE_NO_WINDOW.
        if (!CreateProcess(image, command, 0, 0, true, 0x08080400, environment, Environment.SystemDirectory, ref startup, out var pi))
            throw new Win32Exception();
        using var process = new SafeWaitHandle(pi.Process, true);
        using var thread = new SafeWaitHandle(pi.Thread, true);
        stdout.DisposeLocalCopyOfClientHandle(); stderr.DisposeLocalCopyOfClientHandle(); stdin.DisposeLocalCopyOfClientHandle();
        stdin.Dispose();
        using var cancel = token.Register(job.Dispose);
        async Task Drain(Stream stream, bool error)
        {
            try
            {
                using var reader = new StreamReader(stream, new UTF8Encoding(false, true), false, 2048, true);
                char[] buffer = new char[2048];
                var current = new StringBuilder();
                int length;
                while ((length = await reader.ReadAsync(buffer.AsMemory()).ConfigureAwait(false)) != 0)
                {
                    for (int i = 0; i < length; i++)
                    {
                        char c = buffer[i];
                        if (c == '\n') { line(error, current.ToString().TrimEnd('\r')); current.Clear(); }
                        else if (current.Length < 32768) current.Append(c);
                        else throw new HiShareProblem("HiShare 输出超出预期，已停止本次操作。");
                    }
                }
                if (current.Length > 0) line(error, current.ToString().TrimEnd('\r'));
            }
            catch { job.Dispose(); throw; }
        }
        await Task.WhenAll(Drain(stdout, false), Drain(stderr, true)).ConfigureAwait(false);
        token.ThrowIfCancellationRequested();
        if (WaitForSingleObject(process, 5000) != 0 || !GetExitCodeProcess(process, out uint exit))
            throw new HiShareProblem("HiShare 退出状态未知，请先核对对端。");
        return unchecked((int)exit);
    }

    private static string Quote(string value)
    {
        if (value.Contains('"') || value.Contains('\0')) throw new HiShareProblem("文件路径包含不支持的字符。");
        return "\"" + value + new string('\\', value.Length - value.TrimEnd('\\').Length) + "\"";
    }

    private sealed class Attributes : IDisposable
    {
        internal nint List;
        private nint inherited, jobs;
        internal Attributes(nint[] handles, nint job)
        {
            nuint bytes = 0;
            InitializeProcThreadAttributeList(0, 2, 0, ref bytes);
            List = Marshal.AllocHGlobal(checked((int)bytes));
            if (!InitializeProcThreadAttributeList(List, 2, 0, ref bytes))
            { int error = Marshal.GetLastPInvokeError(); Marshal.FreeHGlobal(List); List = 0; throw new Win32Exception(error); }
            try
            {
                inherited = Marshal.AllocHGlobal(handles.Length * IntPtr.Size);
                Marshal.Copy(handles, 0, inherited, handles.Length);
                jobs = Marshal.AllocHGlobal(IntPtr.Size); Marshal.WriteIntPtr(jobs, job);
                if (!UpdateProcThreadAttribute(List, 0, 0x20002, inherited, (nuint)(handles.Length * IntPtr.Size), 0, 0) ||
                    !UpdateProcThreadAttribute(List, 0, 0x2000D, jobs, (nuint)IntPtr.Size, 0, 0)) throw new Win32Exception();
            }
            catch { Dispose(); throw; }
        }
        public void Dispose()
        {
            if (List != 0) { DeleteProcThreadAttributeList(List); Marshal.FreeHGlobal(List); List = 0; }
            Marshal.FreeHGlobal(inherited); Marshal.FreeHGlobal(jobs); inherited = jobs = 0;
        }
    }

    [StructLayout(LayoutKind.Sequential)] private struct Startup
    {
        internal int Size; internal nint Reserved, Desktop, Title;
        internal uint X, Y, Width, Height, Columns, Rows, Fill, Flags;
        internal ushort Show, ReservedSize; internal nint Bytes, Input, Output, Error;
    }
    [StructLayout(LayoutKind.Sequential)] private struct StartupEx { internal Startup Startup; internal nint Attributes; }
    [StructLayout(LayoutKind.Sequential)] private struct ProcessInfo { internal nint Process, Thread; internal uint Pid, Tid; }
    [StructLayout(LayoutKind.Sequential)] private struct BasicLimits
    {
        internal long ProcessTime, JobTime; internal uint Flags; internal nuint Min, Max; internal uint Active;
        internal nuint Affinity; internal uint Priority, Schedule;
    }
    [StructLayout(LayoutKind.Sequential)] private struct ExtendedLimits
    {
        internal BasicLimits Basic; internal ulong Io1, Io2, Io3, Io4, Io5, Io6;
        internal nuint ProcessMemory, JobMemory, PeakProcessMemory, PeakJobMemory;
    }
    [DllImport("kernel32.dll", EntryPoint = "CreateJobObjectW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateJobObject(nint security, string? name);
    [DllImport("kernel32.dll", EntryPoint = "SetInformationJobObject", SetLastError = true)]
    private static extern bool SetLimits(SafeFileHandle job, int kind, ref ExtendedLimits info, uint size);
    [DllImport("kernel32.dll", EntryPoint = "SetInformationJobObject", SetLastError = true)]
    private static extern bool SetUi(SafeFileHandle job, int kind, ref uint info, uint size);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool InitializeProcThreadAttributeList(nint list, int count, uint flags, ref nuint bytes);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool UpdateProcThreadAttribute(nint list, uint flags, nuint attribute, nint value, nuint bytes, nint prev, nint returned);
    [DllImport("kernel32.dll")] private static extern void DeleteProcThreadAttributeList(nint list);
    [DllImport("kernel32.dll", EntryPoint = "CreateProcessW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateProcess(string app, StringBuilder command, nint processSecurity, nint threadSecurity, bool inherit,
        uint flags, string environment, string directory, ref StartupEx startup, out ProcessInfo process);
    [DllImport("kernel32.dll")] private static extern uint WaitForSingleObject(SafeWaitHandle process, uint timeout);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetExitCodeProcess(SafeWaitHandle process, out uint exit);
}
