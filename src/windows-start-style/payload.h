#pragma once
#include "identity.h"
#include <cstring>
#include <limits>
namespace MagicWindowsStartStyle {
// Read the two fixed PE data exports without loading or executing a companion.
// The caller keeps the read-only/no-delete file handle through SDK Initialize.
inline bool VerifyTapPayload(std::wstring const& path,Handle& held){
    held.Reset(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));if(!held)return false;
    LARGE_INTEGER length{};if(!GetFileSizeEx(held.Get(),&length)||length.QuadPart<sizeof(IMAGE_DOS_HEADER)||length.QuadPart>64*1024*1024)return false;
    Handle mapping(CreateFileMappingW(held.Get(),nullptr,PAGE_READONLY,0,0,nullptr));if(!mapping)return false;
    auto data=static_cast<unsigned char const*>(MapViewOfFile(mapping.Get(),FILE_MAP_READ,0,0,0));if(!data)return false;
    struct View{void const* p;~View(){UnmapViewOfFile(p);}} view{data};auto size=static_cast<std::uint64_t>(length.QuadPart);
    auto span=[&](std::uint64_t offset,std::uint64_t count){return offset<=size&&count<=size-offset;};
    IMAGE_DOS_HEADER dos{};std::memcpy(&dos,data,sizeof(dos));if(dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0||!span(dos.e_lfanew,sizeof(IMAGE_NT_HEADERS64)))return false;
    IMAGE_NT_HEADERS64 nt{};std::memcpy(&nt,data+dos.e_lfanew,sizeof(nt));
    if(nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||nt.FileHeader.NumberOfSections==0||nt.FileHeader.NumberOfSections>96||nt.OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_EXPORT||nt.FileHeader.SizeOfOptionalHeader<sizeof(IMAGE_OPTIONAL_HEADER64))return false;
    auto sections=static_cast<std::uint64_t>(dos.e_lfanew)+sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)+nt.FileHeader.SizeOfOptionalHeader;
    if(!span(sections,static_cast<std::uint64_t>(nt.FileHeader.NumberOfSections)*sizeof(IMAGE_SECTION_HEADER)))return false;
    auto rva=[&](std::uint64_t address,std::size_t bytes)->unsigned char const*{
        if(address<nt.OptionalHeader.SizeOfHeaders&&span(address,bytes))return data+address;
        for(unsigned n=0;n<nt.FileHeader.NumberOfSections;++n){IMAGE_SECTION_HEADER section{};std::memcpy(&section,data+sections+n*sizeof(section),sizeof(section));
            if(address<section.VirtualAddress)continue;auto delta=address-section.VirtualAddress;
            if(delta<=section.SizeOfRawData&&bytes<=section.SizeOfRawData-delta&&span(static_cast<std::uint64_t>(section.PointerToRawData)+delta,bytes))return data+section.PointerToRawData+delta;
        }return nullptr;
    };
    auto directory=nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];auto raw=rva(directory.VirtualAddress,sizeof(IMAGE_EXPORT_DIRECTORY));if(!raw)return false;
    IMAGE_EXPORT_DIRECTORY exports{};std::memcpy(&exports,raw,sizeof(exports));if(exports.NumberOfNames>4096||exports.NumberOfFunctions>4096)return false;
    auto fixedExport=[&](char const* wanted,std::size_t bytes)->unsigned char const*{
        for(std::uint32_t n=0;n<exports.NumberOfNames;++n){auto p=rva(static_cast<std::uint64_t>(exports.AddressOfNames)+n*sizeof(DWORD),sizeof(DWORD));if(!p)return nullptr;DWORD name=0;std::memcpy(&name,p,sizeof(name));
            bool equal=true;for(unsigned k=0;k<128;++k){auto character=rva(static_cast<std::uint64_t>(name)+k,1);if(!character)return nullptr;if(*character!=static_cast<unsigned char>(wanted[k])){equal=false;break;}if(!*character)break;if(k==127)equal=false;}
            if(!equal)continue;auto o=rva(static_cast<std::uint64_t>(exports.AddressOfNameOrdinals)+n*sizeof(WORD),sizeof(WORD));if(!o)return nullptr;WORD ordinal=0;std::memcpy(&ordinal,o,sizeof(ordinal));if(ordinal>=exports.NumberOfFunctions)return nullptr;
            auto f=rva(static_cast<std::uint64_t>(exports.AddressOfFunctions)+ordinal*sizeof(DWORD),sizeof(DWORD));if(!f)return nullptr;DWORD value=0;std::memcpy(&value,f,sizeof(value));
            if(value>=directory.VirtualAddress&&static_cast<std::uint64_t>(value)<static_cast<std::uint64_t>(directory.VirtualAddress)+directory.Size)return nullptr;return rva(value,bytes);
        }return nullptr;
    };
    auto profile=fixedExport("MagicWindowsStartStyleBuildProfile",sizeof(BuildProfile));auto source=fixedExport("MagicWindowsStartStyleSourceCommit",sizeof(SourceCommit));if(!profile||!source)return false;
    auto expected=Profile("tap");return std::memcmp(profile,&expected,sizeof(expected))==0&&std::memcmp(source,SourceCommit,sizeof(SourceCommit))==0;
}
}