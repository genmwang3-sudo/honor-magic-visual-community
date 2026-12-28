#pragma once
inline int CheckSnapshotOrder(App &app){
    auto prior=app.model;int count=0;auto expect=[&](bool ok,char const *reason){if(!ok)throw std::runtime_error(reason);++count;};
    app.model=Model{};app.model.session=L"owned-order";app.model.revision=10;
    Board keep;keep.id=L"keep";keep.pageId=L"page-2";keep.pages={L"page-1",L"page-2"};keep.positions[L"item:kept"]={3,4,1,1};app.model.boards={keep};
    bool replied=false;long long id=++app.nextId;app.callbacks[id]=[&](JsonObject const &reply){replied=Bool(reply,L"ok");};
    auto stale=JsonObject::Parse(LR"({"ok":true,"snapshot":{"session":"owned-order","revision":9,"boards":[]}})");Put(stale,L"id",static_cast<double>(id));app.Packet(to_string(stale.Stringify()));
    expect(app.model.revision==10&&app.model.boards.size()==1&&app.model.boards[0].pageId==L"page-2"&&app.model.boards[0].positions[L"item:kept"].x==3,"Late file reply replaced newer desktop placement/page");
    expect(replied&&!app.callbacks.contains(id),"Ignoring stale state lost the file-result callback");
    auto foreign=JsonObject::Parse(LR"({"snapshot":{"session":"other-session","revision":99,"boards":[]}})");app.Packet(to_string(foreign.Stringify()));
    expect(app.model.session==L"owned-order"&&app.model.revision==10&&app.model.boards.size()==1,"Foreign session replaced active desktop");
    auto equal=JsonObject::Parse(LR"({"snapshot":{"session":"owned-order","revision":10,"boards":[],"preferences":{"themeMode":"dark"}}})");app.Packet(to_string(equal.Stringify()));
    expect(app.model.revision==10&&app.model.boards.empty()&&Str(app.model.preferences,L"themeMode")==L"dark","Equal layout revision blocked a material/configuration update");
    auto newer=JsonObject::Parse(LR"({"snapshot":{"session":"owned-order","revision":11,"boards":[]}})");app.Packet(to_string(newer.Stringify()));
    expect(app.model.revision==11,"Newer desktop snapshot was rejected");
    app.model=Model{};expect(app.model.AcceptsSnapshot(newer.GetNamedObject(L"snapshot")),"Initial session snapshot was rejected");
    app.model=prior;return count;
}
