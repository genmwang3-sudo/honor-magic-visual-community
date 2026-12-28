using System.IO;
using System.Runtime.InteropServices;
namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    // Own provider + own filesystem only. No Windows pin handler is invoked.
    internal static void CheckStartPinMenu(string root,Action<string,bool> check)
    {
        string source=Path.Combine(root,"own-app.exe");File.WriteAllText(source,"fixture");
        DesktopContextMenu Lease(out OwnedStartPinProvider provider,out string id,bool disabled=false,string verb="PinToStartScreen",string? selected=null)
        {
            id=Guid.NewGuid().ToString("N");provider=new(verb);
            var path=selected??source;
            var menu=new DesktopContextMenu{active=id,target=path,targets=[path],popup=CreatePopupMenu(),context=provider};
            if(!RecycleAppendMenu(menu.popup,disabled?1u:0u,1,"Owned arbitrary label"))throw new IOException();
            menu.PrepareStartPin([path]);return menu;
        }
        using(var menu=Lease(out var provider,out var id))
        {
            menu.Invoke(id,[0]);
            check("actual Invoke uses offered ordinal once and returns receipt",provider.Calls==1&&provider.Ordinal==0&&menu.StartPin is {Invoked:true,Hresult:0});
        }
        using(var menu=Lease(out var provider,out var id))
        {
            provider.Result=unchecked((int)0x80070005);menu.Invoke(id,[0]);
            check("actual Invoke preserves mapped system refusal",provider.Calls==1&&menu.StartPin is {Hresult:<0,Invoked:true});
        }
        using(var menu=Lease(out var provider,out var id))
        {
            provider.Result=unchecked((int)0x800704c7);menu.Invoke(id,[0]);
            check("actual Invoke native cancellation yields cancellation receipt",provider.Calls==1&&menu.StartPin is {Cancelled:true});
        }
        using(var menu=Lease(out var provider,out var id,true))
        {
            bool refused=false;try{menu.Invoke(id,[0]);}catch(InvalidDataException){refused=true;}
            check("disabled Shell pin cannot invoke",refused&&provider.Calls==0&&menu.StartPin is null);
        }
        using(var menu=Lease(out var provider,out var id))
        {
            bool refused=false;try{menu.Invoke(Guid.NewGuid().ToString("N"),[0]);}catch(InvalidDataException){refused=true;}
            check("stale request cannot invoke pin",refused&&provider.Calls==0);
        }
        using(var menu=Lease(out var provider,out var id))
        {
            File.Move(source,source+".before");File.WriteAllText(source,"replacement");
            menu.Invoke(id,[0]);
            check("actual Invoke rejects replaced path before Shell",provider.Calls==0&&menu.StartPin is {Invoked:false});
        }
        using(var menu=Lease(out var provider,out var id,selected:@"\\server\redirected-desktop\owned.lnk"))
        {
            menu.Invoke(id,[0]);
            check("actual Invoke preserves unverifiable redirected Shell target",provider.Calls==1&&menu.StartPin is {Invoked:true,Source.Error:not null});
        }
        using(var menu=Lease(out var provider,out var id,verb:"pintohome"))
        {
            menu.Invoke(id,[0]);
            check("other pin verb keeps original execution without start receipt",provider.Calls==1&&menu.StartPin is null);
        }
    }
    private sealed class OwnedStartPinProvider(string verb):IContextMenu
    {
        internal int Calls,Ordinal,Result;
        public int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags)=>0;
        public int InvokeCommand(ref InvokeInfo info){Calls++;Ordinal=info.Verb.ToInt32();return Result;}
        public int GetCommandString(UIntPtr id,uint flags,IntPtr reserved,IntPtr buffer,uint size)
        {
            if(id!=UIntPtr.Zero||flags!=4)return unchecked((int)0x80004001);
            char[] text=(verb+"\0").ToCharArray();if(text.Length>size)return unchecked((int)0x80070057);
            Marshal.Copy(text,0,buffer,text.Length);return 0;
        }
    }
}
