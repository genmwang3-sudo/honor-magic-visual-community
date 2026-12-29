#pragma once
// Walk real provider methods with a strict bound: malformed graphs fail here
// instead of blocking UIAutomationCore or querying any other application's UI.
inline int CheckPopupNavigation(NativePopup &popup){
    int checks=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++checks;};
    auto ownedLife=std::make_shared<PopupLife>();ownedLife->owner=&popup;
    com_ptr<IRawElementProviderSimple> simple;simple.attach(PopupProvider(ownedLife));auto root=simple.as<IRawElementProviderFragment>();
    auto walk=[&](bool reverse){
        std::vector<std::wstring> names;std::set<std::vector<LONG>> runtimeIds;
        com_ptr<IRawElementProviderFragment> node;check_hresult(root->Navigate(reverse?NavigateDirection_LastChild:NavigateDirection_FirstChild,node.put()));
        while(node){
            expect(names.size()<=popup.rows.size(),"UIA sibling chain exceeds the number of rows");
            VARIANT id{};check_hresult(node.as<IRawElementProviderSimple>()->GetPropertyValue(UIA_AutomationIdPropertyId,&id));
            std::wstring name=id.vt==VT_BSTR?id.bstrVal:L"";VariantClear(&id);
            expect(!name.empty()&&name!=L"magic-native-popup","UIA child returned the fragment root");
            expect(std::find(names.begin(),names.end(),name)==names.end(),"UIA sibling cycle during toolbar/Dock drag");names.push_back(name);
            SAFEARRAY *array=nullptr;check_hresult(node->GetRuntimeId(&array));expect(array!=nullptr,"UIA child has no runtime identity");
            LONG low=0,high=-1;SafeArrayGetLBound(array,1,&low);SafeArrayGetUBound(array,1,&high);std::vector<LONG> value;
            for(LONG i=low;i<=high;++i){LONG item=0;SafeArrayGetElement(array,&i,&item);value.push_back(item);}SafeArrayDestroy(array);
            expect(runtimeIds.insert(value).second,"UIA children share a runtime identity");
            com_ptr<IRawElementProviderFragment> parent;check_hresult(node->Navigate(NavigateDirection_Parent,parent.put()));expect(parent!=nullptr,"UIA child lost its parent");
            com_ptr<IRawElementProviderFragment> next;check_hresult(node->Navigate(reverse?NavigateDirection_PreviousSibling:NavigateDirection_NextSibling,next.put()));node=std::move(next);
        }return names;
    };
    auto forward=walk(false),backward=walk(true);std::reverse(backward.begin(),backward.end());expect(forward==backward,"UIA siblings differ by navigation direction");
    std::set<std::wstring> expected;for(auto const &row:popup.rows)if(!row.key.empty()&&row.control!=L"drag-ghost"&&row.control!=L"drag-gap")expected.insert(row.key);
    expect(forward.size()==expected.size(),"UIA omitted a real control or exposed a drag decoration");
    for(auto const &id:forward)expect(expected.contains(id),"UIA exposed an unknown control");return checks;
}

inline int CheckPopupNavigationCases(App &app){
    int checks=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++checks;};
    NativePopup popup(app);popup.visible=true;
    for(auto key:{L"a",L"b",L"b",L"",L"c"}){PopupRow row;row.key=row.id=key;row.label=key;popup.rows.push_back(row);}
    PopupRow ghost;ghost.key=ghost.id=L"a";ghost.control=L"drag-ghost";popup.rows.push_back(ghost);
    PopupRow gap;gap.key=gap.id=L"gap";gap.control=L"drag-gap";popup.rows.push_back(gap);
    checks+=CheckPopupNavigation(popup);
    auto life=std::make_shared<PopupLife>();life->owner=&popup;
    com_ptr<IRawElementProviderSimple> child;child.attach(PopupProvider(life,L"a"));auto fragment=child.as<IRawElementProviderFragment>();
    popup.rows.erase(popup.rows.begin()); // Remaining ghost must not keep a removed action alive.
    VARIANT property{};expect(child->GetPropertyValue(UIA_NamePropertyId,&property)==UIA_E_ELEMENTNOTAVAILABLE,"Removed control resolved to its drag ghost");VariantClear(&property);
    SAFEARRAY *id=nullptr;expect(fragment->GetRuntimeId(&id)==UIA_E_ELEMENTNOTAVAILABLE&&!id,"Removed control retained a runtime ID");
    com_ptr<IRawElementProviderFragment> next;expect(fragment->Navigate(NavigateDirection_NextSibling,next.put())==UIA_E_ELEMENTNOTAVAILABLE&&!next,"Removed control still navigates");
    popup.rows.clear();checks+=CheckPopupNavigation(popup);life->owner=nullptr;
    expect(fragment->Navigate(NavigateDirection_Parent,next.put())==UIA_E_ELEMENTNOTAVAILABLE,"Closed popup left a live UIA fragment");
    NativeShell shell(app,false);NativeBar dock(app,shell,L"split-fixture",true);dock.visible=true;dock.primary=true;dock.width=480;dock.height=64;dock.dpi=96;dock.iconSize=40;dock.padding=dock.gap=8;
    dock.settings=JsonObject::Parse(LR"({"position":"Bottom","splitWindows":true})");
    dock.data=JsonObject::Parse(LR"({"dock":{"left":[],"center":[{"id":"editor","key":"editor","type":"AppOrFile","pinned":true,"windows":[{"hwnd":101,"title":"One"},{"hwnd":102,"title":"Two"}]}],"right":[]}})");
    dock.Layout();std::set<std::wstring> appIds;
    for(size_t i=0;i<dock.rows.size();++i)if(Str(dock.entries[i],L"type")==L"AppOrFile")expect(appIds.insert(dock.rows[i].key).second,"Split Dock windows share a UIA key");
    expect(appIds.size()==2,"Split Dock fixture omitted a window");checks+=CheckPopupNavigation(dock);return checks;
}
