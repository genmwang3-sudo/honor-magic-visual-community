#pragma once
#include "identity.h"
#include <array>
#include <stdexcept>
namespace MagicWindowsStartStyle {
inline constexpr std::wstring_view BootstrapPrefix=L"Magic.WindowsStartStyle.Init/1";
inline constexpr std::size_t BootstrapLimit=256;
struct Bootstrap {std::wstring nonce,epoch;ProcessKey parent,helper,target;};
inline bool DecodeBootstrap(std::wstring_view text,Bootstrap& output){
    if(text.empty()||text.size()>BootstrapLimit)return false;
    for(auto c:text)if(c<33||c>126)return false;
    std::array<std::wstring_view,10> fields{};std::size_t offset=0;
    for(std::size_t i=0;i<fields.size();++i){auto end=text.find(L'|',offset);if(i+1==fields.size()){if(end!=text.npos)return false;end=text.size();}else if(end==text.npos)return false;if(end==offset)return false;fields[i]=text.substr(offset,end-offset);offset=end+1;}
    if(fields[0]!=BootstrapPrefix||fields[1]!=SourceCommit||!Nonce(fields[2])||!Nonce(fields[3]))return false;
    Bootstrap value;value.nonce=fields[2];value.epoch=fields[3];std::array<ProcessKey*,3> processes{&value.parent,&value.helper,&value.target};
    for(unsigned i=0;i<processes.size();++i){std::uint64_t pid=0,born=0;if(!Decimal(fields[4+2*i],pid)||!pid||pid>UINT32_MAX||!Decimal(fields[5+2*i],born)||!born)return false;processes[i]->pid=static_cast<std::uint32_t>(pid);processes[i]->created=born;}
    output=std::move(value);return true;
}
inline std::wstring EncodeBootstrap(Bootstrap const& value){
    auto text=std::wstring(BootstrapPrefix)+L"|"+SourceCommit+L"|"+value.nonce+L"|"+value.epoch;
    for(auto key:{value.parent,value.helper,value.target})text+=L"|"+std::to_wstring(key.pid)+L"|"+std::to_wstring(key.created);
    Bootstrap checked;if(!DecodeBootstrap(text,checked))throw std::invalid_argument("invalid-bootstrap");return text;
}
}