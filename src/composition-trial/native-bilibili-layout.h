#pragma once
#include "native-card-type.h"
#include "native-card-layout.h"
#include <array>
#include <string>
// Measured, bounded content plan. There is no retained HWND/COM object here.
struct NativeBiliHeaderLayout{D2D1_RECT_F brand{},badge{},account{};std::array<D2D1_RECT_F,2> tabs;};
enum class NativeBiliTargetKind{None,Row,Tab,Detail,Refresh,Account,Retry,QrRefresh,QrCancel,Profile,SwitchAccount,Logout,Previous,Next,OpenAll};
struct NativeBiliTarget{NativeBiliTargetKind kind=NativeBiliTargetKind::None;int index=-1;};
struct NativeBiliLayout {
    NativeCardLayout::Bands bands;NativeBiliHeaderLayout heading;
    D2D1_RECT_F logo{},detailButton{},refreshButton{},accountButton{},footerStatus{},footerAction{},previous{},next{},page{};
    D2D1_RECT_F qrImage{},qrTitle{},qrMessage{},qrRefresh{},qrCancel{},accountAvatar{},accountName{},accountStatus{},retryMessage{},retryButton{};
    std::array<D2D1_RECT_F,3> accountActions{};
    float width=0,height=0,rowStep=28;int columns=1,visibleRows=0;bool stackedText=false;
    static constexpr NativeCardLayout::Minimum Minimum{280,160};
    // Detail cells span 2 to 4 items. Avoid text measurement just to arm the timer.
    template<class MeasurePages> static bool NeedsRotation(int count,MeasurePages pages){
        if(count<=2)return false;
        return count>4||pages()>1;
    }
    int DetailCapacity(bool following)const{
        if(NativeCardLayout::Height(bands.body)<180)return 2;
        return following?2*columns:3;
    }
    int DetailPages(bool following,int count)const{
        int per=DetailCapacity(following);
        return std::max(1,(count+per-1)/per);
    }
    int Capacity()const{return visibleRows*columns;}
    D2D1_RECT_F Cell(int index,bool following,bool detail)const{
        if(!detail)return NativeCardLayout::Cell(bands.body,index,following?columns:1,rowStep);
        int across=following?columns:1;
        int down=DetailCapacity(following)/across;float step=std::max(0.f,(NativeCardLayout::Height(bands.body)-(down-1)*6)/down);
        float cw=std::max(0.f,(NativeCardLayout::Width(bands.body)-(across-1)*8)/across);
        float x=bands.body.left+(index%across)*(cw+8),y=bands.body.top+(index/across)*(step+6);
        return NativeCardLayout::Clamp({x,y,x+cw,y+step},bands.body);
    }
};
template<class Measure> inline NativeBiliLayout NativeBiliMakeLayout(float width,float height,bool following,Measure const&measure,std::wstring const&badge=L"",std::wstring const&account=L"",std::array<std::wstring,2> const&tabs={L"动态",L"关注"}){
    using namespace NativeCardLayout;NativeBiliLayout r;r.width=std::max(0.f,width);r.height=std::max(0.f,height);
    float w=r.width,h=r.height;auto outer=Inset({0,0,w,h},Gutter,8);float right=outer.right;
    auto action=[&](int i){return Clamp({right-24-i*28,8,right-i*28,32},outer);};
    r.accountButton=action(0);r.refreshButton=action(1);r.detailButton=action(2);
    r.logo=Clamp({outer.left,10,outer.left+20,30},outer);
    if(r.logo.right+6>r.detailButton.left)r.logo.right=r.logo.left;
    float start=r.logo.right+6,end=std::max(start,r.detailButton.left-6);
    float tw[2]{std::max(36.f,measure(tabs[0],NativeCardType::Caption,500).width+12),std::max(36.f,measure(tabs[1],NativeCardType::Caption,500).width+12)};
    bool second=tw[0]+tw[1]+4>end-start;
    r.bands=Divide(w,h,second?56.f:28.f,20.f);
    if(second){
        r.heading.brand=Clamp({start,8,end,32},r.bands.header);
        start=outer.left;end=outer.right;
    }else{
        float brand=measure(L"bilibili",NativeCardType::Title,600).width+2;
        bool wordmark=start+brand+6+tw[0]+tw[1]+4+(badge.empty()?0.f:measure(badge,NativeCardType::Caption,500).width+8)<=end;
        r.heading.brand=Clamp({start,8,wordmark?start+brand:start,32},r.bands.header);
        if(wordmark)start+=brand+6;
    }
    float available=std::max(0.f,end-start),tabWidth=std::max(0.f,(available-4)/2),top=second?36.f:8.f;
    for(int i=0;i<2;i++){float used=std::min(tw[i],tabWidth);r.heading.tabs[i]=Clamp({start,top,start+used,top+24},r.bands.header);start+=used+4;}
    float room=std::max(0.f,end-start),count=badge.empty()?0.f:std::min(room,measure(badge,NativeCardType::Caption,500).width+2);
    r.heading.badge=Clamp({start,top,start+count,top+24},r.bands.header);
    float at=std::min(end,start+count+(count?6.f:0.f));r.heading.account=Clamp({at,top,end,top+24},r.bands.header);
    (void)account; // The remaining account lane is ellipsized, never overlaps actions.
    auto line=measure(L"Mg国",NativeCardType::Body,400).line;
    r.stackedText=!following&&(Width(r.bands.body)<std::max(280.f,line*16)||!Meets(NativeBiliLayout::Minimum,w,h));
    r.rowStep=std::max(Row,std::ceil(line)*(r.stackedText?2.f:1.f)+8);
    r.columns=following?Columns(r.bands.body,std::max(148.f,line*8.5f)):1;r.visibleRows=VisibleRows(r.bands.body,r.rowStep);
    auto foot=r.bands.footer;float center=(foot.left+foot.right)/2;
    r.footerStatus=Clamp({foot.left,foot.top,center-4,foot.bottom},foot);r.footerAction=Clamp({center+4,foot.top,foot.right,foot.bottom},foot);
    r.previous=Clamp({center-65,foot.top,center-41,foot.bottom},foot);r.page=Clamp({center-37,foot.top,center+37,foot.bottom},foot);r.next=Clamp({center+41,foot.top,center+65,foot.bottom},foot);
    auto body=r.bands.body;float side=std::max(0.f,std::min({104.f,Height(body),Width(body)*.40f}));
    r.qrImage=Clamp({body.left,body.top,body.left+side,body.top+side},body);float tx=std::min(body.right,r.qrImage.right+12);
    auto text=D2D1::RectF(tx,body.top,body.right,body.bottom);float buttons=std::min(28.f,Height(text));
    r.qrTitle=Clamp({tx,text.top,text.right,text.top+24},text);r.qrMessage=Clamp({tx,r.qrTitle.bottom+4,text.right,text.bottom-buttons-4},text);
    float split=tx+Width(text)*.64f;r.qrRefresh=Clamp({tx,text.bottom-buttons,split-3,text.bottom},text);r.qrCancel=Clamp({split+3,text.bottom-buttons,text.right,text.bottom},text);
    r.accountAvatar=Clamp({body.left+8,body.top+6,body.left+46,body.top+44},body);
    r.accountName=Clamp({body.left+58,body.top+2,body.right-6,body.top+26},body);r.accountStatus=Clamp({body.left+58,body.top+26,body.right-6,body.top+46},body);
    for(int i=0;i<3;i++){float cell=std::max(0.f,(Width(body)-16)/3),x=body.left+i*(cell+8);r.accountActions[i]=Clamp({x,std::max(body.top+50,body.bottom-34),x+cell,body.bottom},body);}
    r.retryButton=Clamp({std::max(body.left,(w-156)/2),body.bottom-34,std::min(body.right,(w+156)/2),body.bottom},body);
    r.retryMessage=Clamp({body.left,body.top,body.right,r.retryButton.top-6},body);return r;
}
inline NativeBiliTarget NativeBiliTargetAt(NativeBiliLayout const &r,float x,float y,bool following,bool detail,bool account,bool qr,bool logged,bool ready,int count,int start){
    auto in=[&](auto box){return NativeCardLayout::Present(box)&&x>=box.left&&x<box.right&&y>=box.top&&y<box.bottom;};
    if(x<0||y<0||x>r.width||y>r.height)return {};
    if(in(r.accountButton))return {NativeBiliTargetKind::Account};
    if(in(r.refreshButton))return {NativeBiliTargetKind::Refresh};
    if(in(r.detailButton))return {NativeBiliTargetKind::Detail};
    for(int i=0;i<2;i++)if(in(r.heading.tabs[i]))return {NativeBiliTargetKind::Tab,i};
    if(qr){if(in(r.qrRefresh))return {NativeBiliTargetKind::QrRefresh};if(in(r.qrCancel))return {NativeBiliTargetKind::QrCancel};return {};}
    if(!ready||!logged)return in(r.retryButton)?NativeBiliTarget{NativeBiliTargetKind::Retry}:NativeBiliTarget{};
    if(account){for(int i=0;i<3;i++)if(in(r.accountActions[i]))return {i==0?NativeBiliTargetKind::Profile:i==1?NativeBiliTargetKind::SwitchAccount:NativeBiliTargetKind::Logout};return {};}
    if(detail){if(in(r.previous))return {NativeBiliTargetKind::Previous};if(in(r.next))return {NativeBiliTargetKind::Next};}
    else if(in(r.footerAction))return {NativeBiliTargetKind::OpenAll};
    int capacity=detail?r.DetailCapacity(following):r.Capacity();for(int i=0;i<capacity&&start+i<count;i++)if(in(r.Cell(i,following,detail)))return {NativeBiliTargetKind::Row,start+i};
    return {};
}
