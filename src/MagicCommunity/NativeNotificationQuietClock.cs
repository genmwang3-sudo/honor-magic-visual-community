using System.Windows.Threading;
using Microsoft.Win32;
namespace MagicCommunity;
// One timer at the next schedule boundary, never a periodic sampling timer.
internal sealed class NativeNotificationQuietClock : IDisposable
{
    private readonly Dispatcher ui;private readonly DispatcherTimer boundary;private readonly Action<bool> changed;
    private NativeNotificationQuiet options=new();private volatile bool disposed;private bool active;private int pending;
    internal NativeNotificationQuietClock(Dispatcher ui,Action<bool> changed){
        this.ui=ui;this.changed=changed;boundary=new(DispatcherPriority.Normal,ui);boundary.Tick+=Tick;
        try{SystemEvents.TimeChanged+=ClockChanged;SystemEvents.PowerModeChanged+=PowerChanged;}catch(InvalidOperationException){}
    }
    internal void Configure(NativeNotificationQuiet value){options=value;Apply();}
    private void Tick(object? sender,EventArgs e){boundary.Stop();Apply();}
    private void ClockChanged(object? sender,EventArgs e)=>Queue();
    private void PowerChanged(object? sender,PowerModeChangedEventArgs e){if(e.Mode==PowerModes.Resume)Queue();}
    private void Queue(){if(disposed||ui.HasShutdownStarted||Interlocked.Exchange(ref pending,1)!=0)return;ui.BeginInvoke(new Action(()=>{Interlocked.Exchange(ref pending,0);if(!disposed)Apply();}));}
    private void Apply(){
        boundary.Stop();if(disposed)return;DateTime now=DateTime.Now;bool next=options.InWindow(now);if(next!=active){active=next;changed(next);}
        if(options.NextBoundary(now) is not{} at)return;
        // A clock/timezone or resume event rearms the wall-clock deadline.
        var wait=at.ToUniversalTime()-DateTime.UtcNow;boundary.Interval=wait>TimeSpan.Zero?wait:TimeSpan.FromSeconds(1);boundary.Start();
    }
    public void Dispose(){if(disposed)return;disposed=true;boundary.Stop();boundary.Tick-=Tick;SystemEvents.TimeChanged-=ClockChanged;SystemEvents.PowerModeChanged-=PowerChanged;}
}
