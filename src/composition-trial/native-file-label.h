#pragma once
#include <algorithm>
#include <cstdint>
#ifdef MAGIC_LABEL_TEST_TIMING
#include <chrono>
#endif
#include <array>
#include <bit>
#include <icu.h>
#include <memory>
#include <functional>
#include <cmath>
#include <dwrite.h>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <winrt/base.h>

// Only for desktop items. Keep the full shell name in the model, rename field,
// tooltip and accessibility provider. DirectWrite and the caller both use DIPs.
namespace NativeFileLabel {
#ifdef MAGIC_LABEL_TEST_COUNTERS
struct Counts {
    uint64_t requests{},hits{},evictions{},layouts{},words{},signs{};
};
inline Counts counts;
#define MAGIC_LABEL_COUNT(field) (++counts.field)
#else
#define MAGIC_LABEL_COUNT(field) ((void)0)
#endif
#ifdef MAGIC_LABEL_TEST_TIMING
inline double layoutMs=0;
struct MeasureLayout {
    std::chrono::steady_clock::time_point begin=std::chrono::steady_clock::now();
    ~MeasureLayout() {
        layoutMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    }
};
#endif
struct Unit {
    UINT32 end;
    float x;
    bool space;
    bool opportunity;
};

inline bool Cjk(wchar_t c) {
    return (c>=0x3040&&c<=0x9fff)||(c>=0xac00&&c<=0xd7af)||(c>=0xf900&&c<=0xfaff);
}

inline bool Joins(std::wstring_view s, UINT32 at) {
    wchar_t c=s[at];
    if(c<0x300) return s[at-1]==0x200d;
    if(c==0x200d||s[at-1]==0x200d||(c>=0xfe00&&c<=0xfe0f)||(c>=0xdc00&&c<=0xdfff)) return true;
    if(c==0xd83c&&at+1<s.size()&&s[at+1]>=0xdffb&&s[at+1]<=0xdfff) return true;
    if(Cjk(c)&&c!=0x3099&&c!=0x309a) return false;
    WORD type{};
    return GetStringTypeW(CT_CTYPE3,s.data()+at,1,&type)&&(type&(C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK));
}

// Retain DirectWrite's shaped clusters, including surrogate pairs and ligatures.
// Fallback fonts can report a combining mark or a joined emoji separately.
inline size_t Units(std::wstring_view s,std::span<DWRITE_CLUSTER_METRICS const> clusters,Unit *out) {
    UINT32 at=0; float x=0; size_t n=0;
    for(auto const& c:clusters) {
        if(n&&Joins(s,at)) --n;
        at+=c.length;
        x+=c.width;
        bool space=c.isWhitespace||s[at-1]==L' '||s[at-1]==L'\t'||s[at-1]==0x3000;
        out[n++]={at,x,space,c.canWrapLineAfter!=0};
    }
    return n;
}

inline int Priority(wchar_t a,wchar_t b,bool space,bool opportunity) {
    if(space) return 4;
    if(a==L'-'||a==L'_'||a==L'/'||a==L'·') return 3;
    if(std::wstring_view(L"，。！？、：；．）】》…,.!?:;)").find(b)!=std::wstring_view::npos||
       std::wstring_view(L"（【《(").find(a)!=std::wstring_view::npos) return 0;
    if(Cjk(a)!=Cjk(b)) return 2;
    if(opportunity&&(Cjk(a)||(a>0x7f&&b>0x7f))) return 1;
    return 0;
}

struct Split { UINT32 left=0,right=0; int priority=0; };

// Windows ships ICU. Resolve only when two lines can fit and a Chinese word
// boundary is needed. Never make ICU a start-up dependency of the renderer.
struct Breaks {
    HMODULE module=LoadLibraryExW(L"icu.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&ubrk_open) open=module?std::bit_cast<decltype(&ubrk_open)>(GetProcAddress(module,"ubrk_open")):nullptr;
    decltype(&ubrk_next) next=module?std::bit_cast<decltype(&ubrk_next)>(GetProcAddress(module,"ubrk_next")):nullptr;
    decltype(&ubrk_close) close=module?std::bit_cast<decltype(&ubrk_close)>(GetProcAddress(module,"ubrk_close")):nullptr;
    ~Breaks(){if(module) FreeLibrary(module);}
};
inline Breaks const& BreakApi() {
    static Breaks const api;
    return api;
}

inline bool Han(wchar_t c) {
    return (c>=0x3400&&c<=0x9fff)||(c>=0xf900&&c<=0xfaff);
}

inline Split ChineseWords(std::wstring_view text,std::span<Unit const> units,float width,Split fallback) {
    MAGIC_LABEL_COUNT(words);
    auto const& api=BreakApi();
    if(!api.open||!api.next||!api.close) return fallback;
    UErrorCode status=U_ZERO_ERROR;
    auto words=api.open(UBRK_WORD,"zh",reinterpret_cast<UChar const*>(text.data()),static_cast<int32_t>(text.size()),&status);
    if(!words) return fallback;
    if(U_SUCCESS(status)) {
        size_t i=0;
        float best=width+1;
        for(int32_t at=api.next(words);at!=UBRK_DONE;at=api.next(words)) {
            auto offset=static_cast<UINT32>(at);
            if(offset>=text.size()) break;
            while(i<units.size()&&units[i].end<offset) ++i;
            if(i>=units.size()||units[i].x>width+.001f) break;
            if(units[i].end!=offset||!Han(text[offset-1])||!Han(text[offset])) continue;
            float rest=units.back().x-units[i].x;
            float score=std::abs(units[i].x-rest);
            if(rest<=width+.001f&&score<=best) {
                fallback={offset,offset,1};
                best=score;
            }
        }
    }
    api.close(words);
    return fallback;
}

inline Split FullName(std::wstring_view s,std::span<Unit const> units,float width) {
    Split result{};
    int best=-1;
    float imbalance=0;
    for(size_t i=0;i+1<units.size();++i) {
        auto const& first=units[i];
        if(first.x>width+.001f) break;
        if(first.space) continue;
        size_t j=i+1;
        while(j<units.size()&&units[j].space) ++j;
        if(j==units.size()) break;
        float rest=units.back().x-units[j-1].x;
        if(rest>width+.001f) continue;
        auto right=units[j-1].end;
        auto rank=Priority(s[first.end-1],s[right],j>i+1,first.opportunity);
        float score=std::abs(first.x-rest);
        if(rank>best||(rank==best&&score<imbalance)) {
            result={first.end,right,rank};
            best=rank;
            imbalance=score;
        }
    }
    if(result.left&&best<=1&&Han(s[result.left-1])&&Han(s[result.right])) return ChineseWords(s,units,width,result);
    return result;
}

inline Split Version(std::wstring_view s) {
    // Prefer a dotted numeric version, optionally carrying a v prefix or r suffix.
    auto digit=[](wchar_t c){return c>=L'0'&&c<=L'9';};
    for(UINT32 i=0;i<s.size();) {
        if(!digit(s[i])) {++i; continue;}
        UINT32 start=i;
        while(i<s.size()&&digit(s[i])) ++i;
        if(i+1>=s.size()||s[i]!=L'.'||!digit(s[i+1])) continue;
        while(i+1<s.size()&&s[i]==L'.'&&digit(s[i+1])) {
            ++i;
            while(i<s.size()&&digit(s[i])) ++i;
        }
        if(i+1<s.size()&&(s[i]==L'r'||s[i]==L'R')&&digit(s[i+1])) {
            ++i;
            while(i<s.size()&&digit(s[i])) ++i;
        }
        if(start&&(s[start-1]==L'v'||s[start-1]==L'V')) --start;
        return {start,i};
    }
    return {};
}

inline std::wstring Elide(std::wstring_view s,std::span<Unit const> units,float width,float dots,bool two) {
    if(dots>width||units.empty()) return {};
    auto before=[&](size_t i){return i?units[i-1].x:0.f;};
    auto offset=[&](size_t i){return i?units[i-1].end:0u;};
    size_t head=0,tail=units.size();
    float left=two?width-dots:(width-dots)*.5f;
    auto extension=s.find_last_of(L'.');
    if(!two&&extension!=s.npos&&extension>0) {
        size_t at=0;
        while(at<units.size()&&offset(at)<extension) ++at;
        float keep=width-dots-(units.back().x-before(at));
        if(keep>=units.front().x) left=std::min(left,keep);
    }
    while(head<units.size()&&units[head].x<=left) ++head;
    float right=two?width:width-dots-before(head);
    while(tail>head&&units.back().x-before(tail-1)<=right) --tail;
    if(!two) {
        left=width-dots-(units.back().x-before(tail));
        while(head<tail&&units[head].x<=left) ++head;
    }
    while(head&&units[head-1].space) --head;
    while(tail<units.size()&&units[tail].space) ++tail;
    auto v=two?Version(s):Split{};
    std::wstring result{s.substr(0,offset(head))};
    result+=L'…';
    if(two&&tail<units.size()) {
        result+=L'\n';
        // If the version is buried before a long architecture / channel suffix,
        // keep it as well as the extension. Mark both omitted spans explicitly.
        if(v.right>offset(head)&&v.left<offset(tail)) {
            size_t a=0,b=0;
            while(a<units.size()&&offset(a)<v.left) ++a;
            b=a;
            while(b<units.size()&&offset(b)<v.right) ++b;
            size_t ext=extension;
            if(ext==s.npos||ext<v.right) ext=s.size();
            float version=before(b)-before(a);
            size_t end=tail;
            while(end<units.size()&&units.back().x-before(end)+version+dots>width) ++end;
            if(offset(a)==v.left&&offset(b)==v.right&&end>b&&end<units.size()&&offset(end)<=ext) {
                if(v.left<offset(head)) {
                    result.resize(v.left);
                    result+=L"…\n";
                }
                result.append(s.substr(v.left,v.right-v.left));
                result+=L'…';
                tail=end;
            }
        }
    }
    result.append(s.substr(offset(tail)));
    return result;
}

// The renderer owns the layouts. Layout dimensions are natural DIPs (no pixel
// rounding). Format identity includes the font collection, locale and size.
// A fixed LRU keeps a hot page across open/close and bounds retained COM state.
struct Cache {
    struct Entry {
        std::wstring name;
        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::com_ptr<IDWriteTextFormat> format;
        float width,line,baseline;
        int rows;
        size_t hash;
        std::wstring display; // Empty for the original text and DirectWrite wrapping.
    };
    // A desktop page plus an open folder can share the 48 most recent objects.
    // Colder entries keep just the final break/ellipsis decision and key.
    static constexpr size_t capacity=128, hot=48;
    static_assert(hot>0&&hot<=capacity&&capacity<=256);
    using Slots=std::array<Entry,capacity>;
    std::unique_ptr<Slots> slots;
    size_t used=0;
    std::array<uint8_t,capacity> order{};
    void Promote(size_t position) {
        if(position>=hot) (*slots)[order[hot-1]].layout=nullptr;
        auto index=order[position];
        std::move_backward(order.begin(),order.begin()+position,order.begin()+position+1);
        order[0]=index;
    }
    winrt::com_ptr<IDWriteTextFormat> signFormat;
    float signWidth=0;
    PTP_WORK warm=nullptr;
    Cache()=default;
    Cache(Cache const&)=delete;
    Cache& operator=(Cache const&)=delete;
    ~Cache() {
        if(warm) {
            WaitForThreadpoolWorkCallbacks(warm,TRUE);
            CloseThreadpoolWork(warm);
        }
    }
    void Clear(){
        slots.reset();
        used=0;
        signFormat=nullptr;
    }
    // Start the system dictionary only when the visible board has a plausible
    // word break. This hint never decides wrapping. Actual file names stay on
    // the render thread. With no worker available the normal path still works.
    void PrepareDictionary() {
        if(warm) return;
        warm=CreateThreadpoolWork([](PTP_CALLBACK_INSTANCE,void*,PTP_WORK) {
            auto const& api=BreakApi();
            if(!api.open||!api.next||!api.close) return;
            UErrorCode status=U_ZERO_ERROR;
            auto it=api.open(UBRK_WORD,"zh",u"中文分词",4,&status);
            if(it) {
                if(U_SUCCESS(status)) api.next(it);
                api.close(it);
            }
        },nullptr,nullptr);
        if(warm) SubmitThreadpoolWork(warm);
    }
    float Ellipsis(IDWriteFactory* factory, IDWriteTextFormat* format) {
        if(signFormat.get()!=format) {
            MAGIC_LABEL_COUNT(signs);
            winrt::com_ptr<IDWriteInlineObject> ellipsis;
            winrt::check_hresult(factory->CreateEllipsisTrimmingSign(format,ellipsis.put()));
            DWRITE_INLINE_OBJECT_METRICS mark{};
            winrt::check_hresult(ellipsis->GetMetrics(&mark));
            signWidth=mark.width;
            signFormat.copy_from(format);
        }
        return signWidth;
    }
};

inline bool MightNeedWords(std::wstring_view name) {
    int run=0;
    for(auto c:name) {
        if(!Han(c)) run=0;
        else if(++run>=6) return true;
    }
    return false;
}

inline winrt::com_ptr<IDWriteTextLayout> Layout(Cache& cache,IDWriteFactory *factory,IDWriteTextFormat *format,
    std::wstring_view s,float width,float line,float baseline,int rows) {
    using winrt::check_hresult;
    using winrt::com_ptr;
#ifdef MAGIC_LABEL_TEST_TIMING
    MeasureLayout sample;
#endif
    if(width<=0||rows<1||s.empty()) return {};
    rows=std::min(rows,2);
    std::wstring clean;
    if(s.find_first_of(L"\r\n")!=s.npos) {
        clean=s;
        for(auto& c:clean) if(c==L'\r'||c==L'\n') c=L' ';
        s=clean;
    }
    MAGIC_LABEL_COUNT(requests);
    auto make=[&](std::wstring_view text,bool wrap=false) {
        MAGIC_LABEL_COUNT(layouts);
        com_ptr<IDWriteTextLayout> p;
        check_hresult(factory->CreateTextLayout(text.data(),static_cast<UINT32>(text.size()),format,width,line*rows,p.put()));
        check_hresult(p->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_CHARACTER:DWRITE_WORD_WRAPPING_NO_WRAP));
        check_hresult(p->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,line,baseline));
        return p;
    };
    const auto hash=std::hash<std::wstring_view>{}(s);
    for(size_t i=0;i<cache.used;++i) {
        auto& entry=(*cache.slots)[cache.order[i]];
        if(entry.hash==hash&&entry.format.get()==format&&entry.width==width&&entry.line==line&&
           entry.baseline==baseline&&entry.rows==rows&&entry.name==s) {
            MAGIC_LABEL_COUNT(hits);
            if(!entry.layout)
                entry.layout=entry.display.empty()?make(s,rows==2):make(entry.display);
            cache.Promote(i);
            return entry.layout;
        }
    }
    auto remember=[&](com_ptr<IDWriteTextLayout> const& p,std::wstring display={}) {
        // A length guard bounds retention only, never the measured text.
        if(s.size()<=255) {
            if(!cache.slots) cache.slots=std::make_unique<Cache::Slots>();
            auto pos=cache.used;
            auto index=pos;
            if(pos==cache.capacity) {
                MAGIC_LABEL_COUNT(evictions);
                index=cache.order[--pos];
            }
            com_ptr<IDWriteTextFormat> owner;
            owner.copy_from(format);
            (*cache.slots)[index]={std::wstring(s),p,std::move(owner),width,line,baseline,rows,hash,std::move(display)};
            if(cache.used<cache.capacity) cache.order[cache.used++]=static_cast<uint8_t>(index);
            cache.Promote(pos);
        }
        return p;
    };
    auto layout=make(s,rows==2);
    auto fits=[&](auto const& p) {
        DWRITE_TEXT_METRICS m{};
        check_hresult(p->GetMetrics(&m));
        return m.width<=width+.001f&&m.lineCount<=static_cast<UINT32>(rows);
    };
    DWRITE_TEXT_METRICS original{};
    check_hresult(layout->GetMetrics(&original));
    bool visible=original.width<=width+.001f&&original.lineCount<=static_cast<UINT32>(rows);
    if(visible&&original.lineCount==1) return remember(layout);
    UINT32 originalBreak=0;
    if(visible) {
        DWRITE_LINE_METRICS lines[2]{};
        UINT32 lineCount;
        check_hresult(layout->GetLineMetrics(lines,2,&lineCount));
        auto cut=originalBreak=lines[0].length;
        if(cut&&cut<s.size()&&(s[cut-1]==L' '||s[cut]==L' ')) return remember(layout);
    }

