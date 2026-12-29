using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows.Automation;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal static partial class NativeMediaSource
{
 internal sealed record Window(string Id,long Hwnd,int Pid,long Created,string Path,string Aumid,string Title);
 internal sealed record Probe(string Title,Window[] Windows,bool Select,bool AllowAudioFallback=false);
 internal static bool Matches(string appId,string aumid,string executable){
  if(string.IsNullOrWhiteSpace(appId))return false;
  if(appId.Equals(aumid,StringComparison.OrdinalIgnoreCase))return true;
  string name=System.IO.Path.GetFileName(executable);
  if(appId.Equals(name,StringComparison.OrdinalIgnoreCase)||appId.Equals(System.IO.Path.GetFileNameWithoutExtension(name),StringComparison.OrdinalIgnoreCase))return true;
  return name.ToLowerInvariant() switch{"msedge.exe"=>appId.Equals("MicrosoftEdge",StringComparison.OrdinalIgnoreCase)||appId.StartsWith("MSEdge",StringComparison.OrdinalIgnoreCase),"chrome.exe"=>appId.Equals("Chrome",StringComparison.OrdinalIgnoreCase),"firefox.exe"=>appId.Equals("org.mozilla.firefox",StringComparison.OrdinalIgnoreCase),_=>false};
 }
 internal static bool Browser(string path)=>ApplicationIconIdentity.BrowserExecutable(path);
 internal static bool SameTitle(string title,string actual){
  title=title.Trim();actual=actual.Trim();if(title.Length<2||title.Length>512)return false;
  return actual.Equals(title,StringComparison.OrdinalIgnoreCase)||actual.StartsWith(title+" - ",StringComparison.OrdinalIgnoreCase)||actual.StartsWith(title+" — ",StringComparison.OrdinalIgnoreCase);
 }
 internal static bool BrowserTitleMatches(string mediaTitle,string browserTitle)
 {
  static string Normalize(string value)
  {
   var text=new StringBuilder(value.Length);
   foreach(char character in value.Normalize(NormalizationForm.FormKC))
    if(!char.IsWhiteSpace(character)&&char.GetUnicodeCategory(character)!=UnicodeCategory.Format)
     text.Append(character);
   return text.ToString();
  }

  if(mediaTitle.Length is <2 or >512||browserTitle.Length is <2 or >4096)return false;
  string title=Normalize(mediaTitle),actual=Normalize(browserTitle);
  if(title.Length<2||!actual.StartsWith(title,StringComparison.OrdinalIgnoreCase))return false;
  // Sites append their brand with separators such as an underscore or pipe.
  // Browsers may append their name or an accessibility label for audio.
  return actual.Length==title.Length||actual[title.Length] is '-' or '–' or '—' or '_' or '|' or '·';
 }
 private static bool Verify(Window w)
 {
  if(!IsWindow(new(w.Hwnd)))return false;
  GetWindowThreadProcessId(new(w.Hwnd),out uint pid);
  if(pid!=w.Pid)return false;
  try
  {
   using var process=Process.GetProcessById(w.Pid);
   return process.StartTime.ToFileTimeUtc()==w.Created&&string.Equals(process.MainModule?.FileName,w.Path,StringComparison.OrdinalIgnoreCase);
  }
  catch(Exception error)when(error is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception){return false;}
 }
 private static bool LiveCaptionMatches(Window window,string title)
 {
  var caption=new StringBuilder(4097);
  return Verify(window)&&GetWindowText(new(window.Hwnd),caption,caption.Capacity)>0&&BrowserTitleMatches(title,caption.ToString());
 }
 internal static bool IsOnlyPlayingSession(string sessionId,Window browser,JsonElement[] sessions)
 {
  const int playing=4; // Windows media session playback status.
  var live=sessions.Where(session=>Number(session,"status")==playing &&
    Matches(Text(session,"appId"),browser.Aumid,browser.Path)).Take(2).ToArray();
  return live.Length==1&&Text(live[0],"id")==sessionId;
 }

 internal static async Task OpenBrowser(string title,Window[] windows,bool completeWindowList,
    Func<Task<bool>> verifySession,Func<Window,Task> activate,CancellationToken token)
 {
  bool single=completeWindowList&&windows.Length==1&&Browser(windows[0].Path);
  Window? target;
  // A minimized browser can hide the tab strip from UI Automation.
  if(single&&Verify(windows[0])&&IsIconic(new(windows[0].Hwnd)))
   target=windows[0];
  else
  {
   bool allowAudio=single&&await verifySession();
   var found=await Query(title,windows,false,token,allowAudio);
   target=windows.SingleOrDefault(w=>w.Id==Text(found,"id"));
  }
  if(target is null)
   throw new InvalidOperationException("未能唯一定位正在播放的标签页，请在浏览器中打开该页面后重试。");

  await verifySession();
  await activate(target);
  bool stillOnlyPlaying=await verifySession();
  var selected=await Query(title,[target],true,token,single&&stillOnlyPlaying);
  if(!Flag(selected,"selected"))
   throw new InvalidOperationException("来源窗口已打开，但未能唯一定位播放标签页。");
  await activate(target);
 }

 private static bool TabShowsPlayingAudio(AutomationElement tab,TreeWalker walker,Stopwatch watch)
 {
  int inspected=0;
  for(var child=walker.GetFirstChild(tab);child is not null&&inspected<12&&watch.ElapsedMilliseconds<=2200;
      child=walker.GetNextSibling(child),inspected++)
  {
   var properties=child.Current;
   // The browser's own audio control distinguishes an audible tab from a page title.
   if(properties.ControlType==ControlType.Button&&properties.ClassName=="AlertIndicatorButton"&&
       (properties.Name.Equals("Mute tab",StringComparison.OrdinalIgnoreCase)||
        properties.Name is "将标签页静音" or "将此标签页静音" or "静音标签页" or "將分頁設為靜音"))
    return true;
  }
  return false;
 }
 internal static int Run(){
  try{
   char[] chars=new char[32769];int count=0,n;while(count<chars.Length&&(n=Console.In.Read(chars,count,chars.Length-count))>0)count+=n;if(count>32768)throw new InvalidDataException();
   var request=JsonSerializer.Deserialize<Probe>(new string(chars,0,count))??throw new InvalidDataException();if(request.Title.Length is <2 or >512||request.Windows.Length is <1 or >16)throw new InvalidDataException();
   var watch=Stopwatch.StartNew();var matches=new List<(Window W,AutomationElement Tab)>();int nodes=0;
   var audible=new List<(Window W,AutomationElement Tab)>();
   var walker=TreeWalker.ControlViewWalker;
   var windows=request.Windows.Where(window=>Browser(window.Path)&&Verify(window)).ToArray();
   bool checkAudio=request.AllowAudioFallback&&request.Windows.Length==1&&windows.Length==1&&!IsIconic(new(windows[0].Hwnd));
   bool incomplete=false;
   // If browser chrome omits a tab from UI Automation, the live caption can
   // confirm that the only browser window already displays the matching page.
   // This fallback does not select an unknown tab.
   Window? activeWindow=windows.Length==1&&request.Windows.Length==1&&LiveCaptionMatches(windows[0],request.Title)?windows[0]:null;
   foreach(var w in windows){
    void Visit(AutomationElement element,int depth){
     if(depth>12){incomplete=true;return;}
     if(++nodes>1200||watch.ElapsedMilliseconds>2200)return;
     var current=element.Current;var type=current.ControlType;
     if(type==ControlType.Document||type==ControlType.Edit)return; // Do not traverse web content or address/search fields.
     if(type==ControlType.TabItem)
     {
      if(current.IsEnabled)
      {
       if(BrowserTitleMatches(request.Title,current.Name))matches.Add((w,element));
       else if(checkAudio&&TabShowsPlayingAudio(element,walker,watch))audible.Add((w,element));
      }
      return;
     }
     var child=walker.GetFirstChild(element);
     while(child is not null&&nodes<1200&&watch.ElapsedMilliseconds<=2200){Visit(child,depth+1);child=walker.GetNextSibling(child);}
    }
    try{Visit(AutomationElement.FromHandle(new(w.Hwnd)),0);}
    catch(Exception error)when(error is ElementNotAvailableException or COMException){
     incomplete=true;
     if(activeWindow is null){Console.WriteLine("{}");return 0;}
    }
   }
   if(matches.Count==0&&activeWindow is not null&&LiveCaptionMatches(activeWindow,request.Title))
   {
    Console.WriteLine(JsonSerializer.Serialize(new{id=activeWindow.Id,hwnd=activeWindow.Hwnd,selected=true}));
    return 0;
   }
   bool titleMatch=matches.Count==1;
   bool audioMatch=checkAudio&&!incomplete&&matches.Count==0&&audible.Count==1;
   if(nodes>=1200||watch.ElapsedMilliseconds>2200||(!titleMatch&&!audioMatch)){Console.WriteLine("{}");return 0;}
   var chosen=titleMatch?matches[0]:audible[0];
   if(!Verify(chosen.W)||!(titleMatch?BrowserTitleMatches(request.Title,chosen.Tab.Current.Name):TabShowsPlayingAudio(chosen.Tab,walker,watch)))
    throw new InvalidDataException();
   bool selected=false;
   if(request.Select)
   {
    if(chosen.Tab.TryGetCurrentPattern(SelectionItemPattern.Pattern,out var pattern))
    {
     var tab=(SelectionItemPattern)pattern;
     if(!tab.Current.IsSelected)tab.Select();
     selected=tab.Current.IsSelected;
    }
    else selected=activeWindow is not null&&LiveCaptionMatches(activeWindow,request.Title);
   }
   Console.WriteLine(JsonSerializer.Serialize(new{id=chosen.W.Id,hwnd=chosen.W.Hwnd,selected,matchedBy=titleMatch?"title":"audio"}));return 0;
  }catch(Exception e)when(e is not OutOfMemoryException){Console.WriteLine("{}");return 1;}
 }
 internal static async Task<JsonElement> Query(string title,Window[] windows,bool select,CancellationToken token,bool allowAudioFallback=false){
  var start=new ProcessStartInfo(System.IO.Path.Combine(AppContext.BaseDirectory,"MagicCommunity.exe")){UseShellExecute=false,CreateNoWindow=true,RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true};start.ArgumentList.Add("--media-source-probe");
  using var child=Process.Start(start)??throw new IOException();using var deadline=CancellationTokenSource.CreateLinkedTokenSource(token);deadline.CancelAfter(TimeSpan.FromSeconds(4));
  try{
   string packet=JsonSerializer.Serialize(new Probe(title,windows,select,allowAudioFallback));if(packet.Length>32768)throw new InvalidDataException();await child.StandardInput.WriteAsync(packet.AsMemory(),deadline.Token);child.StandardInput.Close();
   var output=child.StandardOutput.ReadToEndAsync(deadline.Token);var error=child.StandardError.ReadToEndAsync(deadline.Token);await child.WaitForExitAsync(deadline.Token);string data=await output;await error;if(data.Length>2048||child.ExitCode!=0)throw new InvalidOperationException("无法读取媒体来源的标签页。");return JsonSerializer.Deserialize<JsonElement>(data);
  }finally{if(!child.HasExited){child.Kill();await child.WaitForExitAsync();}}
 }
 [DllImport("user32.dll",EntryPoint="GetWindowTextW",ExactSpelling=true,CharSet=CharSet.Unicode)]
 private static extern int GetWindowText(IntPtr h,StringBuilder caption,int capacity);
 [DllImport("user32.dll")]private static extern bool IsIconic(IntPtr h);
 [DllImport("user32.dll")]private static extern bool IsWindow(IntPtr h);
 [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
}
