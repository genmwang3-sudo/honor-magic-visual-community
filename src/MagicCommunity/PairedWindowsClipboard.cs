using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Interop;

namespace MagicCommunity;

// The format list is examined under the same clipboard lock as the value. Unknown formats,
// file drops, clipboard exclusions and password-manager markers are never read as text.
internal sealed class PairedWindowsClipboard : IPairedTextClipboard
{
    private readonly HwndSource window;
    private readonly Action changed;
    private readonly uint excluded,own;
    private bool disposed;
    internal PairedWindowsClipboard(Action changed)
    {
        this.changed=changed;
        excluded=RegisterClipboardFormat("ExcludeClipboardContentFromMonitorProcessing");
        own=RegisterClipboardFormat("MagicCommunity.PairedText.v1");
        if(excluded==0||own==0)throw new Win32Exception();
        window=new HwndSource(new HwndSourceParameters("互联 · 已配对文本同步"){ParentWindow=new IntPtr(-3),WindowStyle=0,Width=0,Height=0});
        window.AddHook(Message);
        if(!AddClipboardFormatListener(window.Handle)){window.Dispose();throw new Win32Exception();}
    }
    public uint Sequence=>GetClipboardSequenceNumber();
    private nint Message(nint hwnd,int msg,nint w,nint l,ref bool handled)
    {
        if(msg==0x031D&&!disposed)changed();
        return 0;
    }
    private static bool Interactive()
    {
        var desk=OpenInputDesktop(0,false,1);
        if(desk==0)return false;
        static string? Name(nint handle){
            var s=new StringBuilder(256);return GetUserObjectInformation(handle,2,s,s.Capacity*2,out _)?s.ToString():null;
        }
        try{return Name(desk) is {} active&&active==Name(GetThreadDesktop(GetCurrentThreadId()));}
        finally{CloseDesktop(desk);}
    }
    internal static bool AllowedFormat(uint f,bool replacingOwn,uint own,uint excluded) =>
        f is 1 or 7 or 13 or 16 || replacingOwn && (f==own || f==excluded);

    private bool Ordinary(bool replacing)
    {
        bool ours=replacing&&IsClipboardFormatAvailable(own)&&IsClipboardFormatAvailable(excluded);
        uint f=0;
        do{
            Marshal.SetLastPInvokeError(0);f=EnumClipboardFormats(f);
            if(f==0)return Marshal.GetLastPInvokeError()==0;
            if(!AllowedFormat(f,ours,own,excluded))return false;
        }while(true);
    }
    public string? ReadNew(uint seq)
    {
        if(disposed||!Interactive()||!OpenClipboard(window.Handle))return null;
        try{
            if(seq!=Sequence||!IsClipboardFormatAvailable(13)||!Ordinary(false))return null;
            var data=GetClipboardData(13);if(data==0)return null;
            nuint size=GlobalSize(data);
            if(size<4||size>8448||size%2!=0)return null;
            var p=GlobalLock(data);if(p==0)return null;
            try{
                int capacity=(int)size/2,count=0;
                while(count<capacity&&count<=4096&&Marshal.ReadInt16(p,count*2)!=0)count++;
                return count==capacity||count>4096?null:Marshal.PtrToStringUni(p,count);
            }finally{GlobalUnlock(data);}
        }finally{CloseClipboard();}
    }
    private static nint Memory(byte[] bytes)
    {
        nint block=GlobalAlloc(2,(nuint)bytes.Length);if(block==0)throw new OutOfMemoryException();
        nint dest=GlobalLock(block);
        if(dest==0){GlobalFree(block);throw new Win32Exception();}
        try{Marshal.Copy(bytes,0,dest,bytes.Length);}finally{GlobalUnlock(block);}
        return block;
    }
    private static bool Give(uint format,ref nint data)
    {
        if(SetClipboardData(format,data)==0)return false;
        data=0;return true;
    }
    public bool ApplyIfUnchanged(string text,uint seq)
    {
        if(disposed||!PairedDesktopClipboard.Plain(text)||!Interactive())return false;
        nint value=0,marker=0,identity=0;
        try{
            value=Memory(Encoding.Unicode.GetBytes(text+"\0"));marker=Memory([1,0,0,0]);identity=Memory([1,0,0,0]);
            if(!OpenClipboard(window.Handle))return false;
            try{
                if(Sequence!=seq||!Ordinary(true)||!EmptyClipboard())return false;
                return Give(excluded,ref marker)&&Give(own,ref identity)&&Give(13,ref value);
            }finally{CloseClipboard();}
        }finally{
            if(value!=0)GlobalFree(value);if(marker!=0)GlobalFree(marker);if(identity!=0)GlobalFree(identity);
        }
    }
    public void Dispose(){if(disposed)return;disposed=true;RemoveClipboardFormatListener(window.Handle);window.RemoveHook(Message);window.Dispose();}
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]private static extern uint RegisterClipboardFormat(string format);
    [DllImport("user32.dll",SetLastError=true)]private static extern bool AddClipboardFormatListener(nint hwnd);
    [DllImport("user32.dll")]private static extern bool RemoveClipboardFormatListener(nint hwnd);
    [DllImport("user32.dll")]private static extern uint GetClipboardSequenceNumber();
    [DllImport("user32.dll")]private static extern bool OpenClipboard(nint hwnd);
    [DllImport("user32.dll")]private static extern bool CloseClipboard();
    [DllImport("user32.dll")]private static extern bool EmptyClipboard();
    [DllImport("user32.dll",SetLastError=true)]private static extern uint EnumClipboardFormats(uint format);
    [DllImport("user32.dll")]private static extern bool IsClipboardFormatAvailable(uint format);
    [DllImport("user32.dll")]private static extern nint GetClipboardData(uint format);
    [DllImport("user32.dll")]private static extern nint SetClipboardData(uint format,nint data);
    [DllImport("kernel32.dll")]private static extern nint GlobalAlloc(uint flags,nuint size);
    [DllImport("kernel32.dll")]private static extern nint GlobalFree(nint data);
    [DllImport("kernel32.dll")]private static extern nuint GlobalSize(nint data);
    [DllImport("kernel32.dll")]private static extern nint GlobalLock(nint data);
    [DllImport("kernel32.dll")]private static extern bool GlobalUnlock(nint data);
    [DllImport("user32.dll")]private static extern nint OpenInputDesktop(uint flags,bool inherit,uint access);
    [DllImport("user32.dll")]private static extern bool CloseDesktop(nint desktop);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern nint GetThreadDesktop(uint id);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]private static extern bool GetUserObjectInformation(nint handle,int index,StringBuilder value,int length,out int needed);
}
