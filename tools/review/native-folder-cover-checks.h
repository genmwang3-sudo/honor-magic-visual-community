#pragma once
// Layout/input contract for fixed-size collapsed folders; no desktop
// HWND/input.
inline int CheckNativeFolderCovers(App &app)
{
    int count = 0;
    auto expect = [&](bool ok, char const *message) {
        ++count;
        if (!ok)
            throw std::runtime_error(message);
    };
    auto same = [](D2D1_RECT_F a, D2D1_RECT_F b) {
        return std::abs(a.left - b.left) < .001f && std::abs(a.top - b.top) < .001f &&
               std::abs(a.right - b.right) < .001f && std::abs(a.bottom - b.bottom) < .001f;
    };
    auto within = [](D2D1_RECT_F a, D2D1_RECT_F b) {
        return a.left >= b.left - .001f && a.top >= b.top - .001f && a.right <= b.right + .001f &&
               a.bottom <= b.bottom + .001f;
    };
    for (int cols=1;cols<=6;++cols)for(int rows=1;rows<=6;++rows){
        if(cols==1&&rows==1)continue;
        auto size=std::pair{cols,rows};
        for(auto mode:{L"",L"grid-3x3",L"hero"})for(float step:{72.f,96.f,128.f})
        {
            Board board;
            board.id = L"cover-contract";
            board.originX = 13.25f;
            board.originY = 17.5f;
            board.stepX = step;
            board.stepY = step;
            Tile folder;
            folder.key = L"folder:cover-contract";
            folder.folder = L"cover-contract";
            folder.coverLayout=mode;
            board.tiles.push_back(folder);
            board.positions[folder.key] = {1, 1, size.first, size.second};
            app.model.boards.push_back(board);
            Window window(app, board.id);
            auto rect = window.RootBounds(folder.key);
            auto grid=rect;grid.right+=8*step/96;grid.bottom+=8*step/96;
            auto cover = window.CoverLayout(folder, rect);
            auto cellsForStrip=[](int n){return std::array{0,1,3,5,7,9,11}[n];};
            bool strip=cols==1||rows==1,standard=std::wstring_view(mode).empty();
            int horizontal=standard?(strip?cellsForStrip(cols):cols):2*cols-1;
            int vertical=standard?(strip?cellsForStrip(rows):rows):2*rows-1;
            bool primary=std::wstring_view(mode)==L"hero"&&!strip;
            expect(cover.columns==horizontal&&cover.rows==vertical&&cover.hero==primary&&
                cover.Capacity()==horizontal*vertical-(primary?3:0)&&same(window.RootBounds(folder.key),rect),
                "Collapsed folder changed its footprint or reserve for the primary icon");
            auto first=cover.Cell(0);
            expect(primary?(first.right-first.left)>2*cover.tile:std::abs(first.right-first.left-cover.tile)<.001f,
                "Only the primary style should give the first item four compact slots");
            bool cells = true;
            for (int i = 0; i < cover.Capacity(); i++)
            {
                auto cell = cover.Cell(i);
                cells &= within(cell, cover.bounds) && cell.bottom <= cover.bounds.bottom + .001f;
                for (int j = 0; j < i; j++)
                {
                    auto other = cover.Cell(j);
                    cells &= cell.right <= other.left + .001f || cell.left >= other.right - .001f ||
                             cell.bottom <= other.top + .001f || cell.top >= other.bottom - .001f;
                }
            }
            expect(cells && within(cover.Caption(), grid)&&cover.Caption().top>cover.bounds.bottom,
                   "Folder cells/caption overlap or exceed the original bounds");
            expect(std::abs(cover.bounds.left-grid.left-step*(1-NativeCardGeometry::WidthRatio))<.001f&&std::abs(cover.bounds.top-grid.top-9*step/96)<.001f&&
                std::abs(grid.bottom-cover.bounds.bottom-(9+NativeCardGeometry::CaptionLine+NativeCardGeometry::CaptionGap)*step/96)<.001f,"Folder does not share fixed card grid insets and its caption lane");
            expect(same(window.NameBounds(folder, rect, false), cover.Caption()), "Caption edit/paint bounds diverged");
            bool preview = true;
            for (int i = 0; i < 4; i++)
                preview &= within(cover.Mini(i), cover.Corner());
            expect(preview && same(cover.Corner(), cover.Cell(cover.Capacity() - 1)),
                   "Expand cluster left the bottom-right function cell");
            int cap = cover.Capacity();
            expect(cover.MainCount(0) == 0 && cover.PreviewCount(0) == 0 && cover.VisibleCount(0) == 0,
                   "Empty folder lost its plus target");
            expect(cover.MainCount(cap - 1)==cap-1&&cover.PreviewCount(cap-1)==0&&cover.ExpandSlot(cap-1),
                "An unfilled cover lost its shortcut");
            expect(cover.MainCount(cap)==cap&&cover.PreviewCount(cap)==0&&!cover.ExpandSlot(cap),
                "An exactly filled folder hid or shrank its last file");
            expect(cover.MainCount(cap+1)==cap-1&&cover.PreviewCount(cap+1)==2&&cover.ExpandSlot(cap+1),
                "The overflow preview did not keep file order");
            expect(cover.PreviewCount(cap + 3) == 4 && cover.VisibleCount(1000) == cap + 3,
                   "Collapsed preview exceeded four icons or requested hidden items");
            app.model.boards.pop_back();
        }
    }
    return count;
}
