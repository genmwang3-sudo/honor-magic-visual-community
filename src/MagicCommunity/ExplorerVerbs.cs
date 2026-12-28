using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// A static verb has no callbacks during menu construction. Only invocation
// launches the installed apphost, in forwarding-only mode.
internal sealed class ExplorerVerbs(ExplorerVerbs.IStore store, string executable)
{
    internal const string Verb = "MagicCommunity.Interconnect.v1";
    internal const string Switch = "--interconnect-explorer";
    internal const string Owner = "80B5D4B1-E952-4B68-B38A-368DC145B09F/v1";
    internal sealed record Entry(string OwnerId,string Title,string Command,string Model);
    internal interface IStore
    {
        Entry? Read(string key);
        void Create(string key,Entry value);
        void Remove(string key,Entry expected);
        void NotifyShell();
    }
    internal static readonly string[] Keys = [@"DesktopBackground\shell\"+Verb,@"Directory\Background\shell\"+Verb,@"*\shell\"+Verb];
    internal static Entry Definition(string key,string exe)
    {
        bool file = key==Keys[2];
        return new(Owner,file?"互联 · 发送到设备":"互联设置",$"\"{exe}\" {Switch} "+(file?"file \"%1\"":"settings"),"Single");
    }
    private static bool Owned(string key,Entry value)
    {
        if(value.OwnerId!=Owner||!value.Command.StartsWith('"'))return false;
        int end=value.Command.IndexOf('"',1);
        if(end<2)return false;
        string path=value.Command[1..end];
        return DesktopDeviceMenu.Local(path)&&Path.GetFileName(path)=="MagicNativeEntry.exe"&&value==Definition(key,path);
    }

    // Only touch exact registrations of this schema, including a previous
    // installation directory. A foreign or modified entry is never overwritten.
    internal void Apply(bool enable)
    {
        bool changed=false;
        try
        {
            if(enable)foreach(string key in Keys)
                if(store.Read(key) is {} other&&!Owned(key,other))throw new IOException("Verb collision");
            foreach(string key in Keys)
            {
                var value=store.Read(key);
                var next=Definition(key,executable);
                if(enable&&value==next)continue;
                if(value!=null){
                    if(!Owned(key,value))continue;
                    store.Remove(key,value);changed=true;
                }
                if(enable){store.Create(key,next);changed=true;}
            }
        }
        catch(Exception ex)when(enable&&ex is not OutOfMemoryException)
        {
            Apply(false);
            throw;
        }
        finally {if(changed)store.NotifyShell();}
    }
}

internal sealed class UserExplorerStore : ExplorerVerbs.IStore
{
    private const string Classes=@"Software\Classes\";
    private const string Marker="MagicCommunityOwner";
    private static readonly ExplorerVerbs.Entry Foreign=new("","","","");
    private static string? StringValue(RegistryKey key,string name)=>
        key.GetValue(name,null,RegistryValueOptions.DoNotExpandEnvironmentNames) is string value &&
        key.GetValueKind(name)==RegistryValueKind.String ? value : null;

    public ExplorerVerbs.Entry? Read(string key)
    {
        using var verb = Registry.CurrentUser.OpenSubKey(Classes+key);
        if(verb==null)return null;
        if(verb.ValueCount!=3||verb.SubKeyCount!=1||StringValue(verb,Marker)!=ExplorerVerbs.Owner)return Foreign;
        using var command=verb.OpenSubKey("command");
        if(command is not {ValueCount:1,SubKeyCount:0})return Foreign;
        return new(ExplorerVerbs.Owner,StringValue(verb,"MUIVerb")??"",StringValue(command,"")??"",StringValue(verb,"MultiSelectModel")??"");
    }
    public void Create(string key, ExplorerVerbs.Entry entry)
    {
        int index=key.LastIndexOf('\\');
        using var parent=Registry.CurrentUser.CreateSubKey(Classes+key[..index],true);
        string leaf=key[(index+1)..];
        // Atomic create-only. Do not adopt a key inserted between check and creation.
        int error=RegCreateKeyExW(parent.Handle,leaf,0,null,1,0x2001f,0,out var handle,out int disposition);
        using(handle){
            if(error!=0)throw new Win32Exception(error);
            if(disposition!=1)throw new IOException("Verb exists");
            try{
                using var node=RegistryKey.FromHandle(handle);
                node.SetValue(Marker,entry.OwnerId);
                node.SetValue("MUIVerb",entry.Title);
                node.SetValue("MultiSelectModel",entry.Model);
                using var command=node.CreateSubKey("command",true,RegistryOptions.Volatile);
                command.SetValue("",entry.Command);
            }catch{
                // The leaf was new. Never recursively remove unexpected children.
                using(var node=parent.OpenSubKey(leaf)){
                    if(node!=null && node.GetValueNames().All(n=>n is Marker or "MUIVerb" or "MultiSelectModel")){
                        using(var cmd=node.OpenSubKey("command"))
                            if(cmd is {SubKeyCount:0,ValueCount:0})parent.DeleteSubKey(leaf+@"\command",false);
                        if(node.SubKeyCount==0)parent.DeleteSubKey(leaf,false);
                    }
                }
                throw;
            }
        }
    }
    public void Remove(string key,ExplorerVerbs.Entry expected)
    {
        if(Read(key)!=expected||expected.OwnerId!=ExplorerVerbs.Owner)throw new IOException("Verb changed");
        Registry.CurrentUser.DeleteSubKey(Classes+key+@"\command",false);
        Registry.CurrentUser.DeleteSubKey(Classes+key,false);
    }
    public void NotifyShell()=>SHChangeNotify(0x08000000,0,0,0);
    [DllImport("advapi32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
    private static extern int RegCreateKeyExW(SafeRegistryHandle parent,string name,uint reserved,string? type,uint options,
        int access,nint security,out SafeRegistryHandle result,out int disposition);
    [DllImport("shell32.dll")] private static extern void SHChangeNotify(int what,uint flags,nint first,nint second);
}
