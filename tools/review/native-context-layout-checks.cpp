#include "../../src/composition-trial/native-context-layout.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

// A console-only test of the exact layout header used by the renderer. It does
// not link Windows UI/COM/graphics libraries or create windows, hooks or timers.
int main(int argc,char **argv){
    if(argc!=2)return 2;int checks=0;
    auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++checks;};
    using namespace NativeContextLayout;
    try{
        for(bool child:{false,true})for(bool toolbar:{false,true})for(float scale:{1.f,1.25f,1.5f,1.75f,2.f,2.25f,2.5f,3.f})for(int count:{1,8,18,38,80}){
            std::vector<Item> items;for(int i=0;i<count;++i)items.push_back({i==0?L"open":i==1?L"cut":i==2?L"copy":i==3?L"rename":i==4?L"delete":L"special-command",i>5&&i%13==0,i>5&&i%17==0,i==7});
            auto original=items;auto result=Measure(items,child,toolbar,1920/scale,1080/scale,child?ChildPreferred:Preferred);
            expect(result.width<=1920/scale+.001f&&result.height<=1080/scale+.001f,"Menu escaped available space");
            expect(result.rows.size()==items.size()&&result.quick.size()==items.size(),"A command was removed");
            for(size_t i=0;i<items.size();++i){auto r=result.rows[i];expect(r.left>=0&&r.right<=result.width+.001f&&r.top>=0&&r.bottom<=result.height+.001f,"Command bounds leave the measured menu");expect(r.right>r.left&&r.bottom>r.top,"A command lost its hit rectangle");expect(items[i].key==original[i].key,"Presentation reordered command identities");}
            if(!toolbar&&count>=5){for(int i=1;i<5;++i)expect(result.quick[i]&&result.rows[i].top==result.rows[1].top,"Contiguous quick commands are not one row");expect(result.rows[0].top<result.rows[1].top,"Quick commands moved ahead of the original first item");}
            if(toolbar)for(bool quick:result.quick)expect(!quick,"Toolbar command arrangement was changed");
        }
        for(int span:{2,3,4}){std::vector<Item> items{{L"pages",false,false,true},{L"separator",true},{L"cut"},{L"copy"}};if(span>2)items.push_back({L"rename"});if(span>3)items.push_back({L"delete"});items.push_back({L"properties"});
            auto result=Measure(items,false,false,1000,1000,300);expect(result.rows[0].top<result.rows[2].top&&result.rows[2].top<result.rows.back().top,"Special commands changed relative order");
            for(int n=2;n<2+span;++n)expect(result.quick[n]&&result.rows[n].top==result.rows[2].top,"Partial quick group was not retained");}
        {std::vector<Item> items{{L"pages",false,false,true},{L"page-before"},{L"page:0"},{L"page:1"},{L"page-after"},{L"settings"},{L"delete",false,false,false}};auto r=Measure(items,true,false,640,300,ChildPreferred);for(size_t i=1;i<items.size();++i)expect(r.rows[i].top>=r.rows[i-1].top||r.rows[i].left>r.rows[i-1].left,"Page-management order was changed");}
        std::ofstream out(argv[1]);out<<"{\"allPass\":true,\"checks\":"<<checks<<",\"windowsCreated\":false,\"graphicsInitialized\":false,\"shellOrDeviceCommandsExecuted\":false}";
        std::cout<<"Passed "<<checks<<" console layout checks\n";return 0;
    }catch(std::exception const &e){std::cerr<<checks<<" "<<e.what()<<"\n";return 1;}
}
