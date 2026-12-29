namespace MagicCommunity;

// One on-demand settings object for menu and single-instance requests.
internal sealed class CommunitySettingsSession(Func<CommunitySettingsWindow> create,Action? empty=null)
{
    private CommunitySettingsWindow? current;
    private bool reopen;
    private string? reopenPage;
    internal CommunitySettingsWindow Open(string? page=null)
    {
        if(current is {ClosePending:true}){reopen=true;reopenPage=page;return current;}
        if(current is null){
            var window=create();current=window;
            window.Closed+=(_,_)=>{
                if(!ReferenceEquals(current,window))return;
                current=null;bool again=reopen;string? next=reopenPage;reopen=false;reopenPage=null;
                if(again&&!window.Dispatcher.HasShutdownStarted)window.Dispatcher.BeginInvoke(new Action(()=>Open(next)));
                else empty?.Invoke();
            };
        }
        if(page is not null)current.Navigate(page);
        current.Show();
        if(current.WindowState==System.Windows.WindowState.Minimized)current.WindowState=System.Windows.WindowState.Normal;
        current.Activate();return current;
    }
}
