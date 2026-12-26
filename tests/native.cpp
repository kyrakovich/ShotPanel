// Synthetic fixtures only. No user clipboard reads, writes or global hotkeys.
#define SHOTPANEL_TEST
#include "../mods/shotpanel.wh.cpp"
#include <cassert>
using namespace shotpanel;
static com_ptr<IWICBitmap> surfaceBitmap(Imaging& codec, Canvas& canvas) {
    com_ptr<IWICBitmap> bitmap;
    GdiFlush();
    check_hresult(codec.factory->CreateBitmapFromHBITMAP(canvas.surface,nullptr,
                                        WICBitmapIgnoreAlpha,bitmap.put()));
    return bitmap;
}
static void shot(Imaging& codec, View& view, const fs::path& filename, UINT dpi=120) {
    view.c.dirty=true;
    view.render(456*dpi/96,540*dpi/96,dpi);
    auto bitmap=surfaceBitmap(codec,view.c);
    codec.save(bitmap.get(),filename);
}
static Entry sample(Imaging& codec,int i) {
    // All pixels are synthetic. No screenshots of the desktop or clipboard.
    Canvas card;
    card.prepare(800+i*8,390+i*5,96);
    constexpr Color palettes[]={0x255B74,0x35665F,0x73569B,0xA86141,0x345D97,0x795252};
    Color base=palettes[i%6];
    card.begin(base);
    card.fill({34,28,750,330},0x151C2B,18,.75f);
    card.text(L"STUDIO   /   0"+std::to_wstring(i+1),{65,40,400,40},20,0xBAE5FA,true);
    const wchar_t* names[]={L"Обложка",L"Палитра",L"Галерея",L"Типографика",L"Навигация",L"Каталог"};
    card.text(names[i%6],{64,90,399,93},55,0xFAFAFF,true);
    for(int k=0;k<3;k++) card.fill({68,206.f+k*35.f,280.f-35.f*k,11},0xD6E4FC,5,.85f-.19f*k);
    card.fill({456,59,289,269},base,17);
    card.fill({583.f+(i%3)*16,102,100,100},0xFFE6AC,50);
    card.fill({502,189.f+(i%3)*22,109,91},0x92D5FF,16,.91f);
    card.fill({592,171,103,103},0xABD8C4,52,.84f);
    card.end();
    auto pic=surfaceBitmap(codec,card);
    auto it=std::make_shared<Item>();
    it->type=Item::Type::File;
    it->stamp=1000-i;
    it->id=std::to_wstring(i);
    it->label=L"16:"+std::to_wstring(56-i*2);
    codec.thumbnail(*it,pic.get());
    return it;
}
static void checkGallery(Imaging& codec,const fs::path& root) {
    View v;
    auto text=std::make_shared<Item>();
    text->type=Item::Type::Text;
    text->label=L"17:01";
    text->content=text->preview=L"Макеты для встречи\nСначала обложка, затем палитра и каталог.";
    v.g.all.push_back(text);
    for(int i=0;i<10;i++)v.g.all.push_back(sample(codec,i));
    v.g.rebuild();
    assert(v.g.visible.size()==11 && v.g.pictures==10);
    shot(codec,v,root/L"gallery.png");
    for(int i:{3,1,5,2})v.g.toggle(v.g.all[i]);
    v.g.toggle(text);
    assert(v.g.selected.size()==4);
    assert(v.l.hit(v.g,false,63,97).action==Act::Card);
    assert(v.l.hit(v.g,false,400,493).action==Act::Copy);
    shot(codec,v,root/L"preview.png");
    shot(codec,v,root/L"small.png",96);
    shot(codec,v,root/L"large.png",192);
    v.g.move(2,0);
    assert(v.g.number(v.g.all[5])==1 && v.g.number(v.g.all[3])==2);
    v.g.toggle(v.g.all[3]);
    assert(v.g.number(v.g.all[1])==2);
    v.g.oldest=true;
    v.g.tab=1;
    v.g.rebuild();
    assert(v.g.visible.size()==10 && v.g.visible.front()==v.g.all.back());
    v.g.selectAll();
    assert(v.g.selected.size()==10 && v.g.selected[0]==v.g.all[5]);
    v.l.strip=v.l.maxStrip(v.g);
    shot(codec,v,root/L"select-all.png");
    v.g.tab=2;v.g.rebuild();
    assert(v.g.visible.size()==1 && v.g.visible[0]==text);
    v.g.reset();
    assert(v.g.all.size()==1 && v.g.visible.size()==1 && v.g.selected.empty());
    puts("Rendering, order, removal, reset, filters, selection and layout OK");
}
static void checkTransfer(const fs::path& root) {
    UniqueHandle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    History history(stop.value);
    auto temp = root/L"Temp";
    Job imports{Task::Import};
    imports.paths={root/L"preview.png", root/L"small.png", root/L"large.png"};
    Result images{};
    history.import(imports,images);
    assert(images.items.size()==3 && images.skipped==0);
    Job save{Task::Copy,2,{images.items[1],images.items[2],images.items[0]}};
    Result files{};
    history.resolve(save,files,temp);
    assert(files.paths.size()==3);
    UINT widths[]{456,912,570};
    auto data=fileDrop(files.paths);
    DROPFILES header{};
    memcpy(&header,data.data(),sizeof(header));
    assert(header.fWide && header.pFiles==sizeof(DROPFILES));
    const auto* name=reinterpret_cast<const wchar_t*>(data.data()+header.pFiles);
    puts("Constructing file drop");
    auto object=fileObject(files.paths);
    FORMATETC fmt{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium{};
    puts("Requesting OLE CF_HDROP");
    check_hresult(object->GetData(&fmt,&medium));
    HDROP drop=reinterpret_cast<HDROP>(medium.hGlobal);
    assert(DragQueryFileW(drop,0xffffffff,nullptr,0)==3);
    for(UINT i=0;i<3;i++){
        auto& file=files.paths[i];
        assert(file.native()==name);
        name+=wcslen(name)+1;
        assert(file.filename().native()==L"0"+std::to_wstring(i+1)+L".png");
        auto img=history.imaging.fileFrame(file.native());
        UINT w{},h{};
        check_hresult(img->GetSize(&w,&h));
        assert(w==widths[i] && h==save.items[i]->height);
        wchar_t shellPath[1024]{};
        DragQueryFileW(drop,i,shellPath,1024);
        assert(file.native()==shellPath);
    }
    assert(*name==0);
    ReleaseStgMedium(&medium);
    object=nullptr;
    auto batch=files.paths.front().parent_path();
    cleanBatches(temp);
    assert(fs::exists(files.paths.front()));
    auto old=nowTicks()-DayTicks*2;
    FILETIME when{DWORD(old),DWORD(old>>32)};
    auto age=[&](auto& p){
        UniqueHandle file{CreateFileW(p.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
        assert(SetFileTime(file.value,&when,nullptr,&when));
    };
    for(auto& file:files.paths)age(file);
    age(batch);
    cleanBatches(temp);
    assert(!fs::exists(batch));
    assert(!batchName(L"regular folder") && !numberedPng(L"notes.png"));
    puts("WIC import/export, CF_HDROP, OLE file order and age-based cleanup OK");
}

#include <psapi.h>
static void memory(const char* label) {
    PROCESS_MEMORY_COUNTERS_EX c{};
    GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c),sizeof(c));
    printf("%s: private=%.1f MiB, GDI=%lu, USER=%lu\n",label,double(c.PrivateUsage)/(1024*1024),
        GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS),GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS));
}
static void settle(unsigned ms) {
    auto until=GetTickCount64()+ms;
    do{
        pumpApartment();
        if(GetTickCount64()>=until)break;
        MsgWaitForMultipleObjectsEx(0,nullptr,10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }while(true);
    GdiFlush();
}
static void checkUi(Imaging& codec,HANDLE stop) {
    using Clock=std::chrono::steady_clock;
    Ui panel;
    panel.create(GetModuleHandleW(nullptr),stop);
    auto h=panel.window;
    assert(h && !IsWindowVisible(h));
    assert(!panel.listening && !panel.fallback && !panel.shortcut.active);
    auto& v=panel.v;
    auto text=std::make_shared<Item>();
    text->type=Item::Type::Text;
    text->label=L"12:34";
    text->content=L"Строка 1\r\nСтрока 2\r\nБуфер 😀\t123";
    text->preview=text->content;
    v.g.all.push_back(text);
    for(int i=0;i<24;i++){
        auto item=std::make_shared<Item>(*sample(codec,i));
        item->type=Item::Type::Bitmap;
        v.g.all.push_back(item);
    }
    v.g.rebuild();
    panel.valid=true;
    panel.sequence=panel.testSequence;
    memory("25 synthetic items");
    auto start=Clock::now();
    panel.toggle();
    double first=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    assert(panel.shown && IsWindowVisible(h));
    assert(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOPMOST);
    assert(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW);
    assert(panel.requests==0);
    RECT r{};
    GetWindowRect(h,&r);
    MONITORINFO info{sizeof(info)};
    assert(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&info));
    assert(r.left>=info.rcWork.left && r.top>=info.rcWork.top &&
           r.right<=info.rcWork.right && r.bottom<=info.rcWork.bottom);
    assert(v.c.surface && !v.c.dirty);
    HBITMAP surface=v.c.surface;
    Entry item=v.g.all[1];
    const auto* pixels=item->thumb.bytes.data();
    settle(600);
    memory("first show after Windows initialization");
    bool top=panel.exposed();
    if(top)SendMessageW(h,ToggleMsg,0,0);else panel.hide();
    assert(!IsWindowVisible(h) && !panel.shown);
    settle(400);
    memory("first hide");
    std::array<double,20> times{};
    unsigned toggles=top;
    for(auto& ms:times) {
        start=Clock::now();
        SendMessageW(h,ToggleMsg,0,0);
        ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        assert(IsWindowVisible(h) && v.c.surface==surface && !v.c.dirty);
        if(panel.exposed()){
            SendMessageW(h,ToggleMsg,0,0);
            ++toggles;
        }else panel.hide();
        assert(!IsWindowVisible(h) && !panel.shown);
        assert(panel.requests==0 && v.g.all.size()==25 && v.g.all[1]==item);
        assert(v.g.all[1]->thumb.bytes.data()==pixels && !v.c.dirty);
        pumpApartment();
    }

    std::sort(times.begin(),times.end());
    printf("Window first=%.2f ms, warm median=%.2f ms, p95=%.2f ms. Full toggles=%u/21. Refresh=0.\n",
            first,times[10],times[18],toggles);
    assert(toggles==21);
    settle(200);
    memory("20 warm opens");
    DWORD gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    DWORD user=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
    for(int batch=0;batch<3;batch++){
        for(int i=0;i<30;i++){
            panel.toggle(); assert(panel.shown);
            panel.toggle(); assert(!panel.shown);
            pumpApartment();
        }
        settle(150);
        memory("30 more cycles");
    }
    assert(panel.requests==0);
    assert(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=gdi+2);
    assert(GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS)<=user+3);
    panel.show();
    panel.press(300,112);panel.release(300,112);
    panel.press(160,220);panel.release(160,220);
    assert(v.g.selected.size()==2 && v.g.selected[0]==item);
    auto y=v.l.bottom(v.g)+18;
    panel.press(34,y);panel.motion(108,y);panel.release(108,y);
    assert(v.g.selected.size()==2 && v.g.selected[1]==item);
    panel.textToClipboard(text);
    assert(panel.shown && v.g.selected.size()==2);
    panel.refresh();
    assert(panel.pendingRefresh && !panel.busy);
    panel.act({Act::All});
    assert(v.g.selected.size()==24);
    panel.act({Act::Clear});
    panel.act({Act::Texts});
    assert(v.g.visible.size()==1);
    panel.preview(text);
    assert(IsWindowVisible(panel.edit) && GetWindowTextLengthW(panel.edit)==int(text->content.size()));
    MSG esc{panel.edit,WM_KEYDOWN,VK_ESCAPE};
    assert(panel.keyboard(esc));
    assert(!v.preview && !IsWindowVisible(panel.edit) && !GetWindowTextLengthW(panel.edit));
    panel.hide();
    assert(!v.g.tab && v.g.visible.size()==25 && !v.preview);
    ++panel.testSequence;
    panel.show();
    assert(panel.requests==1 && panel.busy==Task::Refresh);
    Result stale{Task::Refresh,panel.generation};
    stale.items.push_back(text);
    panel.hide();
    panel.complete(stale);
    assert(!panel.busy && v.g.all.size()==25 && panel.worker.pending.empty());
    panel.show();
    Result fresh{Task::Refresh,panel.generation};
    fresh.sequence=panel.testSequence;
    fresh.items={item,text};
    panel.complete(fresh);
    assert(v.g.all.size()==2 && panel.valid);
    SendMessageW(h,WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK,0);
    assert(!panel.shown && !panel.valid && v.g.all.empty() && !v.c.surface);
    panel.cacheMinutes=0;
    panel.valid=true;panel.sequence=panel.testSequence;
    v.g.all={text,item};v.g.rebuild();
    panel.show();
    panel.hide();
    assert(!panel.valid && v.g.all.empty() && !v.c.surface);
    panel.cacheMinutes=5;
    panel.valid=true;panel.sequence=panel.testSequence;
    v.g.all={text,item};v.g.rebuild();
    panel.show();
    panel.hide();
    assert(panel.valid);
    panel.timer(Expire);
    assert(!panel.valid && v.g.all.empty() && !v.c.surface);
    // Real STA worker with synthetic images in a test-only export directory.
    auto root=fs::absolute(L"build/test-results").lexically_normal();
    panel.valid=true; panel.sequence=panel.testSequence;
    panel.worker.start(h,root/L"Temp");
    panel.show();
    panel.begin({Task::Import,0,{},{root/L"small.png",root/L"large.png"}});
    auto awaitJob=[&]{
        auto until=GetTickCount64()+6000;
        while(panel.busy && GetTickCount64()<until)settle(20);
        assert(!panel.busy && !panel.failed);
    };
    awaitJob();
    assert(v.g.pictures==2 && panel.shown);
    panel.preview(v.g.all.front());
    awaitJob();
    assert(v.preview && v.full.w && v.full.h);
    panel.back();
    panel.preview(v.g.all.back());
    panel.hide();
    settle(80);
    assert(!panel.busy && !v.preview && v.g.all.empty() && !panel.shown);
    panel.close();
    assert(!IsWindow(h) && !panel.worker.thread.joinable());
    puts("Window, input, cache lifetime, changed sequence, stale result, session lock and teardown OK");
}

int main() {
    // A non-interactive test desktop keeps the flyout from stealing focus.
    auto original=GetThreadDesktop(GetCurrentThreadId());
    auto name=L"ShotPanelTest-"+std::to_wstring(GetCurrentProcessId());
    auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop || !SetThreadDesktop(desktop)){puts("Cannot create isolated test desktop");return 3;}
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    check_hresult(OleInitialize(nullptr));
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    int status=0;
    try {
        auto root=fs::absolute(L"build/test-results").lexically_normal();
        fs::create_directories(root);
        UniqueHandle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        Imaging codec(stop.value);
        checkGallery(codec,root);
        checkTransfer(root);
        checkUi(codec,stop.value);
    } catch (const winrt::hresult_error& e) {
        printf("ERROR: %08lx\n",(unsigned long)e.code().value);
        status=2;
    }
    winrt::uninit_apartment();
    OleUninitialize();
    if(SetThreadDesktop(original))CloseDesktop(desktop);
    return status;
}
