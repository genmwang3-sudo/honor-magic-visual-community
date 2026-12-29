#pragma once
inline std::pair<std::wstring,std::wstring> NativeNoticeText(std::wstring const &detail)
{
    auto split=detail.find(L'\n');return {detail.substr(0,split),split==detail.npos?L"":detail.substr(split+1)};
}
inline float NativeNoticeHeight(Graphics &g,std::wstring const &text,float width,float size,int weight=400)
{
    if(text.empty())return 0;com_ptr<IDWriteTextLayout> layout;auto format=g.Format(size,false,weight);
    auto wrap=format->GetWordWrapping();format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    auto result=g.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),format,std::max(40.f,width),4096,layout.put());format->SetWordWrapping(wrap);check_hresult(result);
    DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));return std::ceil(metrics.height);
}
inline std::wstring NativeNoticeClock(JsonObject const &item)
{
    auto stamp=Str(item,L"createdFileTime");if(stamp.empty())return L"";
    ULARGE_INTEGER number{};number.QuadPart=_wcstoui64(stamp.c_str(),nullptr,10);FILETIME utc{number.LowPart,number.HighPart},local{};SYSTEMTIME time{},now{};
    if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&time))return L"";GetLocalTime(&now);wchar_t text[32]{};
    if(time.wYear==now.wYear&&time.wMonth==now.wMonth&&time.wDay==now.wDay)swprintf_s(text,L"%02u:%02u",time.wHour,time.wMinute);
    else swprintf_s(text,L"%u/%u",time.wMonth,time.wDay);return text;
}
