using System.Windows.Threading;
namespace MagicCommunity;

// One bounded, coalesced read job on the existing icon STA. No extra thread,
// scan timer or process enumeration. Reads yield to the icon queue every 32 links.
internal sealed class DesktopShortcutObserver(Func<Action,bool> schedule,Action changed):IDisposable
{
    private readonly Dispatcher ui=Dispatcher.CurrentDispatcher;
    private readonly Dictionary<string,DesktopShortcutInfo> cache=new(StringComparer.OrdinalIgnoreCase);
    private HashSet<string> current=new(StringComparer.OrdinalIgnoreCase);
    private readonly Queue<string> refreshQueue=new();
    private bool pending,force;private volatile bool disposed;private long epoch;
    internal DesktopShortcutInfo? Get(DesktopItem item)=>cache.GetValueOrDefault(item.Target);
    internal IEnumerable<DesktopShortcutInfo> WatchedTargets=>cache.Values;
    internal void Request(IEnumerable<DesktopItem> items,bool refresh=false){
        if(disposed)return;
        current=items.Where(DesktopShortcutPolicy.Eligible).Select(i=>i.Target).Take(2048).ToHashSet(StringComparer.OrdinalIgnoreCase);
        // Keep hidden duplicates/broken links known, otherwise the next raw
        // Shell refresh would reintroduce them before their next probe.
        foreach(string old in cache.Keys.Where(k=>!current.Contains(k)).Take(Math.Max(0,cache.Count-2048)).ToArray())cache.Remove(old);
        if(refresh){force=true;epoch++;}Start();
    }
    private void Start(){
        if(disposed||pending)return;
        if(force){refreshQueue.Clear();foreach(string path in current.Concat(cache.Keys).Distinct(StringComparer.OrdinalIgnoreCase).Take(2048))refreshQueue.Enqueue(path);force=false;}
        var paths=refreshQueue.Count>0?Enumerable.Range(0,Math.Min(32,refreshQueue.Count)).Select(_=>refreshQueue.Dequeue()).ToArray():current.Where(p=>!cache.ContainsKey(p)).Take(32).ToArray();
        if(paths.Length==0)return;long generation=epoch;pending=true;
        if(!schedule(()=>{
            var values=new Dictionary<string,DesktopShortcutInfo>(StringComparer.OrdinalIgnoreCase);
            foreach(string path in paths){if(disposed)break;try{values[path]=DesktopShortcutPolicy.Read(path);}catch(Exception e)when(e is not OutOfMemoryException){values[path]=new(false);}}
            if(ui.HasShutdownStarted)return;
            try{ui.BeginInvoke(DispatcherPriority.Background,new Action(()=>{
                pending=false;if(disposed)return;
                bool accepted=generation==epoch;
                if(accepted)foreach(var value in values)if(current.Contains(value.Key)||cache.ContainsKey(value.Key))cache[value.Key]=value.Value;
                Start();if(accepted&&!pending)changed();
            }));}catch(InvalidOperationException)when(ui.HasShutdownStarted){}
        })){pending=false;foreach(string path in paths)refreshQueue.Enqueue(path);}
    }
    public void Dispose(){disposed=true;epoch++;cache.Clear();current.Clear();refreshQueue.Clear();}
}
