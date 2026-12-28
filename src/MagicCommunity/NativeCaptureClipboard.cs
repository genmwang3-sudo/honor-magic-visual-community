using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Threading;
using OleDataObject = System.Runtime.InteropServices.ComTypes.IDataObject;

namespace MagicCommunity;

// Capture-owned image/text publications share this guarded path. Each OLE call is made on
// the UI STA, but contention waits yield instead of sleeping on that thread.
internal static class NativeCaptureClipboard
{
    internal const int CannotOpen = unchecked((int)0x800401D0);
    internal sealed record Calls(Func<OleDataObject, int> Set, Func<int> Flush,
        Func<OleDataObject, int> IsCurrent, Func<uint> Sequence,
        Func<int> Initialize, Action Uninitialize);
    private static readonly Calls Windows = new(OleSetClipboard, OleFlushClipboard,
        OleIsCurrentClipboard, GetClipboardSequenceNumber, () => OleInitialize(0), OleUninitialize);

    internal static async Task Publish(Dispatcher ui, DataObject data, Func<bool> sourceCurrent,
        CancellationToken cancellation, Calls? calls = null, Func<int, CancellationToken, Task>? wait = null)
    {
        ui.VerifyAccess();
        if (Thread.CurrentThread.GetApartmentState() != ApartmentState.STA || SynchronizationContext.Current is not DispatcherSynchronizationContext)
            throw new InvalidOperationException("截图复制需要可用的界面线程。");
        cancellation.ThrowIfCancellationRequested();
        calls ??= Windows;
        wait ??= Task.Delay;
        int initialized = calls.Initialize();
        Marshal.ThrowExceptionForHR(initialized);
        try
        {
            OleDataObject ole = data;
            uint before = calls.Sequence();
            if (before == 0) throw new InvalidOperationException("当前会话的剪贴板不可用，请稍后重试。");
            bool published = false;
            int waits = 0;
            while (true)
            {
                ui.VerifyAccess();
                cancellation.ThrowIfCancellationRequested();
                if (!sourceCurrent()) throw new InvalidOperationException("截图或录屏来源已变化，请重新复制。");
                string stage;
                int status;
                if (!published)
                {
                    if (calls.Sequence() != before)
                        throw new InvalidOperationException("等待期间剪贴板内容已变化，未覆盖新内容。请重新复制。");
                    stage = "set";
                    status = calls.Set(ole);
                    if (status >= 0) { published = true; continue; }
                }
                else
                {
                    stage = "identity";
                    status = calls.IsCurrent(ole);
                    if (status == 1)
                        throw new InvalidOperationException("剪贴板已被新的复制操作替换，未重复写入旧截图。");
                    if (status == 0) { stage = "flush"; status = calls.Flush(); if (status >= 0) return; }
                    else if (status > 0) throw new COMException("无法确认截图的剪贴板身份。", status);
                }
                if (status != CannotOpen || waits == 10)
                {
                    var error = status == CannotOpen ? new COMException("剪贴板仍被占用，请稍后重试。", status)
                        : Marshal.GetExceptionForHR(status) ?? new COMException("Windows 未能完成截图复制。", status);
                    error.Data["captureClipboardStage"] = stage;
                    throw error;
                }
                waits++;
                await wait(100, cancellation);
            }
        }
        finally { calls.Uninitialize(); GC.KeepAlive(data); }
    }

    [DllImport("ole32.dll")] private static extern int OleInitialize(nint reserved);
    [DllImport("ole32.dll")] private static extern void OleUninitialize();
    [DllImport("ole32.dll")] private static extern int OleSetClipboard([In] OleDataObject data);
    [DllImport("ole32.dll")] private static extern int OleIsCurrentClipboard([In] OleDataObject data);
    [DllImport("ole32.dll")] private static extern int OleFlushClipboard();
    [DllImport("user32.dll")] private static extern uint GetClipboardSequenceNumber();
}
