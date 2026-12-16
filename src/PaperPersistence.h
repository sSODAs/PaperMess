#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>

namespace PaperPersistence {
using Bytes = std::vector<uint8_t>;
constexpr uint32_t MAX_NOTES=512, MAX_TEXT=4096;
constexpr size_t MAX_FILE=48u*1024u*1024u;
struct Style { uint32_t size=16, face=0, ink=0; bool operator==(const Style&) const=default; };
struct Record {
    int32_t x=0,y=0; // center in virtual-desktop physical pixels
    uint32_t width=280,height=280,color=0,hAlign=0,vAlign=0;
    Style base;
    double angle=0,rest=0;
    std::u16string text;
    std::vector<Style> styles;
    std::vector<uint32_t> paragraphs;
    bool operator==(const Record&) const=default;
};
using Workspace=std::vector<Record>; // bottom to top
inline void Put32(Bytes& b,uint32_t v){for(int i=0;i<4;++i)b.push_back(uint8_t(v>>(i*8)));}
inline void Put64(Bytes& b,uint64_t v){for(int i=0;i<8;++i)b.push_back(uint8_t(v>>(i*8)));}
inline uint32_t Hash(const uint8_t* p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^p[i])*16777619u;return h;}
inline bool ValidStyle(const Style& s){return s.size>=12&&s.size<=48&&s.face<6&&s.ink<=0xFFFFFFu;}
inline bool Valid(const Record& r){
    if(r.width<144||r.width>624||r.height<144||r.height>624||(r.width&1)||(r.height&1)||r.color>=5||r.hAlign>3||r.vAlign>2||!ValidStyle(r.base)||!std::isfinite(r.angle)||std::abs(r.angle)>3.141593||!std::isfinite(r.rest)||r.rest<0||r.rest>0.8||r.text.size()>MAX_TEXT||r.styles.size()!=r.text.size()||r.paragraphs.size()!=r.text.size()+1)return false;
    for(auto& s:r.styles)if(!ValidStyle(s))return false;
    for(auto p:r.paragraphs)if(p>3)return false;
    return true;
}
inline bool Encode(const Workspace& ws,Bytes& out){
    if(ws.size()>MAX_NOTES)return false;
    Bytes b{'P','M','S','W'}; Put32(b,1);Put32(b,uint32_t(ws.size()));
    auto style=[&](const Style& s){Put32(b,s.size);Put32(b,s.face);Put32(b,s.ink);};
    for(auto& r:ws){if(!Valid(r))return false;
        Put32(b,std::bit_cast<uint32_t>(r.x));Put32(b,std::bit_cast<uint32_t>(r.y));
        Put32(b,r.width);Put32(b,r.height);Put32(b,r.color);Put32(b,r.hAlign);Put32(b,r.vAlign);style(r.base);
        Put64(b,std::bit_cast<uint64_t>(r.angle));Put64(b,std::bit_cast<uint64_t>(r.rest));Put32(b,uint32_t(r.text.size()));
        for(char16_t c:r.text){b.push_back(uint8_t(c));b.push_back(uint8_t(c>>8));}
        for(auto& s:r.styles)style(s);
        for(auto p:r.paragraphs)Put32(b,p);
    }
    if(b.size()+4>MAX_FILE)return false;
    Put32(b,Hash(b.data(),b.size()));out=std::move(b);return true;
}
struct Reader {
    const Bytes& b;size_t at=0,end;bool ok=true;
    uint64_t Get(unsigned n){if(!ok||n>end-at){ok=false;return 0;}uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(b[at++])<<(i*8);return v;}
    uint32_t U32(){return uint32_t(Get(4));}
    Style ReadStyle(){Style s;s.size=U32();s.face=U32();s.ink=U32();return s;}
};
inline bool Decode(const Bytes& b,Workspace& out){
    if(b.size()<16||b.size()>MAX_FILE||b[0]!='P'||b[1]!='M'||b[2]!='S'||b[3]!='W')return false;
    Reader tail{b,b.size()-4,b.size()};if(tail.U32()!=Hash(b.data(),b.size()-4))return false;
    Reader rd{b,4,b.size()-4};if(rd.U32()!=1)return false;auto count=rd.U32();if(count>MAX_NOTES)return false;
    Workspace ws;ws.reserve(count);
    for(uint32_t i=0;i<count;++i){Record r;r.x=std::bit_cast<int32_t>(rd.U32());r.y=std::bit_cast<int32_t>(rd.U32());
        r.width=rd.U32();r.height=rd.U32();r.color=rd.U32();r.hAlign=rd.U32();r.vAlign=rd.U32();r.base=rd.ReadStyle();
        r.angle=std::bit_cast<double>(rd.Get(8));r.rest=std::bit_cast<double>(rd.Get(8));auto n=rd.U32();
        if(!rd.ok||n>MAX_TEXT||size_t(n)*18+4>rd.end-rd.at)return false;
        r.text.reserve(n);r.styles.reserve(n);r.paragraphs.reserve(n+1);
        for(uint32_t j=0;j<n;++j)r.text.push_back(char16_t(rd.Get(2)));
        for(uint32_t j=0;j<n;++j)r.styles.push_back(rd.ReadStyle());
        for(uint32_t j=0;j<=n;++j)r.paragraphs.push_back(rd.U32());
        if(!rd.ok||!Valid(r))return false;
        ws.push_back(std::move(r));
    }
    if(!rd.ok||rd.at!=rd.end)return false;
    out=std::move(ws);return true;
}
}
#ifdef _WIN32
#include <windows.h>
#include <filesystem>
namespace PaperPersistence {
inline std::filesystem::path Directory(){
    DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",nullptr,0);if(!n)return {};
    std::wstring s(n,L'\0');DWORD got=GetEnvironmentVariableW(L"LOCALAPPDATA",s.data(),n);if(!got||got>=n)return {};s.resize(got);
    return std::filesystem::path(s)/L"PaperMess";
}
enum class ReadStatus { Missing, Invalid, Valid };
inline ReadStatus Read(const std::filesystem::path& path,Bytes& bytes,Workspace& ws){
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE){auto e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?ReadStatus::Missing:ReadStatus::Invalid;}
    LARGE_INTEGER n{};bool ok=GetFileSizeEx(h,&n)&&n.QuadPart>=16&&n.QuadPart<=static_cast<LONGLONG>(MAX_FILE);
    Bytes b;DWORD got=0;if(ok){b.resize(size_t(n.QuadPart));ok=ReadFile(h,b.data(),DWORD(b.size()),&got,nullptr)&&got==b.size();}CloseHandle(h);
    if(!ok||!Decode(b,ws))return ReadStatus::Invalid;
    bytes=std::move(b);return ReadStatus::Valid;
}
inline bool AtomicWrite(const std::filesystem::path& path,const Bytes& bytes){
    auto tmp=path;tmp+=L".tmp";
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD wrote=0;bool ok=WriteFile(h,bytes.data(),DWORD(bytes.size()),&wrote,nullptr)&&wrote==bytes.size()&&FlushFileBuffers(h);
    if(!CloseHandle(h))ok=false;
    if(ok)ok=MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if(!ok)DeleteFileW(tmp.c_str());return ok;
}
}
#endif
