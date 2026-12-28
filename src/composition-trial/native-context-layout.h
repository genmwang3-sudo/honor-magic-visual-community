#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Presentation-only layout. No Windows, Shell, COM, command dispatch or IO.
// Input order is also the visual/keyboard/accessibility order.
namespace NativeContextLayout {
inline constexpr float Padding=12,Row=42,ChildRow=40,Separator=13,Header=28,Quick=60,Gap=4;
inline constexpr float RootRadius=18,ChildRadius=16,ItemRadius=12,Preferred=196,ChildPreferred=196;
struct Item{std::wstring key;bool separator=false,header=false,submenu=false,folderStyle=false;};
struct Rect{float left,top,right,bottom;};
struct Block{size_t first,count;float height;bool quick;};
struct Result{float width,height,columnWidth;int columns;std::vector<Rect> rows;std::vector<bool> quick;};
inline bool QuickKey(std::wstring const &key){return key==L"cut"||key==L"copy"||key==L"rename"||key==L"delete";}
inline std::vector<Block> Blocks(std::vector<Item> const &items,bool child,bool toolbar){
    std::vector<Block> blocks;
    for(size_t i=0;i<items.size();){auto const &row=items[i];size_t end=i;
        if(row.folderStyle){
            while(end<items.size()&&items[end].folderStyle)++end;
            blocks.push_back({i,end-i,54.f,true});i=end;continue;
        }
        if(!toolbar&&!row.submenu&&!row.separator&&!row.header&&QuickKey(row.key))
            while(end<items.size()&&end-i<4&&!items[end].submenu&&!items[end].separator&&!items[end].header&&QuickKey(items[end].key))++end;
        if(end-i>=2){blocks.push_back({i,end-i,Quick,true});i=end;}
        else{blocks.push_back({i,1,row.separator?Separator:row.header?Header:child?ChildRow:Row,false});++i;}
    }return blocks;
}
inline Result Arrange(std::vector<Item> const &items,bool child,bool toolbar,float width,float height,float columnWidth,bool wrap=true){
    Result result{width,height,columnWidth,1,std::vector<Rect>(items.size()),std::vector<bool>(items.size(),false)};
    float x=0,y=Padding,view=std::max(1.f,height-Padding*2);auto blocks=Blocks(items,child,toolbar);
    for(auto const &block:blocks){float visible=block.height-(items[block.first].separator?0:Gap);if(wrap&&y>Padding&&y-Padding+visible>view+.1f){x+=columnWidth;y=Padding;++result.columns;}
        float cell=(columnWidth-Padding*2+(items[block.first].folderStyle?Gap:0.f))/static_cast<float>(block.count);
        for(size_t n=0;n<block.count;++n){size_t i=block.first+n;float left=x+Padding+(block.quick?n*cell:0),right=block.quick?left+cell-Gap:x+columnWidth-Padding;
            result.rows[i]={left,y,right,y+block.height-(items[i].separator?0:Gap)};result.quick[i]=block.quick;}
        y+=block.height;
    }return result;
}
inline Result Measure(std::vector<Item> const &items,bool child,bool toolbar,float maxWidth,float maxHeight,float preferred){
    auto blocks=Blocks(items,child,toolbar);float content=Padding*2;for(auto const &b:blocks)content+=b.height;
    if(!blocks.empty()&&!items[blocks.back().first].separator)content-=Gap;
    float height=std::min(content,maxHeight),used=0,view=std::max(1.f,height-Padding*2);int columns=1;
    for(auto const &block:blocks){float visible=block.height-(items[block.first].separator?0:Gap);if(used>0&&used+visible>view+.1f){++columns;used=0;}used+=block.height;}
    float column=std::min(preferred,maxWidth/columns);return Arrange(items,child,toolbar,column*columns,height,column);
}
}
