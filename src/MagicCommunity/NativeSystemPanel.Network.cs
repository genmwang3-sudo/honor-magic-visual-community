using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
namespace MagicCommunity;

internal sealed partial class NativeSystemPanel
{
    private sealed record NetworkTarget(JsonElement Adapter, JsonElement Network)
    {
        internal string AdapterId => Text(Adapter,"id");
        internal string Hex => Text(Network,"ssidHex");
        internal string Profile => Text(Network,"profile");
        internal long Authentication => (long)Number(Network,"authentication");
        internal long Cipher => (long)Number(Network,"cipher");
        internal bool Connected => Flag(Network,"connected");
        internal string Identity => AdapterId+":"+Hex+":"+Authentication+":"+Cipher+":"+Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Profile)));
        internal string Security => Authentication switch {1 when !Flag(Network,"secured")=>"开放网络",7=>"WPA2",9=>"WPA3",10=>"增强开放网络",_=>"Windows 网络认证"};
    }
    private void Network(JsonElement wifi)
    {
        if(!Flag(wifi,"networkDetailsRequested"))Add("network-details-status",Flag(wifi,"networkDetailsFailed")?"网络列表暂不可用，请刷新":"正在读取网络…");
        var adapters=Array(wifi,"interfaces");
        foreach(var limited in adapters.Where(i=>Number(i,"state")==1&&Text(i,"portalHint").Length>0).Take(1))Add("network-auth",Text(limited,"portalHint"),"点击打开默认浏览器完成网络认证",Local("wifi-auth"));
        foreach(var item in adapters.Take(16)){
            string adapter=Text(item,"id");bool known=item.TryGetProperty("radioOn",out var radio)&&radio.ValueKind is JsonValueKind.True or JsonValueKind.False;
            Add("radio:"+adapter,known?"Wi-Fi":"Wi-Fi（状态未知）",command:known?Backend("wifi-action",new{action="radio",interfaceId=adapter},"value",true):null,control:"toggle",active:Flag(item,"radioOn"));
            Add("scan:"+adapter,"刷新网络",command:Backend("wifi-action",new{action="scan",interfaceId=adapter}));
        }
        // One SSID disclosure, with a chosen configuration above one action trio.
        // Keep different adapters, security modes and saved profiles selectable;
        // their long labels never become the text of a narrow action button.
        var all=adapters.SelectMany(a=>Array(a,"networks").Select(n=>new NetworkTarget(a,n)))
            .Where(n=>n.Hex.Length>0).GroupBy(n=>n.Identity,StringComparer.Ordinal)
            .Select(g=>g.OrderByDescending(n=>n.Connected).ThenByDescending(n=>Number(n.Network,"signal")).First()).ToArray();
        foreach(var group in all.GroupBy(n=>n.Hex,StringComparer.Ordinal).OrderByDescending(g=>g.Any(n=>n.Connected)).ThenByDescending(g=>g.Max(n=>Number(n.Network,"signal")))){
            var variants=group.OrderByDescending(n=>n.Connected).ThenByDescending(n=>n.Authentication==9?3:n.Authentication==7?2:Flag(n.Network,"secured")?1:0).ThenByDescending(n=>n.Profile.Length>0).ThenByDescending(n=>Number(n.Network,"signal")).ToArray();
            // Reserve a complete configuration and the settings footer.
            if(Rows.Count+5>=192)break;
            string name;try{name=Encoding.UTF8.GetString(Convert.FromHexString(group.Key));}catch(FormatException){name=group.Key;}
            string groupId="wifi-group:"+group.Key;
            Add(groupId,name,control:"button");var header=Rows.Last()!.AsObject();header["networkGroup"]=groupId;header["connected"]=variants.Any(n=>n.Connected);
            header["networkPreferred"]=variants[0].Identity;
            foreach(var target in variants){
                if(Rows.Count+5>=192)break;
                string id=target.Identity,profile=target.Profile;bool connected=target.Connected;
                void Mark(bool choice=false){var row=Rows.Last()!.AsObject();row["networkGroup"]=groupId;row["networkTarget"]=id;if(choice)row["networkChoice"]=true;}
                if(variants.Length>1){
                    string label=target.Security+" · "+(profile.Length==0?"新连接":profile.StartsWith("Magic-",StringComparison.Ordinal)?"已保存配置":profile);
                    if(adapters.Length>1)label+=" · "+Text(target.Adapter,"name");
                    Add("wifi-target:"+id,label,control:"button",active:connected);Mark(true);
                }
                Add("network:"+id,"连接",connected?"已连接":target.Security,connected?null:Local("wifi-connect",new{interfaceId=target.AdapterId,profile,ssidHex=target.Hex,secured=Flag(target.Network,"secured"),authentication=target.Authentication,cipher=target.Cipher,name}));Mark();
                Add("disconnect-network:"+id,"断开",command:connected?Backend("wifi-action",new{action="disconnect",interfaceId=target.AdapterId,ssidHex=target.Hex}):null);Mark();
                Add("forget-network:"+id,"不保存",command:profile.Length>0?Backend("wifi-action",new{action="forget-profile",interfaceId=target.AdapterId,profile}):null);Mark();
            }
        }
    }
    internal static bool WifiForgetConfirmed(JsonElement result)=>Flag(result,"confirmed");
    internal static bool WifiPasswordRequired(long authentication,long cipher)=>cipher==4&&authentication is 7 or 9;
    internal static bool WifiDirectSupported(long authentication,long cipher)=>cipher==0&&authentication==1||cipher==4&&authentication is 7 or 9 or 10;
    internal static NativeSystemPanel WifiPassword(JsonElement args){
        long authentication=(long)Number(args,"authentication"),cipher=(long)Number(args,"cipher");
        if(!WifiPasswordRequired(authentication,cipher))throw new System.IO.InvalidDataException("此网络不使用个人网络密码。");
        var panel=new NativeSystemPanel();panel.Data["title"]="连接 Wi-Fi";panel.Data["nativeNetworkPassword"]=true;
        panel.Add("network-name",Text(args,"name"),control:"label");panel.Add("password","网络密码",control:"password");
        panel.Add("connect-network","连接",command:new Command("wifi-action",new JsonObject{["action"]="connect-network",["interfaceId"]=Text(args,"interfaceId"),["ssidHex"]=Text(args,"ssidHex"),["authentication"]=authentication,["cipher"]=cipher},ValueField:"password"));return panel;
    }
}
