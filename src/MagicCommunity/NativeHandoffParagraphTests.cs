using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Interop;
using System.Windows.Input;
using System.Windows.Threading;

namespace MagicCommunity;

internal static class NativeHandoffParagraphTests
{
    internal static void Run(string fixture,Action<string,bool> check){
        RequireInactiveDesktop();var results=new List<object>();var advances=new List<(double First,double Reopen,double Again)>();
        var prior=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        try{foreach(bool cleared in new[]{false,true})foreach(bool composed in new[]{false,true}){
            string name=(cleared?"cleared":"new")+"-"+(composed?"composition":"direct"),root=Path.Combine(fixture,"paragraph-"+name);var controller=new AppController(root);
            var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
            if(cleared)card.Settings=NativeHandoffStorage.Write(card.Settings,[new("text","旧内容\n第二行")],controller.Store.DirectoryPath,card.Id);
            board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
            using var origin=new HwndSource(new HwndSourceParameters("Owned paragraph origin",800,600){WindowStyle=unchecked((int)0x80000000),PositionX=-30000,PositionY=-30000});
            NativeHandoffInputHost? host=null;using var service=new NativeHandoffCards(controller,()=>{},null,(source,path)=>host=new(source,path));
            void Pump(Task task){while(!task.IsCompleted){var frame=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>frame.Continue=false);Dispatcher.PushFrame(frame);}task.GetAwaiter().GetResult();}
            void Settle(){host!.Window.UpdateLayout();Dispatcher.CurrentDispatcher.Invoke(()=>{},DispatcherPriority.ContextIdle);host.Window.UpdateLayout();}
            RichTextBox Open(){Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();var box=(RichTextBox)host!.Root.Children[0];check(name+" uses real WPF keyboard focus on the private desktop",box.IsKeyboardFocused);return box;}
            TextPointer Find(FlowDocument doc,string text){for(var at=doc.ContentStart;at is not null&&at.CompareTo(doc.ContentEnd)<0;at=at.GetNextContextPosition(LogicalDirection.Forward))if(at.GetPointerContext(LogicalDirection.Forward)==TextPointerContext.Text){int offset=at.GetTextInRun(LogicalDirection.Forward).IndexOf(text,StringComparison.Ordinal);if(offset>=0)return at.GetPositionAtOffset(offset)!;}throw new InvalidOperationException("Measured text not found: "+text);}
            double Y(RichTextBox box,string text)=>Find(box.Document,text).GetCharacterRect(LogicalDirection.Forward).Top;
            object Describe(RichTextBox box)=>new{text=new TextRange(box.Document.ContentStart,box.Document.ContentEnd).Text,paragraphs=box.Document.Blocks.OfType<Paragraph>().Select(p=>new{margin=p.Margin.ToString(),lineHeight=p.LineHeight.ToString("G17",System.Globalization.CultureInfo.InvariantCulture),stack=p.LineStackingStrategy.ToString()}).ToArray()};
            var input=Open();if(cleared){input.SelectAll();check(name+" actual WPF delete is enabled",EditingCommands.Delete.CanExecute(null,input));EditingCommands.Delete.Execute(null,input);Settle();}
            var empty=Describe(input);int textInputs=0;input.AddHandler(TextCompositionManager.TextInputEvent,new TextCompositionEventHandler((_,e)=>{if(e.Text.Length>0)textInputs++;}),true);
            string first="第一行";if(composed){var composition=new TextComposition(InputManager.Current,input,first,TextCompositionAutoComplete.Off);TextCompositionManager.StartComposition(composition);TextCompositionManager.CompleteComposition(composition);}
            else input.RaiseEvent(new TextCompositionEventArgs(Keyboard.PrimaryDevice,new TextComposition(InputManager.Current,input,first)){RoutedEvent=TextCompositionManager.TextInputEvent});
            Settle();check(name+" actual WPF text input commits once",textInputs==1&&new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains(first));
            int paragraphsBeforeEnter=input.Document.Blocks.Count;var source=HwndSource.FromHwnd(host!.Handle)!;var native=new List<uint>();
            IntPtr Trace(IntPtr h,int message,IntPtr w,IntPtr l,ref bool handled){if(message is 0x100 or 0x101 or 0x102)native.Add((uint)message);return IntPtr.Zero;}
            source.AddHook(Trace);input.CaretPosition=input.Document.ContentEnd.GetInsertionPosition(LogicalDirection.Backward);
            var down=new NativeMessage{Window=host.Handle,Message=0x100,W=new IntPtr(13),L=new IntPtr(0x001c0001)};
            bool translated=TranslateMessage(ref down);DispatchMessage(ref down);var up=down;up.Message=0x101;up.L=new IntPtr(unchecked((int)0xc01c0001));DispatchMessage(ref up);
            var wait=new DispatcherFrame();var timer=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(50)};timer.Tick+=(_,_)=>wait.Continue=false;timer.Start();Dispatcher.PushFrame(wait);timer.Stop();source.RemoveHook(Trace);
            input.Selection.Text="第二行";Settle();double firstY=Y(input,first),secondY=Y(input,"第二行"),initial=secondY-firstY;int paragraphsAfterEnter=input.Document.Blocks.Count;var beforeSave=Describe(input);
            check(name+" key translation delivers one WM_CHAR",translated&&native.Count(m=>m==0x100)==1&&native.Count(m=>m==0x102)==1&&native.Count(m=>m==0x101)==1);
            bool saved=host.TryClose();if(!saved)File.WriteAllText(Path.Combine(fixture,"paragraph-save-failure.json"),JsonSerializer.Serialize(new{name,status=host.Window.Status.Text}));check(name+" saves after native Enter",saved);
            input=Open();double reopened=Y(input,"第二行")-Y(input,first);var afterOpen=Describe(input);
            input.CaretPosition=input.Document.ContentEnd.GetInsertionPosition(LogicalDirection.Backward);check(name+" explicit WPF Enter command is enabled",EditingCommands.EnterParagraphBreak.CanExecute(null,input));EditingCommands.EnterParagraphBreak.Execute(null,input);input.Selection.Text="第三行";Settle();double again=Y(input,"第三行")-Y(input,"第二行");
            results.Add(new{name,empty,nativeMessages=native,paragraphsBeforeEnter,paragraphsAfterEnter,firstCharacterY=firstY,secondCharacterY=secondY,explicitEnterCommands=1,initialAdvanceDip=initial,reopenedAdvanceDip=reopened,commandAdvanceDip=again,beforeSave,afterOpen,afterCommand=Describe(input)});advances.Add((initial,reopened,again));check(name+" closes",host.TryClose());
        }}finally{SynchronizationContext.SetSynchronizationContext(prior);}
        File.WriteAllText(Path.Combine(fixture,"paragraph-metrics.json"),JsonSerializer.Serialize(new{cases=results,scope="Real WPF typing/composition events, native TranslateMessage/DispatchMessage and editing commands on the inactive private desktop; no real IME language switching or input injection."},new JsonSerializerOptions{WriteIndented=true}));
        check("all four first and reopened Enter paths advance exactly 28 DIP",advances.Count==4&&advances.All(v=>Math.Abs(v.First-28)<.2&&Math.Abs(v.Reopen-28)<.2&&Math.Abs(v.Again-28)<.2));
    }
    [StructLayout(LayoutKind.Sequential)]private struct NativeMessage{public IntPtr Window;public uint Message;public IntPtr W,L;public uint Time;public int X,Y;public uint Private;}
    [DllImport("user32.dll")]private static extern bool TranslateMessage(ref NativeMessage message);
    [DllImport("user32.dll",EntryPoint="DispatchMessageW")]private static extern IntPtr DispatchMessage(ref NativeMessage message);
    internal static void RequireInactiveDesktop(){
        string Name(IntPtr value){var name=new StringBuilder(256);if(!GetUserObjectInformation(value,2,name,name.Capacity*2,out _))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());return name.ToString();}
        var input=OpenInputDesktop(0,false,1);if(input==IntPtr.Zero)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        try{if(Name(input)==Name(GetThreadDesktop(GetCurrentThreadId())))throw new InvalidOperationException("Actual keyboard command checks require the runner's inactive private desktop.");}finally{CloseDesktop(input);}
    }
    [DllImport("user32.dll",EntryPoint="GetUserObjectInformationW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool GetUserObjectInformation(IntPtr handle,int index,StringBuilder value,int length,out int needed);
    [DllImport("user32.dll",SetLastError=true)]private static extern IntPtr OpenInputDesktop(uint flags,bool inherit,uint access);
    [DllImport("user32.dll")]private static extern IntPtr GetThreadDesktop(uint thread);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern bool CloseDesktop(IntPtr desktop);
    [DllImport("user32.dll",EntryPoint="PostMessageW")]private static extern bool PostMessage(IntPtr window,uint message,IntPtr w,IntPtr l);
}
