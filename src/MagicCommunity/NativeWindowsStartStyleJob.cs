using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Owned helper only. Start is an independently verified target and is never
// assigned here. An owner close bounds an uncancellable SDK Initialize call;
// it is not evidence that the target's UI restoration has completed.
internal sealed class NativeWindowsStartStyleJob : IDisposable
{
    internal sealed class Handle : SafeHandleZeroOrMinusOneIsInvalid
    {
        internal Handle(nint value) : base(true) => SetHandle(value);
        protected override bool ReleaseHandle() => CloseHandle(handle);
    }
    private readonly Handle handle;
    private NativeWindowsStartStyleJob(Handle handle) => this.handle = handle;
    internal static NativeWindowsStartStyleJob Assign(Process child, string expectedImage)
    {
        var job = new Handle(CreateJobObject(0, null));
        if (job.IsInvalid) { int error = Marshal.GetLastPInvokeError(); job.Dispose(); TerminateOwned(child, expectedImage); throw new Win32Exception(error); }
        try
        {
            // No inheritable SECURITY_ATTRIBUTES and no named job to reopen.
            // The one-process limit also prevents a surprise child inheriting it.
            var limits = new ExtendedLimits { Basic = new() { Flags = 0x2000 | 8, ActiveProcesses = 1 } };
            if (!SetInformationJobObject(job, 9, ref limits, (uint)Marshal.SizeOf<ExtendedLimits>())) throw new Win32Exception();
        }
        catch { job.Dispose(); TerminateOwned(child, expectedImage); throw; }
        return AssignVerified(child, expectedImage, job);
    }
    internal static NativeWindowsStartStyleJob AssignVerified(Process child, string expectedImage, Handle job)
    {
        try
        {
            if (child.Id == Environment.ProcessId || !NativeWindowsStartStyleIdentity.Matches(child.Id, (ulong)child.StartTime.ToFileTimeUtc(), expectedImage))
                throw new UnauthorizedAccessException("Start style helper identity differs before job assignment.");
            if (!AssignProcessToJobObject(job, child.SafeHandle)) throw new Win32Exception();
            return new(job);
        }
        catch { job.Dispose(); TerminateOwned(child, expectedImage); throw; }
    }
    private static void TerminateOwned(Process child, string expectedImage)
    {
        try
        {
            if (child.Id != Environment.ProcessId && NativeWindowsStartStyleIdentity.Matches(child.Id, (ulong)child.StartTime.ToFileTimeUtc(), expectedImage))
                TerminateProcess(child.SafeHandle, 1223);
        }
        catch (Exception error) when (error is Win32Exception or InvalidOperationException or UnauthorizedAccessException) { }
    }
    public void Dispose() => handle.Dispose();
    [StructLayout(LayoutKind.Sequential)] private struct BasicLimits
    {
        internal long ProcessTime, JobTime;
        internal uint Flags;
        internal nuint MinimumWorkingSet, MaximumWorkingSet;
        internal uint ActiveProcesses;
        internal nuint Affinity;
        internal uint Priority, Scheduling;
    }
    [StructLayout(LayoutKind.Sequential)] private struct IoCounters { internal ulong ReadCount, WriteCount, OtherCount, ReadBytes, WriteBytes, OtherBytes; }
    [StructLayout(LayoutKind.Sequential)] private struct ExtendedLimits
    {
        internal BasicLimits Basic;
        internal IoCounters Io;
        internal nuint ProcessMemory, JobMemory, PeakProcess, PeakJob;
    }
    [DllImport("kernel32.dll", EntryPoint = "CreateJobObjectW", CharSet = CharSet.Unicode, SetLastError = true)] private static extern nint CreateJobObject(nint attributes, string? name);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetInformationJobObject(Handle job, int kind, ref ExtendedLimits limits, uint size);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool AssignProcessToJobObject(Handle job, SafeProcessHandle process);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool TerminateProcess(SafeProcessHandle process, uint code);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(nint value);
}
