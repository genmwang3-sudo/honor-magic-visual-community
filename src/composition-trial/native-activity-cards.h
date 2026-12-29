#pragma once
#include <chrono>

namespace NativeActivity {
using Box=D2D1_RECT_F;
using Color=D2D1_COLOR_F;
using String=std::wstring;
inline constexpr auto Battery=L"system.battery",Recorder=L"system.recorder",Usage=L"system.screen-time",Countdown=L"system.countdown";
inline bool Handles(String const &type){return type==Battery||type==Recorder||type==Usage||type==Countdown;}
inline bool ButtonContains(Box b,float x,float y){return x>=b.left&&x<b.right&&y>=b.top&&y<b.bottom;}
inline bool Error(JsonObject const&data){return Str(data,L"state")==L"error";}
inline bool Denied(JsonObject const&data){return Error(data)&&Str(data,L"error")==L"denied";}
struct Layout {
    float w,h,pad;
    bool slim,shortRow,wide,tall,busy=false;
    bool active=false,paused=false;
    Box main{},open{},settings{},disable{},pause{};
    Layout(float width,float height,String const &type,JsonObject const &data):
        w(width),h(height),pad(w<145?7.f:h<105?9.f:14.f),slim(w<145),shortRow(h<105),wide(w>=326),tall(h>=236){
        if(type==Countdown){main={0,0,w,h};return;}
        if(type==Recorder){
            auto state=Str(data,L"state");
            busy=state==L"saving"||state==L"starting";
            paused=state==L"paused";
            active=paused||state==L"recording";
            float d=slim?std::min(32.f,(w-2*pad-4)/2):shortRow?std::min(34.f,h-8):tall?46.f:38.f;
            float cx=shortRow?w-pad-d-4:w/2,cy=shortRow?h/2:h-pad-d/2;
            main={cx-2-d,cy-d/2,cx-2,cy+d/2};open={cx+2,cy-d/2,cx+2+d,cy+d/2};
            if(active){
                // Compact cards trade the launcher for pause. Keep three
                // full-size targets when a landscape card has room for them.
                if(w>=h&&w>=2*pad+3*d+8+(shortRow?112.f:0.f)){
                    float shift=shortRow?d+4:(d+4)/2;
                    main.left-=shift;main.right-=shift;
                    pause={main.right+4,main.top,main.right+4+d,main.bottom};
                    open={pause.right+4,main.top,pause.right+4+d,main.bottom};
                }else{pause=open;open={};}
            }
            if(Denied(data))settings={pad,shortRow?h-27:main.top-33,shortRow?main.left-4:w-pad,shortRow?h-3:main.top-5};
        }
        if(type==Usage&&data){
            bool enabled=Bool(data,L"enabled");
            if(enabled)disable={w-pad-22,shortRow?3.f:pad,w-pad,shortRow?25.f:pad+22};
            if(!enabled||(!Bool(data,L"available")&&!Bool(data,L"loading")))
                main={pad,h-pad-24,std::min(w-pad,pad+90),h-pad};
        }
    }
    String Hit(String const &type,float x,float y)const{
        if(ButtonContains(settings,x,y))return L"recorder-mic-settings";
        if(ButtonContains(pause,x,y))return paused?L"recorder-resume":L"recorder-pause";
        if(ButtonContains(open,x,y))return L"recorder-open";
        if(ButtonContains(disable,x,y))return L"usage-disable";
        if(busy||!ButtonContains(main,x,y))return {};
        return type==Recorder?(active?L"recorder-stop":L"recorder-toggle"):type==Countdown?L"countdown-edit":L"usage-retry";
    }
};
inline String Duration(int minutes){
    return (minutes>=60?std::to_wstring(minutes/60)+L"小时":String{})+std::to_wstring(minutes%60)+L"分";
}
inline String Clock(int seconds){
    wchar_t s[24]{};swprintf_s(s,L"%02d:%02d:%02d",seconds/3600,seconds/60%60,seconds%60);return s;
}
inline std::optional<std::chrono::sys_days> Date(String const &v){
    using namespace std::chrono;
    if(v.size()!=10||v[4]!=L'-'||v[7]!=L'-')return {};
    int parts[3]{};
    for(int i=0;i<10;i++){
        if(i==4||i==7)continue;
        if(v[i]<L'0'||v[i]>L'9')return {};
        int k=i<4?0:i<7?1:2;parts[k]=parts[k]*10+(v[i]-L'0');
    }
    year_month_day ymd{year{parts[0]},month{unsigned(parts[1])},day{unsigned(parts[2])}};
    if(!ymd.ok()||parts[0]<1900||parts[0]>2199)return {};
    return sys_days{ymd};
}
struct Painter {
    NativePaint &p;
    Layout g;
    JsonObject data;
    Color ink,dim,accent;
    Preview70Icons *icons=nullptr;
    void Label(String const&s,Box b,float em,Color color,bool center=false,int weight=400){
        if(b.right>b.left&&b.bottom>b.top)p.Text(s,b,em,color,weight,center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    void Value(String const&s,Box b,float em,Color color,bool center=false){
        if(b.right>b.left&&b.bottom>b.top)p.CardValue(s,b,em,color,600,center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    void Pill(Box b,String const&s,Color color){
        auto wash=color;wash.a=.13f;p.Fill(b,wash,(b.bottom-b.top)/2);
        Label(s,{b.left+3,b.top,b.right-3,b.bottom},11,color,true,600);
    }
    void Power(){
        float w=g.w,h=g.h,a=g.pad;
        auto state=Str(data,L"state"),trend=Str(data,L"trend"),mode=Str(data,L"mode");
        bool ac=Bool(data,L"ac"),down=trend==L"down";
        int pct=static_cast<int>(Num(data,L"percent",-1)),eta=static_cast<int>(Num(data,L"etaMinutes",-1));
        bool valid=Bool(data,L"available")&&pct>=0&&pct<=100&&state!=L"no-battery";
        bool low=valid&&pct<=20&&(!ac||down),urgent=low&&pct<=10;
        Color tone=valid?Color(D2D1::ColorF(p.theme.dark?(urgent?0xff7474:low?0xffc354:0x52dd91):(urgent?0xd83035:low?0xb46b00:0x0f9a4e))):dim;
        String status=!valid?(state==L"no-battery"?L"无电池":L"暂无读数"):urgent?L"请连接电源":state==L"full"?L"已充满":
            ac&&!down?(trend==L"flat"?L"电量持平":eta>0?Duration(eta)+L"充满":L"充电中"):
            eta>0?L"可用 "+Duration(eta):ac?L"接电仍放电":L"正在放电";
        if(g.slim&&valid&&!low&&eta>0&&state!=L"full"&&(!ac||down||trend!=L"flat")){
            wchar_t compact[32]{};
            swprintf_s(compact,L"%d:%02d",eta/60,eta%60);
            status=(ac&&!down?String(L"充满 "):String(L"可用 "))+compact;
        }
        String value=valid?std::to_wstring(pct)+L"%":L"—";
        float right=w-a;
        auto track=ink;track.a=.10f;
        auto progress=[&](float x,float y,float r){
            p.Fill({x,y,r,y+5},track,2.5f);
            if(valid&&pct>0)p.Fill({x,y,x+(r-x)*pct/100,y+5},tone,2.5f);
        };
        if(g.shortRow){
            float split=std::min(100.f,w*.43f);
            Value(value,{a,4,split,h-4},28,tone);
            Label(low?L"低电量":L"剩余电量",{split,2,right,h*.37f},11,low?tone:dim);
            Label(status,{split,h*.37f,right,h*.72f},11,ink);
            progress(split,h*.78f,right);return;
        }
        float end=g.wide?(g.tall?w-116:w*.48f):right;
        Label(L"剩余电量",{a,a,end,a+20},13,dim,g.slim);
        float top=a+22;
        Value(value,{a,top,end,top+49},g.slim?28.f:40.f,tone,g.slim);
        if(low)Pill({a,top+51,std::min(end,a+112),top+73},urgent?L"请接电":L"低电量",tone);
        else Label(status,{a,top+49,end,top+73},g.slim?11.f:13.f,ink,g.slim);
        progress(a,top+81,end);
        if(!valid)return;
        String details[]={mode==L"balanced"?L"平衡":mode==L"performance"?L"最佳性能":mode==L"efficiency"?L"最佳能效":L"—",
            Num(data,L"healthPercent",-1)<0?L"—":std::to_wstring(int(Num(data,L"healthPercent")))+L"%",
            Num(data,L"cycles",-1)<0?L"—":std::to_wstring(int(Num(data,L"cycles")))};
        String names[]={L"电源模式",L"电池健康",L"循环次数"};
        if(g.wide&&g.tall){
            float x=w-106;p.Fill({x,39,w-27,84},track,9);
            if(pct>0)p.Fill({x+4,43,x+4+71*pct/100.f,80},tone,6);
            p.Fill({w-25,51,w-20,72},dim,2);
            for(int i=0;i<3;i++){
                float step=(w-2*a+6)/3,l=a+i*step,r=l+step-6;
                p.Fill({l,top+110,r,h-a},track,10);
                Label(names[i],{l,top+118,r,top+140},11,dim,true);
                Label(details[i],{l,top+140,r,h-a},16,ink,true,600);
            }
        }else{
            float x=g.wide?w*.52f:a,y=g.wide?a:top+98;
            int rows=std::min(3,int((h-y-a)/(g.slim?37:26)));
            for(int i=0;i<rows;i++){
                float step=(h-a-y)/rows,b=y+i*step;
                if(g.slim){Label(names[i],{x,b,right,b+16},11,dim,true);Label(details[i],{x,b+16,right,b+step},13,ink,true);}
                else {Label(names[i],{x,b,x+(right-x)*.5f,b+step},11,dim);Label(details[i],{x+(right-x)*.5f,b,right,b+step},13,ink,true);}
            }
        }
    }
    void Record(){
        float w=g.w,h=g.h,a=g.pad;
        auto state=Str(data,L"state");
        bool active=g.active,error=Error(data),busy=g.busy;
        Color red=D2D1::ColorF(p.theme.dark?0xff6369:0xde303b);
        auto label=busy?L"处理中":error?L"录音失败":g.paused?L"已暂停":active?L"录音中":state==L"saved"?L"已保存":L"录音";
        auto time=Clock(int(std::clamp(Num(data,L"elapsedMs")/1000,0.,21600.)));
        float right=g.shortRow?g.main.left-4:w-a;
        if(g.shortRow){
            Value(time,{a,2,right,h-27},20,error?red:ink);
            if(!Denied(data))Label(label,{a,h-27,right,h-3},11,error||active?red:dim);
        }else{
            Pill({a,a,std::min(w-a,a+76),a+22},label,active||error?red:accent);
            if(w>=260)Label(L"默认麦克风 · M4A",{a+86,a,w-a,a+22},11,dim,true);
            Value(time,{a,a+24,w-a,a+61},g.slim?16.f:30.f,error?red:ink,true);
            float bottom=g.main.top-5;
            if(!Denied(data)){
                if(g.tall||g.wide){
                    Label(state==L"saved"?Str(data,L"savedFile"):L"右键打开录音文件夹",{a,bottom-21,w-a,bottom},11,dim,true);
                    bottom-=22;
                }
                if(bottom-a>99){
                    Label(error?L"点击重试":active?L"停止并保存":L"点击开始",{a,bottom-20,w-a,bottom},11,dim,true);
                    bottom-=21;
                }
                float y=a+62,mid=(bottom+y)/2;
                int bars=std::clamp(int((w-2*a)/5),8,64);
                float level=g.paused?0.f:active?float(std::clamp(Num(data,L"level"),0.,1.)):.55f;
                for(int i=0;i<bars&&bottom-y>=8;i++){
                    float x=a+(i+.5f)*(w-2*a)/bars;
                    float r=1+(bottom-y-4)*.48f*level*(.25f+.75f*std::abs(std::sin(i*1.83f)));
                    auto color=active?red:ink;color.a=active?.85f:i<bars*.6f?.8f:.22f;
                    p.Fill({x-1.25f,mid-r,x+1.25f,mid+r},color,1.25f);
                }
            }
        }
        if(Denied(data))Pill(g.settings,w<225?L"麦克风设置":L"打开麦克风设置",accent);
        auto b=g.main;float d=b.bottom-b.top;
        p.Fill(b,busy?dim:red,d/2);
        auto white=D2D1::ColorF(0xffffff);
        Box icon{b.left+d*.24f,b.top+d*.24f,b.right-d*.24f,b.bottom-d*.24f};
        if(active)p.Fill(icon,white,3);else p.Icon(L"mic",icon,white);
        auto button=[&](Box box,const wchar_t *key){
            if(box.right<=box.left)return;
            auto wash=ink;wash.a=.08f;p.Fill(box,wash,d/2);
            p.Icon(key,{box.left+d*.24f,box.top+d*.24f,box.right-d*.24f,box.bottom-d*.24f},ink);
        };
        button(g.pause,g.paused?L"play":L"pause");
        button(g.open,L"external-link");
    }
    void Screen(){
        float w=g.w,h=g.h,a=g.pad;
        bool enabled=Bool(data,L"enabled");
        float y=g.shortRow?3:a;
        auto total=int(std::clamp(Num(data,L"totalMinutes"),0.,1440.));
        bool available=Bool(data,L"available")&&enabled;
        bool loading=!data||Bool(data,L"loading");
        Label(g.slim?L"用时":L"今日用机时长",{a,y,w-a-(enabled?24:0),y+21},11,dim);
        if(enabled){
            auto b=g.disable;
            p.Icon(L"power",{b.left+4,b.top+4,b.right-4,b.bottom-4},dim);
        }
        if(!available){
            if(!g.shortRow)Label(loading?L"正在读取…":!enabled?L"统计未开启":L"统计不可用",{a,y+27,w-a,h-a-29},13,ink,true);
            if(g.main.right>0)Pill(g.main,enabled?L"重试":L"开启统计",accent);
            return;
        }
        bool side=g.wide&&!g.tall&&!g.shortRow;
        float right=side?w*.60f:w-a;
        Value(Duration(total),{a,y+22,g.shortRow?w*.56f:right,y+(g.shortRow?51:55)},g.slim?15.f:22.f,ink);
        if(total==0){
            if(!g.shortRow)Label(L"暂无记录",{a,y+58,w-a,h-a},13,dim,true);
            return;
        }
        auto series=data.GetNamedArray(L"hours",JsonArray{}),cats=data.GetNamedArray(L"cats",JsonArray{});
        auto number=[](JsonArray const &arr,unsigned i){
            if(i>=arr.Size())return 0.f;
            auto v=arr.GetAt(i);return v.ValueType()==JsonValueType::Number?float(std::clamp(v.GetNumber(),0.,1440.)):0.f;
        };
        unsigned palette[]={0x2f7cf6,0x8b5cf6,0xf59e0b,0x9aa3b2,0x5b9bff,0xa78bfa,0xfbbf24,0x8e99ad};
        auto color=[&](int i){return D2D1::ColorF(palette[i+(p.theme.dark?4:0)]);};
        float l=g.shortRow?w*.58f:a,t=g.shortRow?27:y+60;
        bool grid=g.tall&&w>=260;
        float b=g.shortRow?h-7:side?h-a-18:grid?h-a-126:g.tall?h-a-98:h-a-30;
        float r=side||grid?right-20:right;
        auto faint=dim;faint.a=.17f;
        for(int i=0;i<=3;i++){
            float line=b-(b-t)*i/3;
            p.Line(l,line,r,line,faint,1);
            if((side||grid)&&i)Label(std::to_wstring(i*20),{r+2,line-8,right,line+8},11,dim);
        }
        int span=g.shortRow||w<260?4:1;
        float step=(r-l)*span/24;
        for(int hour=0;hour<24;hour+=span){
            float bottom=b;
            for(int i=0;i<4;i++){
                float sum=0;
                for(int j=hour;j<hour+span&&j<int(series.Size());j++){
                    auto part=series.GetAt(j);
                    if(part.ValueType()==JsonValueType::Array)sum+=number(part.GetArray(),i);
                }
                float top=std::max(t,bottom-(b-t)*sum/(60*span));
                float x=l+step*(hour/span);
                if(top<bottom)p.Fill({x+step*.15f,top,x+step*.85f,bottom},color(i),1);
                bottom=top;
            }
        }
        if(g.shortRow)return;
        if(side||grid)for(int i=0;i<4;i++){
            float dx=(r-l)/4;Label(std::to_wstring(i*6)+L":00",{l+i*dx,b,l+(i+1)*dx,b+18},11,dim);
        }
        if(!side){
            String names[]={L"视频",L"资讯",L"办公",L"其他"};
            int cols=g.slim?1:grid||w>=245?4:g.tall?1:3;
            int count=g.tall?4:cols;
            if(g.slim&&!g.tall)count=1;
            float dx=(right-a)/cols;
            for(int i=0;i<count;i++){
                float x=a+(i%cols)*dx,yy=b+(grid?19:4)+(i/cols)*22;
                p.Fill({x,yy+7,x+6,yy+13},color(i),3);
                Label(names[i]+(cols==1?L" "+std::to_wstring(int(number(cats,i)))+L"分":L""),{x+9,yy,x+dx,yy+20},11,ink);
                if(grid)Label(Duration(int(number(cats,i))),{x,yy+20,x+dx,yy+38},11,dim);
            }
        }
        if(!side&&!grid)return;
        auto apps=data.GetNamedArray(L"apps",JsonArray{});
        for(int i=0;i<4&&i<int(apps.Size());i++){
            auto item=apps.GetAt(i);if(item.ValueType()!=JsonValueType::Object)continue;
            auto app=item.GetObject();float dx=(w-2*a)/2;
            float x=side?right+9:a+(i%2)*dx,yy=side?a+i*(h-2*a)/4:b+60+i/2*33;
            float edge=side?w-a-(i==0?24:0):x+dx-5;
            Box image{x,yy+6,x+18,yy+24};
            bool drawn=false;
            if(icons){
                auto key=Str(app,L"name"),png=Str(app,L"icon");
                if(!png.empty()){
                    if(!icons->values.contains(key))icons->Load(p.graphics,key,png,false,64);
                    drawn=icons->Draw(p.c,key,image,nullptr,true);
                }
            }
            if(!drawn)p.Icon(L"app-window",image,dim);
            Label(Str(app,L"name"),{x+22,yy,edge,yy+16},11,ink,false,600);
            Label(Duration(int(Num(app,L"minutes"))),{x+22,yy+16,edge,yy+32},11,dim);
        }
    }
    void Days(){
        auto name=Str(data,L"label"),target=Str(data,L"target");
        auto today=Date(NativeTodoToday()),date=Date(target);
        float w=g.w,h=g.h,a=g.pad;
        if(name.empty()||!today||!date){
            Label(L"倒数日",{a,4,w-a,h*.46f},13,dim,true);
            Label(L"点击设置",{a,h*.46f,w-a,h-4},16,accent,true,600);return;
        }
        int delta=int((*date-*today).count()),n=std::abs(delta);
        String count=n?std::to_wstring(n):L"今天",suffix=delta>0?L"天后":delta<0?L"天前":L"就是今天";
        String week=L"星期"+String(1,L"日一二三四五六"[std::chrono::weekday{*date}.c_encoding()]);
        String rest=(delta<0?L"已过 ":L"还有 ")+(n>=7?std::to_wstring(n/7)+L"周":String{})+std::to_wstring(n%7)+L"天";
        if(g.shortRow){
            Label(name,{a,3,w*.53f,h/2},13,ink,false,600);
            Label(target,{a,h/2,w*.53f,h-3},11,dim);
            Value(count+(n?suffix:L""),{w*.54f,3,w-a,h-3},24,accent,true);return;
        }
        bool side=g.wide;
        float x=side?w*.46f:a;
        Label(name,{x,a,w-a,a+29},16,ink,true,600);
        float mid=side?w*.23f:w/2,half=mid-a,y=side?h*.48f:h*.43f;
        Value(count,{mid-half,y-34,mid+half,y+31},g.slim?30.f:side?54.f:46.f,accent,true);
        Label(suffix,{mid-half,y+31,mid+half,y+54},13,dim,true);
        float top=side?a+41:g.tall?h-a-76:h-a-21;
        Value(g.slim?target.substr(5):target,{x,top,w-a,top+21},13,ink,true);
        if(side||g.tall){
            Label(week,{x,top+24,w-a,top+46},13,dim,true);
            Label(n?rest:L"就是今天",{x,top+47,w-a,top+70},11,dim,true);
            if(side&&g.tall)Label(L"按本地日历日计算",{x,h-a-24,w-a,h-a},11,dim,true);
        }
    }
};
// The host owns the surface, clip, DPI transform and data lifetime.
inline void Paint(NativePaint &p,String const &type,JsonObject const &source,float w,float h,bool preview,Preview70Icons *icons=nullptr,bool covered=false){
    auto data=source;
    if(preview){
        if(type==Battery)data=JsonObject::Parse(LR"({"available":true,"percent":78,"etaMinutes":265,"mode":"balanced","healthPercent":96,"cycles":42})");
        if(type==Countdown)data=JsonObject::Parse(LR"({"label":"冬季旅行","target":"2027-09-12"})");
        if(type==Recorder)data=JsonObject::Parse(LR"({"state":"idle"})");
        if(type==Usage){
            data=JsonObject::Parse(LR"({"available":true,"enabled":true,"totalMinutes":360,"cats":[144,108,72,36],"apps":[{"name":"视频","minutes":144},{"name":"阅读","minutes":108},{"name":"办公","minutes":72},{"name":"其他","minutes":36}]})");
            JsonArray hours;auto hour=JsonArray::Parse(L"[12,9,6,3]");JsonArray empty;
            for(int i=0;i<24;i++)hours.Append(i>=7&&i<19?hour:empty);
            data.Insert(L"hours",hours);
        }
    }
    Painter card{p,Layout(w,h,type,data),data,p.theme.Ink(),p.theme.MaterialMuted(),p.theme.Accent()};
    if(covered&&type==Countdown){
        card.ink=card.dim=D2D1::ColorF(p.theme.dark?0xffffff:0x10131b);
        card.accent=D2D1::ColorF(p.theme.dark?0xbdeaff:0x003461);
    }
    card.icons=icons;
    if(type==Battery)card.Power();
    else if(type==Recorder)card.Record();
    else if(type==Usage)card.Screen();
    else card.Days();
}
}
