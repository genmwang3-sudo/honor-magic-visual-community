#pragma once
// Developer-only full batch export. Transparent PNGs are rasterized at their
// physical size, never scaled from an earlier PNG. No desktop or bridge starts.
inline int ExportLucidePack(std::wstring const &output){
    Graphics graphics;graphics.Start();int images=0;
    for(int hundredths:{150,175,200}){
        auto stroke=L"stroke_"+std::to_wstring(hundredths/100)+L"p"+(hundredths%100==0?L"00":std::to_wstring(hundredths%100));
        for(int size:{16,20,24,32,48,64,96,128}){
            auto folder=std::filesystem::path(output)/L"variants"/stroke/(L"size_"+std::to_wstring(size)+L"px")/L"PNG";std::filesystem::create_directories(folder);
            for(auto const &[name,_]:NativeLucideAssets::Svg){AppearancePng(graphics,(folder/(name+L".png")).wstring(),static_cast<float>(size),static_cast<float>(size),96,[&](auto c){if(!NativeLucide::Draw(graphics,c,name,{0,0,static_cast<float>(size),static_cast<float>(size)},D2D1::ColorF(0x606268),hundredths/100.f))throw std::runtime_error("Lucide export failed");});++images;}
        }
        for(int dip:{16,20,24})for(int percent:{100,125,150,175,200,225,250,300}){
            int size=dip*percent/100;auto folder=std::filesystem::path(output)/L"dpi"/(std::to_wstring(dip)+L"DIP")/stroke/(std::to_wstring(percent)+L"pct_"+std::to_wstring(size)+L"px");std::filesystem::create_directories(folder);
            for(auto const &[name,_]:NativeLucideAssets::Svg){AppearancePng(graphics,(folder/(name+L".png")).wstring(),static_cast<float>(size),static_cast<float>(size),96,[&](auto c){if(!NativeLucide::Draw(graphics,c,name,{0,0,static_cast<float>(size),static_cast<float>(size)},D2D1::ColorF(0x606268),hundredths/100.f))throw std::runtime_error("Lucide DPI export failed");});++images;}
        }
    }
    std::ofstream(std::filesystem::path(output)/L"raster-export.json")<<"{\"allPass\":true,\"pngCount\":"<<images<<",\"iconCount\":"<<NativeLucideAssets::Svg.size()<<",\"formalDesktopLoaded\":false}";return 0;
}
