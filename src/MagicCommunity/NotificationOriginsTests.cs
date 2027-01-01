using System.Text.Json;
using System.IO;
namespace MagicCommunity;

internal static class NotificationOriginsTests
{
    internal static void Run(Action<bool,string> expect)
    {
        int calls = 0;
        var resolver = new NotificationOrigins(k => {
            calls++;
            if (k.Id == 6) throw new IOException();
            return k.Id == 5 ? null : new("关联应用 · 示例", @"C:\Apps\Demo.exe");
        });
        JsonElement Make(string name="",string access="allowed",string id="notification:17:111", string stamp="111") =>
            JsonSerializer.SerializeToElement(new { available=true,access,notifications=new[]{
                new {id,createdFileTime=stamp,appId="",appName=name,text=new[]{"正文"}}}});
        JsonElement Apply(JsonElement provider) => resolver.Enrich(provider, default).GetAwaiter().GetResult().GetProperty("notifications")[0];
        string Label(JsonElement x) => x.GetProperty("appName").GetString()!;
        expect(Label(Apply(Make("Windows应用")))=="Windows应用" && calls==0,"retain OS metadata");
        Apply(Make(access:"denied")); Apply(Make(stamp:"222")); Apply(Make(id:"not-a-notification"));
        expect(calls==0,"no lookup for denied or mismatched identities");
        var original=Make("来源信息不可用");
        var row=Apply(original);
        expect(Label(row)=="关联应用 · 示例" && row.GetProperty("originIconPath").GetString()==@"C:\Apps\Demo.exe","related app icon");
        expect(row.GetProperty("id").GetString()=="notification:17:111" && row.GetProperty("appId").GetString()=="" &&
            row.GetProperty("text")[0].GetString()=="正文" && Label(original.GetProperty("notifications")[0])=="来源信息不可用","original identity and body unchanged");
        Apply(original);expect(calls==1,"cache hit");
        Apply(Make(stamp:"222",id:"notification:17:222"));expect(calls==2,"reused ID not confused with prior notification");
        foreach(var n in new[]{5,6}) {
            var unresolved=Make("来源信息不可用",id:$"notification:{n}:111");
            expect(Label(Apply(unresolved))=="来源信息不可用","unresolved or lookup failure preserved");
            Apply(unresolved);
        }
        expect(calls==4,"cache negative results");
        expect(NotificationOrigins.LocalHandler("\"C:\\Demo App\\app.exe\" \"%1\"")==@"C:\Demo App\app.exe","direct executable");
        expect(NotificationOrigins.LocalHandler("\"D:\\douyin\\douyin.exe\" \"--\" \"%1\"")==@"D:\douyin\douyin.exe","end-of-options quoted separator");
        expect(NotificationOrigins.LocalHandler("\"D:\\douyin\\douyin.exe\" -- \"%1\"")==@"D:\douyin\douyin.exe","end-of-options separator");
        expect(NotificationOrigins.ResolveSchemeAlias("sslocal")=="douyin-pc","sslocal alias");
        foreach(var cmd in new[]{@"\\server\app.exe %1",@"C:\Windows\explorer.exe %1",@"C:\App.exe --exec %1",
            @"C:\x\..\App.exe %1",@"C:\Apps\app.bat %1",@"C:\App.exe %1 more", "relative.exe %1"})
            expect(NotificationOrigins.LocalHandler(cmd)==null,"reject ambiguous handler");
    }
}
