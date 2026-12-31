#include "platform/windows/dock/launchpad_window.h"
#include "platform/windows/lume_window_ids.h"
#include <objbase.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <chrono>
#include <stdexcept>

using namespace lume::platform::windows;
using lume::dock::Entry;
namespace {
void Check(bool ok,const char* reason){if(!ok){std::cerr<<"FAIL: "<<reason<<'\n';std::exit(1);}}
void Pump(DWORD ms=0){
    const auto end=GetTickCount64()+ms;
    do{
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            TranslateMessage(&m);DispatchMessageW(&m);
            // A slow animation can queue the next frame before dispatch returns.
            // Stop in time to reverse the close even when the queue never empties.
            if(ms&&GetTickCount64()>=end)return;
        }
        if(ms)Sleep(2);
    }
    while(GetTickCount64()<end);
}
// Fixture-only: user activity must not dismiss synthetic pointer sequences.
WNDPROC original=nullptr;
bool sampleFrames=false;
std::vector<double> frameCosts;
LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_ACTIVATEAPP&&!w)return 0;
    const auto begin=std::chrono::steady_clock::now();
    const auto result=CallWindowProcW(original,window,message,w,l);
    if(sampleFrames&&message==WM_APP+0x7a5)
        frameCosts.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count());
    return result;
}
LaunchpadWindow::Layout Layout(LaunchpadWindow& pad,bool collection=false){
    RECT r{};GetClientRect(pad.Handle(),&r);const float scale=GetDpiForWindow(pad.Handle())/96.f;
    return LaunchpadWindow::LayoutFor(r.right/scale,r.bottom/scale,collection);
}
LPARAM At(LaunchpadWindow& pad,float x,float y){
    const float scale=GetDpiForWindow(pad.Handle())/96.f;
    return MAKELPARAM(static_cast<int>(std::lround(x*scale)),static_cast<int>(std::lround(y*scale)));
}
void Click(LaunchpadWindow& pad,WidgetRect r){
    const auto at=At(pad,r.x+r.width/2,r.y+r.height/2);
    SendMessageW(pad.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,at);SendMessageW(pad.Handle(),WM_LBUTTONUP,0,at);
}
void Drag(LaunchpadWindow& pad,WidgetRect from,WidgetRect to,bool release=true){
    const float x=from.x+from.width/2,y=from.y+from.height/2;
    SendMessageW(pad.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,At(pad,x,y));
    for(int i=1;i<=24;++i){
        SendMessageW(pad.Handle(),WM_MOUSEMOVE,MK_LBUTTON,
            At(pad,x+(to.x+to.width/2-x)*i/24,y+(to.y+to.height/2-y)*i/24));Pump(4);
    }
    if(release)SendMessageW(pad.Handle(),WM_LBUTTONUP,0,At(pad,to.x+to.width/2,to.y+to.height/2));
}
void SaveFrame(LaunchpadWindow& pad,const wchar_t* name){
    wchar_t directory[32768]{};
    if(!GetEnvironmentVariableW(L"LUME_COLLECTION_PREVIEW",directory,32768))return;
    // Retained production foreground, with premultiplied BGRA and alpha intact.
    // This is an offscreen content image, not a capture of desktop glass.
    const auto frame=pad.ContentSnapshot();
    Check(frame.width&&frame.height&&frame.pixels.size()==static_cast<std::size_t>(frame.width)*frame.height,
          "preview has a complete retained foreground bitmap");
    BITMAPV4HEADER info{};info.bV4Size=sizeof(info);info.bV4Width=static_cast<LONG>(frame.width);
    info.bV4Height=-static_cast<LONG>(frame.height);info.bV4Planes=1;info.bV4BitCount=32;
    info.bV4V4Compression=BI_BITFIELDS;info.bV4SizeImage=static_cast<DWORD>(frame.pixels.size()*sizeof(std::uint32_t));
    info.bV4RedMask=0x00ff0000;info.bV4GreenMask=0x0000ff00;info.bV4BlueMask=0x000000ff;info.bV4AlphaMask=0xff000000;
    info.bV4CSType=LCS_sRGB;
    BITMAPFILEHEADER header{};header.bfType=0x4d42;header.bfOffBits=sizeof(header)+sizeof(info);
    header.bfSize=header.bfOffBits+info.bV4SizeImage;
    std::filesystem::create_directories(directory);
    std::ofstream file(std::filesystem::path(directory)/name,std::ios::binary);
    file.write(reinterpret_cast<const char*>(&header),sizeof(header));
    file.write(reinterpret_cast<const char*>(&info),sizeof(info));
    file.write(reinterpret_cast<const char*>(frame.pixels.data()),static_cast<std::streamsize>(frame.pixels.size()*sizeof(std::uint32_t)));
    Check(static_cast<bool>(file),"retained foreground preview is written completely");
}
struct DesktopEvents {
    HWND owner=nullptr;
    UINT changed=0;
    unsigned registrations=0,cancellations=0;
    std::weak_ptr<int> subscription;
    LaunchpadPorts::DesktopWatch Watch(){
        return [this](HWND hwnd,UINT message){
            Check(!owner&&subscription.expired()&&IsWindow(hwnd)&&message,"one live desktop subscription");
            const auto token=std::make_shared<int>(0);
            subscription=token;
            owner=hwnd;changed=message;++registrations;
            return [this,hwnd,token]{
                Check(owner==hwnd&&subscription.lock()==token,"cancel the active subscription exactly once");
                owner=nullptr;++cancellations;
            };
        };
    }
    bool Notify()const{return owner&&PostMessageW(owner,changed,0,0);}
    bool Idle()const{return !owner&&subscription.expired()&&registrations==cancellations;}
};
void CheckHiddenFrames(){
    // Only the drawing canvas can keep this synthetic icon alive between paints.
    std::weak_ptr<const WidgetBitmap> icon;
    DesktopEvents events;
    LaunchpadPorts ports;
    ports.watchDesktop=events.Watch();
    ports.entries=[] {return std::vector<Entry>{{"C:\\Fixture\\app.exe","App",false}};};
    ports.icon=[&](const std::string&){
        auto image=std::make_shared<WidgetBitmap>(WidgetBitmap{32,32,std::vector<std::uint32_t>(32*32,0xff40a0ee)});
        icon=image;
        return image;
    };
    LaunchpadWindow pad(GetModuleHandleW(nullptr),std::move(ports));
    constexpr auto edge=lume::dock::Edge::Bottom;
    Check(pad.Prepare({},false,edge,true),"hidden launchpad prepares");
    Check(!events.registrations,"hidden preparation does not subscribe");
    const HWND owner=pad.Handle(),edit=pad.SearchHandle();
    Check(owner&&edit&&!IsWindowVisible(owner)&&!IsWindowVisible(edit)&&pad.PageEntries().size()==1&&
          icon.expired()&&pad.ContentSnapshot().pixels.empty(),"initial preparation keeps input and inventory without panel frames");
    Check(pad.Show({},false,edge,true),"first show after hidden prepare");
    pad.Settle();
    const auto width=pad.ContentSnapshot().width;
    Check(width&&!icon.expired()&&pad.SearchHandle()==edit,"first show rebuilds the foreground and reuses the native edit");
    pad.Hide();pad.Settle();
    Check(!icon.expired()&&!pad.Visible(),"completed close keeps a short reuse interval");
    Check(pad.Show({},false,edge,true),"reopen before queued rewarm");
    pad.Settle();Pump(50);
    constexpr UINT_PTR frameReleaseTimer=0x7a8;
    SendMessageW(owner,WM_TIMER,frameReleaseTimer,0);
    Check(pad.Visible()&&!icon.expired()&&pad.ContentSnapshot().width==width,"stale timer and rewarm leave reopened content intact");
    SendMessageW(owner,WM_DPICHANGED,0,0);
    Pump(50);
    SendMessageW(owner,WM_TIMER,frameReleaseTimer,0);
    Check(!pad.Visible()&&!icon.expired(),"a queued timer from the previous close cannot expire the next interval");
    const auto deadline=GetTickCount64()+2500;
    while(!icon.expired()&&GetTickCount64()<deadline)Pump(20);
    Check(icon.expired()&&pad.ContentSnapshot().pixels.empty()&&pad.SearchHandle()==edit&&IsWindow(edit),
          "idle close releases the canvas and bitmap after rewarm but preserves the edit");
    Check(events.Idle()&&events.registrations==2&&!events.Notify(),"idle rewarm leaves no desktop subscription");
    Check(pad.SetAppearance(80,100)&&pad.Show({},false,edge,true),"resize and reopen after idle release");
    pad.Settle();
    RECT client{};GetClientRect(owner,&client);
    const auto frame=pad.ContentSnapshot();
    Check(frame.width==static_cast<unsigned>(client.right)&&frame.height==static_cast<unsigned>(client.bottom)&&
          frame.pixels.size()==static_cast<std::size_t>(frame.width)*frame.height&&!icon.expired(),
          "recreated pixels cover the current window");
    pad.Hide();pad.Settle();pad.Stop();Pump(30);
    Check(!pad.Handle()&&!pad.SearchHandle()&&icon.expired()&&pad.ContentSnapshot().pixels.empty(),
          "stop releases immediately with rewarm and frame expiry pending");
    Check(pad.Show({},false,edge,true),"show after stop");
    pad.Settle();pad.Hide();pad.Settle();
    Check(!icon.expired()&&DestroyWindow(pad.Handle()),"destroy hidden owner before frame expiry");
    Check(!pad.Handle()&&icon.expired()&&pad.ContentSnapshot().pixels.empty(),
          "destroying the timer owner also releases its hidden frames");
    pad.Stop();
    Check(events.Idle(),"hidden frame test releases every subscription");
}
void CheckDesktopNotifications(){
    DesktopEvents events;
    unsigned reads=0;
    LaunchpadPorts ports;
    ports.watchDesktop=events.Watch();
    ports.entries=[&]{++reads;return std::vector<Entry>{};};
    const auto show=[](LaunchpadWindow& pad){
        Check(pad.Show({},false,lume::dock::Edge::Bottom,true),"notification fixture opens");
        pad.Settle();
    };
    LaunchpadWindow other(GetModuleHandleW(nullptr),ports);
    Check(other.Prepare({},false,lume::dock::Edge::Bottom,true),"create an independent hidden notification owner");
    LaunchpadWindow pad(GetModuleHandleW(nullptr),ports);
    show(pad);show(pad);
    const auto owner=pad.Handle();
    const auto changed=events.changed;
    Check(events.owner==owner&&events.registrations==1,"repeated show reuses the same subscription");
    const auto previous=reads;
    SendMessageW(owner,changed,0,0);
    Check(SetPropW(owner,lume::window_ids::LayerSuppressedProp,reinterpret_cast<HANDLE>(1))!=FALSE,"suppress launchpad");
    SendMessageW(owner,WM_CANCELMODE,0,0);
    RemovePropW(owner,lume::window_ids::LayerSuppressedProp);
    SendMessageW(owner,changed,0,0);Pump(400);
    Check(!pad.Visible()&&reads==previous&&events.Idle(),"suppression cancels pending refresh and ignores later notifications");
    show(pad);
    constexpr UINT unrelated=WM_APP+0x4e2;
    Check(PostMessageW(owner,unrelated,0,0),"queue an unrelated message");
    Check(PostMessageW(other.Handle(),changed,0,0),"queue the same message for another instance");
    Check(events.Notify(),"queue a notification before reversing a close");
    pad.Hide();
    MSG pending{};
    Check(PeekMessageW(&pending,owner,unrelated,unrelated,PM_REMOVE)&&pending.message==unrelated,
          "cancellation preserves unrelated messages");
    Check(PeekMessageW(&pending,other.Handle(),changed,changed,PM_REMOVE)&&pending.hwnd==other.Handle(),
          "cancellation preserves another instance's queued notification");
    other.Stop();
    show(pad);
    const auto afterReopen=reads;
    Pump(400);
    Check(events.owner==owner&&reads==afterReopen,"an old queued notification cannot refresh a new subscription");
    Check(events.Notify()&&DestroyWindow(owner),"destroy with a queued notification");
    Check(events.Idle()&&!events.Notify(),"destroy immediately cancels the subscription");
    const auto atDestroy=reads;
    pad.Stop();pad.Stop();Pump(400);
    Check(!pad.Handle()&&reads==atDestroy,"stale notifications cannot refresh a destroyed owner");
    LaunchpadWindow replacement(GetModuleHandleW(nullptr),ports);
    show(replacement);
    const auto beforeRefresh=reads;
    Check(events.owner==replacement.Handle()&&events.Notify()&&events.Notify(),"send a synthetic burst to the new owner");
    Pump(400);
    Check(replacement.Visible()&&reads==beforeRefresh+1,"replacement owner coalesces and refreshes its synthetic inventory");
    PostQuitMessage(37);
    replacement.Stop();
    Check(PeekMessageW(&pending,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)&&pending.message==WM_QUIT&&pending.wParam==37,
          "cancellation preserves quit and its exit code");
    Check(events.Idle()&&events.registrations==4,"all four subscriptions were cancelled");
}
void CheckDesktopWatchFailures(){
    DesktopEvents events;
    unsigned attempts=0;
    LaunchpadWindow* active=nullptr;
    LaunchpadPorts ports;
    ports.entries=[] {return std::vector<Entry>{};};
    ports.watchDesktop=[&](HWND hwnd,UINT message)->std::function<void()>{
        if(++attempts==1)return {};
        if(attempts==2)throw std::runtime_error("subscription failed");
        auto cancel=events.Watch()(hwnd,message);
        return [&,cancel]{
            cancel();
            active->Stop();
            throw std::runtime_error("cancellation failed");
        };
    };
    LaunchpadWindow pad(GetModuleHandleW(nullptr),std::move(ports),LaunchpadWindow::Presentation::CollectionPopup);
    active=&pad;
    for(unsigned attempt=1;attempt<=3;++attempt){
        Check(pad.Show({},false,lume::dock::Edge::Bottom,true),"failed subscription does not prevent showing a popup");
        pad.Settle();
        Check(attempts==attempt&&(attempt<3?events.Idle():events.owner==pad.Handle()),"show retries only the injected source");
    }
    pad.Stop();pad.Stop();
    Check(!pad.Handle()&&events.Idle()&&events.cancellations==1,"reentrant throwing cancellation is disarmed before Stop");
}
void CheckDesktopWatchGenerations(){
    DesktopEvents events;
    unsigned reads=0;
    LaunchpadWindow* active=nullptr;
    LaunchpadPorts ports;
    ports.entries=[&]{++reads;return std::vector<Entry>{};};
    ports.watchDesktop=[&](HWND hwnd,UINT message){
        auto cancel=events.Watch()(hwnd,message);
        if(events.registrations==1){
            Check(events.Notify(),"post a change before registration returns");
            active->Hide();
        }
        return cancel;
    };
    LaunchpadWindow pad(GetModuleHandleW(nullptr),std::move(ports));
    active=&pad;
    const auto show=[&]{
        Check(pad.Show({},false,lume::dock::Edge::Bottom,true),"show for desktop subscription generation");
        pad.Settle();
    };
    show();
    const auto owner=pad.Handle();
    Check(!pad.Visible()&&events.Idle(),"synchronous close cancels the just-created subscription");
    show();
    const auto reopened=reads;
    Pump(420);
    Check(events.owner==owner&&reads==reopened,"changes posted during cancelled registration cannot escape to a new watch");
    for(bool overlap:{false,true}){
        SendMessageW(owner,events.changed,0,0);
        // Peek without removing forces Windows to queue a real WM_TIMER.
        MSG queued{};
        const auto deadline=GetTickCount64()+2000;
        while(!PeekMessageW(&queued,owner,WM_TIMER,WM_TIMER,PM_NOREMOVE)&&GetTickCount64()<deadline)Sleep(5);
        Check(queued.hwnd==owner&&queued.message==WM_TIMER,"materialize refresh timer before hiding");
        pad.Hide();show();
        const auto before=reads;
        Check(events.owner==owner,"new subscription reuses the same HWND");
        if(overlap)SendMessageW(owner,events.changed,0,0);
        MSG stale{};
        Check(PeekMessageW(&stale,owner,WM_TIMER,WM_TIMER,PM_REMOVE)&&stale.wParam==queued.wParam,
              "old timer remains queued across the close");
        DispatchMessageW(&stale);
        Check(reads==before,"stale timer does not refresh the reopened panel");
        Pump(420);
        Check(reads==before+(overlap?1u:0u),"old timer neither refreshes nor cancels a newly scheduled refresh");
        const auto fresh=reads;
        Check(events.Notify()&&events.Notify(),"notify the new subscription");
        Pump(420);
        Check(reads==fresh+1,"new subscription still coalesces each burst into exactly one read");
    }
    pad.Stop();
    Check(events.Idle()&&events.cancellations==4,"all desktop generations cancelled once");
}
}
int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    std::vector<Entry> flat{{"collection:c1","收纳",true,true,"c1"}},members;
    for(int i=0;i<27;++i)flat.push_back({"C:\\Fixture\\app"+std::to_string(i)+".exe","App "+std::to_string(i),false});
    for(int i=0;i<12;++i)members.push_back({"C:\\Fixture\\member"+std::to_string(i)+".exe","Member "+std::to_string(i),false});
    members.back().name+=" 中文工具";
    bool inCollection=false,failMove=false,failRemove=false,collectionOnPageTwo=false;
    int visibility=0,moves=0,removed=0,opens=0,renames=0;std::string opened;
    LaunchpadWindow* window=nullptr;
    const auto arrange=[](std::vector<Entry>& entries,const std::vector<std::string>& order){
        const auto previous=entries;entries.clear();
        for(const auto& path:order)for(const auto& entry:previous)if(entry.path==path){entries.push_back(entry);break;}
    };
    DesktopEvents events;
    LaunchpadPorts ports;
    ports.watchDesktop=events.Watch();
    ports.entries=[&]{
        flat[0].previewPaths.clear();
        for(std::size_t i=0;i<std::min<std::size_t>(4,members.size());++i)flat[0].previewPaths.push_back(members[i].path);
        if(inCollection)return members;
        auto entries=flat;
        if(collectionOnPageTwo)std::rotate(entries.begin(),entries.begin()+1,entries.begin()+22);
        return entries;
    };
    ports.filter=[](const auto& all,const auto& query){
        std::vector<Entry> result;for(const auto& entry:all)if(entry.name.find(query)!=std::string::npos)result.push_back(entry);
        return result;
    };
    std::set<std::string> requestedIcons;
    std::map<std::string,std::shared_ptr<const WidgetBitmap>> images;
    ports.icon=[&](const std::string& path){
        requestedIcons.insert(path);auto& image=images[path];
        if(!image){
            const std::uint32_t colors[]{0xff40a0ee,0xffed8750,0xff62cf87,0xffb481ed};
            const auto it=std::find_if(members.begin(),members.end(),[&](const auto& e){return e.path==path;});
            const auto index=it==members.end()?0:static_cast<std::size_t>(it-members.begin())%4;
            image=std::make_shared<const WidgetBitmap>(WidgetBitmap{32,32,std::vector<std::uint32_t>(32*32,colors[index])});
        }
        return image;
    };
    ports.rename=[&](const auto& id,const auto& title){
        Check(id=="c1","rename keeps collection identity");++renames;flat[0].name=title;
        if(inCollection)window->SetCollection(id,title);
        window->Refresh();
    };
    ports.visibility=[&]{++visibility;};
    ports.open=[&](const Entry& entry){if(entry.collection){inCollection=true;window->SetCollection("c1","收纳");}
        else{++opens;opened=entry.path;}};
    ports.back=[&]{inCollection=false;window->SetCollection("","");};
    ports.arrange=[&](const auto& order){arrange(inCollection?members:flat,order);};
    ports.moveIntoCollection=[&](const Entry& entry,const std::string& id){
        Check(id=="c1","drop keeps collection identity");if(failMove)return false;
        ++moves;members.push_back(entry);flat.erase(std::remove_if(flat.begin(),flat.end(),[&](const auto& e){return e.path==entry.path;}),flat.end());
        window->Refresh();return true;
    };
    ports.removeFromCollection=[&](const Entry& entry){
        if(failRemove)return false;++removed;flat.push_back(entry);
        members.erase(std::remove_if(members.begin(),members.end(),[&](const auto& e){return e.path==entry.path;}),members.end());
        inCollection=false;window->SetCollection("","");window->Refresh();return true;
    };
    LaunchpadWindow pad(GetModuleHandleW(nullptr),ports);window=&pad;
    Check(pad.Show({},true),"launchpad opens");
    original=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(pad.Handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(Procedure)));
    pad.Settle();auto layout=Layout(pad);
    SaveFrame(pad,L"flat.bmp");
    for(std::size_t i=0;i<4;++i)Check(requestedIcons.count(members[i].path)!=0,"flat tile requests actual member thumbnail");
    pad.BeginRename("c1",flat[0].name);
    const HWND edit=pad.SearchHandle();RECT editRect{},padRect{};GetWindowRect(edit,&editRect);GetWindowRect(pad.Handle(),&padRect);
    const auto tile=LaunchpadWindow::Cell(layout,0);const float scale=GetDpiForWindow(pad.Handle())/96.f;
    if(std::abs((editRect.left+editRect.right)/2.f-padRect.left-(tile.x+tile.width/2)*scale)>=2)
        std::cerr<<"rename geometry: edit="<<editRect.left<<','<<editRect.right<<" pad="<<padRect.left<<','<<padRect.right
                 <<" expected DIP="<<tile.x+tile.width/2<<" dpi scale="<<scale<<'\n';
    Check((GetWindowLongPtrW(edit,GWL_STYLE)&ES_CENTER)!=0,"inline rename uses centered native text");
    Check(std::abs((editRect.left+editRect.right)/2.f-padRect.left-(tile.x+tile.width/2)*scale)<2,
          "inline rename centered over tile label");
    SetWindowTextW(edit,L"新的收纳名称");Pump(60);SaveFrame(pad,L"renaming.bmp");
    Check(pad.PageEntries().size()==21,"rename text never filters launchpad items");
    SendMessageW(edit,WM_KEYDOWN,VK_RETURN,0);SendMessageW(edit,WM_CHAR,L'\r',0);Pump(30);
    Check(renames==1&&flat[0].name=="新的收纳名称"&&pad.PageEntries().size()==21&&pad.Page()==0,
          "rename commits without turning into search results");
    Check(GetWindowTextLengthW(edit)==0&&(GetWindowLongPtrW(edit,GWL_STYLE)&(ES_CENTER|ES_RIGHT))==0,
          "search native text and alignment restored");
    SaveFrame(pad,L"renamed.bmp");
    SetWindowTextW(edit,L"收纳");Check(pad.PageEntries().size()==1,"fixture search really filters");
    pad.BeginRename("c1",flat[0].name);SetWindowTextW(edit,L"收纳重命名");SendMessageW(edit,WM_KEYDOWN,VK_RETURN,0);
    wchar_t restoredQuery[32]{};GetWindowTextW(edit,restoredQuery,32);
    Check(renames==2&&std::wstring(restoredQuery)==L"收纳"&&pad.PageEntries().size()==1,
          "rename preserves an existing search query");
    SetWindowTextW(edit,L"");collectionOnPageTwo=true;pad.Refresh();pad.Turn(1);pad.Settle();
    const auto pageTwo=pad.PageEntries().front().path;
    Check(pad.PageEntries().front().collection,"rename fixture collection is on the second page");
    pad.BeginRename("c1",flat[0].name);SetWindowTextW(edit,L"第二页收纳");SendMessageW(edit,WM_KEYDOWN,VK_RETURN,0);
    Check(renames==3&&pad.Page()==1&&pad.PageEntries().front().path==pageTwo&&GetWindowTextLengthW(edit)==0,
          "commit keeps the renamed tile on its original second page");
    pad.BeginRename("c1",flat[0].name);SetWindowTextW(edit,L"取消的名称");SendMessageW(edit,WM_KEYDOWN,VK_ESCAPE,0);
    Check(renames==3&&pad.Page()==1&&pad.PageEntries().front().path==pageTwo&&GetWindowTextLengthW(edit)==0,
          "cancel keeps the original page and search text");
    collectionOnPageTwo=false;pad.Refresh();pad.Turn(-1);pad.Settle();
    // Follow a continuous trajectory across insertion gaps; one-jump tests miss this regression.
    const auto firstPath=flat[6].path;
    Drag(pad,LaunchpadWindow::Cell(layout,6),LaunchpadWindow::Cell(layout,0));
    Check(moves==1&&members.back().path==firstPath&&pad.Visible(),"continuous drag enters stationary collection and persists");
    pad.Settle();failMove=true;const auto count=flat.size();
    Drag(pad,LaunchpadWindow::Cell(layout,5),LaunchpadWindow::Cell(layout,0));
    Check(moves==1&&flat.size()==count&&pad.Visible(),"failed save retains flat item and open launchpad");
    failMove=false;pad.Settle();
    // Carry an item from page two to the collection on page one.
    pad.Turn(1);pad.Settle();
    Drag(pad,LaunchpadWindow::Cell(layout,0),LaunchpadWindow::Cell(layout,2),false);
    pad.Turn(-1);Pump(30);
    const auto collection=LaunchpadWindow::Cell(layout,0);
    SendMessageW(pad.Handle(),WM_MOUSEMOVE,MK_LBUTTON,At(pad,collection.x+collection.width/2,collection.y+collection.height/2));
    SendMessageW(pad.Handle(),WM_LBUTTONUP,0,At(pad,collection.x+collection.width/2,collection.y+collection.height/2));
    Check(moves==2,"cross-page drag enters collection");pad.Settle();
    const auto native=pad.Handle();const auto presence=pad.Presence();
    const auto collectionBegin=std::chrono::steady_clock::now();
    Click(pad,LaunchpadWindow::Cell(layout,0));
    const auto collectionCost=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-collectionBegin).count();
    Check(inCollection&&pad.Visible()&&pad.Handle()==native&&pad.Presence()==presence&&visibility==1,
          "collection click stays in the same visible launchpad without a close cycle");
    BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    const auto initialBounds=pad.CollectionBounds();Pump(55);const auto middle=pad.CollectionBounds();
    Check(!animations||middle.width>initialBounds.width,"collection expansion advances in real frame messages");
    const auto collectionSearchDeadline=GetTickCount64()+2000;
    while(GetTickCount64()<collectionSearchDeadline&&
          (pad.Animating()||!IsWindowVisible(edit)||GetFocus()!=edit))Pump(10);
    Check(!pad.Animating()&&IsWindowVisible(edit)&&GetFocus()==edit,
          "real collection frame delivery reveals and focuses native search without Settle");
    Check(pad.PageEntries().size()==9&&pad.Pages()==2,"collection keeps three by three paging");
    Pump(100);SaveFrame(pad,L"expanded.bmp");
    const auto expandedFrame=pad.ContentSnapshot();
    Check(expandedFrame.width>1&&expandedFrame.height>1&&
          expandedFrame.pixels.size()==static_cast<std::size_t>(expandedFrame.width)*expandedFrame.height,
          "expanded collection retains its rendered foreground");
    const auto alphaAt=[&](unsigned x,unsigned y){
        return expandedFrame.pixels[static_cast<std::size_t>(y)*expandedFrame.width+x]>>24;
    };
    Check(alphaAt(0,0)==0&&alphaAt(expandedFrame.width-1,0)==0&&
          alphaAt(0,expandedFrame.height-1)==0&&alphaAt(expandedFrame.width-1,expandedFrame.height-1)==0,
          "expanded collection keeps all four foreground corners transparent");
    Check(alphaAt(expandedFrame.width/2,0)>0,"expanded collection preserves foreground at the top center");
    Check(pad.SearchHandle()==edit&&IsWindowVisible(edit),"expanded collection exposes the retained native search input");
    GetWindowRect(edit,&editRect);GetWindowRect(pad.Handle(),&padRect);
    Check(editRect.top>=padRect.top&&editRect.bottom<padRect.top+(padRect.bottom-padRect.top)/3,
          "collection search input is at the top of the launchpad");
    const auto collectionSearch=Layout(pad,true).search;
    Click(pad,{collectionSearch.x+1,collectionSearch.y+collectionSearch.height/2-1,2,2});Pump(20);
    Check(inCollection&&pad.Visible()&&IsWindowVisible(edit)&&GetFocus()==edit,
          "clicking the collection search background edge focuses input without returning to the main grid");
    const auto searchableMember=members[11].path;
    for(const auto character:std::wstring(L"Member 11"))SendMessageW(edit,WM_CHAR,character,0);
    Pump(30);
    Check(inCollection&&pad.Page()==0&&pad.Pages()==1&&pad.PageEntries().size()==1&&
          pad.PageEntries().front().path==searchableMember,"English typing searches the current collection");
    SaveFrame(pad,L"expanded-search.bmp");
    SetWindowTextW(edit,L"");
    for(const auto character:std::wstring(L"中文"))SendMessageW(edit,WM_CHAR,character,0);
    Pump(30);
    Check(pad.PageEntries().size()==1&&pad.PageEntries().front().path==searchableMember,
          "native Unicode typing searches collection member names");
    SaveFrame(pad,L"expanded-search-chinese.bmp");
    Check(std::any_of(flat.begin(),flat.end(),[](const auto& entry){return entry.name=="App 0";}),
          "scope fixture retains the matching application outside the collection");
    SetWindowTextW(edit,L"App 0");
    Check(inCollection&&pad.PageEntries().empty(),"collection search does not include matching entries from the main grid");
    SetWindowTextW(edit,L"no-such-member");Pump(30);
    Check(inCollection&&pad.Page()==0&&pad.Pages()==1&&pad.PageEntries().empty(),
          "unmatched collection query shows an empty result without leaving the collection");
    SaveFrame(pad,L"expanded-search-empty.bmp");
    SetWindowTextW(edit,L"");
    Check(pad.Page()==0&&pad.PageEntries().size()==9&&pad.Pages()==2,
          "clearing collection search restores the unfiltered member pages");
    SetWindowTextW(edit,L"Member");
    pad.Turn(1);pad.Settle();const auto secondPageMembers=pad.PageEntries().size();
    pad.BeginRename("c1",flat[0].name);SetWindowTextW(pad.SearchHandle(),L"收纳里的重命名");
    SendMessageW(pad.SearchHandle(),WM_KEYDOWN,VK_RETURN,0);SendMessageW(pad.SearchHandle(),WM_CHAR,L'\r',0);Pump(20);
    wchar_t collectionQuery[32]{};GetWindowTextW(edit,collectionQuery,32);
    Check(renames==4&&inCollection&&pad.Page()==1&&pad.PageEntries().size()==secondPageMembers&&
          IsWindowVisible(edit)&&std::wstring(collectionQuery)==L"Member",
          "open collection rename restores the current search query and page after its callback");
    GetWindowRect(edit,&editRect);
    Check(editRect.bottom<padRect.top+(padRect.bottom-padRect.top)/3,"rename restores the search input to the top");
    SetWindowTextW(edit,L"");pad.Settle();
    const auto folder=Layout(pad,true);const auto path=members[0].path;
    Drag(pad,LaunchpadWindow::Cell(folder,0),LaunchpadWindow::Cell(folder,2));pad.Settle();
    Check(members[2].path==path&&pad.PageEntries()[2].path==path,"members use native reorder motion and persisted order");
    failRemove=true;
    const WidgetRect outside{10,folder.panel.y+folder.panel.height/2,2,2};
    Drag(pad,LaunchpadWindow::Cell(folder,0),outside);
    Check(inCollection&&removed==0&&pad.Visible(),"failed drag-out preserves collection membership");pad.Settle();failRemove=false;
    Drag(pad,LaunchpadWindow::Cell(folder,0),outside,false);
    Check(!inCollection&&removed==1&&GetCapture()==pad.Handle()&&pad.Visible(),"drag out transfers to flat grid without releasing pointer capture");
    SendMessageW(pad.Handle(),WM_MOUSEMOVE,MK_LBUTTON,At(pad,layout.grid.x+layout.grid.width-20,layout.grid.y+50));
    SendMessageW(pad.Handle(),WM_LBUTTONUP,0,At(pad,layout.grid.x+layout.grid.width-20,layout.grid.y+50));
    pad.Settle();pad.Turn(-9);pad.Settle();
    Click(pad,LaunchpadWindow::Cell(layout,0));pad.Settle();
    Check(inCollection,"collection reopens with a single click");
    SetWindowTextW(edit,L"Member 11");SendMessageW(edit,WM_KEYDOWN,VK_ESCAPE,0);pad.Settle();
    Check(inCollection&&pad.Visible()&&GetWindowTextLengthW(edit)==0&&pad.PageEntries().size()==9&&pad.Pages()==2,
          "first Escape clears the collection query and keeps the collection open");
    SendMessageW(edit,WM_KEYDOWN,VK_ESCAPE,0);pad.Settle();
    Check(!inCollection&&pad.Visible()&&visibility==1&&pad.CollectionPresence()==0,"Escape reverses expansion and keeps the launchpad open");
    SaveFrame(pad,L"returned.bmp");Pump(100);SaveFrame(pad,L"returned-stable.bmp");
    Click(pad,LaunchpadWindow::Cell(layout,0));pad.Settle();
    const WidgetRect blank{folder.width-18,folder.height/2,2,2};
    Click(pad,blank);pad.Settle();
    Check(!inCollection&&pad.Visible()&&pad.CollectionPresence()==0,"blank click returns from collection to launchpad");
    SetWindowTextW(edit,L"收纳");pad.Settle();
    Check(pad.PageEntries().size()==1&&pad.PageEntries().front().collection,"main search selects the collection");
    Click(pad,LaunchpadWindow::Cell(layout,0));pad.Settle();
    Check(inCollection&&GetWindowTextLengthW(edit)==0,"entering a collection starts with its own empty search");
    SetWindowTextW(edit,L"Member 11");Click(pad,folder.back);pad.Settle();
    GetWindowTextW(edit,restoredQuery,32);
    Check(!inCollection&&pad.Page()==0&&std::wstring(restoredQuery)==L"收纳"&&
          pad.PageEntries().size()==1&&pad.PageEntries().front().collection,
          "Back restores the main grid query instead of retaining the collection query");
    SetWindowTextW(edit,L"");collectionOnPageTwo=true;pad.Refresh();pad.Turn(1);pad.Settle();
    const auto mainPageEntry=pad.PageEntries().front().path;
    Check(pad.Page()==1&&pad.PageEntries().front().collection,"return-page fixture opens the collection from page two");
    Click(pad,LaunchpadWindow::Cell(layout,0));pad.Settle();
    SetWindowTextW(edit,L"中文");Click(pad,folder.back);pad.Settle();
    Check(!inCollection&&pad.Page()==1&&GetWindowTextLengthW(edit)==0&&
          pad.PageEntries().front().path==mainPageEntry,"Back restores the main grid page after collection search");
    collectionOnPageTwo=false;pad.Refresh();pad.Turn(-9);pad.Settle();
    Click(pad,LaunchpadWindow::Cell(layout,0));pad.Settle();
    const auto expected=members.front().path;Click(pad,LaunchpadWindow::Cell(folder,0));
    Check(opens==1&&opened==expected&&!pad.Visible()&&visibility==2,"member click uses ordinary application launch and close behavior");
    // Actual frame delivery, without Settle, verifies the EDIT handoff and
    // repeated open/close lifecycle rather than only the final layout.
    const HWND retainedEdit=pad.SearchHandle();
    Check(retainedEdit==edit&&IsWindow(retainedEdit)&&!IsWindowVisible(retainedEdit),
          "closing retains and hides the prepared native EDIT");
    pad.Settle();sampleFrames=true;
    Check(pad.Show({},true),"launchpad reopens with retained surfaces");
    Check(pad.SearchHandle()==retainedEdit&&GetWindowTextLengthW(retainedEdit)==0,
          "reopening reuses EDIT without stale collection rename text");
    Pump(80);SaveFrame(pad,L"opening-motion.bmp");
    Drag(pad,LaunchpadWindow::Cell(layout,1),LaunchpadWindow::Cell(layout,2),false);
    Pump(850);
    if(!IsWindowVisible(retainedEdit)||GetCapture()!=pad.Handle())
        std::cerr<<"search handoff: launchpadVisible="<<pad.Visible()<<" editVisible="<<IsWindowVisible(retainedEdit)
                 <<" capture="<<GetCapture()<<" launchpad="<<pad.Handle()<<" focus="<<GetFocus()
                 <<" animating="<<pad.Animating()<<" presence="<<pad.Presence()<<'\n';
    Check(IsWindowVisible(retainedEdit)&&GetCapture()==pad.Handle(),
          "search takes over when the panel settles even while an ongoing drag keeps the frame clock active");
    SendMessageW(pad.Handle(),WM_LBUTTONUP,0,At(pad,layout.grid.x+layout.grid.width/2,layout.grid.y+layout.grid.height/2));
    SetWindowTextW(retainedEdit,L"App");Pump(30);
    SaveFrame(pad,L"before-close.bmp");
    const auto closeFrom=pad.Presence();pad.Hide();
    Check(events.Idle(),"closing cancels notifications before reversal");
    Check(pad.SearchHandle()==retainedEdit&&!IsWindowVisible(retainedEdit)&&(!animations||IsWindowVisible(pad.Handle())),
          "live EDIT yields to retained text while the launchpad is still visibly closing");
    Pump(45);SaveFrame(pad,L"closing-motion.bmp");
    Check(!animations||pad.Presence()<closeFrom,"closing progresses with real display frame messages");
    // Reverse a close, then complete another close and a fresh open.
    Check(pad.Show({},true),"rapid close-open reversal succeeds");Pump(700);
    Check(events.owner==pad.Handle(),"reversal restores one desktop subscription");
    wchar_t reversedText[16]{};GetWindowTextW(retainedEdit,reversedText,16);
    Check(pad.Visible()&&IsWindowVisible(retainedEdit)&&std::wstring(reversedText)==L"App",
          "reversal preserves query and restores input without another EDIT");
    pad.Hide();Pump(600);
    Check(!IsWindowVisible(pad.Handle())&&IsWindow(retainedEdit),"completed close keeps input resources for reuse");
    Check(pad.Show({},true),"fresh open after animation completes");
    const auto input=IsWindowVisible(retainedEdit)?retainedEdit:pad.Handle();
    SendMessageW(input,WM_CHAR,L'A',0);SendMessageW(input,WM_CHAR,L'p',0);SendMessageW(input,WM_CHAR,L'p',0);
    Pump(700);GetWindowTextW(retainedEdit,reversedText,16);
    Check(std::wstring(reversedText)==L"App"&&pad.PageEntries().size()>1&&IsWindowVisible(retainedEdit),
          "typing during the opening animation transfers to the live search");
    sampleFrames=false;
    if(!frameCosts.empty()){
        std::sort(frameCosts.begin(),frameCosts.end());
        std::cout<<"animation UI frame work ms: p50="<<frameCosts[frameCosts.size()/2]
                 <<" p95="<<frameCosts[(frameCosts.size()-1)*95/100]<<" max="<<frameCosts.back()
                 <<" samples="<<frameCosts.size()<<" collection open ms="<<collectionCost<<'\n';
    }
    pad.Stop();Check(events.Idle(),"all launchpad subscriptions cancelled");
    CheckHiddenFrames();CheckDesktopNotifications();CheckDesktopWatchFailures();CheckDesktopWatchGenerations();
    CoUninitialize();std::cout<<"launchpad collection interactions passed\n";
}
