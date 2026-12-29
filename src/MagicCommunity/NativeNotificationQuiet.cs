using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
namespace MagicCommunity;
// Local banner policy; the user's Windows plan is independent of banner routing.
internal sealed record NativeNotificationQuiet(bool Quiet=false,bool Game=false,bool Schedule=false,int Start=1320,int End=480,int Days=127)
{
    internal bool InWindow(DateTime local)
    {
        if(!Schedule)return false;
        int minute=local.Hour*60+local.Minute,day=((int)local.DayOfWeek+6)%7;
        bool Has(int d)=>(Days&(1<<((d+7)%7)))!=0;
        return Start<End?Has(day)&&minute>=Start&&minute<End:minute>=Start?Has(day):minute<End&&Has(day-1);
    }
    internal DateTime? NextBoundary(DateTime local)
    {
        if(!Schedule)return null;DateTime? next=null;
        for(int d=-1;d<=8;d++){
            var date=local.Date.AddDays(d);if((Days&(1<<(((int)date.DayOfWeek+6)%7)))==0)continue;
            foreach(var at in new[]{date.AddMinutes(Start),date.AddDays(End<Start?1:0).AddMinutes(End)})if(at>local&&(next is null||at<next))next=at;
        }return next;
    }
    internal static bool Muted(bool manual,bool system,bool scheduled,bool game)=>manual||system||scheduled||game;
    internal NativeNotificationQuiet Time(bool end,int total){total=(total%1440+1440)%1440;if(total==(end?Start:End))total=(total+(end?5:1435))%1440;return end?this with{End=total}:this with{Start=total};}
    internal NativeNotificationQuiet ToggleDay(int day){if(day is <0 or >6)throw new InvalidDataException("Quiet day outside 0..6.");int days=Days^(1<<day);return days==0?this:this with{Days=days};}
    internal static NativeNotificationQuiet Change(NativeNotificationQuiet current,string action,JsonElement args,JsonElement result)
    {
        bool End()=>args.GetProperty("end").GetBoolean();
        return action switch{
            "notification-quiet"=>current with{Quiet=args.GetProperty("enabled").GetBoolean()},
            "notification-quiet-game"=>current with{Game=args.GetProperty("enabled").GetBoolean()},
            "notification-quiet-schedule"=>current with{Schedule=args.GetProperty("enabled").GetBoolean()},
            "notification-quiet-day"=>current.ToggleDay(args.GetProperty("day").GetInt32()),
            "notification-quiet-step"=>Step(),"notification-quiet-time"=>Field(),
            _=>throw new InvalidDataException("Unknown quiet command.")};
        NativeNotificationQuiet Step(){int delta=args.GetProperty("delta").GetInt32();if(delta is not (-60 or -5 or 5 or 60))throw new InvalidDataException("Invalid quiet step.");return current.Time(End(),(End()?current.End:current.Start)+delta);}
        NativeNotificationQuiet Field(){bool hour=args.GetProperty("hour").GetBoolean();double raw=result.GetProperty("value").GetDouble();if(!double.IsFinite(raw)||Math.Truncate(raw)!=raw)throw new InvalidDataException("Quiet field must be an integral finite number.");int value=(int)Math.Clamp(raw,0,hour?23:59);int original=End()?current.End:current.Start;return current.Time(End(),hour?value*60+original%60:original/60*60+value);}
    }
}
internal sealed record NativeQuietControl(string Id,string Label,string Control,string Action,JsonObject Args,bool Active=false,double Value=0,string Detail="");
internal static class NativeNotificationControls
{
    internal static IReadOnlyList<NativeQuietControl> Rows(NativeNotificationQuiet p,bool expanded,bool system,bool schedule,bool game)
    {
        var rows=new List<NativeQuietControl>();
        void Add(string id,string label,string control,string action,object args,bool active=false,double value=0,string detail="")=>rows.Add(new(id,label,control,action,JsonSerializer.SerializeToNode(args)!.AsObject(),active,value,detail));
        string why=system?"Windows 系统免打扰时段仍受保护":game?"游戏或全屏应用时自动免打扰":schedule?"社区定时免打扰时段内":p.Quiet?"社区手动免打扰已开启":"仅控制社区版横幅，通知仍保留在列表";
        Add("focus","免打扰","notification-quiet","notification-quiet",new{enabled=!p.Quiet},NativeNotificationQuiet.Muted(p.Quiet,system,schedule,game),detail:why);
        Add("quiet-settings",expanded?"收起免打扰时段":"展开免打扰时段","notification-disclosure","notification-quiet-drawer",new{expanded=!expanded},expanded);
        Add("quiet-game","游戏时自动免打扰","toggle","notification-quiet-game",new{enabled=!p.Game},p.Game,p.Game?1:0);
        Add("quiet-schedule","定时免打扰","toggle","notification-quiet-schedule",new{enabled=!p.Schedule},p.Schedule,p.Schedule?1:0);
        if(p.Schedule){foreach(bool end in new[]{false,true}){
            string prefix=end?"quiet-end":"quiet-start",label=end?"结束":"开始";int total=end?p.End:p.Start;
            foreach(bool hour in new[]{true,false}){
                string part=hour?"hour":"minute",unit=hour?"小时":"分钟";int delta=hour?60:5;
                Add(prefix+":"+part+"-dec",label+unit+"，减少"+(hour?"1小时":"5分钟"),"notification-step","notification-quiet-step",new{end,delta=-delta});
                Add(prefix+":"+part,label+unit,"text","notification-quiet-time",new{end,hour},value:hour?total/60:total%60);
                Add(prefix+":"+part+"-inc",label+unit+"，增加"+(hour?"1小时":"5分钟"),"notification-step","notification-quiet-step",new{end,delta});
            }}for(int d=0;d<7;d++)Add("quiet-day:"+d,"星期"+"一二三四五六日"[d],"toggle","notification-quiet-day",new{day=d},(p.Days&(1<<d))!=0,value:d);
        }return rows;
    }
}