    // The scratch buffers grow only if DirectWrite reports more than 64 clusters.
    constexpr UINT32 count=64;
    DWRITE_CLUSTER_METRICS m[count];
    UINT32 used=0;
    auto hr=layout->GetClusterMetrics(m,count,&used);
    std::vector<DWRITE_CLUSTER_METRICS> extra;
    std::vector<Unit> longUnits;
    Unit local[count];
    if(hr==E_NOT_SUFFICIENT_BUFFER) {
        extra.resize(used);
        check_hresult(layout->GetClusterMetrics(extra.data(),used,&used));
        longUnits.resize(used);
    } else check_hresult(hr);
    auto storage=longUnits.empty()?local:longUnits.data();
    std::span<Unit const> units(storage,Units(s,{extra.empty()?m:extra.data(),used},storage));
    if(rows==2) {
        auto cut=FullName(s,units,width);
        if(cut.left) {
            if(visible&&(cut.left==originalBreak||(!cut.priority&&originalBreak&&originalBreak<s.size()&&!Joins(s,originalBreak)))) return remember(layout);
            std::wstring text{s.substr(0,cut.left)};
            text+=L'\n';
            text.append(s.substr(cut.right));
            auto split=make(text);
            if(fits(split)) return remember(split,std::move(text));
        }
        // If a manual word break reshapes too wide, let DirectWrite keep all
        // visible clusters before considering a middle omission.
        if(visible) return remember(layout);
    }
    layout=nullptr;
    const float dots=cache.Ellipsis(factory,format);
    auto text=Elide(s,units,width,dots,rows==2);
    if(text.empty()) return {};
    // Re-shaping at a ligature/kerning boundary can add a fraction of a DIP.
    // Only retry on an actual overflow. Use the observed excess as margin.
    float budget=width;
    for(;;) {
        auto clipped=make(text);
        DWRITE_TEXT_METRICS measured{};
        check_hresult(clipped->GetMetrics(&measured));
        if(measured.width<=width+.001f) return remember(clipped,std::move(text));
        budget-=std::max(.5f,measured.width-width);
        text=Elide(s,units,budget,dots,rows==2);
        if(text.empty()) return {};
    }
}
}
#undef MAGIC_LABEL_COUNT
