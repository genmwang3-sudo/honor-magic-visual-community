using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Only our private WinExe menu worker gets STARTF_FORCEOFFFEEDBACK. Shell verbs
// and the user's cursor settings are untouched. No standby is required.
internal sealed class DesktopMenuWorker : IDisposable
{
    internal Process Child { get; }
    internal int Id => Child.Id;
    internal bool HasExited => Child.HasExited;
    internal StreamWriter StandardInput { get; }
    internal StreamReader Reply { get; }
    private readonly AnonymousPipeServerStream input;

    private DesktopMenuWorker(Process child, AnonymousPipeServerStream request, AnonymousPipeServerStream reply)
    {
        Child = child;
        input = request;
        StandardInput = new StreamWriter(request, new UTF8Encoding(false));
        Reply = new StreamReader(reply, Encoding.UTF8);
    }

    public void Dispose()
    {
        // Cancellation may overlap a writer. Close its pipe without flushing
        // a partial command. Normal shutdown already closed the StreamWriter.
        input.Dispose();
        Reply.Dispose();
        Child.Dispose();
    }

    internal static DesktopMenuWorker Start(string root)
    {
        using var parent = Process.GetCurrentProcess();
        var request = new AnonymousPipeServerStream(PipeDirection.Out, HandleInheritability.Inheritable);
        AnonymousPipeServerStream? reply = null;
        Process? child = null;
        try
        {
            reply = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
            // Unbounded extension diagnostics must not block the command pipe.
            // Sink stdout/stderr directly instead of holding two async drains.
            var security = new Security { Size = Marshal.SizeOf<Security>(), Inherit = 1 };
            using var sink = CreateFileW("NUL", 0x40000000, 3, ref security, 3, 0, 0);
            if (sink.IsInvalid) throw new Win32Exception();
            nint[] handles = [request.ClientSafePipeHandle.DangerousGetHandle(),
                sink.DangerousGetHandle(), reply.ClientSafePipeHandle.DangerousGetHandle()];
            string image = Environment.ProcessPath ?? throw new InvalidOperationException("Missing menu worker path.");
            var args = new List<string> { image };
            if (Path.GetFileNameWithoutExtension(image).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
                args.Add(Assembly.GetExecutingAssembly().Location);
            args.AddRange(["--shell-menu-worker", "--root", root, "--parent", parent.Id.ToString(),
                "--parent-created", parent.StartTime.ToFileTimeUtc().ToString(), "--menu-pipe", reply.GetClientHandleAsString()]);
            child = Launch(image, new StringBuilder(string.Join(' ', args.Select(Quote))), handles);
            GC.KeepAlive(sink);
            request.DisposeLocalCopyOfClientHandle();
            reply.DisposeLocalCopyOfClientHandle();
            return new DesktopMenuWorker(child, request, reply);
        }
        catch
        {
            request.Dispose();
            reply?.Dispose();
            child?.Dispose();
            throw;
        }
    }

    // Arguments are internal flags, decimal IDs and absolute Windows paths.
    private static string Quote(string value)
    {
        if (value.Contains('"') || value.Contains('\0')) throw new ArgumentException("Invalid menu worker argument.");
        return "\"" + value + new string('\\', value.Length - value.TrimEnd('\\').Length) + "\"";
    }

    private static Process Launch(string image, StringBuilder command, nint[] handles)
    {
        const uint UseStdHandles = 0x100, ForceOffFeedback = 0x80;
        const uint ExtendedStartupInfo = 0x80000, CreateNoWindow = 0x08000000;
        const int HandleList = 0x20002;
        nuint bytes = 0;
        InitializeProcThreadAttributeList(0, 1, 0, ref bytes);
        if (bytes == 0) throw new Win32Exception();
        var storage = Marshal.AllocHGlobal(checked((int)bytes + handles.Length * IntPtr.Size));
        bool initialized = false;
        try
        {
            initialized = InitializeProcThreadAttributeList(storage, 1, 0, ref bytes);
            if (!initialized) throw new Win32Exception();
            nint list = storage + checked((int)bytes);
            Marshal.Copy(handles, 0, list, handles.Length);
            if (!UpdateProcThreadAttribute(storage, 0, HandleList, list, (nuint)(handles.Length * IntPtr.Size), 0, 0))
                throw new Win32Exception();
            var startup = new StartupEx { Size = Marshal.SizeOf<StartupEx>(), Flags = UseStdHandles | ForceOffFeedback,
                Input = handles[0], Output = handles[1], Error = handles[1], Attributes = storage };
            if (!CreateProcessW(image, command, 0, 0, true, ExtendedStartupInfo | CreateNoWindow, 0, 0, ref startup, out var pi))
                throw new Win32Exception();
            using var thread = new SafeWaitHandle(pi.Thread, true);
            using var created = new SafeProcessHandle(pi.Process, true);
            // Retain a pinned Process handle for existing lifetime/timeout logic.
            // Never run a command or cancel by PID alone.
            var process = Process.GetProcessById(pi.Pid);
            try
            {
                if (!CompareObjectHandles(created, process.SafeHandle)) throw new IOException("Menu worker identity changed.");
                return process;
            }
            catch { process.Dispose(); throw; }
        }
        finally
        {
            if (initialized) DeleteProcThreadAttributeList(storage);
            Marshal.FreeHGlobal(storage);
        }
    }

    [StructLayout(LayoutKind.Sequential)] private struct Security { internal int Size; internal nint Descriptor; internal int Inherit; }
    [StructLayout(LayoutKind.Sequential)] private struct StartupEx
    {
        internal int Size; internal nint Reserved, Desktop, Title;
        internal uint X, Y, Width, Height, Columns, Rows, Fill, Flags;
        internal ushort Show, ReservedSize; internal nint Bytes, Input, Output, Error, Attributes;
    }
    [StructLayout(LayoutKind.Sequential)] private struct ProcessInfo { internal nint Process, Thread; internal int Pid, Tid; }
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true, SetLastError=true)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, ref Security sa, uint creation, uint flags, nint template);
    [DllImport("kernel32.dll", SetLastError=true)] private static extern bool InitializeProcThreadAttributeList(nint list, int count, uint flags, ref nuint bytes);
    [DllImport("kernel32.dll", SetLastError=true)] private static extern bool UpdateProcThreadAttribute(nint list, uint flags, nuint key, nint data, nuint size, nint previous, nint returned);
    [DllImport("kernel32.dll")] private static extern void DeleteProcThreadAttributeList(nint list);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true, SetLastError=true)]
    private static extern bool CreateProcessW(string image, StringBuilder command, nint processSecurity, nint threadSecurity, bool inherit,
        uint flags, nint environment, nint directory, ref StartupEx startup, out ProcessInfo pi);
    [DllImport("kernelbase.dll")] private static extern bool CompareObjectHandles(SafeProcessHandle first, SafeProcessHandle second);
}
