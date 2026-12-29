namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    internal DesktopStartPinReceipt? StartPin {get;private set;}
    private DesktopStartPinSource? startPinSource;
    private void PrepareStartPin(string[] selection)
    {
        StartPin=null;
        startPinSource=selection.Length==1?DesktopStartPin.Capture(selection):null;
    }
    private bool InvokeStartPin(string? verb,Action invoke)
    {
        if(!DesktopStartPin.IsPin(verb))return false;
        var opened=startPinSource??new("",null,"",false,"selection");
        var inspection=DesktopStartPin.ForInvocation(opened);var source=inspection.Source;
        if(inspection.Changed){StartPin=new(active!,source,0,false);return true;}
        int hresult=0;bool cancelled=false;
        try{invoke();}
        catch(Exception failure)when(failure is not OutOfMemoryException)
        {
            hresult=failure.HResult;
            cancelled=failure is OperationCanceledException||hresult==unchecked((int)0x800704c7)||hresult==unchecked((int)0x80004004);
        }
        StartPin=new(active!,source,hresult,true,cancelled);
        return true;
    }
}
