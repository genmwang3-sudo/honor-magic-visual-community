using System.IO;
using System.Text.Json;
namespace MagicCommunity;

internal static class DesktopOrganizerTests
{
    internal static object Run(string root)
    {
        var checks=new List<object>();void Check(string name,Action test){test();checks.Add(new{name,pass=true});}
        void Expect(bool pass,string why){if(!pass)throw new InvalidDataException(why);}
        const string Desk=@"C:\Users\fixture\Desktop",Card="card:0123456789abcdef0123456789abcdef";
        var projection=new AccessoryProjection(14,76,96,96,1,14,9);
        DesktopItem Item(string name,bool folder=false)=>new(){Name=name,Target=Path.Combine(Desk,name),IsFolder=folder};
        DesktopItem Virtual(string name,string id)=>new(){Name=name,Target="::"+id,IsVirtual=true};
        Board Screen(bool paged,params DesktopItem[] items)
        {
            var board=new Board{Id="one",Name="主屏",RootItems=[..items]};
            DesktopPages.Initialize(new LayoutState{SchemaVersion=6,Boards=[board]},board,projection,paged);
            return board;
        }
        string[] Names(Board board,string name)=>board.Boxes.Single(box=>box.Name==name).Items.Select(item=>item.Name).ToArray();
        void Conserved(Board before,Board after)
        {
            string[] Targets(Board board)=>board.RootItems.Concat(board.Boxes.SelectMany(box=>box.Items)).Select(item=>item.Target).OrderBy(target=>target,StringComparer.OrdinalIgnoreCase).ToArray();
            Expect(Targets(before).SequenceEqual(Targets(after),StringComparer.OrdinalIgnoreCase),"items were lost or duplicated");
            DesktopGridActions.Validate(after);
        }
        Check("shortcuts and launchers collect into 应用 while a folder shortcut stays a folder",()=>{
            var before=Screen(true,Item("微信.lnk"),Item("备忘.url"),Item("Word (64位).lnk"),Item("服务.msc"),Item("客户门户.appref-ms"),Item("下载.lnk",true),Item("照片.jpg"));
            string untouched=DesktopGridLayout.Stamp(before);
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(Names(result.Board,"应用").SequenceEqual(["微信.lnk","备忘.url","Word (64位).lnk","服务.msc","客户门户.appref-ms"]),"应用 membership changed");
            Expect(Names(result.Board,"文件夹").SequenceEqual(["下载.lnk"]),"folder shortcut counted as an application");
            Expect(Names(result.Board,"图片").SequenceEqual(["照片.jpg"]),"generic photo stem named a group");
            Expect(result.MovedCount==7&&result.CreatedFolders==3&&result.ReusedFolders==0&&result.Board.RootItems.Count==0,"counts");
            Conserved(before,result.Board);Expect(DesktopGridLayout.Stamp(before)==untouched,"original board mutated");
        });
        Check("related names group across file types and skip leading numbers",()=>{
            var before=Screen(true,Item("毕业论文_初稿.docx"),Item("毕业论文_修改.pdf"),Item("毕业论文_答辩.pptx"),Item("report_2026_01.xlsx"),Item("report_2026_02.docx"),Item("01_合同.docx"),Item("02_合同.pdf"));
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(Names(result.Board,"毕业论文").Length==3&&Names(result.Board,"report").Length==2&&Names(result.Board,"合同").Length==2,"related groups missing");
            Expect(result.Board.Boxes.Select(box=>box.Name).SequenceEqual(["report","合同","毕业论文"]),"related groups are not in stable name order");
            Expect(result.CreatedFolders==3&&result.MovedCount==7,"counts");Conserved(before,result.Board);
        });
        Check("generic and auto-generated stems never name a group",()=>{
            var before=Screen(true,Item("微信图片_20260101.png"),Item("微信图片_20260102.jpg"),Item("新建文件夹",true),Item("新建文件夹 (1)",true),Item("DSCN1234.JPG"),Item("DSCN1235.JPG"),Item("未命名.txt"),Item("未命名 (1).txt"),Item("屏幕截图 2026-01-01 123456.png"),Item("QQ截图20260101120000.png"),Item("IMG_1234.JPG"),Item("IMG_5678.JPG"));
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(new SortedSet<string>(result.Board.Boxes.Select(box=>box.Name),StringComparer.Ordinal).SetEquals(["图片","文档","文件夹"]),"a generic stem named a group");
            Expect(Names(result.Board,"图片").Length==8&&Names(result.Board,"文档").Length==2&&Names(result.Board,"文件夹").Length==2,"bucket membership");
            Conserved(before,result.Board);
        });
        Check("files without separators group by a long shared prefix",()=>{
            var before=Screen(true,Item("合同甲方.docx"),Item("合同乙方.pdf"),Item("年度报告2024.xlsx"),Item("年度报告2025.xlsx"),Item("TemperatureLog1.xlsx"),Item("TemperatureLog2.xlsx"),Item("视频剪辑教程1.mp4"),Item("视频剪辑教程2.mp4"),Item("报表.docx"));
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(Names(result.Board,"合同").Length==2&&Names(result.Board,"年度报告").Length==2&&Names(result.Board,"TemperatureLog").Length==2&&Names(result.Board,"视频剪辑教程").Length==2,"shared-prefix groups missing");
            Expect(Names(result.Board,"文档").SequenceEqual(["报表.docx"]),"unrelated file joined a group");
            Conserved(before,result.Board);
        });
        Check("remaining files fall into type buckets in a fixed order",()=>{
            var before=Screen(true,Item("合同.pdf"),Item("预算.xlsx"),Item("幻灯.pptx"),Item("假期.jpg"),Item("专辑.mp3"),Item("备份.zip"),Item("脚本.ps1"),Item("安装.msi"),Item("数据.dat"),Item("资料",true));
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(result.Board.Boxes.Select(box=>box.Name).SequenceEqual(["文件夹","文档","表格与演示","图片","音视频","压缩包","代码与配置","安装包","其他文件"]),"bucket order");
            Expect(result.Board.Boxes.All(box=>box.Columns==2&&box.Rows==2)&&result.Board.Boxes.Sum(box=>box.Items.Count)==10&&Names(result.Board,"表格与演示").SequenceEqual(["预算.xlsx","幻灯.pptx"]),"bucket membership or size");
            Expect(result.CreatedFolders==9&&result.MovedCount==10,"counts");Conserved(before,result.Board);
        });
        Check("virtual icons, cards and existing folders stay put and a same-name folder is reused",()=>{
            var board=new Board{Id="one",Name="主屏",RootItems=[Virtual("此电脑","pc"),Virtual("回收站","bin"),Item("新软件.exe"),Item("记事本.lnk"),Item("风景.png"),Item("report_1.docx"),Item("report_2.docx")],
                Boxes=[new(){Id="apps",Name="应用",Items=[Item("旧软件.exe"),Item("旧快捷.lnk")]},new(){Id="report",Name="Report",Items=[Item("report_2025.xlsx")]}],
                Cards=[new(){Id="0123456789abcdef0123456789abcdef",Type="system.clock",Columns=2,Rows=2,Settings=JsonSerializer.SerializeToElement(new{})}]};
            DesktopPages.Initialize(new LayoutState{SchemaVersion=5,Boards=[board]},board,projection,true);
            DesktopGridActions.Place(board,"folder:apps",10,6);DesktopGridActions.Place(board,"folder:report",6,6);DesktopGridActions.Place(board,Card,0,0);
            string[] pinned=["folder:apps","folder:report",Card,DesktopGridActions.ItemKey(board.RootItems[0]),DesktopGridActions.ItemKey(board.RootItems[1])];
            var before=DesktopGridLayout.Copy(board);
            var result=DesktopOrganizer.Organize(board,projection);
            Expect(result.Board.RootItems.Select(item=>item.Name).SequenceEqual(["此电脑","回收站"]),"virtual icons moved");
            Expect(result.Board.Boxes.Select(box=>box.Id).Take(2).SequenceEqual(["apps","report"])&&result.Board.Boxes.Count==3&&result.Board.Boxes[^1].Name=="图片","existing folders reordered or a same-name folder duplicated: "+string.Join(",",result.Board.Boxes.Select(box=>box.Id+":"+box.Name+"("+box.Items.Count+")")));
            Expect(Names(result.Board,"应用").SequenceEqual(["旧软件.exe","旧快捷.lnk","新软件.exe","记事本.lnk"])&&Names(result.Board,"Report").SequenceEqual(["report_2025.xlsx","report_1.docx","report_2.docx"]),"same-name folders not reused in place");
            Expect(pinned.All(key=>result.Board.Grid!.Placements[key]==before.Grid!.Placements[key]),"a pinned placement moved");
            Expect(result.MovedCount==5&&result.ReusedFolders==2&&result.CreatedFolders==1,"counts");
            Conserved(before,result.Board);
        });
        Check("a new folder takes the cells the collected items vacated",()=>{
            // Every cell is placed. Row-major placement puts the four loose images at (5,5)-(6,6); the rest are virtual icons.
            var images=new Queue<DesktopItem>([Item("a.png"),Item("b.png"),Item("c.png"),Item("d.png")]);
            int[] holes=[75,76,89,90];
            var items=Enumerable.Range(0,126).Select(i=>holes.Contains(i)?images.Dequeue():Virtual("icon"+i,$"{i}")).ToArray();
            var before=Screen(true,[..items]);
            var result=DesktopOrganizer.Organize(before,projection);
            var box=result.Board.Boxes.Single();
            Expect(box.Name=="图片"&&box.Items.Count==4,"image bucket");
            Expect(result.Board.Pages!.Count==1&&result.Board.Grid!.Placements[DesktopGridActions.FolderKey(box)]==new GridRect(5,5,2,2),"new folder ignored the vacated cells");
            Conserved(before,result.Board);
        });
        Check("a full page never loses a folder",()=>{
            // 125 placed virtual icons leave one cell; a single freed cell cannot hold a 2×2 folder.
            var items=Enumerable.Range(0,125).Select(i=>Virtual("icon"+i,$"{i}")).Append(Item("新软件.exe")).ToArray();
            var before=Screen(true,items);
            var result=DesktopOrganizer.Organize(before,projection);
            var box=result.Board.Boxes.Single();
            Expect(box.Name=="应用"&&result.Board.Pages!.Count==2&&DesktopPages.Position(result.Board,DesktopGridActions.FolderKey(box))==new GridRect(0,0,2,2)&&result.Board.Unplaced.Count==0,"paged screen did not gain a page for the folder");
            Conserved(before,result.Board);
            var single=Screen(false,items);
            var recoverable=DesktopOrganizer.Organize(single,projection);
            var pending=recoverable.Board.Boxes.Single();
            Expect(recoverable.Board.Pages!.Count==1&&recoverable.Board.Unplaced.Count==1&&recoverable.Board.Unplaced.ContainsKey(DesktopGridActions.FolderKey(pending)),"single-page screen lost the folder");
            Conserved(single,recoverable.Board);
        });
        Check("the 100-box limit keeps the layout saveable",()=>{
            var board=new Board{Id="one",Name="主屏",RootItems=[Item("a.exe"),Item("note_1.docx"),Item("note_2.docx"),Item("y.pdf")],Boxes=Enumerable.Range(0,99).Select(i=>new Box{Id="box"+i,Name="盒"+i,Items=[Item("旧"+i+".docx")]}).ToList()};
            DesktopPages.Initialize(new LayoutState{SchemaVersion=6,Boards=[board]},board,projection,true);
            var before=DesktopGridLayout.Copy(board);
            var result=DesktopOrganizer.Organize(board,projection);
            Expect(result.Board.Boxes.Count==100&&result.Board.Boxes[^1].Name=="应用"&&Names(result.Board,"应用").SequenceEqual(["a.exe"]),"application folder missing");
            Expect(result.Board.RootItems.Select(item=>item.Name).SequenceEqual(["note_1.docx","note_2.docx","y.pdf"])&&result.Board.RootItems.All(item=>DesktopPages.Position(result.Board,DesktopGridActions.ItemKey(item))==DesktopPages.Position(before,DesktopGridActions.ItemKey(item))),"items that did not fit moved");
            Expect(result.MovedCount==1&&result.CreatedFolders==1,"counts");Conserved(before,result.Board);
        });
        Check("Ctrl+Z restores the previous layout exactly",()=>{
            var controller=new AppController(Path.Combine(root,"organize-session-"+Guid.NewGuid().ToString("N")));
            var board=new Board{Id="organize-fixture",Name="主屏",RootItems=[Virtual("此电脑","pc"),Item("微信.lnk"),Item("毕业论文_初稿.docx"),Item("毕业论文_修改.pdf"),Item("风景.png")],Boxes=[new(){Id="keep",Name="保留",Items=[Item("旧文档.docx")]}]};
            DesktopPages.Initialize(new LayoutState{SchemaVersion=5,Boards=[board]},board,projection,true);
            controller.Commit(state=>{state.Boards.Add(board);state.SchemaVersion=Math.Max(6,state.SchemaVersion);},"Fixture");
            Board Live()=>controller.State.Boards.Single(b=>b.Id=="organize-fixture");
            var before=DesktopGridLayout.Copy(Live());string stamp=DesktopGridLayout.Stamp(before);var undo=new DesktopLayoutUndo();
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(result.MovedCount==4&&result.CreatedFolders==3,"fixture was not organized");
            controller.Commit(state=>state.Boards[state.Boards.FindIndex(b=>b.Id=="organize-fixture")]=result.Board,"一键整理");
            undo.Push(before,Live());
            Expect(DesktopGridLayout.Stamp(Live())!=stamp,"organize changed nothing");
            Expect(undo.Undo(controller,"organize-fixture")&&stamp==DesktopGridLayout.Stamp(Live()),"undo did not restore the layout");
        });
        Check("a desktop without loose items is left untouched",()=>{
            var before=Screen(true,Virtual("此电脑","pc"),Virtual("回收站","bin"));
            var result=DesktopOrganizer.Organize(before,projection);
            Expect(result.MovedCount==0&&result.CreatedFolders==0&&result.ReusedFolders==0&&DesktopGridLayout.Stamp(result.Board)==DesktopGridLayout.Stamp(before),"empty desktop changed");
        });
        Check("legacy single-grid boards are organized too",()=>{
            var legacy=new Board{Id="legacy",Grid=new(){Columns=14,Rows=9,NativeInitialized=true,Bounded=true},RootItems=[Item("a.exe"),Item("b.png")]};
            DesktopGridActions.ReconcileBoard(legacy);
            var result=DesktopOrganizer.Organize(legacy,projection);
            Expect(result.CreatedFolders==2&&result.Board.RootItems.Count==0&&result.Board.Grid!.Placements.Count==2,"legacy board not organized");
            Conserved(legacy,result.Board);
        });
        Check("topic extraction follows the documented rules",()=>{
            string? Topic(string name)=>DesktopOrganizer.ExtractTopic(Item(name));
            Expect(Topic("毕业论文_初稿.docx")=="毕业论文"&&Topic("公司 A-2026 报告.docx")=="公司"&&Topic("2026_计划.docx")=="计划"&&Topic("合同_副本_北京.docx")=="合同","first-segment rule");
            Expect(Topic("新建 文本文档.txt") is null&&Topic("微信图片 2026-01-01.png") is null&&Topic("v1_说明.docx") is null&&Topic("2026_01_02.xlsx") is null,"generic or numeric segments accepted");
            Expect(Topic("report_2026_01.xlsx") is null&&Topic("项目计划_v2.pptx") is null&&Topic("新建文件夹") is null,"single-segment names given a first-segment topic");
            Expect(DesktopOrganizer.Stem(Item("报告 2026-01-01 - 副本 (2).docx"))=="报告"&&DesktopOrganizer.Stem(Item("演示_v2.3.pptx"))=="演示","trailing noise not removed");
            Expect(DesktopOrganizer.TypeOf(Item("镜像.iso"))=="压缩包"&&DesktopOrganizer.TypeOf(Item("矢量.ai"))=="图片"&&DesktopOrganizer.TypeOf(Item("主题.key"))=="表格与演示"&&DesktopOrganizer.TypeOf(Item("数据.dat"))=="其他文件"&&DesktopOrganizer.TypeOf(Item("归档.zip",true))=="文件夹"&&DesktopOrganizer.TypeOf(Item("README"))=="其他文件","type buckets");
            Expect(!DesktopOrganizer.IsApplication(Item("下载.lnk",true))&&DesktopOrganizer.IsApplication(Item("服务.msc")),"application rule");
            string emoji=new string('a',23)+"😀尾部";
            Expect(DesktopOrganizer.FolderName("毕业论文")=="毕业论文"&&DesktopOrganizer.FolderName(emoji).Length==23&&DesktopOrganizer.FolderName(new string('a',40)).Length==24,"folder name truncation");
            var lengthy=new Board{Id="one",Name="主屏",RootItems=[Item(new string('一',26)+"_1.docx"),Item(new string('一',26)+"_2.pdf")]};
            var truncated=DesktopOrganizer.Organize(lengthy,projection);
            Expect(truncated.Board.Boxes.Single().Name==new string('一',24)&&truncated.Board.Boxes.Single().Items.Count==2&&truncated.MovedCount==2,"long topic not truncated between characters");
            string rockets="A"+string.Concat(Enumerable.Repeat("🚀",12))+"计划";
            var split=new Board{Id="one",Name="主屏",RootItems=[Item(rockets+"_1.docx"),Item(rockets+"_2.pdf")]};
            var safe=DesktopOrganizer.Organize(split,projection);
            Expect(safe.Board.Boxes.Single().Name==rockets[..23]&&safe.Board.Boxes.Single().Items.Count==2,"topic cut inside a surrogate pair");
        });
        Check("new folders pick initial size based on item count",()=>{
            var small=Enumerable.Range(1,4).Select(i=>Item($"s{i}.png")).ToArray();
            var medium=Enumerable.Range(1,6).Select(i=>Item($"m{i}.pdf")).ToArray();
            var large=Enumerable.Range(1,10).Select(i=>Item($"l{i}.exe")).ToArray();
            var board=Screen(true,[..small,..medium,..large]);
            var result=DesktopOrganizer.Organize(board,projection);
            var img=result.Board.Boxes.Single(b=>b.Name=="图片");
            var doc=result.Board.Boxes.Single(b=>b.Name=="文档");
            var apps=result.Board.Boxes.Single(b=>b.Name=="应用");
            Expect((img.Columns,img.Rows)==(2,2),"4 items should be 2x2");
            Expect((doc.Columns,doc.Rows)==(4,2),"6 items should be 4x2");
            Expect((apps.Columns,apps.Rows)==(4,4),"10 items should be 4x4");
            Conserved(board,result.Board);
        });
        return new{allPass=true,checks,scope="Owned in-memory layout fixtures only; no real desktop files, clipboard, settings or layout touched."};
    }
}
