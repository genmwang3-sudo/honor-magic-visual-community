using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    // Called only by the unswitched private-desktop folder-context runner.
    // Menus use the production Invoke/Children/site/lifetime code; providers,
    // dialogs and output files are owned fixtures, never a real Windows wizard.
    internal static void CheckVirtualNew(string output,Action<string,bool> check)
    {
        string root=Path.Combine(output,"new-provider");Directory.CreateDirectory(root);
        var log=new List<object>();
        void Assert(string name,bool pass)=>check("virtual New: "+name,pass);
        void Reject(string name,Action action){try{action();throw new Exception("Accepted: "+name);}catch(Exception e)when(e is LayoutEditException or IOException or InvalidOperationException or Win32Exception){Assert(name,true);}}
        void Case(string name,bool shortcut,Action<OwnedNewProvider> run,Action<DesktopContextMenu,OwnedNewProvider> verify,bool site=true){
            string directory=Path.Combine(root,name);Directory.CreateDirectory(directory);
            OwnedNewProvider provider=site?new OwnedNewSiteProvider(directory,run):new OwnedNewProvider(directory,run);
            using var menu=new DesktopContextMenu();string id=Guid.NewGuid().ToString("N");
            menu.context=provider;menu.popup=CreatePopupMenu();menu.active=id;menu.backgroundDirectory=directory;menu.virtualBackground=true;
            IntPtr children=CreatePopupMenu();
            NewAppendMenu(children,0,10,"Folder");NewAppendMenu(children,0,11,"Shortcut");NewAppendMenu(children,0x800,0,"");NewAppendMenu(children,0,13,"Owned registered template");
            NewAppendMenu(menu.popup,0x10,(nuint)children,"New");
            var rows=menu.Children(id,[0]);Assert(name+" keeps the provider's complete command table",rows.Length==4&&rows[1].Key=="new-shortcut"&&rows[3].Label=="Owned registered template");
            if(!site){Reject(name+" refuses a provider without result site before Invoke",()=>menu.Invoke(id,[0,3]));Assert(name+" did not launch the provider",provider.Invocations==0);return;}
            File.AppendAllText(Path.Combine(root,"progress.log"),name+": before lifetime\n");
            using(var lifetime=new ShellCommandLifetime()){
                menu.Invoke(id,[0,shortcut?1:3]);
                File.AppendAllText(Path.Combine(root,"progress.log"),name+": after Invoke\n");
            }
            File.AppendAllText(Path.Combine(root,"progress.log"),name+": after lifetime\n");
            if(provider.Failure is {} failure)throw new Exception(name+": "+failure);
            Assert(name+" invokes only the selected captured command",provider.Invocations==1&&provider.Verb==(shortcut?10:12)&&provider.Owner!=IntPtr.Zero&&NewIsWindow(provider.Owner)&&!NewIsVisible(provider.Owner));
            verify(menu,provider);
            log.Add(new{name,shortcut,provider.Verb,receipts=menu.CreatedItems});
            menu.Dispose();Assert(name+" releases its hidden command HWND after completion",!NewIsWindow(provider.Owner));
        }
        Case("synchronous-template",false,p=>{
            p.Create("owned.custom");p.Report("owned.custom");p.Create("unrelated.custom");
        },(m,p)=>Assert("exact synchronous receipt excludes unrelated simultaneous file",m.CreatedItems is [{Path:var path}]&&path==p.PathOf("owned.custom")));
        Case("asynchronous-template",false,p=>p.Later(false,()=>{p.Create("late.custom");p.Report("late.custom");}),
            (m,p)=>Assert("asynchronous receipt without a window survives Invoke return",m.CreatedItems is [{Path:var path}]&&path==p.PathOf("late.custom")));
        Case("shortcut-rename",true,p=>{
            p.Create("placeholder.lnk");p.Report("placeholder.lnk");p.Later(true,()=>File.Move(p.PathOf("placeholder.lnk"),p.PathOf("renamed shortcut.lnk")));
        },(m,p)=>Assert("reported object follows final wizard rename",m.CreatedItems is [{Path:var path}]&&path==p.PathOf("renamed shortcut.lnk")));
        Case("template-dialog-early-receipt",false,p=>{
            p.Create("placeholder.custom");p.Later(true,()=>File.Move(p.PathOf("placeholder.custom"),p.PathOf("final.custom")));p.Report("placeholder.custom");
        },(m,p)=>Assert("queued SHOW does not let an early receipt kill the dialog",m.CreatedItems is [{Path:var path}]&&path==p.PathOf("final.custom")));
        Case("cancel-without-result",true,p=>p.Later(true,()=>{}),
            (m,p)=>Assert("cancelled wizard fabricates no item",m.CreatedItems is {Length:0}));
        Case("cancel-placeholder",true,p=>{
            p.Create("cancelled.lnk");p.Report("cancelled.lnk");p.Later(true,()=>File.Delete(p.PathOf("cancelled.lnk")));
        },(m,p)=>Assert("cancelled placeholder deleted by provider is not adopted",m.CreatedItems is {Length:0}));
        Case("duplicate-callback",false,p=>{p.Create("one.custom");p.Report("one.custom");p.Report("one.custom");},
            (m,p)=>Assert("duplicate callbacks hold only one object",m.CreatedItems is {Length:1}));
        Case("no-site",false,_=>throw new Exception("must not invoke"),(_,_)=>{},false);
        // Exercise site identity and bounded-resource failure independently of
        // command startup, including the period between callback and commit.
        string directory=Path.Combine(root,"identity");Directory.CreateDirectory(directory);
        string made=Path.Combine(directory,"made.custom");File.WriteAllText(made,"owned");
        using(var site=new ShellNewItemSite()){
            NewReport(site,made);File.Move(made,made+"-original");File.WriteAllText(made,"replacement");
            var result=site.Snapshot(directory);
            Assert("rename plus same-path replacement follows only original object",result.Single().Path==made+"-original"&&result.Single().Identity==ManagedDesktopFiles.NativeIdentity(made+"-original"));
            site.Dispose();using var exclusive=new FileStream(made+"-original",FileMode.Open,FileAccess.ReadWrite,FileShare.None);
            Assert("disposing the site releases all result handles",site.Snapshot(directory).Length==0&&exclusive.Length==5);
        }
        using(var site=new ShellNewItemSite()){
            NewReport(site,made);Reject("outside captured backing directory is rejected",()=>site.Snapshot(Path.Combine(directory,"elsewhere")));
        }
        using(var site=new ShellNewItemSite()){
            for(int i=0;i<17;i++){string path=Path.Combine(directory,"bounded-"+i);File.WriteAllText(path,"owned");NewReport(site,path);}
            Reject("more than sixteen reported objects fails closed",()=>site.Snapshot(directory));
        }
        using(var site=new ShellNewItemSite()){
            string missing=Path.Combine(directory,"missing");File.WriteAllText(missing,"owned placeholder");
            Marshal.ThrowExceptionForHR(NewParseDisplayName(missing,IntPtr.Zero,out var stale,0,out _));File.Delete(missing);
            try{site.SelectAndEditItem(stale,0);}finally{Marshal.FreeCoTaskMem(stale);}
            Reject("missing reported file is never replaced by latest directory entry",()=>site.Snapshot(directory));
        }
        var box=new Box{Id="captured",Name="Captured"};var other=new Box{Id="other",Name="Other"};
        var state=new LayoutState{Revision=10,Boards=[new(){Id="board",Boxes=[box,other]}]};
        var target=DesktopFolderContext.Resolve(DesktopFolderContext.Capture(state,"board",box.Id,10),directory);
        var before=DesktopFolderContext.Existing(target);
        string final=Path.Combine(directory,"completion.custom");File.WriteAllText(final,"owned exact output");
        var receipt=ShellNewItemSite.Capture(final);
        box.Name="Later renamed";box.SortSettings=new(){Mode="name"};state.Revision++;
        state.Boards[0].RootItems.Add(new(){Target=final,Name="transient root"});
        var settings=box.SortSettings;
        DesktopFolderContext.AttachCreated(state,target,[final],before,receipts:[receipt]);
        Assert("late completion stays in captured Box and preserves later name and sort settings",box.Items.Single().Target==final&&box.Name=="Later renamed"&&ReferenceEquals(settings,box.SortSettings)&&other.Items.Count==0);
        Assert("captured result is absent from desktop-visible root",state.Boards[0].RootItems.Count==0&&File.Exists(final));
        Reject("duplicate receipts rejected",()=>DesktopFolderContext.Results(target,[final],before,receipts:[receipt,receipt]));
        Reject("path list must exactly match its identity receipts",()=>DesktopFolderContext.Results(target,[],before,receipts:[receipt]));
        File.Move(final,final+"-original");File.WriteAllText(final,"same path, different object");
        Reject("replacement between worker receipt and layout commit is rejected",()=>DesktopFolderContext.Results(target,[final],before,receipts:[receipt]));
        state.Boards[0].Boxes.Remove(box);
        Reject("deleted captured Box cannot redirect a delayed result to another Box",()=>DesktopFolderContext.AttachCreated(state,target,[],before,receipts:[]));
        // A real registered FileName template is safe here: its current
        // registration has no Command, so no external wizard is launched.
        using(var registration=Microsoft.Win32.Registry.ClassesRoot.OpenSubKey(@".docx\Word.Document.12\ShellNew")){
            if(registration?.GetValue("FileName") is string template&&File.Exists(template)&&registration.GetValue("Command") is null){
                string real=Path.Combine(root,"real-file-template");Directory.CreateDirectory(real);
                using var menu=new DesktopContextMenu();string id=Guid.NewGuid().ToString("N");
                Trace=value=>File.AppendAllText(Path.Combine(root,"real-template-trace.log"),value+Environment.NewLine);
                menu.Open(id,real,folderBackground:true,virtualBackground:true);
                var newRoot=menu.Children(id,[]).Single(row=>row.Key=="new");
                var types=menu.Children(id,[newRoot.Index]);
                var info=new NewTypeInfo();NewGetFileInfo("file.docx",0x80,ref info,(uint)Marshal.SizeOf<NewTypeInfo>(),0x400|0x10);
                var document=types.Single(row=>Normalize(row.Label)==info.Type);
                using(var lifetime=new ShellCommandLifetime())menu.Invoke(id,[newRoot.Index,document.Index]);
                var results=menu.CreatedItems!;Trace=null;
                File.WriteAllText(Path.Combine(root,"real-template-receipts.json"),JsonSerializer.Serialize(new{reported=menu.newItemSite?.Reported,createdPath=menu.CreatedPath,receipts=results}));
                Assert("real registered FileName template reports its exact Shell-created .docx",results is [{Path:var path}]&&Path.GetDirectoryName(path)==real&&Path.GetExtension(path)==".docx"&&File.Exists(path));
                log.Add(new{name="real-file-template",template,document.Label,receipts=results});
                string original=results.Single().Path;id=Guid.NewGuid().ToString("N");
                menu.Open(id,real,folderBackground:true,virtualBackground:true);
                newRoot=menu.Children(id,[]).Single(row=>row.Key=="new");document=menu.Children(id,[newRoot.Index]).Single(row=>Normalize(row.Label)==info.Type);
                using(var lifetime=new ShellCommandLifetime())menu.Invoke(id,[newRoot.Index,document.Index]);
                var duplicate=menu.CreatedItems!;
                Assert("real Windows template duplicate name returns a distinct exact receipt without overwriting original",duplicate is [{Path:var second}]&&second!=original&&File.Exists(original)&&File.Exists(second)&&duplicate[0].Identity!=results[0].Identity);
                log.Add(new{name="real-file-template-duplicate",receipts=duplicate});
            }else Assert("real FileName fixture unavailable; no actual command or wizard launched",true);
        }
        File.WriteAllText(Path.Combine(root,"provider-receipts.json"),JsonSerializer.Serialize(log,new JsonSerializerOptions{WriteIndented=true}));
    }
    private class OwnedNewProvider(string directory,Action<OwnedNewProvider> run):IContextMenu
    {
        public string DirectoryPath=directory;
        public ShellNewItemSite? Site;
        public int Invocations,Verb;public IntPtr Owner;public string? Failure;
        private NewTimer? timer;
        public string PathOf(string name)=>Path.Combine(DirectoryPath,name);
        public void Create(string name)=>File.WriteAllText(PathOf(name),"owned provider output");
        public void Report(string name)=>NewReport(Site??throw new InvalidOperationException("No result site"),PathOf(name));
        public int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags)=>0;
        public int GetCommandString(UIntPtr id,uint flags,IntPtr reserved,IntPtr text,uint size)=>unchecked((int)0x80004001);
        public int InvokeCommand(ref InvokeInfo info){Invocations++;Verb=info.Verb.ToInt32();Owner=info.Window;run(this);return 0;}
        public void Later(bool window,Action action){
            IntPtr hwnd=window?NewCreateWindow(0x08000080,"STATIC","Owned New provider",unchecked((int)0x80000000),-30000,-30000,200,100,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero):IntPtr.Zero;
            if(window&&hwnd==IntPtr.Zero)throw new Win32Exception(Marshal.GetLastWin32Error());
            if(window)NewShowWindow(hwnd,4);
            timer=(handle,_,id,_)=>{
                NewKillTimer(handle,id);
                try{action();}catch(Exception e){Failure=e.ToString();}
                finally{if(hwnd!=IntPtr.Zero)NewDestroyWindow(hwnd);}
            };
            if(NewSetTimer(hwnd,0,40,timer)==0)throw new Win32Exception(Marshal.GetLastWin32Error());
        }
    }
    private sealed class OwnedNewSiteProvider(string directory,Action<OwnedNewProvider> run):OwnedNewProvider(directory,run),ShellNewItemSite.IObjectWithSite
    {
        public int SetSite(object value){Site=(ShellNewItemSite)value;var service=typeof(ShellNewItemSite.INewMenuClient).GUID;var iid=service;
            Marshal.ThrowExceptionForHR(((ShellNewItemSite.IServiceProvider)Site).QueryService(ref service,ref iid,out var pointer));
            try{if(Marshal.GetObjectForIUnknown(pointer) is not ShellNewItemSite.INewMenuClient)throw new Exception("No New-menu client service");}finally{Marshal.Release(pointer);}return 0;}
        public int GetSite(ref Guid iid,out IntPtr value){value=IntPtr.Zero;return unchecked((int)0x80004002);}
    }
    private static void NewReport(ShellNewItemSite site,string path){
        Marshal.ThrowExceptionForHR(NewParseDisplayName(path,IntPtr.Zero,out var pidl,0,out _));
        try{site.SelectAndEditItem(pidl,0);}finally{Marshal.FreeCoTaskMem(pidl);}
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct NewTypeInfo{public IntPtr Icon;public int Index;public uint Attributes;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=260)]public string Name;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=80)]public string Type;}
    [DllImport("shell32.dll",EntryPoint="SHGetFileInfoW",CharSet=CharSet.Unicode)]private static extern IntPtr NewGetFileInfo(string path,uint attributes,ref NewTypeInfo info,uint size,uint flags);
    [DllImport("user32.dll",EntryPoint="IsWindow")]private static extern bool NewIsWindow(IntPtr hwnd);
    [DllImport("user32.dll",EntryPoint="IsWindowVisible")]private static extern bool NewIsVisible(IntPtr hwnd);
    private delegate void NewTimer(IntPtr hwnd,uint message,nuint id,uint time);
    [DllImport("user32.dll",EntryPoint="AppendMenuW",CharSet=CharSet.Unicode)]private static extern bool NewAppendMenu(IntPtr menu,uint flags,nuint id,string text);
    [DllImport("user32.dll",EntryPoint="CreateWindowExW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern IntPtr NewCreateWindow(uint ex,string cls,string title,int style,int x,int y,int width,int height,IntPtr parent,IntPtr menu,IntPtr module,IntPtr context);
    [DllImport("user32.dll",EntryPoint="ShowWindow")]private static extern bool NewShowWindow(IntPtr hwnd,int command);
    [DllImport("user32.dll",EntryPoint="DestroyWindow")]private static extern bool NewDestroyWindow(IntPtr hwnd);
    [DllImport("user32.dll",EntryPoint="SetTimer",SetLastError=true)]private static extern nuint NewSetTimer(IntPtr hwnd,nuint id,uint milliseconds,NewTimer callback);
    [DllImport("user32.dll",EntryPoint="KillTimer")]private static extern bool NewKillTimer(IntPtr hwnd,nuint id);
    [DllImport("shell32.dll",EntryPoint="SHParseDisplayName",CharSet=CharSet.Unicode)]private static extern int NewParseDisplayName(string name,IntPtr bind,out IntPtr pidl,uint requested,out uint attributes);
}
