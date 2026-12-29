using System.IO;
using System.Security.Cryptography;
using System.Text.Json;

namespace MagicCommunity;

internal sealed record DesktopStartPinSource(string Target,FileIdentity? Identity,string Stamp,bool Virtual,string? Error=null);
internal sealed record DesktopStartPinReceipt(string RequestId,DesktopStartPinSource Source,int Hresult,bool Invoked,bool Cancelled=false);
internal sealed record DesktopStartPinOutcome(string Community,string Windows,string Text);

internal static class DesktopStartPin
{
    internal static bool IsPin(string? verb)=>string.Equals(verb,"pintostartscreen",StringComparison.OrdinalIgnoreCase);
    internal static bool Virtual(string path)=>string.Equals(path,"::{645FF040-5081-101B-9F08-00AA002F954E}",StringComparison.OrdinalIgnoreCase);
    internal static DesktopStartPinSource Capture(string[] selection,bool hashShortcut=false)
    {
        if(selection.Length!=1)return new("",null,"",false,"selection");
        string path=selection[0];
        if(Virtual(path))return new(path.ToUpperInvariant(),null,"recycle",true);
        try
        {
            if(!Path.IsPathFullyQualified(path)||path.StartsWith(@"\\")||path.Length>32700)throw new InvalidDataException();
            var before=ShellNewItemSite.Capture(path);
            string stamp=Stamp(before.Path,hashShortcut);
            if(ShellNewItemSite.Capture(before.Path).Identity!=before.Identity)throw new IOException();
            return new(before.Path,before.Identity,stamp,false);
        }
        catch(Exception e)when(e is not OutOfMemoryException){return new(path,null,"",false,e.GetType().Name);}
    }
    private static string Stamp(string path,bool hashShortcut)
    {
        if(Directory.Exists(path))return "directory";
        var file=new FileInfo(path);
        if(!file.Exists)throw new FileNotFoundException();
        if(!hashShortcut||!path.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase))return "meta:"+file.Length+":"+file.LastWriteTimeUtc.Ticks;
        using var input=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
        if(input.Length>1024*1024)throw new InvalidDataException("快捷方式过大，无法核验本次身份。");
        return "sha256:"+Convert.ToHexString(SHA256.HashData(input));
    }
    internal static bool Current(DesktopStartPinSource source)
    {
        if(source is null||source.Target is not {Length:>0 and <=32700}||source.Error is not null)return false;
        if(source.Virtual)return Virtual(source.Target)&&source.Identity is null&&source.Stamp=="recycle";
        var current=Capture([source.Target],source.Stamp.StartsWith("sha256:",StringComparison.Ordinal));
        return current.Error is null&&source.Identity is not null&&current.Identity==source.Identity&&current.Stamp==source.Stamp;
    }
    // Only a verified different object/version blocks the Shell command.
    // Unavailable metadata is not proof that Windows' own selection is invalid.
    internal static (bool Changed,DesktopStartPinSource Source) ForInvocation(DesktopStartPinSource opened)
    {
        if(opened.Error is not null)return(false,opened);
        var now=Capture([opened.Target]);
        if(now.Error is not null)return(false,opened with{Error=now.Error});
        if(now.Identity!=opened.Identity||now.Stamp!=opened.Stamp)return(true,opened);
        if(opened.Virtual||!opened.Target.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase))return(false,now);
        // Selected-command path only. Never hash a shortcut during menu open.
        var frozen=Capture([opened.Target],hashShortcut:true);
        var after=Capture([opened.Target]);
        if(frozen.Error is not null||after.Error is not null)return(false,opened with{Error=frozen.Error??after.Error});
        return after.Identity!=opened.Identity||after.Stamp!=opened.Stamp?(true,opened):(false,frozen);
    }
    internal static StartApplication Fallback(DesktopStartPinSource source)=>new(WindowsStartCatalog.Id(source.Target),
        source.Virtual?"回收站":Directory.Exists(source.Target)?Path.GetFileName(source.Target):Path.GetFileNameWithoutExtension(source.Target),
        source.Target,"",Location:source.Target);
    internal static async Task<DesktopStartPinOutcome> Complete(DesktopStartPinReceipt receipt,
        Func<DesktopStartPinSource,bool> current,Func<string,CancellationToken,Task<WindowsStartCatalog>> read,
        Func<StartApplication,Task> persist,CancellationToken token)
    {
        if(receipt.RequestId is not {Length:32}||!receipt.RequestId.All(Uri.IsHexDigit)||receipt.Source is null)throw new InvalidDataException("固定回执无效。");
        if(receipt.Cancelled)return new("unchanged","cancelled","已取消固定，社区版固定项保持原样。");
        if(!receipt.Invoked)return new("unchanged","unchanged","目标已确证变化，未执行本次固定；请重新打开菜单操作。");
        if(receipt.Source.Error is not null)
            return new("unsupported",receipt.Hresult<0?"rejected":"unknown",receipt.Hresult<0
                ?"Windows 未接受本次固定；社区侧无法核验该目标，也未自动追加。"
                :"Windows 已接收固定命令，结果请在原生开始中确认；社区侧无法核验该目标，未自动追加。");
        if(!current(receipt.Source))
            return new("unchanged","unknown","目标已变化或无法核验，未追加社区版固定；Windows 结果请在原生开始中核对。");
        WindowsStartCatalog? catalog=null;
        try{catalog=await read(receipt.Source.Target,token).ConfigureAwait(false);}
        catch(OperationCanceledException)when(token.IsCancellationRequested){throw;}
        catch(Exception error)when(error is not OutOfMemoryException){ }
        if(!current(receipt.Source))
            return new("unchanged","unknown","固定期间目标已变化，未把新的同路径项目加入社区版；Windows 结果请在原生开始中核对。");
        var selected=catalog?.Selection??Fallback(receipt.Source);
        // Selection is resolved by the same exact AUMID / path+arguments index
        // used for exported Windows pins, never by display name or exe stem.
        string windows=catalog?.Pins is {} pins
            ? pins.Any(pin=>pin.Available&&pin.Id==selected.Id)?"confirmed":receipt.Hresult<0?"rejected":"pending"
            : receipt.Hresult<0?"rejected":"unknown";
        bool saved=false;
        try{await persist(selected).ConfigureAwait(false);saved=true;}
        catch(OperationCanceledException)when(token.IsCancellationRequested){throw;}
        catch(Exception error)when(error is not OutOfMemoryException){ }
        string text=saved
            ? windows switch{
                "confirmed"=>"已固定到社区版和 Windows 开始。",
                "rejected"=>"社区版已固定；Windows 未接受本次固定，请检查系统限制或在原生开始中重试。",
                "pending"=>"社区版已固定；Windows 尚未回报该固定项，请在原生开始中确认。",
                _=>"社区版已固定；暂时无法确认 Windows 固定结果。"}
            : windows=="confirmed"?"Windows 已固定；社区版保存未完成，请检查布局是否只读后重试。"
            :"社区版保存未完成，Windows 固定结果也未确认；请检查后重试。";
        return new(saved?"confirmed":"failed",windows,text);
    }
}
