using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

internal static class InputCapsChecks
{
    internal static int Run(string output)
    {
        var checks = new Dictionary<string,bool>();
        void Check(string name,bool pass) { checks[name]=pass; if(!pass) throw new InvalidOperationException(name); }
        JsonElement Input(bool locked,string window="20",string layout="a",string locale="zh-CN",bool native=true,bool ime=true,bool capsKnown=true,bool cause=false,bool available=true,bool includeCaps=true)
        {
            var value=new JsonObject { ["foregroundWindow"]=window,["available"]=available,["imeAvailable"]=ime,["imeOpen"]=native,["imeNative"]=native,["capsLockAvailable"]=capsKnown,["capsLockEvent"]=cause,["capsLockSource"]="input-relay-thread",
                ["layouts"]=new JsonArray(new JsonObject{["id"]=layout,["locale"]=locale,["name"]="Fixture "+layout,["selected"]=true}) };
            if(includeCaps) value["capsLock"]=locked;
            if(!capsKnown)value["capsLockError"]=5;
            return JsonSerializer.SerializeToElement(value);
        }
        bool Caps(NativeInputNotice notice,bool locked) => (string?)notice.Current?["title"]=="大写锁定" && (string?)notice.Current?["detail"]==(locked?"已开启 · ABC":"已关闭 · abc");
        var n=new NativeInputNotice();
        Check("startup establishes caps baseline without toast",!n.Observe(Input(false))&&n.Current is null);
        Check("confirmed caps lock creates explicit uppercase notice",n.Observe(Input(true,cause:true))&&Caps(n,true));
        var first=n.Current;string? firstKey=(string?)first?["key"];
        Check("repeat raw and catchup keep same notice object and key",!n.Observe(Input(true,cause:true))&&ReferenceEquals(first,n.Current));
        Check("confirmed caps unlock creates explicit lowercase notice",n.Observe(Input(false,cause:true))&&Caps(n,false)&&(string?)n.Current?["key"]!=firstKey);
        var before=n.Current;
        Check("failed caps sampling neither unlocks nor increments key",!n.Observe(Input(true,capsKnown:false,includeCaps:false,cause:true))&&ReferenceEquals(before,n.Current));
        Check("success after failed sampling compares last confirmed state",n.Observe(Input(true,cause:true))&&Caps(n,true));
        before=n.Current;
        Check("foreground switch rebases without notice",!n.Observe(Input(false,window:"30"))&&ReferenceEquals(before,n.Current));
        Check("subsequent same foreground change emits",n.Observe(Input(true,window:"30",cause:true))&&Caps(n,true));
        before=n.Current;
        Check("baseline refresh updates state without replay",!n.Observe(Input(false,window:"30"),switchEvent:false)&&ReferenceEquals(before,n.Current)&&!n.Observe(Input(false,window:"30")));
        Check("missing foreground and failed input sample retain confirmed state",!n.Observe(Input(true,window:"0",available:false))&&!n.Observe(Input(true,window:"30",available:false))&&ReferenceEquals(before,n.Current));
        Check("next confirmed sample still detects actual change",n.Observe(Input(true,window:"30",cause:true))&&Caps(n,true));
        firstKey=(string?)n.Current?["key"];n.Reset();
        Check("disable and reenable reset baseline with no old notice",!n.Observe(Input(true,window:"30"))&&n.Current is null);
        Check("new real change after reenable gets a unique revision",n.Observe(Input(false,window:"30",cause:true))&&Caps(n,false)&&(string?)n.Current?["key"]!=firstKey);
        n.Reset();n.Observe(Input(false));
        Check("caps and IME mode change become one caps notice",n.Observe(Input(true,native:false,cause:true))&&Caps(n,true));before=n.Current;
        Check("later IME catchup from same caps action does not double toast",!n.Observe(Input(true,native:true,cause:true))&&ReferenceEquals(before,n.Current));
        Check("different switch candidate permits ordinary IME notice",n.Observe(Input(true,native:false,cause:false))&&(string?)n.Current?["title"]=="输入法");
        n.Reset();n.Observe(Input(false));
        Check("IME result arriving before successful caps read is suppressed",!n.Observe(Input(true,native:false,capsKnown:false,includeCaps:false,cause:true))&&n.Current is null);
        Check("successful caps catchup emits only lock notice",n.Observe(Input(true,native:false,cause:true))&&Caps(n,true));
        n.Reset();n.Observe(Input(false,locale:"en-US"));
        Check("caps works for non Chinese keyboard layout",n.Observe(Input(true,locale:"en-US",cause:true))&&Caps(n,true));
        Check("actual layout and caps change merge into one explicit notice",n.Observe(Input(false,layout:"b",locale:"fr-FR",cause:true))&&(string?)n.Current?["title"]=="大写锁定"&&(string?)n.Current?["detail"]=="已关闭 · abc · Fixture b");
        Check("real layout change is not swallowed during caps cause window",n.Observe(Input(false,layout:"c",locale:"en-US",cause:true))&&(string?)n.Current?["title"]=="输入法");
        n.Reset();n.Observe(Input(true));before=n.Current;
        Check("available without boolean field cannot synthesize unlock",!n.Observe(Input(false,includeCaps:false))&&ReferenceEquals(before,n.Current));
        var malformed=JsonNode.Parse(Input(false).GetRawText())!.AsObject();malformed["capsLock"]="false";
        Check("string lock field is rejected",!n.Observe(JsonSerializer.SerializeToElement(malformed)));
        Check("real boolean after invalid field still compares confirmed state",n.Observe(Input(false,cause:true))&&Caps(n,false));
        var previous=Input(false,native:true);var observed=Input(true,ime:false);var retained=NativeInputNotice.RetainConfirmedIme(observed,previous);
        Check("keepMode retains IME without replacing fresh caps",retained.GetProperty("imeAvailable").GetBoolean()&&retained.GetProperty("imeNative").GetBoolean()&&retained.GetProperty("capsLock").GetBoolean());
        var unavailable=NativeInputNotice.RetainConfirmedIme(Input(false,ime:false,capsKnown:false,includeCaps:false),previous);
        Check("keepMode does not copy old caps over failed sample",!unavailable.GetProperty("capsLockAvailable").GetBoolean()&&!unavailable.TryGetProperty("capsLock",out _));
        n.Reset();n.Observe(previous);Check("keepMode projection cannot create duplicate fake switch",n.Observe(observed)&&Caps(n,true)&&!n.Observe(retained));
        var hidden=new HashSet<string>(StringComparer.Ordinal);var shown=new HashSet<string>(StringComparer.Ordinal){"magic.keyboard"};
        Check("hint demand keeps raw provider when keyboard module removed",NativeSystemPresentationSession.RequiresInput(hidden,true));
        Check("no hint demand and no module unsubscribes raw provider",!NativeSystemPresentationSession.RequiresInput(hidden,false));
        Check("keyboard module retains provider with hints disabled",NativeSystemPresentationSession.RequiresInput(shown,false));
        Check("visible module and hint demand share one subscription",NativeSystemPresentationSession.RequiresInput(shown,true));
        before=n.Current;bool unchanged=true;for(int i=0;i<1000;++i)unchanged&=!n.Observe(retained)&&ReferenceEquals(before,n.Current);
        Check("1000 steady samples retain one notice and do not advance key",unchanged);
        Check("master off disables initial hint demand",!NativeSystemPresentationSession.InputFeedbackEnabled(true,false)&&!NativeSystemPresentationSession.RequiresInput(hidden,NativeSystemPresentationSession.InputFeedbackEnabled(true,false)));
        var demand=new NativeSystemUiSession();Check("constructor reads committed hint before pump",demand.Initialize(true));
        demand.OnApply(_=>throw new InvalidOperationException("Unnecessary startup gate wait"));demand.Reconcile(true,1).GetAwaiter().GetResult();Check("unchanged startup preference never enters presentation gate",demand.Applied.Count==0);demand.OnApply(null);
        demand.Reconcile(false,2).GetAwaiter().GetResult();Check("fresh projected master off is applied immediately",demand.Applied.SequenceEqual(new[]{false}));
        demand.Reconcile(true,1).GetAwaiter().GetResult();Check("older master revision cannot resubscribe hidden module",demand.Applied.SequenceEqual(new[]{false}));
        demand.Preference(false);demand.Reconcile(true,3).GetAwaiter().GetResult();Check("new master does not override actual disabled preference",demand.Applied.SequenceEqual(new[]{false}));
        demand.Preference(true);demand.Reconcile(true,3).GetAwaiter().GetResult();Check("new committed preference re-enables demand",demand.Applied.SequenceEqual(new[]{false,true}));
        demand.Preference(false);demand.Reconcile(true,3).GetAwaiter().GetResult();demand.Preference(true);demand.OnApply(value=>{if(value)demand.Preference(false);return Task.CompletedTask;});demand.Reconcile(true,3).GetAwaiter().GetResult();Check("preference reversal while awaiting reply is reconciled",demand.Applied.TakeLast(2).SequenceEqual(new[]{true,false}));demand.OnApply(null);
        var off=new NativeSystemUiSession();Check("master false startup with preference true is already disabled",!off.Initialize(true,false));off.Reconcile(false,0).GetAwaiter().GetResult();Check("master false startup makes no extra subscription",off.Applied.Count==0);
        var defaults=new NativeSystemUiSession();defaults.Initialize(false);defaults.Preference(true);defaults.Malformed().GetAwaiter().GetResult();Check("malformed optional master safely uses default without crashing publication",defaults.Applied.SequenceEqual(new[]{true}));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);
        File.WriteAllText(output,JsonSerializer.Serialize(new{allPass=true,checks,count=checks.Count,physicalKeyboardValidated=false,scope="Linked production NativeInputNotice, keepMode and input-demand policy with explicit synthetic states; no keypresses, real notifications, desktop activation or installed application."},new JsonSerializerOptions{WriteIndented=true}));
        return 0;
    }
}
