#pragma once
inline int CheckPreview15Bugs(App &app){
    int count=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++count;};
    for(auto text:{L"系统托盘",L"0123456789",L"一二三四五六七八九十十一",L"Application with a long name"}){
        auto result=NativeDockTooltipText(text);expect(result.size()<=10,"Dock tooltip exceeds ten characters");expect(result.find(L'\n')==result.npos,"Dock tooltip retained a newline");
    }
    expect(NativeDockTooltipText(L"一二三四五六七八九十十一")==L"一二三四五六七八九…","Dock tooltip did not ellipsize");
    expect(NativeDockTooltipText(L"系统\n托盘")==L"系统 托盘","Dock tooltip line break not normalized");
    auto emoji=NativeDockTooltipText(L"12345678\U0001f600abcdef");expect(emoji==L"12345678\U0001f600…","Dock tooltip split a surrogate pair");
    {
        NativeShell shell(app);NativeBar toolbar(app,shell,L"owned",false);toolbar.iconSize=16;toolbar.padding=8;
        for(auto module:{L"magic.cpu",L"magic.memory",L"magic.gpu",L"magic.storage",L"magic.network-usage"}){
            float first=0;
            bool network=std::wstring_view(module)==L"magic.network-usage";
            const wchar_t *labels[]{L"0%",L"9%",L"100%",L"—"};
            const wchar_t *rates[]{L"↓ 14 KB/s ↑ 11 KB/s",L"↓ 99.9 MB/s ↑ 999 KB/s",L"↓ 999 GB/s ↑ 99.9 GB/s",L"↓ 999+ GB/s ↑ 999+ GB/s"};
            for(int i=0;i<4;++i){
                JsonObject item;Put(item,L"nativeModule",std::wstring(module));JsonArray content;JsonObject icon,text;Put(icon,L"kind",std::wstring(L"icon"));Put(text,L"kind",std::wstring(L"text"));Put(text,L"value",std::wstring(network?rates[i]:labels[i]));content.Append(icon);content.Append(text);item.Insert(L"content",content);
                float width=toolbar.ItemWidth(item);if(!first)first=width;expect(std::abs(first-width)<.01f,"Metric digits changed the reserved toolbar width");expect(width>=toolbar.ToolbarContentWidth(item)+toolbar.padding,"Metric text exceeds its fixed slot");
            }
        }
        auto source=JsonObject::Parse(LR"({"left":[],"center":[{"id":"b"},{"id":"a"},{"id":"c"},{"id":"d"},{"id":"e"}],"right":[]})");
        std::vector<std::wstring> order{L"@boundary:left",L"b",L"c",L"d",L"a",L"e",L"@boundary:right"};
        shell.pendingOrders.push_back({L"saved",true,order});JsonObject stale;stale.Insert(L"toolbar",source);stale.Insert(L"dock",source);Put(stale,L"configurationRevision",1.);
        stale.Insert(L"orderReceipts",JsonArray::Parse(LR"([{"token":"saved","ok":true,"revision":2}])"));shell.ProjectToolbar(stale);shell.ProjectDock(stale);
        expect(shell.pendingOrders.size()==1,"A save receipt retired drag projection before the configuration arrived");
        expect(Str(stale.GetNamedObject(L"dock").GetNamedArray(L"center").GetAt(3).GetObject(),L"id")==L"a","Dock returned to its original order on stale publication");
        Put(stale,L"configurationRevision",2.);shell.ProjectToolbar(stale);expect(shell.pendingOrders.empty(),"Matching configuration did not settle the pending reorder");
        auto visual=app.graphics.compositor.CreateContainerVisual();visual.Offset({37,0,0});toolbar.AnimateToolbarOffset(visual,{160,0,0},true);
        expect(visual.Offset().x==37,"Drop overwrote the old base offset before starting its animation");expect(bool(visual.TryGetAnimationController(L"Offset")),"Drop glide was removed");
    }
    Window window(app,L"menu-fixture");NativeDesktopMenu menu(window,{});
    auto rows=JsonArray::Parse(LR"([{"key":"view","index":0,"label":"查看","submenu":true},{"key":"refresh","index":1,"label":"刷新"},{"key":"personalize","index":2,"label":"个性化"}])");
    auto compact=menu.Compact(rows);expect(compact.Size()==2,"Desktop View row left a blank menu slot");expect(Str(compact.GetAt(0).GetObject(),L"label")==L"刷新","Removing View changed the next menu row");
    menu.keys.Append(Text(L"item:owned"));expect(menu.Compact(rows).Size()==3,"File selection menu was modified by desktop-only filtering");
    return count;
}
