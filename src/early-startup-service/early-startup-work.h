#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace magic::early {
inline constexpr unsigned MaximumFiles=6;
inline constexpr std::uint64_t MaximumBytes=16ull*1024*1024;
inline constexpr std::uint64_t PerFileBytes=4ull*1024*1024;
inline constexpr unsigned ChunkBytes=128*1024;
inline constexpr unsigned PreparationMs=2200, ParentWaitMs=2500;
inline constexpr std::array<std::wstring_view,MaximumFiles> Files={
    L"MagicCommunity.dll",L"MagicDesktopComposition.exe",L"MagicSystemNative.exe",
    L"dotnet\\dotnet.exe",L"MagicNativeEntry.exe",L"MagicEarlyStartupService.exe"
};
struct WorkResult { unsigned opened=0,failed=0;std::uint64_t bytes=0;bool expired=false; };
// Reader.Open accepts only the fixed relative paths above. No config, profile,
// plugin, network or executable is read as a work instruction.
template<class Reader> WorkResult Warm(Reader& reader) {
    WorkResult result;auto start=reader.Now();
    for(auto path:Files) {
        if(reader.Now()-start>=PreparationMs){result.expired=true;break;}
        if(result.bytes>=MaximumBytes)break;
        if(!reader.Open(path)){++result.failed;continue;}
        ++result.opened;std::uint64_t fileBytes=0;
        while(fileBytes<PerFileBytes&&result.bytes<MaximumBytes) {
            if(reader.Now()-start>=PreparationMs){result.expired=true;break;}
            auto allowed=static_cast<unsigned>(std::min<std::uint64_t>(ChunkBytes,std::min(PerFileBytes-fileBytes,MaximumBytes-result.bytes)));
            unsigned read=0;
            if(!reader.Read(allowed,read)||read>allowed){++result.failed;break;}
            if(!read)break;
            result.bytes+=read;fileBytes+=read;
        }
        reader.Close();
        if(result.expired)break;
    }
    return result;
}
}
