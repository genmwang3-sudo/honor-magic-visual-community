using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    // Reflection review runner only. The live desktop and real Shell providers
    // are deliberately unavailable to this controlled dynamic-menu fixture.
    internal static object CheckQueryTiming(Action<string,bool> check)
    {
        var desktop=new StringBuilder(256);
        if(!TimingObjectInfo(TimingThreadDesktop(TimingThreadId()),2,desktop,512,out _)||
            !desktop.ToString().StartsWith("Magic.Menu.Timing.",StringComparison.Ordinal))throw new InvalidOperationException("Owned non-input desktop required.");
        var snapshots=new List<object>();
        string[] localized=["粘贴(&P)","&New\tCtrl+N","A&&B","Edit (&E) ", "(&&) &&(&x)","(&\n)","a( &b)","(&","a&\tAccelerator","文件(&件)"];
        check("localized-labels-keep-accelerator-semantics",localized.All(text=>
            Normalize(text)==System.Text.RegularExpressions.Regex.Replace(text.Split('\t')[0],@"\(&.\)|&","").Trim()));
        JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value,new JsonSerializerOptions{PropertyNamingPolicy=JsonNamingPolicy.CamelCase});
        void Reject(string name,Action action){bool refused=false;try{action();}catch(InvalidDataException){refused=true;}check(name,refused);}
        foreach(bool legacy in new[]{false,true})
        {
            using var provider=new TimingProvider();
            using var menu=new DesktopContextMenu {timingProvider=()=>legacy?new TimingLegacy(provider):provider};
            menu.newIcons.UseOwnedProvider(false);
            string id=Guid.NewGuid().ToString("N");
            var opened=Json(menu.Open(id,includeIcons:false));var root=opened.GetProperty("timings");
            check("slow-query-measured-"+legacy,root.GetProperty("queryMs").GetDouble()>=55&&provider.Queries==1);
            check("read-and-modern-split-"+legacy,root.GetProperty("classicReadMs").GetDouble()>=0&&root.GetProperty("modernMs").GetDouble()>=0&&root.GetProperty("preparationMs").GetDouble()>=0);
            check("verb-cost-counted-"+legacy,root.GetProperty("detail").GetProperty("verbCalls").GetInt32()==2&&root.GetProperty("detail").GetProperty("verbMs").GetDouble()>=6);
            int oldOrdinal=provider.LastCommand;
            var children=menu.Children(id,[2]);var first=Json(menu.ChildrenTiming!);
            check("real-dynamic-child-initialized-once-"+legacy,provider.Initializations==1&&children.Length==1&&first.GetProperty("detail").GetProperty("initPopupCalls").GetInt32()==1);
            check("slow-init-separated-from-read-"+legacy,first.GetProperty("detail").GetProperty("initPopupMs").GetDouble()>=40&&first.GetProperty("resolveMs").GetDouble()>=40&&first.GetProperty("readMs").GetDouble()>=0);
            check("classic-artwork-phase-and-transport-size-counted-"+legacy,first.GetProperty("detail").GetProperty("artworkCalls").GetInt32()==1&&first.GetProperty("detail").GetProperty("iconChars").GetInt64()>0);
            check("child-read-skips-unrelated-root-rows-"+legacy,first.GetProperty("detail").GetProperty("rows").GetInt32()==children.Length);
            var again=menu.Children(id,[2]);var cached=Json(menu.ChildrenTiming!);
            check("second-read-uses-same-lease-cache-"+legacy,ReferenceEquals(children,again)&&provider.Initializations==1&&cached.GetProperty("cached").GetBoolean()&&cached.GetProperty("detail").GetProperty("initPopupCalls").GetInt32()==0);
            Reject("invalid-child-path-rejected-"+legacy,()=>menu.Children(id,[99]));
            check("invalid-read-does-not-requery-"+legacy,provider.Queries==1&&provider.Invocations.Count==0);
            menu.Invoke(id,[2,0]);
            check("only-original-offered-command-invoked-"+legacy,provider.Invocations.SequenceEqual([oldOrdinal-1])&&provider.Initializations==1);
            Reject("dismissed-child-lease-rejected-"+legacy,()=>menu.Children(id,[2]));
            provider.RootLabel="New";
            string next=Guid.NewGuid().ToString("N");menu.Open(next,includeIcons:false);var fresh=menu.Children(next,[2]);
            check("fresh-open-rebuilds-dynamic-command-ids-"+legacy,provider.Queries==2&&provider.Initializations==2&&provider.LastCommand!=oldOrdinal&&fresh.Length==1);
            check("new-root-keeps-stock-child-key-"+legacy,fresh[0].Key=="new-folder"&&Json(menu.ChildrenTiming!).GetProperty("kind").GetString()=="new");
            Reject("old-id-cannot-query-fresh-lease-"+legacy,()=>menu.Children(id,[2]));
            check("same-owned-sta-for-all-callbacks-"+legacy,provider.SameSta);
            snapshots.Add(new{legacy,open=root,children=first,cached});
            menu.Dismiss(next);
            check("dismiss-releases-owned-hmenu-"+legacy,menu.popup==IntPtr.Zero&&menu.context is null);
        }
        return new{snapshots,scope="Production Open/Children/Resolve/Read/Invoke with owned HMENUs and managed IContextMenu2/3 substitutes on an inactive private desktop. No real Shell handlers or commands."};
    }
    internal static object MeasureOwnedChildren(bool originalAppearance,bool rootIcon)
    {
        var total=Stopwatch.StartNew();double throughFirstMs=0;
        var desktop=new StringBuilder(256);
        if(!TimingObjectInfo(TimingThreadDesktop(TimingThreadId()),2,desktop,512,out _)||!desktop.ToString().StartsWith("Magic.Menu.Timing.",StringComparison.Ordinal))throw new InvalidOperationException("Owned private desktop required.");
        if(originalAppearance)InitializeTimingAppearance();
        using var provider=new TimingProvider{QueryDelay=0,VerbDelay=0,InitDelay=0,ExtraRoots=64,PrimeRoot=rootIcon};
        using var menu=new DesktopContextMenu{timingProvider=()=>provider};
        double setupMs=total.Elapsed.TotalMilliseconds;
        var samples=new List<object>();
        for(int round=0;round<8;round++){
            string id=Guid.NewGuid().ToString("N");var clock=Stopwatch.StartNew();
            menu.Open(id,includeIcons:rootIcon);double openMs=clock.Elapsed.TotalMilliseconds;
            clock.Restart();var first=menu.Children(id,[2]);double firstMs=clock.Elapsed.TotalMilliseconds;object? detail=menu.ChildrenTiming;
            if(round==0)throughFirstMs=total.Elapsed.TotalMilliseconds;
            int initialized=provider.Initializations;
            clock.Restart();var cached=menu.Children(id,[2]);double cachedMs=clock.Elapsed.TotalMilliseconds;
            if(!ReferenceEquals(first,cached)||provider.Initializations!=initialized||first.Length!=1||!provider.SameSta)throw new InvalidOperationException("Owned child cache or STA changed.");
            samples.Add(new{round,openMs,firstMs,cachedMs,toFirstChildMs=openMs+firstMs,detail});menu.Dismiss(id);
        }
        return new{originalAppearance,rootIcon,rootRows=67,setupMs,throughFirstMs,totalMs=total.Elapsed.TotalMilliseconds,samples,scope="Eight fresh menu leases in one owned STA; each has first and cached child read. No artificial sleeps, no external providers. Native bitmap is owned fixture pixels."};
    }
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static void InitializeTimingAppearance()=>NativeContinuousCorners.DefaultRoot=Path.GetTempPath();
    private sealed class TimingProvider:IContextMenu,IContextMenu3,IDisposable
    {
        internal int Queries,Initializations,LastCommand;
        internal bool SameSta=true;
        internal readonly List<int> Invocations=[];
        private readonly uint thread=TimingThreadId();
        private readonly Dictionary<int,string> verbs=[];
        private IntPtr bitmap;
        internal int QueryDelay=65,VerbDelay=4,InitDelay=45,ExtraRoots;
        internal bool PrimeRoot,ChildBitmap=true;
        internal string RootLabel="Owned dynamic submenu";
        private void Observe()=>SameSta&=TimingThreadId()==thread&&Thread.CurrentThread.GetApartmentState()==ApartmentState.STA;
        public int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags)
        {
            Observe();if(QueryDelay>0)Thread.Sleep(QueryDelay);Queries++;verbs.Clear();
            int offset=Queries*20;LastCommand=offset+11;
            var child=CreatePopupMenu();
            if(!TimingAppend(menu,0,(nuint)(offset+1),"Refresh")||!TimingAppend(menu,0,(nuint)(offset+2),"Display settings")||
                !TimingAppend(menu,0x10,(nuint)child,RootLabel))throw new IOException("Owned menu construction failed.");
            verbs[offset]="refresh";verbs[offset+1]="display";verbs[LastCommand-1]="refresh";
            for(int i=0;i<ExtraRoots;i++){int command=1000+i;verbs[command-1]="owned-timing-no-handler";if(!TimingAppend(menu,0,(nuint)command,"Owned row "+i))throw new IOException("Owned root item failed.");}
            if(PrimeRoot)AttachBitmap(menu,0);
            return Math.Max(LastCommand,ExtraRoots==0?0:999+ExtraRoots)-checked((int)first)+1;
        }
        public int InvokeCommand(ref InvokeInfo info){Observe();Invocations.Add(info.Verb.ToInt32());return 0;}
        public int GetCommandString(UIntPtr id,uint flags,IntPtr reserved,IntPtr text,uint size)
        {
            Observe();if(VerbDelay>0)Thread.Sleep(VerbDelay);
            string value=verbs.GetValueOrDefault((int)id.ToUInt64(),"owned")+"\0";
            if(value.Length>size)return unchecked((int)0x80070057);Marshal.Copy(value.ToCharArray(),0,text,value.Length);return 0;
        }
        public int HandleMenuMsg(uint message,IntPtr w,IntPtr l)=>HandleMenuMsg2(message,w,l,out _);
        public int HandleMenuMsg2(uint message,IntPtr w,IntPtr l,out IntPtr result)
        {
            Observe();result=IntPtr.Zero;if(message!=0x117)return 0;if(InitDelay>0)Thread.Sleep(InitDelay);Initializations++;
            if(GetMenuItemCount(w)==0){
                if(!TimingAppend(w,0,(nuint)LastCommand,"Refresh"))throw new IOException("Owned dynamic item failed.");
                if(ChildBitmap)AttachBitmap(w,0);
            }return 0;
        }
        private void AttachBitmap(IntPtr menu,uint position){
            if(bitmap==IntPtr.Zero){var header=new TimingBitmapHeader{Size=40,Width=2,Height=-1,Planes=1,Bits=32};bitmap=TimingCreateBitmap(IntPtr.Zero,ref header,0,out var pixels,IntPtr.Zero,0);if(bitmap==IntPtr.Zero)throw new IOException("Owned bitmap failed.");Marshal.Copy(new byte[]{0,0,255,255,0,0,0,0},0,pixels,8);}
            var info=new MenuItemInfo{Size=(uint)Marshal.SizeOf<MenuItemInfo>(),Mask=0x80,Bitmap=bitmap};if(!TimingSetInfo(menu,position,true,ref info))throw new IOException("Owned menu bitmap failed.");
        }
        public void Dispose(){if(bitmap!=IntPtr.Zero){TimingDeleteBitmap(bitmap);bitmap=IntPtr.Zero;}}
    }
    private sealed class TimingLegacy(TimingProvider provider):IContextMenu,IContextMenu2
    {
        public int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags)=>provider.QueryContextMenu(menu,index,first,last,flags);
        public int InvokeCommand(ref InvokeInfo info)=>provider.InvokeCommand(ref info);
        public int GetCommandString(UIntPtr id,uint flags,IntPtr reserved,IntPtr text,uint size)=>provider.GetCommandString(id,flags,reserved,text,size);
        public int HandleMenuMsg(uint message,IntPtr w,IntPtr l)=>provider.HandleMenuMsg(message,w,l);
    }
    [DllImport("user32.dll",EntryPoint="AppendMenuW",CharSet=CharSet.Unicode)]private static extern bool TimingAppend(IntPtr menu,uint flags,nuint id,string text);
    [StructLayout(LayoutKind.Sequential)]private struct TimingBitmapHeader{public uint Size;public int Width,Height;public ushort Planes,Bits;public uint Compression,ImageSize;public int X,Y;public uint Used,Important;}
    [DllImport("gdi32.dll",EntryPoint="CreateDIBSection")]private static extern IntPtr TimingCreateBitmap(IntPtr dc,ref TimingBitmapHeader info,uint usage,out IntPtr pixels,IntPtr section,uint offset);
    [DllImport("gdi32.dll",EntryPoint="DeleteObject")]private static extern bool TimingDeleteBitmap(IntPtr bitmap);
    [DllImport("user32.dll",EntryPoint="SetMenuItemInfoW",CharSet=CharSet.Unicode)]private static extern bool TimingSetInfo(IntPtr menu,uint item,bool position,ref MenuItemInfo info);
    [DllImport("kernel32.dll",EntryPoint="GetCurrentThreadId")]private static extern uint TimingThreadId();
    [DllImport("user32.dll",EntryPoint="GetThreadDesktop")]private static extern IntPtr TimingThreadDesktop(uint thread);
    [DllImport("user32.dll",EntryPoint="GetUserObjectInformationW",CharSet=CharSet.Unicode)]private static extern bool TimingObjectInfo(IntPtr handle,int index,StringBuilder value,int bytes,out uint needed);
}
