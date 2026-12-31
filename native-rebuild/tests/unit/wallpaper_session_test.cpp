#include "apps/shell/wallpaper_session.h"
#include "core/wallpaper/catalog.h"
#include "core/wallpaper/library.h"
#include "core/wallpaper/playback_preferences.h"
#include "platform/windows/mpv_process_controller.h"
#include "platform/windows/wallpaper/download.h"
#include "platform/windows/wallpaper/folder_library.h"
#include "platform/windows/wallpaper/static_image.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <winioctl.h>
#include <wtsapi32.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
using Session=lume::shell::WallpaperSession;
using Action=lume::ui::WallpaperAction;
using PerformanceSettings=lume::application_settings::Preferences::PerformanceSettings;
void Expect(bool b,const char* why){if(!b)throw std::runtime_error(why);}
unsigned windowScans=0;
BOOL WINAPI EnumerateEmptyDesktop(WNDENUMPROC,LPARAM) {
    ++windowScans;
    return TRUE;
}
void DesktopCoverage(const fs::path&) {
    using lume::shell::detail::WallpaperCoverageWindow;
    using lume::shell::detail::WallpaperDisplayCovered;
    using lume::shell::detail::WallpaperForegroundWindowIntersectsDisplay;
    using lume::shell::detail::WallpaperForegroundApplicationEligible;
    const RECT first{0,0,1920,1080},second{1920,0,3840,1080},desktop{0,0,3840,1080};
    using lume::shell::detail::WallpaperCoverageNative;
    windowScans=0;
    Expect(WallpaperCoverageNative({},true,EnumerateEmptyDesktop).empty()&&windowScans==0,
        "no monitors need no window enumeration");
    for(const bool grid:{true,false}){
        const auto before=windowScans;
        const auto covered=WallpaperCoverageNative({first,second},grid,EnumerateEmptyDesktop);
        Expect(windowScans==before+1&&covered.size()==2&&!covered[0]&&!covered[1],
            "each new poll scans windows once across both screens for grid and all-window policies");
    }
    Expect(WallpaperForegroundWindowIntersectsDisplay(RECT{100,100,900,700},first)&&
        !WallpaperForegroundWindowIntersectsDisplay(RECT{100,100,900,700},second)&&
        WallpaperForegroundWindowIntersectsDisplay(RECT{1800,100,2100,700},first)&&
        WallpaperForegroundWindowIntersectsDisplay(RECT{1800,100,2100,700},second),
        "foreground-window activity is scoped to the displays its bounds intersect");
    Expect(WallpaperForegroundApplicationEligible(true,false,false,false,0),
        "ordinary external foreground windows qualify for the focus policy");
    Expect(!WallpaperForegroundApplicationEligible(false,false,false,false,0)&&
        !WallpaperForegroundApplicationEligible(true,true,false,false,0)&&
        !WallpaperForegroundApplicationEligible(true,false,true,false,0)&&
        !WallpaperForegroundApplicationEligible(true,false,false,true,0),
        "hidden windows, Lume and recognized shell overlays do not trigger foreground pause");
    Expect(!WallpaperForegroundApplicationEligible(true,false,false,false,WS_EX_LAYERED|WS_EX_TRANSPARENT),
        "layered transparent foreground overlays do not trigger foreground pause");
    Expect(WallpaperDisplayCovered(first,{{first,false},{desktop,true}}),"foreground fullscreen app pauses its own display");
    Expect(!WallpaperDisplayCovered(second,{{first,false},{desktop,true}}),"fullscreen on another display leaves this desktop moving");
    Expect(!WallpaperDisplayCovered(first,{{desktop,true},{first,false}}),"Show Desktop above a visible background game resumes wallpaper");
    Expect(!WallpaperDisplayCovered(first,{{first,false},{desktop,true}},true),"an explicitly foreground desktop ignores a background game");
    Expect(WallpaperDisplayCovered(second,{{first,true},{second,false},{desktop,true}}),"desktop on one screen does not dismiss an app covering another");
    Expect(!WallpaperDisplayCovered(first,{{RECT{20,20,800,600},false},{desktop,true}}),"ordinary partial window does not pause fullscreen policy");
    Expect(!WallpaperDisplayCovered(first,std::vector<WallpaperCoverageWindow>{}),"empty desktop is not covered");
    Expect(!WallpaperDisplayCovered(first,{{desktop,false,true},{desktop,true}}),
        "monitor-spanning taskbar preview does not pause the wallpaper behind it");
    Expect(WallpaperDisplayCovered(first,{{desktop,false,true},{first,false},{desktop,true}}),
        "a shell overlay does not exempt a real fullscreen application underneath it");
    Expect(!WallpaperDisplayCovered(second,{{desktop,false,true},{first,false},{desktop,true}}),
        "shell preview keeps fullscreen protection local to the actual game's display");
    lume::shell::detail::WallpaperWindowSnapshot snapshot;
    snapshot.windows={{desktop,false,true},{second,false},{first,false},{desktop,true}};
    snapshot.foregroundDesktop=first;
    Expect(!snapshot.GridCovered(first)&&!snapshot.Fullscreen(first)&&
        snapshot.GridCovered(second)&&snapshot.Fullscreen(second),
        "a shared desktop snapshot keeps Show Desktop and shell exclusions scoped to each monitor");
    snapshot.foregroundDesktop.reset();
    snapshot.windows={{RECT{0,0,960,1080},false},{RECT{960,0,1920,1080},false},{desktop,true}};
    Expect(snapshot.GridCovered(first)&&!snapshot.Fullscreen(first)&&
        !snapshot.GridCovered(second)&&!snapshot.Fullscreen(second),
        "one Z order distinguishes combined grid coverage from individual fullscreen windows");
    snapshot.windows={{RECT{0,0,1930,1080},false,true,true},{desktop,true}};
    Expect(!snapshot.GridCovered(first)&&!snapshot.Fullscreen(first)&&
        snapshot.GridCovered(second)&&snapshot.Fullscreen(second),
        "an overlay exemption on one screen must not leak to a partial maximized overlap on another");
}
void Pump(unsigned millis) {
    const auto until=GetTickCount64()+millis;
    do {MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(5);}
    while(GetTickCount64()<until);
}
bool Wait(const std::function<bool()>& condition,unsigned timeout=3000) {
    const auto until=GetTickCount64()+timeout;
    do {Pump(1);if(condition())return true;}while(GetTickCount64()<until);
    return false;
}
std::string Utf8(const std::wstring& value) {
    const auto size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),
        static_cast<int>(value.size()),nullptr,0,nullptr,nullptr);
    Expect(size>0,"snapshot contains valid UTF-16");
    std::string result(static_cast<std::size_t>(size),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),
        result.data(),size,nullptr,nullptr);
    return result;
}
Json State(const Session& session) {
    const auto text=session.State();
    return text.empty()?Json::object():Json::parse(Utf8(text));
}
Json Screen(const Json& state,std::uint64_t display) {
    if(!state.is_object()||!state.contains("displays")||!state["displays"].is_array())return Json::object();
    for(const auto& item:state["displays"])
        if(item.value("id",std::string{})==std::to_string(display))return item;
    return Json::object();
}
void Write(const fs::path& path,const std::string& value) {
    std::ofstream out(path,std::ios::binary);
    out<<value;
    Expect(bool(out),"write isolated import fixture");
}
std::string Read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    Expect(bool(in),"read isolated import fixture");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
struct ReadGate {
    HANDLE file=INVALID_HANDLE_VALUE;
    OVERLAPPED operation{};
    explicit ReadGate(const fs::path& path) {
        operation.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        Expect(operation.hEvent!=nullptr,"create isolated file-read gate event");
        const auto handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        if(handle==INVALID_HANDLE_VALUE){Release();Expect(false,"open isolated file-read gate");}
        // A real oplock holds the next file open until the test releases it.
        // A synchronous denial can leave Internal set to STATUS_PENDING with
        // no completion forthcoming. Only hand submitted I/O to Release().
        for(unsigned attempt=0;;++attempt) {
            DWORD returned=0;
            const auto ok=DeviceIoControl(handle,FSCTL_REQUEST_OPLOCK_LEVEL_1,nullptr,0,nullptr,0,
                &returned,&operation);
            const auto error=GetLastError();
            if(!ok&&error==ERROR_IO_PENDING){file=handle;return;}
            if(!ok&&error==ERROR_OPLOCK_NOT_GRANTED&&attempt<3) {
                // A newly written file may briefly have another reader.
                const auto event=operation.hEvent;
                operation={};operation.hEvent=event;ResetEvent(event);
                Sleep(5);continue;
            }
            CloseHandle(handle);Release();
            Expect(!ok,"the read gate must remain pending until the next open");
            throw std::system_error(static_cast<int>(error),std::system_category(),"request isolated file-read oplock");
        }
    }
    ~ReadGate(){Release();}
    ReadGate(const ReadGate&)=delete;
    ReadGate& operator=(const ReadGate&)=delete;
    bool Blocked()const{return WaitForSingleObject(operation.hEvent,0)==WAIT_OBJECT_0;}
    void Release() {
        if(file!=INVALID_HANDLE_VALUE) {
            CancelIoEx(file,&operation);
            DWORD ignored=0;GetOverlappedResult(file,&operation,&ignored,TRUE);
            CloseHandle(file);file=INVALID_HANDLE_VALUE;
        }
        if(operation.hEvent){CloseHandle(operation.hEvent);operation.hEvent=nullptr;}
    }
};
void ReadGateContention(const fs::path& root) {
    fs::create_directories(root);
    const auto manifest=root/"library.json";
    Write(manifest,R"({"version":1,"items":[]})");
    std::ifstream reader(manifest,std::ios::binary);
    Expect(bool(reader),"hold an existing handle to force an exclusive oplock denial");
    bool rejected=false;
    const auto started=GetTickCount64();
    try {ReadGate gate(manifest);}
    catch(const std::system_error& error) {
        if(error.code().value()!=ERROR_OPLOCK_NOT_GRANTED)throw;
        rejected=true;
    }
    Expect(rejected&&GetTickCount64()-started<1000,"a refused oplock fails promptly without waiting on unsubmitted I/O");
    reader.close();
    ReadGate retry(manifest);
}
lume::shell::WallpaperSessionOptions ImportOptions(const fs::path& root) {
    lume::shell::WallpaperSessionOptions options;
    options.root=root.u8string();
    options.executable=(root/"not-a-player.exe").wstring();
    options.verification=true;
    return options;
}
void SignInFrameCleanup(const fs::path& base) {
    const auto old=fs::file_time_type::clock::now()-std::chrono::minutes(10);
    const auto makeOld=[&](const fs::path& path) {
        Write(path,"wallpaper frame fixture");
        fs::last_write_time(path,old);
        return path;
    };
    const auto sweep=[](const fs::path& root,std::optional<std::vector<std::wstring>> paths) {
        auto options=ImportOptions(root);
        options.verificationSystemWallpaperPaths=[paths=std::move(paths)]{return paths;};
        Session session(GetModuleHandleW(nullptr),std::move(options),[](const auto&){});
        Expect(session.Restore()&&Wait([&]{return !session.State().empty()&&!session.HasWork();}),
            "isolated sign-in frame cleanup initializes");
    };

    const auto root=base/"valid";
    const auto frames=root/"frames";
    fs::create_directories(frames);
    const auto active=makeOld(frames/"display-1-100.jpg");
    const auto indexed=makeOld(frames/"display-2-101.jpg");
    const auto original=makeOld(frames/"display-2-102.jpg");
    const auto orphan=makeOld(frames/"display-3-103.jpg");
    const auto unrelated=makeOld(frames/"display-3-backup.jpg");
    const auto outside=makeOld(root/"display-3-104.jpg");
    const auto recent=frames/"display-3-105.jpg";
    Write(recent,"recent wallpaper frame fixture");
    const auto nested=frames/"display-3-106.jpg";
    fs::create_directory(nested);
    const auto nestedPhoto=makeOld(nested/"display-3-107.jpg");
    const Json index={{"2",{{"key","selected|cover"},{"image",indexed.u8string()},{"original",original.u8string()}}}};
    const auto metadata=frames/"frames.json";
    Write(metadata,index.dump());

    sweep(root,std::vector<std::wstring>{active.wstring()});

    Expect(!fs::exists(orphan),"remove the old generated image without a reference");
    Expect(fs::exists(active),"retain an active Windows wallpaper even when the frame index does not list it");
    Expect(fs::exists(indexed)&&fs::exists(original),"retain both indexed paths for an indexed monitor, even when Windows does not report them");
    Expect(fs::exists(recent)&&fs::exists(unrelated),"retain recent frames and filenames that are not generated frames");
    Expect(fs::exists(outside)&&fs::exists(nestedPhoto),"cleanup stays inside the frame folder and does not recurse into subdirectories");
    Expect(Read(metadata)==index.dump(),"keep the frame index intact during a sweep");

    const auto uncertain=base/"query-unavailable";
    const auto uncertainFrames=uncertain/"frames";
    fs::create_directories(uncertainFrames);
    const auto possiblyActive=makeOld(uncertainFrames/"display-3-103.jpg");
    Write(uncertainFrames/"frames.json","{}");
    sweep(uncertain,std::nullopt);
    Expect(fs::exists(possiblyActive),"retain frames when Windows cannot confirm its active wallpapers");

    const auto corrupt=base/"corrupt-index";
    const auto corruptFrames=corrupt/"frames";
    fs::create_directories(corruptFrames);
    const auto possiblyIndexed=makeOld(corruptFrames/"display-3-103.jpg");
    const auto corruptMetadata=corruptFrames/"frames.json";
    const std::string badIndex="{\"3\":{\"image\":";
    Write(corruptMetadata,badIndex);
    sweep(corrupt,std::vector<std::wstring>{});
    Expect(fs::exists(possiblyIndexed)&&Read(corruptMetadata)==badIndex,
        "retain frames and the original metadata when the frame index cannot be read");
}
struct ImportFixture {
    fs::path root,sources;
    Session session;
    explicit ImportFixture(const fs::path& base,bool start=true)
        :root(base/"library"),sources(base/"sources"),
        session(GetModuleHandleW(nullptr),ImportOptions(root),[](const auto&){}) {
        fs::create_directories(root);
        fs::create_directories(sources);
        Write(root/"not-a-player.exe","not an executable");
        if(start)Start();
    }
    void Start() {
        Expect(session.Restore(),"restore verification session under explicit isolated root");
        Expect(Wait([&]{return !session.State().empty()&&!session.HasWork();}),
            "isolated import session initializes");
    }
    fs::path Source(const fs::path& name,const std::string& content="import fixture")const {
        const auto path=sources/name;
        Write(path,content);
        return path;
    }
    void Idle() {
        Expect(Wait([&]{return !session.HasWork();}),"import completes without retained worker ownership");
    }
    void Drop(std::vector<std::wstring> paths,unsigned deadlineMs=10000) {
        const auto revision=State(session).value("revision",std::uint64_t{0});
        const auto before=GetTickCount64();
        session.HandleDroppedFiles(std::move(paths));
        Expect(GetTickCount64()-before<100,"drop dispatch does not wait for filesystem I/O");
        const bool completed=Wait([&]{return State(session).value("revision",std::uint64_t{0})>revision&&
            !session.HasWork();},deadlineMs);
        if(!completed||deadlineMs!=10000){
            const auto state=State(session);
            std::cout<<"import observation elapsedMs="<<GetTickCount64()-before<<" completed="<<completed
                <<" busy="<<session.HasWork()<<" library="<<state.value("library",Json::array()).size()
                <<" error="<<state.value("error",std::string{})<<'\n';
        }
        Expect(completed,"nonempty drop publishes its terminal result");
    }
    std::vector<lume::wallpaper::LibraryEntry> Persisted()const {
        lume::wallpaper::Library library(root.u8string());
        Expect(library.Load().ok,"fresh Library loads the real imported manifest");
        return library.Items();
    }
    void Cancel() {
        lume::ui::WallpaperPageCommand command;command.action=Action::Cancel;
        session.HandlePage(command);
    }
};
void MultiFileImport(const fs::path& base) {
    ImportFixture fixture(base);
    const auto image=fixture.Source("photo.jpg","image payload");
    const auto video=fixture.Source(fs::path(L"\u6211\u7684\u89c6\u9891.mp4"),"video payload");
    fixture.Drop({image.wstring(),video.wstring()});
    const auto state=State(fixture.session);
    const auto stored=fixture.Persisted();
    Expect(state["error"]==""&&state["library"].size()==2&&stored.size()==2,
        "verification imports every supplied image and UTF-16 video into the isolated library");
    Expect(stored[0].imported&&stored[1].imported&&
        stored[0].item.kind==lume::wallpaper::MediaKind::Image&&
        stored[1].item.kind==lume::wallpaper::MediaKind::Video,
        "real import preserves local media kinds and input order");
    Expect(Read(fs::u8path(stored[0].localPath))==Read(image)&&
        Read(fs::u8path(stored[1].localPath))==Read(video),
        "imported copies match untouched original source bytes");
    for(const auto& entry:stored)
        Expect(fs::weakly_canonical(fs::u8path(entry.localPath)).parent_path()==
            fs::weakly_canonical(fixture.root/"media"),"all imported files stay inside the fixture root");
    Expect(!state["displays"].empty(),"verification enumerates a monitor without applying media");
    lume::ui::WallpaperPageCommand command;command.action=Action::Apply;
    command.id=stored[0].item.id;command.display=std::stoull(state["displays"][0]["id"].get<std::string>());
    fixture.session.HandlePage(command);
    Expect(Wait([&]{
        return fixture.session.State().find(L"WALLPAPER_SYSTEM_EFFECTS_DISABLED")!=std::wstring::npos;
    }),"allowing verification imports does not allow system playback");
    command.action=Action::StopAll;fixture.session.HandlePage(command);fixture.Idle();
    fixture.session.Shutdown();
    Session reopened(GetModuleHandleW(nullptr),ImportOptions(fixture.root),[](const auto&){});
    Expect(reopened.Restore(),"reopen isolated imported library");
    Expect(Wait([&]{return State(reopened).contains("library")&&!reopened.HasWork();}),
        "reopened import session initializes");
    Expect(State(reopened)["library"].size()==2,"all imported items survive session restart");
}
void DuplicatePaths(const fs::path& base) {
    ImportFixture fixture(base);
    const auto source=fixture.Source(fs::path(L"\u00e4-photo.jpg"));
    const auto upper=(fixture.sources/fs::path(L"\u00c4-PHOTO.JPG")).wstring();
    fixture.Drop({source.wstring(),source.wstring(),upper,
        (fixture.sources/"."/source.filename()).wstring(),source.generic_wstring(),
        source.lexically_relative(fs::current_path()).wstring()});
    Expect(fixture.Persisted().size()==1&&State(fixture.session)["error"]=="",
        "case, Unicode case, dot, slash and relative aliases import only once per batch");
    fixture.Drop({source.wstring()});
    Expect(fixture.Persisted().size()==2,"deduplication is batch-local, not an implicit content deduplication policy");
}
void InvalidFiles(const fs::path& base) {
    ImportFixture fixture(base);
    const auto bad=fixture.Source("unsupported.txt");
    const auto empty=fixture.Source("empty.png","");
    const auto first=fixture.Source("first.jpg");
    const auto second=fixture.Source("second.mp4");
    fixture.Drop({bad.wstring(),first.wstring(),(fixture.sources/"missing.jpg").wstring(),
        fixture.sources.wstring(),empty.wstring(),second.wstring()});
    Expect(fixture.Persisted().size()==2&&State(fixture.session)["library"].size()==2,
        "unsupported, missing, directory and empty inputs do not stop later valid imports");
    Expect(State(fixture.session)["error"]=="WALLPAPER_IMPORT_FORMAT",
        "only the first invalid file error survives the batch");
    fixture.Drop({(fixture.sources/"missing.jpg").wstring(),fixture.sources.wstring(),empty.wstring()});
    Expect(fixture.Persisted().size()==2&&State(fixture.session)["error"]=="WALLPAPER_IMPORT_MISSING",
        "all-invalid batch reports its first error and leaves previous media intact");
    auto embedded=first.wstring();embedded.push_back(L'\0');embedded+=L"suffix";
    fixture.Drop({L"",std::wstring(32768,L'x'),std::wstring(1,static_cast<wchar_t>(0xd800)),
        embedded,second.wstring()});
    Expect(State(fixture.session)["error"]=="WALLPAPER_IMPORT_PATH"&&fixture.Persisted().size()==3,
        "invalid UTF-16, NUL, empty and oversized paths cannot suppress a later valid file");
}
void ImportLimit(const fs::path& base,unsigned deadlineMs=10000) {
    for(unsigned variant=0;variant<3;++variant) {
        ImportFixture fixture(base/std::to_string(variant));
        std::vector<std::wstring> paths;
        const unsigned count=variant==0?32:33;
        for(unsigned i=0;i<count;++i)
            paths.push_back(fixture.Source("limit-"+std::to_string(i)+".jpg").wstring());
        paths.insert(paths.begin()+1,paths.front());
        paths.push_back(paths.front());
        if(variant==2)paths.insert(paths.begin(),fixture.Source("invalid.txt").wstring());
        fixture.Drop(paths,deadlineMs);
        const char* expected=variant==0?"":variant==1?"WALLPAPER_IMPORT_LIMIT":"WALLPAPER_IMPORT_FORMAT";
        Expect(fixture.Persisted().size()==32,"import limit counts successful unique files, not invalid or duplicate paths");
        Expect(State(fixture.session)["error"]==expected,
            "32 files succeed; overflow is explicit unless an earlier file error already exists");
    }
}
void ImportClearsError(const fs::path& base) {
    ImportFixture fixture(base);
    lume::ui::WallpaperPageCommand command;command.action=Action::Like;command.id="unknown";
    fixture.session.HandlePage(command);fixture.Idle();
    Expect(State(fixture.session)["error"]=="WALLPAPER_CATALOG_NOT_FOUND","seed a previous session error");
    const auto source=fixture.Source("blocked.jpg");
    const auto other=fixture.Source("busy.jpg");
    ReadGate gate(source);
    const auto before=GetTickCount64();
    fixture.session.HandleDroppedFiles({source.wstring()});
    Expect(GetTickCount64()-before<100,"blocked input is never opened by drop dispatch");
    Expect(Wait([&]{return gate.Blocked();}),"worker reaches the gated source read");
    Expect(State(fixture.session)["status"]=="busy"&&State(fixture.session)["error"]=="",
        "starting a batch clears stale error before file I/O completes");
    fixture.session.HandleDroppedFiles({other.wstring()});
    Expect(Wait([&]{return State(fixture.session)["error"]=="WALLPAPER_BUSY";}),
        "a concurrent batch is rejected without starting another worker");
    gate.Release();fixture.Idle();
    Expect(fixture.Persisted().size()==1&&State(fixture.session)["error"]=="",
        "successful completion clears the busy rejection without importing the rejected batch");
}
void CancelQueuedImport(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    const auto source=fixture.Source("queued.jpg");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start actor with a gated isolated library load");
    Expect(Wait([&]{return startup.Blocked();}),"actor is blocked before dequeuing imports");
    fixture.session.HandleDroppedFiles({source.wstring()});
    fixture.Cancel();
    startup.Release();fixture.Idle();
    Expect(State(fixture.session)["error"]=="WALLPAPER_CANCELLED"&&fixture.Persisted().empty(),
        "cancel before actor dispatch prevents queued imports and reports cancellation");
    fixture.Drop({source.wstring()});
    Expect(fixture.Persisted().size()==1&&State(fixture.session)["error"]=="",
        "a new batch after cancellation starts with a fresh cancellation state");
}
void CancelAtQueueLimit(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    const auto source=fixture.Source("queued.jpg");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start actor before filling its command queue");
    Expect(Wait([&]{return startup.Blocked();}),"actor load is gated before queue saturation");
    fixture.session.HandleDroppedFiles({source.wstring()});
    lume::ui::WallpaperPageCommand snapshot;snapshot.action=Action::Snapshot;
    for(unsigned i=0;i<63;++i)fixture.session.HandlePage(snapshot);
    fixture.Cancel();
    startup.Release();fixture.Idle();
    Expect(fixture.Persisted().empty(),
        "out-of-band cancellation survives a full queue and cannot be reset by queued import startup");
    fixture.Drop({source.wstring()});
    Expect(fixture.Persisted().size()==1,"new imports recover after a full-queue cancellation");
}
void CompletionKeepsFirstError(const fs::path& base) {
    ImportFixture fixture(base);
    const auto bad=fixture.Source("bad.txt");
    const auto good=fixture.Source("blocked.jpg");
    ReadGate gate(good);
    fixture.session.HandleDroppedFiles({bad.wstring(),good.wstring()});
    Expect(Wait([&]{return gate.Blocked();}),"valid file starts after the first format error");
    const std::string unsupported=R"({"version":999,"items":[]})";
    Write(fixture.root/"library.json",unsupported);
    gate.Release();fixture.Idle();
    Expect(State(fixture.session)["error"]=="WALLPAPER_IMPORT_FORMAT",
        "completion reload failure cannot overwrite the first import error");
    Expect(Read(fixture.root/"library.json")==unsupported&&State(fixture.session)["library"].empty(),
        "an externally changed manifest is preserved and failed copies are not published");
    Expect(fs::is_empty(fixture.root/"media"),"failed import registration cleans its copied media");
}
void CancelPartialImport(const fs::path& base,bool firstError) {
    ImportFixture fixture(base);
    const auto first=fixture.Source("committed.jpg");
    const auto blocked=fixture.Source("blocked.mp4");
    const auto last=fixture.Source("never-started.jpg");
    std::vector<std::wstring> paths{first.wstring(),blocked.wstring(),last.wstring()};
    if(firstError)paths.insert(paths.begin(),fixture.Source("bad.txt").wstring());
    ReadGate gate(blocked);
    fixture.session.HandleDroppedFiles(std::move(paths));
    Expect(Wait([&]{return gate.Blocked();}),"second valid import is held at real file I/O");
    const auto committed=fixture.Persisted();
    Expect(committed.size()==1&&committed[0].item.title=="committed",
        "first file is durably committed before cancellation of the next file");
    fixture.Cancel();gate.Release();fixture.Idle();
    Expect(fixture.Persisted().size()==1&&State(fixture.session)["library"].size()==1,
        "cancellation preserves committed files and skips all remaining files");
    Expect(State(fixture.session)["error"]==(firstError?"WALLPAPER_IMPORT_FORMAT":"WALLPAPER_CANCELLED"),
        "cancellation is reported only when no earlier file error exists");
    Expect(std::distance(fs::directory_iterator(fixture.root/"media"),fs::directory_iterator{})==1,
        "cancelled in-flight file leaves no partial media copy");
    Expect(Read(first)=="import fixture"&&Read(blocked)=="import fixture"&&Read(last)=="import fixture",
        "cancel does not alter original input files");
    fixture.Cancel();fixture.Idle();
    fixture.Drop({last.wstring()});
    Expect(fixture.Persisted().size()==2&&State(fixture.session)["error"]=="",
        "repeated cancellation at idle does not poison the next import");
}
void ShutdownImport(const fs::path& base) {
    ImportFixture fixture(base);
    fixture.session.HandleDroppedFiles({});
    Expect(!fixture.session.HasWork(),"an empty drop is a no-op");
    const auto source=fixture.Source("shutdown.jpg");
    fixture.session.HandleDroppedFiles({source.wstring()});
    fixture.session.Shutdown();
    const auto stored=fixture.Persisted();
    Expect(!fixture.session.HasWork()&&stored.size()<=1,"shutdown drains or cancels the queued import");
    Expect(static_cast<std::size_t>(std::distance(fs::directory_iterator(fixture.root/"media"),
        fs::directory_iterator{}))==stored.size(),"shutdown leaves no unregistered partial media");
    fixture.session.HandleDroppedFiles({source.wstring()});
    Pump(20);
    Expect(!fixture.session.HasWork()&&fixture.Persisted().size()==stored.size(),
        "disposed sessions ignore later drops");
    Session invalid(GetModuleHandleW(nullptr),{},[](const auto&){});
    Expect(!invalid.Restore(),"import cannot create an implicit user configuration root");
    invalid.HandleDroppedFiles({source.wstring()});
    Expect(!invalid.HasWork()&&invalid.State().empty(),"unrestored session cannot write imported files");
}
bool ApplyPolicy(const std::function<bool()>& apply) {
    auto result=std::async(std::launch::async,apply);
    const bool finished=Wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;},10000);
    Expect(finished,"background settings worker receives a bounded mode result");
    return result.get();
}
bool SetBalanced(Session& session,bool enabled) {
    return ApplyPolicy([&]{return session.SetBalancedMode(enabled);});
}
PerformanceSettings FullscreenPolicy(bool enabled) {
    PerformanceSettings settings;
    settings.fullscreenBehavior=enabled?"pause":"ignore";
    return settings;
}
void BalancedPreferences(const fs::path& base) {
    ImportFixture fresh(base/"fresh");
    fresh.session.HandlePage({Action::PauseFullscreen});fresh.Idle();
    Expect(!fs::exists(fresh.root/"preferences.json"),"retired page command does not create playback preferences");
    for(const bool legacy:{false,true}) {
        ImportFixture fixture(base/(legacy?"on":"off"),false);
        Expect(!SetBalanced(fixture.session,true),"unrestored session rejects mode changes");
        std::string saved;
        Expect(lume::wallpaper::EncodePlaybackPreferences({legacy,{}},saved),"encode existing legacy preferences");
        Write(fixture.root/"preferences.json",saved);
        fixture.Start();
        lume::ui::WallpaperPageCommand command;command.action=Action::PauseFullscreen;command.flag=!legacy;
        fixture.session.HandlePage(command);fixture.Idle();
        Expect(State(fixture.session)["pauseFullscreen"]==legacy&&Read(fixture.root/"preferences.json")==saved,
            "old page commands leave both values of the saved legacy field intact");
        for(bool enabled:{true,true,false,false}) {
            Expect(SetBalanced(fixture.session,enabled),"idle actor confirms repeated balanced changes");
            Expect(State(fixture.session)["pauseFullscreen"]==legacy&&
                Read(fixture.root/"preferences.json")==saved,
                "application policy never overwrites the legacy playback preference");
        }
        fixture.session.Shutdown();
        Expect(!SetBalanced(fixture.session,true)&&!SetBalanced(fixture.session,false),
            "shutdown rejects even an idempotent mode request");
    }
}
void BalancedDuringRestore(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start blocked restore for balanced mode");
    Expect(Wait([&]{return startup.Blocked();}),"restore blocks before queued mode work");
    auto result=std::async(std::launch::async,[&]{return fixture.session.SetBalancedMode(false);});
    Pump(40);
    const bool waiting=result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready;
    startup.Release();
    Expect(waiting,"mode cannot report success before the restore actor executes it");
    Expect(Wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;})&&result.get(),
        "queued mode change returns its real result after restore");
}
void BalancedConfirmedRestore(const fs::path& base) {
    for(const bool initial:{false,true}) {
        const auto root=base/(initial?"enabled":"disabled");
        fs::create_directories(root);
        Write(root/"library.json",R"({"version":1,"items":[]})");
        auto options=ImportOptions(root);options.performanceSettings=FullscreenPolicy(initial);
        Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
        ReadGate startup(root/"library.json");
        Expect(session.Restore(),"start confirmed-policy fixture");
        Expect(Wait([&]{return startup.Blocked();}),"actor confirms the policy before blocking on library I/O");
        auto result=std::async(std::launch::async,[&]{return session.SetBalancedMode(initial);});
        const bool finished=Wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;},2500);
        startup.Release();
        const bool applied=result.get();
        Expect(finished&&applied,"already confirmed policy must not expire behind slow restore I/O");
    }
}
void BalancedConfirmedFullQueue(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start policy fixture before saturating unrelated page queue");
    Expect(Wait([&]{return startup.Blocked();}),"actor confirms its default before the queue fills");
    lume::ui::WallpaperPageCommand snapshot;snapshot.action=Action::Snapshot;
    for(unsigned i=0;i<64;++i)fixture.session.HandlePage(snapshot);
    const bool unchanged=SetBalanced(fixture.session,true);
    const bool changed=SetBalanced(fixture.session,false);
    startup.Release();fixture.Idle();
    Expect(unchanged&&!changed,"full page queue permits confirmed no-op but still rejects a real policy change");
}
void BalancedRequestOrder(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start blocked actor for policy request ordering");
    Expect(Wait([&]{return startup.Blocked();}),"actor confirms the default fullscreen pause policy");
    auto change=std::async(std::launch::async,[&]{return fixture.session.SetBalancedMode(false);});
    Pump(40);
    auto previous=std::async(std::launch::async,[&]{return fixture.session.SetBalancedMode(true);});
    Pump(40);
    const bool bothPending=change.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready&&
        previous.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready;
    startup.Release();
    Expect(Wait([&]{return previous.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;}),
        "both ordered requests settle after restore");
    const bool changed=change.get(),restored=previous.get();
    Expect(bothPending&&changed&&restored,"confirmed value cannot bypass an earlier outstanding opposite request");
}
void BalancedTimeout(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    const auto source=fixture.Source("preserved.jpg");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start gated restore for timeout");
    Expect(Wait([&]{return startup.Blocked();}),"actor is held before mode dispatch");
    fixture.session.HandleDroppedFiles({source.wstring()});
    auto result=std::async(std::launch::async,[&]{return fixture.session.SetBalancedMode(false);});
    const auto before=GetTickCount64();
    const bool finished=Wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;},4000);
    startup.Release();
    Expect(finished&&!result.get(),"queued mode expires without waiting indefinitely for restore I/O");
    Expect(GetTickCount64()-before<4000,"pending mode timeout is bounded");
    fixture.Idle();
    Expect(fixture.Persisted().size()==1,"mode cancellation cannot clear earlier wallpaper jobs");
    Expect(SetBalanced(fixture.session,false),"actor remains usable after mode timeout");
}
void BalancedShutdown(const fs::path& base) {
    ImportFixture fixture(base,false);
    Write(fixture.root/"library.json",R"({"version":1,"items":[]})");
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session.Restore(),"start gated restore for shutdown");
    Expect(Wait([&]{return startup.Blocked();}),"actor is held before shutdown");
    auto result=std::async(std::launch::async,[&]{return fixture.session.SetBalancedMode(false);});
    Pump(40);
    bool cancelledBeforeRelease=false;
    std::thread release([&]{
        cancelledBeforeRelease=result.wait_for(std::chrono::milliseconds(600))==std::future_status::ready;
        startup.Release();
    });
    fixture.session.Shutdown();
    release.join();
    Expect(cancelledBeforeRelease&&!result.get(),"shutdown promptly cancels unexecuted mode work even during restore");
    Expect(!fixture.session.HasWork(),"mode shutdown leaves no queued ownership");
}
struct PlaybackFixture {
    fs::path root,media;
    std::uint64_t display=0,otherDisplay=0;
    std::atomic<std::uint64_t> fullscreenDisplay{0};
    std::atomic<bool> foregroundApplication{false},fullscreenApplication{false};
    std::atomic<bool> holdPoll{false},pollHeld{false},pollTimedOut{false};
    std::atomic<unsigned> pollCount{0};
    std::promise<void> releasePoll;
    std::string waitingDownload;
    std::function<void(std::string)> denyDownload;
    HWND parent=CreateWindowExW(0,L"STATIC",L"Balanced session verification",
        WS_POPUP,-30000,-30000,320,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    std::unique_ptr<Session> session;
    explicit PlaybackFixture(const fs::path& base,const PerformanceSettings& settings,const char* extension=".mp4",bool initiallyPaused=true)
        :root(base/"library") {
        Expect(parent!=nullptr,"create an owned playback verification parent");
        fs::create_directories(base);
        const auto source=base/(std::string("source")+extension);
        Write(source,"Controlled session media");
        lume::wallpaper::Library library(root.u8string());
        Expect(library.Load().ok,"load isolated playback library");
        const auto imported=library.ImportLocal(source.u8string());
        Expect(imported.ok,"import stub media using real library");
        media=fs::u8path(imported.path);
        const auto displays=lume::platform::windows::EnumerateMpvDisplays();
        Expect(!displays.empty(),"session playback fixture has a display");
        display=displays.front().id;
        otherDisplay=displays.back().id;
        fullscreenDisplay=display;
        lume::wallpaper::PlaybackPreferences preferences;
        preferences.pauseFullscreen=true;
        preferences.displays.push_back({display,imported.id,initiallyPaused,23,false});
        std::string encoded;
        Expect(lume::wallpaper::EncodePlaybackPreferences(preferences,encoded),"encode independent playback preferences");
        Write(root/"preferences.json",encoded);
        std::array<wchar_t,32768> executable{};
        const auto size=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
        const auto stub=fs::path(std::wstring(executable.data(),size)).parent_path()/"lume-mpv-process-controller-test.exe";
        Expect(fs::is_regular_file(stub),"build the sibling mpv controller test to supply the existing IPC stub");
        auto options=ImportOptions(root);options.executable=stub.wstring();
        options.verificationParent=parent;options.performanceSettings=settings;
        options.authorizeDownload=[this](std::string id,std::string,std::function<void(std::string)> done){
            waitingDownload=std::move(id);denyDownload=std::move(done);
        };
        options.verificationFullscreen=[this](std::uint64_t id){return fullscreenApplication&&id==fullscreenDisplay;};
        options.verificationForegroundApplication=[this]{return foregroundApplication.load();};
        options.verificationAfterResumeSample=[this]{
            ++pollCount;
            if(holdPoll.exchange(false)){
                pollHeld=true;
                pollTimedOut=releasePoll.get_future().wait_for(std::chrono::seconds(2))!=std::future_status::ready;
            }
        };
        session=std::make_unique<Session>(GetModuleHandleW(nullptr),options,[](const auto&){});
    }
    ~PlaybackFixture() {
        if(session)session->Shutdown();
        if(parent)DestroyWindow(parent);
    }
    lume::wallpaper::LibraryResult Import(const fs::path& source)const {
        lume::wallpaper::Library library(root.u8string());
        Expect(library.Load().ok,"load isolated playback library before adding a media fixture");
        const auto item=library.ImportLocal(source.u8string());
        Expect(item.ok,"import the additional playback fixture");
        return item;
    }
    void Ready(bool paused=true)const {
        Expect(Wait([&] {
            return Screen(State(*session),display).value("state","")==
                (paused?"paused":"playing");
        },5000),"restored playback reaches the actor-owned IPC stub");
    }
    DWORD PlayerPid()const {
        struct Search {DWORD owner;DWORD player; } search{GetCurrentProcessId(),0};
        EnumChildWindows(parent,[](HWND child,LPARAM data)->BOOL {
            auto& search=*reinterpret_cast<Search*>(data);DWORD pid=0;
            GetWindowThreadProcessId(child,&pid);
            if(pid&&pid!=search.owner){search.player=pid;return FALSE;}
            return TRUE;
        },reinterpret_cast<LPARAM>(&search));
        return search.player;
    }
    bool PlayerPaused(bool paused)const {
        // The IPC stub can still be writing its state while a wait predicate runs.
        const auto state=Player();
        return state.is_object()&&state.value("pause",!paused)==paused;
    }
    bool PlayerRunning()const {
        const auto state=Player();
        return PlayerPid()!=0&&state.is_object()&&state.value("running",false);
    }
    Json Player(bool runtime=false)const {
        // The stub atomically replaces these files. A stream without delete
        // sharing can block the rename and leave the *old* snapshot in place.
        const auto path=runtime?media.parent_path()/"runtime-state.json":fs::path(media.wstring()+L".state.json");
        const auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_FILE_NOT_FOUND)return Json::object();
        Expect(file!=INVALID_HANDLE_VALUE,"open the current player snapshot with delete sharing");
        std::array<char,65536> bytes;
        DWORD size=0;
        const auto ok=ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&size,nullptr);
        CloseHandle(file);
        Expect(ok&&size&&size<bytes.size(),"read a complete player snapshot");
        return Json::parse(bytes.begin(),bytes.begin()+size);
    }
    void AutomaticPause(bool paused)const {
        Expect(Wait([&]{
            const auto screen=Screen(State(*session),display);
            return screen.value("state","")==std::string(paused?"paused":"playing")&&
                screen.value("autoPaused",!paused)==paused&&PlayerPaused(paused);
        },5000),"actual pause and the automatic pause snapshot match the current policy");
    }
    void Snapshot()const {
        const auto revision=State(*session).at("revision").get<std::uint64_t>();
        session->HandlePage({Action::Snapshot});
        Expect(Wait([&]{return State(*session).at("revision")>revision;}),"actor publishes a later page snapshot");
    }
    void AfterPoll()const {
        // A command and a snapshot can run in the same batch, before Poll.
        // Wait for the next poll to begin before queuing the observation.
        const auto before=pollCount.load();
        session->HandlePage({Action::Snapshot});
        Expect(Wait([&]{return pollCount.load()>before;}),"the actor starts a fresh poll");
        Snapshot();
    }
    std::vector<Json> PauseTraffic()const {
        std::ifstream source(media.parent_path()/"commands.jsonl");
        Expect(bool(source),"read the isolated player command history");
        std::vector<Json> commands;
        std::string line;
        while(std::getline(source,line)) {
            const auto command=Json::parse(line);
            Expect(command[0]!="vf"&&command[0]!="set","fullscreen policy never changes video filters or samplers");
            // The first actor heartbeat may query decoder diagnostics between polls.
            if(command.size()>1&&command[1]=="pause")commands.push_back(command);
        }
        return commands;
    }
    std::vector<bool> PauseCommands()const {
        std::vector<bool> values;
        for(const auto& command:PauseTraffic())
            if(command[0]=="set_property")values.push_back(command.at(2).get<bool>());
        return values;
    }
};
void FullscreenPerformance(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(false),".mp4",false);
    Expect(fixture.session->Restore(),"restore video for fullscreen performance policy");
    fixture.Ready(false);
    const auto pid=fixture.PlayerPid();
    const auto apply=[&](const auto& settings) {
        auto change=std::async(std::launch::async,[&]{return fixture.session->SetPerformanceSettings(settings);});
        Expect(Wait([&]{return change.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;})&&change.get(),
            "settings reach the live wallpaper actor");
    };
    for(const char* algorithm:{"foreground","all","grid"}) {
        lume::application_settings::Preferences::PerformanceSettings settings;
        settings.fullscreenBehavior="pause";
        settings.focusBehavior="ignore";
        settings.algorithm=algorithm;
        settings.displayPausePolicy="per-display";
        apply(settings);
        fixture.fullscreenApplication=true;
        Expect(Wait([&]{return fixture.PlayerPaused(true)&&
            Screen(State(*fixture.session),fixture.display).value("autoPaused",false);},5000),
            "each fullscreen algorithm sends a real pause command and reports automatic pause");
        Expect(fixture.PlayerPid()==pid,"fullscreen pause keeps the same decoder");
        fixture.fullscreenApplication=false;
        Expect(Wait([&]{return fixture.PlayerPaused(false)&&
            !Screen(State(*fixture.session),fixture.display).value("autoPaused",true);},5000),
            "leaving fullscreen resumes playback and clears automatic pause");
        Expect(fixture.PlayerPid()==pid,"fullscreen exit keeps the same decoder");
    }
    lume::application_settings::Preferences::PerformanceSettings settings;
    settings.displayPausePolicy="all";
    // On multi-monitor hosts, the triggering screen has no player of its own.
    fixture.fullscreenDisplay=fixture.otherDisplay;
    fixture.fullscreenApplication=true;
    apply(settings);
    fixture.AutomaticPause(true);
    settings.displayPausePolicy="per-display";
    apply(settings);
    fixture.AutomaticPause(fixture.otherDisplay==fixture.display);
    settings.displayPausePolicy="all";
    apply(settings);
    fixture.AutomaticPause(true);
    std::cout<<"fullscreen scope displays="<<State(*fixture.session).at("displays").size()
        <<" separateTrigger="<<(fixture.otherDisplay!=fixture.display)<<'\n';
    settings.fullscreenBehavior="ignore";
    settings.focusBehavior="pause";
    apply(settings);
    fixture.AutomaticPause(false);
    fixture.foregroundApplication=true;
    fixture.AutomaticPause(true);
    fixture.foregroundApplication=false;
    fixture.AutomaticPause(false);
    Expect(fixture.PlayerPid()==pid,"all-display pause and focus decisions expire on the next poll without restarting");
}
void BalancedPlayback(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(true),".mp4",false);
    fixture.fullscreenApplication=true;
    Expect(fixture.session->Restore(),"restore video under a fullscreen window");
    fixture.AutomaticPause(true);
    const auto pid=fixture.PlayerPid();
    Expect(pid&&fixture.PauseCommands()==std::vector<bool>{true},
        "the first playback command already applies the restored fullscreen policy");
    const auto arguments=Json::parse(Read(fixture.media.parent_path()/"arguments.json"));
    for(const auto* option:{"--scale=bilinear","--cscale=bilinear","--dscale=mitchell","--tscale=oversample"})
        Expect(std::count(arguments.begin(),arguments.end(),Json(option))==1,
            "the first launch keeps the player's fixed sampling options");
    Expect(std::none_of(arguments.begin(),arguments.end(),[](const Json& argument){
        return argument.get<std::string>().find("lume-balanced")!=std::string::npos;
    }),"fullscreen policy never installs a frame-rate filter");
    const auto preferences=Read(fixture.root/"preferences.json");
    for(bool enabled:{true,false,false,true,false}) {
        Expect(SetBalanced(*fixture.session,enabled),"background worker commits fullscreen changes in order");
        fixture.AutomaticPause(enabled);
        const auto state=fixture.Player();
        Expect(fixture.PlayerPid()==pid&&state.is_object()&&state["pause"]==enabled&&
            state["properties"]["volume"]==23&&state["properties"]["panscan"]==0.0&&
            state["properties"]["scale"]=="bilinear"&&state["properties"]["cscale"]=="bilinear"&&
            state["properties"]["dscale"]=="mitchell"&&state["properties"]["tscale"]=="oversample"&&
            state["vf"].size()==1&&state["vf"][0]["label"]=="fixture-other",
            "policy changes preserve the player, volume, fit and unrelated filters");
        Expect(State(*fixture.session)["pauseFullscreen"]==true&&
            Read(fixture.root/"preferences.json")==preferences,"runtime mode preserves manual fullscreen preference");
    }
    auto invalid=FullscreenPolicy(true);invalid.algorithm="invalid";
    Expect(!ApplyPolicy([&]{return fixture.session->SetPerformanceSettings(invalid);}),
        "an invalid policy cannot partially activate fullscreen pause");
    fixture.AutomaticPause(false);
    Expect(SetBalanced(*fixture.session,true),"a valid retry can still pause the player");
    fixture.AutomaticPause(true);
    fixture.session->Shutdown();
    Expect(fixture.PauseCommands()==std::vector<bool>({true,false,true,false,true}),
        "changed policies issue exactly one pause write and repeated policies do not resend it");
}
void OrderedPerformanceChanges(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(true),".mp4",false);
    fixture.foregroundApplication=true;
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session->Restore()&&Wait([&]{return startup.Blocked();}),"hold playback before policy dispatch");
    auto settings=FullscreenPolicy(true);
    settings.focusBehavior="pause";
    auto full=std::async(std::launch::async,[&]{return fixture.session->SetPerformanceSettings(settings);});
    const bool fullWaiting=full.wait_for(std::chrono::milliseconds(40))==std::future_status::timeout;
    auto legacy=std::async(std::launch::async,[&]{return fixture.session->SetBalancedMode(false);});
    const bool legacyWaiting=legacy.wait_for(std::chrono::milliseconds(40))==std::future_status::timeout;
    const auto pending=[](auto& future){return future.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready;};
    startup.Release();
    Expect(Wait([&]{return !pending(full)&&!pending(legacy);})&&fullWaiting&&legacyWaiting&&full.get()&&legacy.get(),
        "full settings and a legacy fullscreen request are ordered through startup");
    fixture.AutomaticPause(true);
    fixture.fullscreenApplication=true;
    fixture.foregroundApplication=false;
    fixture.AfterPoll();
    Expect(fixture.PlayerPaused(false),"only the later legacy request can disable fullscreen without undoing focus pause");
    fixture.AutomaticPause(false);
}
void PolicyPlaybackRecovery(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(false),".mp4",false);
    fixture.fullscreenApplication=true;
    Expect(fixture.session->Restore(),"restore before a playback acknowledgement failure");
    fixture.AutomaticPause(false);
    const auto pid=fixture.PlayerPid();
    const auto saved=Read(fixture.root/"preferences.json");
    const auto reject=fs::path(fixture.media.wstring()+L".reject-pause-read");
    // EnsurePlayback first reads the current pause. Gate only the subsequent
    // write, then stop the stub after it publishes the per-media state but
    // before it can reply and receive the confirmation read.
    const auto delay=fs::path(fixture.media.wstring()+L".delay-pause");
    Write(delay,"0");
    ReadGate writing(delay);
    Expect(SetBalanced(*fixture.session,true),"the actor accepts the fullscreen policy");
    Expect(Wait([&]{return writing.Blocked();}),"the stub receives a pause write after reading the old state");
    const auto runtime=fixture.media.parent_path()/"runtime-state.json.tmp";
    Write(runtime,"");
    ReadGate written(runtime);
    writing.Release();
    Expect(Wait([&]{return written.Blocked();})&&fixture.PlayerPaused(true),
        "pause changed in the player before the failure was armed");
    const auto before=fixture.PauseTraffic();
    const auto readPause=Json::array({"get_property","pause"});
    Expect(before.size()>=2&&before[before.size()-2]==readPause&&
        before.back()==Json::array({"set_property","pause",true}),
        "the pause probe and the actual write precede failure injection");
    Write(reject,"fail once");
    written.Release();
    Expect(Wait([&]{
        const auto screen=Screen(State(*fixture.session),fixture.display);
        return screen.value("state","")=="failed"&&screen.value("error","")=="MPV_COMMAND_REJECTED"&&
            !screen.value("autoPaused",true);
    }),"failed IPC is visible on the display before the actor retries");
    const auto failed=fixture.PauseTraffic();
    Expect(failed.size()==before.size()+1&&failed.back()==readPause&&!fs::exists(reject)&&fixture.PlayerPaused(true),
        "only the confirming read was rejected, leaving the unacknowledged pause in the player");
    fixture.AutomaticPause(true);
    const auto recovered=fixture.PauseTraffic();
    Expect(recovered.size()>failed.size()&&recovered[failed.size()]==readPause&&
        fixture.PauseCommands()==std::vector<bool>({false,true})&&fixture.PlayerPid()==pid&&
        Read(fixture.root/"preferences.json")==saved,
        "the next poll confirms the applied pause without a duplicate write or preference change");
    Expect(SetBalanced(*fixture.session,false),"restore the original fullscreen policy");
    fixture.AutomaticPause(false);
    Expect(fixture.PlayerPid()==pid&&fixture.PauseCommands()==std::vector<bool>({false,true,false})&&
        Read(fixture.root/"preferences.json")==saved,"rollback resumes the same player exactly once");
    std::cout<<"pause confirmation rejected at index "<<before.size()<<" in "<<Json(fixture.PauseTraffic()).dump()<<'\n';
    Expect(SetBalanced(*fixture.session,true),"reapply fullscreen pause before the manual override");
    fixture.AutomaticPause(true);

    fixture.session->HandlePage({Action::Pause,{},fixture.display});
    Expect(Wait([&]{
        const auto screen=Screen(State(*fixture.session),fixture.display);
        return screen.value("state","")=="paused"&&!screen.value("autoPaused",true);
    }),"explicit pause takes ownership from the automatic policy");
    const auto manual=Read(fixture.root/"preferences.json");
    Expect(manual!=saved,"the manual pause is durable");
    for(const bool enabled:{false,true,false}) {
        Expect(SetBalanced(*fixture.session,enabled),"policy changes still work during a manual pause");
        fixture.Snapshot();
        const auto screen=Screen(State(*fixture.session),fixture.display);
        Expect(screen.at("state")=="paused"&&screen.at("autoPaused")==false&&fixture.PlayerPaused(true)&&
            fixture.PlayerPid()==pid&&Read(fixture.root/"preferences.json")==manual,
            "manual pause survives fullscreen policy changes in the same player");
    }
}
void ForegroundApplicationPausesVideoInPlace(const fs::path& base) {
    auto settings=FullscreenPolicy(false);settings.focusBehavior="pause";
    PlaybackFixture fixture(base,settings,".mp4",false);
    Expect(fixture.session->Restore(),"restore video for foreground-app resource policy");
    fixture.Ready(false);
    const auto playerPid=fixture.PlayerPid();
    struct ProcessLease { HANDLE value; ~ProcessLease(){if(value)CloseHandle(value);} } player{
        playerPid?OpenProcess(SYNCHRONIZE,FALSE,playerPid):nullptr};
    Expect(player.value!=nullptr,"open the foreground-policy video player process");
    fixture.foregroundApplication=true;
    fixture.AutomaticPause(true);
    Expect(Wait([&]{return WaitForSingleObject(player.value,0)==WAIT_TIMEOUT&&
        fixture.PlayerRunning()&&fixture.PlayerPid()==playerPid;},5000),
        "focus pause keeps the same wallpaper player and its last frame attached");
    const auto frozen=fixture.Player().at("time-pos").get<double>();
    fixture.foregroundApplication=false;
    Expect(Wait([&]{
        const auto playerState=fixture.Player();
        return playerState.is_object()&&playerState.value("running",false)&&fixture.PlayerPid()==playerPid&&
            !playerState.value("pause",true)&&
            playerState.value("time-pos",0.0)>frozen+.02&&
            Screen(State(*fixture.session),fixture.display).value("state","")=="playing";
    },5000),"returning to the desktop resumes the same wallpaper player and timeline");
}
void ForegroundApplicationPolicyCanBeDisabled(const fs::path& base) {
    PlaybackFixture fixture(base,PerformanceSettings{},".mp4",false);
    fixture.foregroundApplication=true;
    Expect(fixture.session->Restore(),"restore with the default fullscreen-only policy");
    fixture.AutomaticPause(false);
    const auto position=fixture.Player().at("time-pos").get<double>();
    Expect(Wait([&]{
        const auto state=fixture.Player();
        return state.is_object()&&state.value("running",false)&&!state.value("pause",true)&&
            state.value("time-pos",0.0)>position+.02;
    },2500),"a focused application alone allows the video timeline to keep advancing");
    fixture.fullscreenApplication=true;
    fixture.AutomaticPause(true);
    Expect(SetBalanced(*fixture.session,false),"disable fullscreen pause while the application stays focused");
    fixture.AutomaticPause(false);
}
HWND SessionNotificationWindow() {
    HWND notification=nullptr;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND window,LPARAM context)->BOOL {
        wchar_t name[128]{};GetClassNameW(window,name,128);
        if(wcscmp(name,L"silent0flame.verse.NativeWallpaperSession")==0) {
            *reinterpret_cast<HWND*>(context)=window;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&notification));
    Expect(notification!=nullptr,"target only this fixture's own session notification window");
    return notification;
}
void WriteNativeBitmap(const fs::path& source,DWORD rgb);
enum class UnlockCase {Normal,DuringPoll,ResumeAfter,ApplyAfter,ResumeBefore,ApplyBefore,RejectedResume,RejectedApply,UnlockAgain};
void LockResumePolicy(const fs::path& base,UnlockCase scenario) {
    PlaybackFixture fixture(base,PerformanceSettings{},".mp4",false);
    const bool peer=scenario==UnlockCase::ResumeAfter&&fixture.otherDisplay!=fixture.display;
    if(peer) {
        // A native still can share the library without sharing a player's IPC log.
        const auto image=base/"peer.bmp";
        WriteNativeBitmap(image,0x0000ff00);
        const auto item=fixture.Import(image);
        const auto path=fixture.root/"preferences.json";
        lume::wallpaper::PlaybackPreferences prefs;
        Expect(lume::wallpaper::DecodePlaybackPreferences(Read(path),prefs),"load the initial display selection");
        prefs.displays.push_back({fixture.otherDisplay,item.id,false,0,true});
        std::string encoded;
        Expect(lume::wallpaper::EncodePlaybackPreferences(prefs,encoded),"save a second independent display");
        Write(path,encoded);
    }
    std::string rejectedId;
    if(scenario==UnlockCase::RejectedApply) {
        const auto source=base/"candidate.mp4";
        Write(source,"rejected video");
        const auto item=fixture.Import(source);
        rejectedId=item.id;
        Write(fs::path(fs::u8path(item.path).wstring()+L".reject-pause-read"),"fail once");
    }
    Expect(fixture.session->Restore(),"restore with automatic restart after unlocking disabled");
    fixture.AutomaticPause(false);
    const auto pid=fixture.PlayerPid();
    const auto saved=Read(fixture.root/"preferences.json");
    const auto notification=SessionNotificationWindow();
    const auto wallpaperId=Screen(State(*fixture.session),fixture.display).at("wallpaperId").get<std::string>();
    if(peer)Expect(Screen(State(*fixture.session),fixture.otherDisplay).at("state")=="playing",
        "the peer display is playing before the lock");
    SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK,0);
    fixture.AutomaticPause(true);
    if(scenario!=UnlockCase::Normal) {
        fixture.holdPoll=true;
        fixture.session->HandlePage({Action::Snapshot});
        Expect(Wait([&]{return fixture.pollHeld.load();}),"hold the old poll while the desktop is still locked");
        const lume::ui::WallpaperPageCommand resume{Action::Resume,{},fixture.display};
        const lume::ui::WallpaperPageCommand apply{Action::Apply,wallpaperId,fixture.display};
        if(scenario==UnlockCase::ResumeBefore)fixture.session->HandlePage(resume);
        if(scenario==UnlockCase::ApplyBefore)fixture.session->HandlePage(apply);
        SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
        // No synchronization barrier between the UI's unlock and a user's next command.
        if(scenario==UnlockCase::RejectedResume)Write(fs::path(fixture.media.wstring()+L".reject-pause-read"),"fail once");
        if(scenario==UnlockCase::ResumeAfter||scenario==UnlockCase::UnlockAgain)
            for(unsigned i=0;i<128;++i)SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
        if(scenario==UnlockCase::ResumeAfter||scenario==UnlockCase::RejectedResume||scenario==UnlockCase::UnlockAgain)
            fixture.session->HandlePage(resume);
        if(scenario==UnlockCase::UnlockAgain)SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
        if(scenario==UnlockCase::ApplyAfter)fixture.session->HandlePage(apply);
        if(scenario==UnlockCase::RejectedApply)fixture.session->HandlePage({Action::Apply,rejectedId,fixture.display});
        fixture.releasePoll.set_value();
    }else SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
    if(scenario==UnlockCase::RejectedResume||scenario==UnlockCase::RejectedApply)
        Expect(Wait([&]{return State(*fixture.session).value("error","")=="MPV_COMMAND_REJECTED";}),
            "a rejected command after unlock is reported to the page");
    fixture.AfterPoll();
    Expect(!fixture.pollTimedOut,"unlock and page commands finished before the old poll was released");
    if(scenario==UnlockCase::ResumeAfter||scenario==UnlockCase::ApplyAfter) {
        const auto screen=Screen(State(*fixture.session),fixture.display);
        Expect(fixture.PlayerPid()==pid&&fixture.PlayerPaused(false)&&screen.at("state")=="playing"&&
            screen.at("autoPaused")==false&&screen.at("wallpaperId")==wallpaperId&&
            Read(fixture.root/"preferences.json")==saved,
            "the next poll must not suppress an explicit successful command issued after unlock");
        if(scenario==UnlockCase::ResumeAfter)
            Expect(fixture.PauseCommands()==std::vector<bool>({false,true,false}),
                "an immediate resume never bounces back to pause");
        if(peer) {
            const auto other=Screen(State(*fixture.session),fixture.otherDisplay);
            Expect(other.at("state")=="paused"&&other.at("autoPaused")==true,
                "resuming one display keeps the other display suppressed");
            std::cout<<"unlock scope verified on two displays\n";
        }
        return;
    }
    if(scenario!=UnlockCase::RejectedResume) {
        const auto writes=fixture.PauseCommands();
        Expect(writes.size()>=2&&!writes.front()&&std::all_of(writes.begin()+1,writes.end(),[](bool value){return value;}),
            "a stale poll or pre-unlock request must never briefly start the locked player");
    }
    Expect(fixture.PlayerPid()==pid&&fixture.PlayerPaused(true)&&fixture.Player(true).at("media")==fixture.media.u8string()&&
        Screen(State(*fixture.session),fixture.display).at("autoPaused")==true&&
        Read(fixture.root/"preferences.json")==saved,
        "the default lock policy holds the existing player paused until an explicit resume");
    fixture.session->HandlePage({Action::Resume,{},fixture.display});
    fixture.AutomaticPause(false);
    Expect(fixture.PlayerPid()==pid,"explicit resume clears lock suppression in the same player");
}
void DeferredUnlockApply(const fs::path& base,bool reapply) {
    PlaybackFixture fixture(base,PerformanceSettings{},".mp4",false);
    const auto source=base/"candidate.mp4";
    Write(source,"queued video");
    const auto item=fixture.Import(source);
    lume::wallpaper::CatalogResult catalog;
    catalog.videoCatalogLoaded=true;
    for(const auto& id:{std::string("blocked"),item.id})
        catalog.items.push_back({id,id,lume::wallpaper::MediaKind::Video,"https://static.lumedesktop.com/lume/test.jpg",
            "https://static.lumedesktop.com/lume/wallpapers/official/videos/test.mp4",1920,1080,100,std::string(64,'a')});
    lume::wallpaper::CatalogCache cache(fixture.root.u8string());
    Expect(cache.Save(catalog).ok&&fixture.session->Restore(),"restore a cached catalog without network access");
    fixture.AutomaticPause(false);
    // Hold the first admission and make the second file available only after
    // unlock. AdvanceDownloads must then use the real queued apply targets.
    fixture.session->HandlePage({Action::Download,"blocked"});
    Expect(Wait([&]{return fixture.waitingDownload=="blocked";}),"hold the first download before any network I/O");
    const auto path=fs::u8path(item.path);
    fs::rename(path,base/"held.mp4");
    const lume::ui::WallpaperPageCommand apply{Action::Apply,item.id,fixture.display};
    fixture.session->HandlePage(apply);
    Expect(Wait([&]{return State(*fixture.session)["downloadQueue"]==Json::array({item.id});}),
        "the apply waits for a missing catalog file before lock");
    const auto notification=SessionNotificationWindow();
    SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK,0);
    fixture.AutomaticPause(true);
    SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
    if(reapply)fixture.session->HandlePage(apply);
    fixture.AfterPoll();
    Expect(fixture.PlayerPaused(true),"the first wallpaper stays suppressed while the download waits");
    fs::rename(base/"held.mp4",path);
    fixture.denyDownload("WALLPAPER_DOWNLOAD_AUTHORIZATION");
    Expect(Wait([&]{return Screen(State(*fixture.session),fixture.display).value("wallpaperId","")==item.id;}),
        "the queued request applies the now-local candidate");
    fixture.AfterPoll();
    const auto screen=Screen(State(*fixture.session),fixture.display);
    const auto player=fixture.Player(true);
    Expect(fixture.waitingDownload=="blocked"&&player.at("media")==item.path&&player.at("pause")==!reapply&&
        screen.at("state")==std::string(reapply?"playing":"paused")&&screen.at("autoPaused")==!reapply,
        "only an apply requested after unlock can release suppression when its download completes");
}
void DisplayChangePlayback(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(false));
    Expect(fixture.session->Restore(),"restore manually paused video before a display change");
    fixture.Ready();
    const auto pid=fixture.PlayerPid();
    const auto saved=Read(fixture.root/"preferences.json");
    SendMessageW(SessionNotificationWindow(),WM_DISPLAYCHANGE,0,0);
    Expect(Wait([&]{
        const auto current=fixture.PlayerPid();
        const auto player=fixture.Player();
        return current&&current!=pid&&player.is_object()&&player.value("running",false)&&player.value("pause",false);
    },5000),"display notification refreshes the player even with unchanged bounds and preserves manual pause");
    Expect(Read(fixture.root/"preferences.json")==saved,"display refresh does not rewrite playback choices");
}
void EarlyResumePlayback(const fs::path& base) {
    auto settings=FullscreenPolicy(false);
    settings.restartAfterLockScreen=true;
    PlaybackFixture fixture(base,settings);
    const auto restoredAt=GetTickCount64();
    Expect(fixture.session->Restore(),"restore the early-resume playback gate");
    fixture.Ready();
    const auto notification=SessionNotificationWindow();
    const auto players=[&] {
        std::vector<DWORD> result;
        EnumChildWindows(fixture.parent,[](HWND child,LPARAM context)->BOOL {
            DWORD pid=0;GetWindowThreadProcessId(child,&pid);
            auto& values=*reinterpret_cast<std::vector<DWORD>*>(context);
            if(pid!=GetCurrentProcessId()&&std::find(values.begin(),values.end(),pid)==values.end())values.push_back(pid);
            return TRUE;
        },reinterpret_cast<LPARAM>(&result));
        return result;
    };
    const auto paused=[&] {
        const auto state=fixture.Player();
        return state.is_object()&&state.value("running",false)&&state.value("pause",false);
    };
    Expect(Wait([&]{return players().size()==1&&paused();}),
        "one owned child restores the actual manual pause");
    const auto preferences=Read(fixture.root/"preferences.json");
    struct DisplayPower {GUID setting;DWORD length;DWORD value;};
    DisplayPower power{GUID_CONSOLE_DISPLAY_STATE,sizeof(DWORD),0};
    auto freshAt=restoredAt;
    for(unsigned cycle=0;cycle<2;++cycle) {
        const auto before=players();
        power.value=0;
        SendMessageW(notification,WM_POWERBROADCAST,PBT_POWERSETTINGCHANGE,reinterpret_cast<LPARAM>(&power));
        Expect(GetTickCount64()-freshAt<3000,"new display-off cycle invalidates a recently started child");
        const auto revision=State(*fixture.session).value("revision",std::uint64_t{0});
        power.value=1;
        SendMessageW(notification,WM_POWERBROADCAST,PBT_POWERSETTINGCHANGE,reinterpret_cast<LPARAM>(&power));
        Expect(Wait([&] {
            const auto current=players();
            return current.size()==1&&current!=before&&
                State(*fixture.session).value("revision",std::uint64_t{0})>revision&&paused();
        },5000),"each independent early display return refreshes the child and retains manual pause");
        const auto after=players();freshAt=GetTickCount64();
        SendMessageW(notification,WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC,0);
        SendMessageW(notification,WM_POWERBROADCAST,PBT_APMRESUMESUSPEND,0);
        SendMessageW(notification,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
        Pump(250);
        Expect(players()==after,"same-burst resume notifications do not repeatedly restart the fresh child");
        Expect(Wait([&]{return players()==after&&paused();})&&Read(fixture.root/"preferences.json")==preferences,
            "resume events preserve actual manual pause and the saved preference bytes");
    }
    fixture.session->Shutdown();
    Expect(Wait([&]{return players().empty()&&GetWindow(fixture.parent,GW_CHILD)==nullptr;}),
        "early-resume gate releases every owned embedded child and container");
}
void FailedStaticSwitchKeepsSessionPlaying(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(true),".webp");
    const auto sourceVideo=base/"next.mp4";
    Write(sourceVideo,"video fixture");
    const auto importedVideo=fixture.Import(sourceVideo);
    // SwitchMedia confirms the previous pause on the candidate before committing.
    const auto reject=fs::path(fs::u8path(importedVideo.path).wstring()+L".reject-pause-read");
    Write(reject,"fail once");
    Expect(fixture.session->Restore(),"restore the static switch session");
    fixture.Ready();
    const auto initial=State(*fixture.session);
    const auto previous=Screen(initial,fixture.display);
    const auto pid=fixture.PlayerPid();
    const auto preferences=Read(fixture.root/"preferences.json");
    lume::ui::WallpaperPageCommand apply;
    apply.action=Action::Apply;apply.id=importedVideo.id;apply.display=fixture.display;
    fixture.session->HandlePage(apply);
    Expect(Wait([&] {
        return State(*fixture.session).value("revision",std::uint64_t{0})>
            initial.value("revision",std::uint64_t{0});
    },5000),"rejected video switch publishes a terminal snapshot");
    const auto state=State(*fixture.session);
    Expect(!fs::exists(reject)&&state.value("error",std::string{})=="MPV_COMMAND_REJECTED",
        "rejected video switch publishes its original playback error");
    const auto screen=Screen(state,fixture.display);
    Expect(screen["wallpaperId"]==previous["wallpaperId"]&&screen["state"]=="paused",
        "failed video switch keeps the previous static wallpaper and pause state");
    Expect(screen["error"]=="","candidate playback rejection does not replace the retained display's healthy status");
    Expect(Read(fixture.root/"preferences.json")==preferences,
        "failed video switch does not persist an unconfirmed wallpaper");
    Expect(Wait([&] {
        const auto player=fixture.Player(true);
        return pid&&fixture.PlayerPid()==pid&&player.is_object()&&player.value("media","")==fixture.media.u8string()&&
            player.value("running",false)&&player["pause"]==true&&
            player["properties"]["volume"]==23&&player["properties"]["panscan"]==0.0;
    }),
        "the actual player restores the old media, process, pause, volume and fit");
    fixture.session->HandlePage(apply);
    Expect(Wait([&]{
        const auto retry=State(*fixture.session);
        const auto current=Screen(retry,fixture.display);
        return current.value("wallpaperId","")==importedVideo.id&&current.value("state","")=="playing"&&
            retry.value("error","missing").empty();
    }),"retry commits the video after the transient rejection");
}
void WriteNativeBitmap(const fs::path& source,DWORD rgb=0x0000ff00) {
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize=sizeof(info);info.biWidth=2;info.biHeight=2;
    info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;info.biSizeImage=16;
    file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(info);file.bfSize=file.bfOffBits+16;
    {
        std::ofstream image(source,std::ios::binary);
        const std::array<DWORD,4> pixels={rgb,rgb,rgb,rgb};
        image.write(reinterpret_cast<const char*>(&file),sizeof(file));
        image.write(reinterpret_cast<const char*>(&info),sizeof(info));
        image.write(reinterpret_cast<const char*>(pixels.data()),sizeof(pixels));
        Expect(bool(image),"write owned BMP image fixture");
    }
}
void NativeStaticWithoutPlayer(const fs::path& base,bool official,bool mounted=false) {
    fs::create_directories(base);
    const auto source=base/"native.bmp";
    WriteNativeBitmap(source);
    const auto root=base/"library";
    lume::wallpaper::Library library(root.u8string());
    Expect(library.Load().ok,"load isolated native static library");
    lume::wallpaper::LibraryResult registered;
    if(official) {
        const auto encrypted=root/"media"/"native.apk";
        fs::create_directories(encrypted.parent_path());
        std::string failure;
        auto writer=lume::platform::windows::wallpaper::MakeProtectedWriterFactory(root.u8string())(
            encrypted.u8string(),failure);
        const auto clear=Read(source);
        Expect(writer&&writer->Append(reinterpret_cast<const std::uint8_t*>(clear.data()),clear.size(),failure)&&
            writer->Finish(failure),"encrypt owned static fixture with production writer");
        lume::wallpaper::CatalogItem item;
        item.id="native-static-fixture";item.title="Native static fixture";
        item.kind=lume::wallpaper::MediaKind::Image;
        item.thumbnailUrl="https://static.lumedesktop.com/lume/native.bmp";
        item.mediaUrl=item.thumbnailUrl;item.width=2;item.height=2;item.sizeBytes=clear.size();
        item.sha256=std::string(64,'a');
        registered=library.RegisterDownload(item,encrypted.u8string());
    } else if(mounted) {
        fs::create_directories(root);
        const auto folder=base/"pictures";
        fs::create_directories(folder);
        fs::copy_file(source,folder/"original.bmp");
        lume::platform::windows::wallpaper::FolderPreferences settings;
        settings.discover=false;settings.roots.push_back(folder.u8string());
        registered.ok=settings.Save(root.u8string());
    } else registered=library.ImportLocal(source.u8string());
    Expect(registered.ok,"register the isolated native static fixture");
    const auto displays=lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(),"native static fixture enumerates a display");
    const auto parent=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Native session fixture",
        WS_POPUP,-30000,-30000,320,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Expect(parent!=nullptr,"create owned offscreen native parent");
    auto options=ImportOptions(root);options.verificationParent=parent;
    // The executable deliberately does not exist; static decode must never need it.
    options.executable=(root/"missing-mpv.exe").wstring();
    try {
        Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(session.Restore(),"restore native static session without a player");
        Expect(Wait([&]{return State(session).contains("library")&&!session.HasWork();}),
            "native static session publishes initial state");
        Expect(State(session)["playerAvailable"]==false,"video player remains accurately unavailable");
        if(mounted) {
            session.HandlePage({Action::ScanFolders});
            Expect(Wait([&]{return State(session)["folderItems"].size()==1&&!session.HasWork();}),
                "background scan publishes read-only items");
            const auto snapshot=State(session);
            registered.id=snapshot["folderItems"][0]["id"].get<std::string>();
            Expect(snapshot["library"].empty(),"no import or download");
            session.HandlePage({Action::RevealFile,registered.id});
            Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_REVEAL_DISABLED";}),
                "verification dispatch resolves a scanned file without launching Explorer");
            session.HandlePage({Action::Remove,registered.id});
            Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_LIBRARY_NOT_FOUND";}),
                "managed deletion cannot touch mounted files");
            session.HandlePage({Action::FolderFavorite,registered.id,0,0,true});
            Expect(Wait([&]{return State(session)["folders"]["favorites"].size()==1;}),"favorite persisted");
        }
        lume::ui::WallpaperPageCommand command;
        command.action=Action::Apply;command.id=registered.id;command.display=displays.front().id;
        session.HandlePage(command);
        Expect(Wait([&]{return Screen(State(session),command.display).value("state","")=="playing";},5000),
            "static image applies through production actor with no mpv executable");
        if(mounted) {
            session.HandlePage({Action::FolderRotation,"",command.display,0,false,5});
            Expect(Wait([&]{return State(session)["folders"]["rotations"].size()==1;}),"set shuffle timer");
            session.HandlePage({Action::RemoveFolder,State(session)["folders"]["roots"][0]["id"].get<std::string>()});
            Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_MEDIA_IN_USE";}),
                "active folder cannot be detached");
        }
        DWORD childProcess=0;
        const auto host=GetWindow(parent,GW_CHILD);
        GetWindowThreadProcessId(host,&childProcess);
        Expect(host&&childProcess==GetCurrentProcessId()&&GetWindow(host,GW_CHILD)==nullptr,
            "native image owns only an in-process drawing window");
        command.action=Action::Fit;command.flag=false;session.HandlePage(command);
        Expect(Wait([&]{return Screen(State(session),command.display).value("fit","")=="contain";}),
            "native image accepts and persists contain fit");
        command.action=Action::Pause;session.HandlePage(command);
        Expect(Wait([&]{return Screen(State(session),command.display).value("state","")=="paused";}),
            "native image preserves manual pause semantics");
        session.Shutdown();
        Expect(GetWindow(parent,GW_CHILD)==nullptr,"native actor shutdown releases its host");
        Session reopened(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(reopened.Restore(),"reopen native static session without a player");
        Expect(Wait([&]{return Screen(State(reopened),command.display).value("state","")=="paused";},5000),
            "native image restores persisted wallpaper and pause without mpv");
        command.action=Action::StopAll;reopened.HandlePage(command);
        Expect(Wait([&]{return Screen(State(reopened),command.display).value("state","")=="stopped"&&
            !reopened.HasWork();}),"native image cancels and releases actor ownership");
        if(mounted) {
            const auto state=State(reopened);
            Expect(state["folders"]["recent"][0]==registered.id&&state["folders"]["favorites"][0]==registered.id&&
                state["folders"]["rotations"].empty(),"recent and favorite restored, stop clears shuffle");
            reopened.HandlePage({Action::RemoveFolder,state["folders"]["roots"][0]["id"].get<std::string>()});
            Expect(Wait([&]{return State(reopened)["folderItems"].empty()&&!reopened.HasWork();})&&
                Read(base/"pictures"/"original.bmp")==Read(source),"disconnect keeps original untouched");
        }
        reopened.Shutdown();
        if(official) {
            const auto stored=library.Find(registered.id);
            Expect(stored&&stored->protectedMedia&&Read(fs::u8path(stored->localPath)).substr(0,8)=="LUMEWP02",
                "official native image remains encrypted at rest after apply and restore");
            std::size_t mediaFiles=0;
            for(const auto& entry:fs::directory_iterator(root/"media")) {
                ++mediaFiles;Expect(entry.path().extension()==".apk","protected playback exports no cleartext media");
            }
            Expect(mediaFiles==1,"protected native playback creates no extra cache file");
        }
    } catch(...) {DestroyWindow(parent);throw;}
    DestroyWindow(parent);
}
void WallpaperAccent(const fs::path& base) {
    using namespace lume::platform::windows::wallpaper;
    fs::create_directories(base);
    const auto file=base/"poster.gif";
    // Two 1x1 frames using palette entries #13689a and #f28718.
    const unsigned char gif[]={
        'G','I','F','8','9','a',1,0,1,0,128,0,0,0x13,0x68,0x9a,0xf2,0x87,0x18,
        44,0,0,0,0,1,0,1,0,0,2,2,68,1,0,
        44,0,0,0,0,1,0,1,0,0,2,2,76,1,0,59
    };
    Write(file,{reinterpret_cast<const char*>(gif),sizeof(gif)});
    Expect(SampleWallpaperAccent(file.native(),nullptr)==0x13689au,"use frame zero of an animated poster");
    Expect(SampleWallpaperAccent(file.generic_wstring(),nullptr)==0x13689au,
        "library paths using forward slashes still resolve to a local file");
    StaticImage image;std::string error;
    Expect(LoadStaticImage(file.native(),nullptr,64,64,false,nullptr,image,error)==StaticImageLoad::Unsupported,
        "native playback still rejects animations");
    std::atomic<bool> cancelled{true};
    Expect(!SampleWallpaperAccent(file.native(),&cancelled),"cancel obsolete decode");
    Write(file,"broken");
    Expect(!SampleWallpaperAccent(file.native(),nullptr),"corrupt preview returns no replacement color");
}
void EngineTransfer(const fs::path& base) {
    const auto root=base/"library",folder=base/"projects";
    fs::create_directories(root);fs::create_directories(folder/"1234");
    WriteNativeBitmap(folder/"still.bmp");
    WriteNativeBitmap(base/"windows.bmp",0x13689a);
    WriteNativeBitmap(folder/"1234"/"poster.bmp",0xb03091);
    Write(folder/"1234"/"project.json",R"({"title":"Video","file":"sample.webm","type":"video","preview":"poster.bmp"})");
    Write(folder/"1234"/"sample.webm","sample");
    lume::platform::windows::wallpaper::FolderPreferences settings;
    settings.discover=false;settings.roots={folder.u8string()};
    Expect(settings.Save(root.u8string()),"prepare handoff fixtures");
    const auto displays=lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(),"handoff fixture has display");
    const auto primary=std::find_if(displays.begin(),displays.end(),[](const auto& d){return d.primary;});
    const auto display=(primary!=displays.end()?*primary:displays.front()).id;
    const auto parent=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Transfer fixture",
        WS_POPUP,-30000,-30000,320,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Expect(parent!=nullptr,"create offscreen transfer fixture");
    auto options=ImportOptions(root);options.verificationParent=parent;
    std::atomic<unsigned> accent{0},samples{0};
    std::atomic<bool> badSample{false},delaySample{false},sampleStarted{false};
    const auto owner=GetCurrentThreadId();
    options.verificationSystemWallpaperPaths=[&]{
        if(badSample.exchange(false))return std::vector<std::wstring>{(base/"bad.bmp").wstring()};
        if(delaySample) {
            sampleStarted=true;
            const auto until=GetTickCount64()+7000;
            while(delaySample&&GetTickCount64()<until)Sleep(5);
        }
        return std::vector<std::wstring>{(base/"windows.bmp").wstring()};
    };
    options.wallpaperAccent=[&](unsigned color){
        if(GetCurrentThreadId()!=owner){accent=color;++samples;}
    };
    std::atomic<int> outcome{0};
    options.verificationEngineCompletion=[&](std::uint64_t screen,unsigned monitor)->std::optional<bool>{
        if(screen!=display||monitor!=0)return false;
        const auto result=outcome.load();
        if(!result)return std::nullopt;
        return result>0;
    };
    try {
        Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(session.Restore()&&Wait([&]{return !session.State().empty()&&!session.HasWork();}),"transfer ready");
        Expect(Wait([&]{return accent==0x13689a;}),"sample Windows wallpaper on background startup without a page");
        session.RefreshAccent();
        Expect(Wait([&]{return samples==2;}),"explicit refresh re-emits the current color");
        Write(base/"bad.bmp","corrupt");
        badSample=true;
        session.RefreshAccent();
        Expect(Wait([&]{return !badSample.load();}),"attempt to decode the broken preview");
        Expect(samples==2&&accent==0x13689a,"unreadable wallpaper retains the previous color");
        WriteNativeBitmap(base/"windows.bmp",0x2080ab);
        session.HandlePage({Action::ScanFolders});
        Expect(Wait([&]{return State(session)["folderItems"].size()==2&&!session.HasWork();}),"image and WE project");
        const auto snapshot=State(session);
        std::string still,video;
        for(const auto& item:snapshot.at("folderItems"))
            (item.value("engine",false)?video:still)=item.at("id").get<std::string>();
        Expect(!video.empty()&&!still.empty(),"identify local files");
        delaySample=true;
        session.RefreshAccent();
        Expect(Wait([&]{return sampleStarted.load();}),"hold the previous Windows sample in flight");
        session.HandlePage({Action::ApplyAll,still});
        Expect(Wait([&]{
            const auto state=State(session);
            for(const auto& d:displays)if(Screen(state,d.id).value("state","")!="playing")return false;
            return true;
        },5000),"apply still before transfer");
        delaySample=false;
        Expect(Wait([&]{return accent==0x00ff00&&samples==3;}),
            "a slow old sample is discarded without delaying the new wallpaper");
        session.HandlePage({Action::FolderRotation,"",display,0,false,5});
        Expect(Wait([&]{return State(session)["folders"]["rotations"].size()==1;}),"enable shuffle");
        session.HandlePage({Action::ApplyLocal,video,display});
        Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_BUSY";})&&
            Screen(State(session),display).value("wallpaperId","")==still,"theme respects active rotation");
        const auto open=[&]{
            session.HandlePage({Action::OpenEngine,video,display});
            Expect(Wait([&]{return Screen(State(session),display).value("openingEngine","")==video;}),"await delivery");
            Expect(Screen(State(session),display).value("wallpaperId","")==still,"retain still until delivery");
        };
        open();
        outcome=-1;
        Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_ENGINE_FAILED";}),"failed delivery reported");
        Expect(Screen(State(session),display).value("state","")=="playing"&&
            State(session)["folders"]["rotations"].size()==1,"failure preserves image and timer");
        Expect(accent==0x00ff00&&samples==3,"failed transfer and state-only updates do not resample");
        outcome=0;
        open();
        WriteNativeBitmap(folder/"still.bmp",0x556688);
        session.HandlePage({Action::Apply,still,display});
        Expect(Wait([&]{return !Screen(State(session),display).contains("openingEngine");}),"new apply cancels release");
        Expect(Wait([&]{return accent==0x556688;}),"re-applying a replaced file refreshes its color");
        outcome=1;Pump(200);
        Expect(Screen(State(session),display).value("state","")=="playing","late success cannot undo newer apply");
        session.HandlePage({Action::OpenEngine,video,display});
        Expect(Wait([&]{
            const auto state=State(session);
            return Screen(state,display).value("state","")=="stopped"&&state.at("folders").at("recent").at(0)==video;
        }),"successful transfer releases only the requested display");
        Expect(Wait([&]{return accent==0xb03091;}),"primary WE poster wins over other displays after acknowledgement");
        Expect(State(session)["folders"]["rotations"].empty(),"no shuffle can reclaim the display");
        for(const auto& d:displays)if(d.id!=display)
            Expect(Screen(State(session),d.id).value("wallpaperId","")==still,"preserve other display");
        session.Shutdown();
        Session reopened(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(reopened.Restore()&&Wait([&]{
            const auto state=State(reopened);
            for(const auto& d:displays)if(Screen(state,d.id).value("state","")!=
                (d.id==display?"stopped":"playing"))return false;
            return true;
        },5000),"restart does not restore the released wallpaper or stop other screens");
        Expect(Wait([&]{return accent==(displays.size()>1?0x556688u:0x2080abu);}),
            "on restart prefer another assigned screen over Windows, forget previous WE handoff");
        reopened.HandlePage({Action::StopAll});
        Expect(Wait([&]{return !reopened.HasWork();}),"transfer fixture idle");
        Expect(Wait([&]{return accent==0x2080ab;}),"stop returns to Windows wallpaper");
    }catch(...){DestroyWindow(parent);throw;}
    DestroyWindow(parent);
}
void MountedVideo(const fs::path& base,const fs::path& player={},const fs::path& movie={}) {
    const auto root=base/"library",folder=base/"projects"/"1234";
    fs::create_directories(root);fs::create_directories(folder);
    WriteNativeBitmap(folder/"poster.bmp",0xf28718);
    Write(folder/"project.json",R"({"title":"Video","file":"sample.webm","type":"video","preview":"poster.bmp"})");
    if(movie.empty())Write(folder/"sample.webm","Controlled session media");
    else fs::copy_file(movie,folder/"sample.webm");
    lume::platform::windows::wallpaper::FolderPreferences settings;
    settings.discover=false;settings.roots.push_back(folder.parent_path().u8string());
    Expect(settings.Save(root.u8string()),"prepare external projects");
    auto options=ImportOptions(root);
    std::array<wchar_t,32768> module{};
    GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));
    options.executable=player.empty()?(fs::path(module.data()).parent_path()/"lume-mpv-process-controller-test.exe").wstring():player.wstring();
    const auto displays=lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(),"video fixture has display");
    const auto display=displays.front().id;
    const auto parent=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Folder session fixture",
        WS_POPUP,-30000,-30000,320,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Expect(parent!=nullptr,"create verification surface");
    options.verificationParent=parent;
    std::atomic<unsigned> accent{0};
    options.wallpaperAccent=[&](unsigned color){accent=color;};
    try {
        Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(session.Restore()&&Wait([&]{return !session.State().empty()&&!session.HasWork();}),"ready for folder scan");
        session.HandlePage({Action::ScanFolders});
        Expect(Wait([&]{return State(session)["folderItems"].size()==1&&!session.HasWork();}),"one project");
        const auto id=State(session)["folderItems"][0]["id"].get<std::string>();
        session.HandlePage({Action::OpenEngine,id,display});
        Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_SYSTEM_EFFECTS_DISABLED";}),
            "verification blocks external engine launches");
        session.HandlePage({Action::ApplyLocal,"absent-id",display});
        Expect(Wait([&]{return State(session).value("error","")=="WALLPAPER_FILE_MISSING";})&&
            State(session)["download"]["status"]=="idle","missing theme media never starts a download");
        session.HandlePage({Action::ApplyLocal,id,display,0,false});
        const bool started=Wait([&]{return Screen(State(session),display).value("state","")=="playing";},8000);
        if(!started)throw std::runtime_error("play project video: "+State(session).value("error",""));
        Expect(Wait([&]{return accent==0xf28718;}),"sample the local project poster for a playing video");
        session.HandlePage({Action::Pause,"",display});
        Expect(Wait([&]{return Screen(State(session),display).value("state","")=="paused";}),"pause project video");
        Expect(Screen(State(session),display).value("fit","")=="contain","theme restores display fit");
        session.HandlePage({Action::ApplyLocal,id,display,0,true});
        Expect(Wait([&]{const auto screen=Screen(State(session),display);
            return screen.value("fit","")=="cover"&&screen.value("state","")=="paused";}),
            "changing theme fit keeps a paused video paused");
        session.HandlePage({Action::Resume,"",display});
        Expect(Wait([&]{return Screen(State(session),display).value("state","")=="playing";}),"resume project video");
        session.HandlePage({Action::Stop,"",display});
        Expect(Wait([&]{return !session.HasWork()&&Screen(State(session),display).value("state","")=="stopped";}),
            "stop project video");
        Expect(State(session)["library"].empty()&&fs::is_regular_file(folder/"sample.webm"),"no managed copy");
    }catch(...){DestroyWindow(parent);throw;}
    DestroyWindow(parent);
}
void BalancedPlaybackTimeout(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(false),".mp4",false);
    fixture.fullscreenApplication=true;
    ReadGate startup(fixture.root/"library.json");
    Expect(fixture.session->Restore(),"start a gated restored player");
    Expect(Wait([&]{return startup.Blocked();}),"startup is held before the first frame");
    auto result=std::async(std::launch::async,[&]{return fixture.session->SetBalancedMode(true);});
    const bool finished=Wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;},4000);
    startup.Release();
    Expect(finished&&!result.get(),"blocked startup mode request expires");
    fixture.AutomaticPause(false);
    fixture.Snapshot();
    fixture.AutomaticPause(false);
    fixture.session->Shutdown();
    Expect(fixture.PauseCommands()==std::vector<bool>{false},
        "the expired request never sends a late pause, filter or sampler command");
}
void BalancedPlaybackShutdown(const fs::path& base) {
    PlaybackFixture fixture(base,FullscreenPolicy(false),".mp4",false);
    fixture.fullscreenApplication=true;
    Expect(fixture.session->Restore(),"start playback before in-flight shutdown");
    fixture.AutomaticPause(false);
    const auto preferences=Read(fixture.root/"preferences.json");
    // Gate the real player's next IPC reply. This actor cannot execute a
    // queued policy change while it is waiting for the manual pause command.
    const auto control=fs::path(fixture.media.wstring()+L".control.json");
    Write(control,"{}");
    ReadGate reply(control);
    fixture.session->HandlePage({Action::Pause,{},fixture.display});
    Expect(Wait([&]{return reply.Blocked();}),"the player is handling an actual command");
    auto result=std::async(std::launch::async,[&]{return fixture.session->SetBalancedMode(true);});
    const bool pending=result.wait_for(std::chrono::milliseconds(40))==std::future_status::timeout;
    bool cancelledBeforeRelease=false;
    std::thread release([&]{
        cancelledBeforeRelease=result.wait_for(std::chrono::milliseconds(600))==std::future_status::ready;
        reply.Release();
    });
    fixture.session->Shutdown();
    release.join();
    Expect(pending&&cancelledBeforeRelease&&!result.get(),
        "shutdown cancels queued settings even while an actual player command is blocked");
    Expect(Read(fixture.root/"preferences.json")==preferences&&
        GetWindow(fixture.parent,GW_CHILD)==nullptr&&!fixture.session->HasWork(),
        "shutdown does not persist an unconfirmed pause or leave an owned player");
}
void BalancedDuringImport(const fs::path& base) {
    ImportFixture fixture(base);
    const auto source=fixture.Source("blocked.jpg");
    ReadGate read(source);
    fixture.session.HandleDroppedFiles({source.wstring()});
    Expect(Wait([&]{return read.Blocked();}),"network worker is occupied by real import I/O");
    const auto before=GetTickCount64();
    const auto applied=SetBalanced(fixture.session,false);
    const auto elapsed=GetTickCount64()-before;
    const auto state=State(fixture.session);
    read.Release();fixture.Idle();
    Expect(applied&&elapsed<1000&&state["status"]=="busy",
        "mode jobs do not wait for or cancel the independent network worker");
    Expect(fixture.Persisted().size()==1,"network operation finishes normally after mode changes");
}
void SessionLifecycle(const fs::path& root) {
    std::filesystem::create_directories(root);
    lume::wallpaper::CatalogCache cache(root.u8string());
    lume::wallpaper::CatalogResult cached;
    cached.videoCatalogLoaded=true;
    cached.items.push_back({"cached-video","Cached video",lume::wallpaper::MediaKind::Video,
        "https://static.lumedesktop.com/lume/test.jpg","https://static.lumedesktop.com/lume/test.mp4",
        1920,1080,100,std::string(64,'a')});
    cached.items.front().heroThumbnailUrl="https://static.lumedesktop.com/lume/test-hero.jpg";
    cached.items.front().homeOrder=0;
    Expect(cache.Save(cached).ok,"seed validated offline catalog in an isolated library");
    {
        std::ofstream legacy(root/"favorites.json");
        legacy << R"({"version":1,"ids":["cached-video"]})";
    }
    lume::shell::WallpaperSessionOptions options;
    options.root=root.u8string();options.executable=(root/"missing-mpv.exe").wstring();options.verification=true;
    unsigned notifications=0;
    std::wstring lastUpdate;
    lume::shell::WallpaperSession session(GetModuleHandleW(nullptr),options,[&](const std::wstring& update){
        ++notifications;lastUpdate=update;
    });
    Expect(session.Restore(),"restore isolated empty wallpaper library");
    for(unsigned i=0;i<100&&!notifications;++i)Pump(10);
    Expect(notifications>0,"host receives asynchronous initial snapshot");
    const auto wide=session.State();
    const auto state=nlohmann::json::parse(wide);
    Expect(state["type"]=="wallpaper-state"&&state["library"].empty()&&!state["playerAvailable"]&&
        !state["pauseFullscreen"],"fresh snapshot preserves original muted and unthrottled defaults");
    Expect(!session.HasWork(),"empty wallpaper does not keep shell alive");
    Expect(state["likedIds"].empty(),"shared device favorites are not loaded into an account");
    Expect(session.IsOfficialId("cached-video")&&!session.IsOfficialId("missing")&&!session.IsOfficialId("../x"),
        "account routing accepts only known official catalog or downloaded IDs");
    Expect(state["catalog"].size()==1&&state["catalogStatus"]=="ready"&&
        state["catalogError"]=="WALLPAPER_CATALOG_CACHED",
        "startup exposes cached official metadata without a network request or player");
    Expect(state["catalog"][0].value("heroThumbnail","")=="https://static.lumedesktop.com/lume/test-hero.jpg"&&
        state["catalog"][0].value("homeOrder",-1)==0&&
        state["catalog"][0]["thumbnail"]=="https://static.lumedesktop.com/lume/test.jpg",
        "page snapshot carries the ordered hero cover separately from the card thumbnail");
    lume::ui::WallpaperPageCommand command;command.action=lume::ui::WallpaperAction::Like;
    command.id="cached-video";command.flag=true;
    const auto beforeLikeNotifications=notifications;
    session.HandlePage(command);
    for(unsigned i=0;i<100&&notifications==beforeLikeNotifications;++i)Pump(10);
    Expect(notifications>beforeLikeNotifications&&
        lastUpdate.find(L"WALLPAPER_AUTH_REQUIRED")!=std::wstring::npos&&
        lastUpdate.find(L"\"catalog\"")==std::wstring::npos&&
        lastUpdate.find(L"\"library\"")==std::wstring::npos,
        "direct actor likes require native account authorization");
    Expect(session.State().find(L"\"likedIds\":[]")!=std::wstring::npos&&
        std::filesystem::is_regular_file(root/"favorites.json"),
        "legacy favorites file is preserved without uploading or applying it");
    command.flag=false;session.HandlePage(command);Pump(80);
    Expect(session.State().find(L"\"likedIds\":[]")!=std::wstring::npos,
        "unauthorized unlikes cannot change device data");
    command.action=lume::ui::WallpaperAction::Apply;
    Expect(!state["displays"].empty(),"isolated state enumerates an actual monitor without changing it");
    command.id="missing";command.display=std::stoull(state["displays"][0]["id"].get<std::string>());
    const auto before=GetTickCount64();session.HandlePage(command);
    Expect(GetTickCount64()-before<100,"dispatch cannot block UI waiting for a player");
    Pump(100);
    Expect(session.State().find(L"missing")!=std::wstring::npos||
        session.State().find(L"NOT_FOUND")!=std::wstring::npos,"missing media is not marked playing");
    Expect(lastUpdate.find(L"\"catalog\"")==std::wstring::npos&&
        lastUpdate.find(L"\"library\"")==std::wstring::npos,
        "playback-only update does not resend the entire wallpaper catalog and library");
    Expect(session.State().find(L"\"catalog\"")!=std::wstring::npos,
        "reopened management page still receives a complete snapshot");
    command.action=lume::ui::WallpaperAction::Snapshot;
    session.HandlePage(command);Pump(50);
    Expect(lastUpdate.find(L"\"catalog\"")!=std::wstring::npos,
        "explicit page snapshot contains the complete catalog");
    session.Shutdown();session.Shutdown();
    Expect(!session.HasWork(),"shutdown cancels all module ownership");
    Expect(!session.Restore(),"disposed wallpaper session cannot restart stale cancellation state");
    lume::shell::WallpaperSession reopened(GetModuleHandleW(nullptr),options,[](const auto&){});
    Expect(reopened.Restore(),"reopen independent wallpaper session");
    for(unsigned i=0;i<100&&reopened.State().empty();++i)Pump(10);
    Expect(reopened.State().find(L"\"likedIds\":[]")!=std::wstring::npos,
        "a fresh session never reintroduces device-wide likes");
    reopened.Shutdown();
    lume::shell::WallpaperSession invalid(GetModuleHandleW(nullptr),{},[](const auto&){});
    Expect(!invalid.Restore(),"missing explicit config root cannot access installed data");
}
void DownloadAdmission(const fs::path& root) {
    fs::create_directories(root);
    lume::wallpaper::CatalogCache cache(root.u8string());lume::wallpaper::CatalogResult catalog;
    catalog.videoCatalogLoaded=true;catalog.items.push_back({"quota-video","Quota video",lume::wallpaper::MediaKind::Video,
        "https://static.lumedesktop.com/lume/test.jpg",
        "https://static.lumedesktop.com/lume/wallpapers/official/videos/quota.mp4",1920,1080,100,std::string(64,'a')});
    Expect(cache.Save(catalog).ok,"admission test seeds catalog without network");
    auto options=ImportOptions(root);std::function<void(std::string)> complete;unsigned requests=0;
    const auto owner=GetCurrentThreadId();
    options.authorizeDownload=[&](std::string id,std::string source,std::function<void(std::string)> callback) {
        Expect(GetCurrentThreadId()==owner&&id=="quota-video"&&source==catalog.items[0].mediaUrl,"admission reaches UI account port with catalog identity");
        ++requests;complete=std::move(callback);
    };
    Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
    Expect(session.Restore()&&Wait([&]{return !session.State().empty()&&!session.HasWork();}),"admission fixture initialized");
    session.HandlePage({Action::Download,"quota-video"});
    Expect(Wait([&]{return requests==1;}),"download asks for authorization before media");
    Expect(State(session)["download"]["received"]==0&&State(session)["library"].empty()&&fs::is_empty(root/"media"),
        "waiting for quota never writes media bytes or creates library entry");
    complete("WALLPAPER_DOWNLOAD_QUOTA");
    Expect(Wait([&]{return State(session)["download"]["status"]=="failed"&&!session.HasWork();}),"quota denial finishes without network download");
    Expect(State(session)["download"]["error"]=="WALLPAPER_DOWNLOAD_QUOTA"&&State(session)["library"].empty()&&fs::is_empty(root/"media"),
        "third guest and sixth member denial cannot leave any downloadable file");
    session.HandlePage({Action::Download,"quota-video"});
    Expect(Wait([&]{return requests==2;}),"new attempt obtains a new admission");
    session.HandlePage({Action::Cancel});complete({});
    Expect(Wait([&]{return State(session)["download"]["status"]=="cancelled"&&!session.HasWork();}),"cancelled admission cannot start media on late success");
    session.HandlePage({Action::Download,"quota-video"});
    Expect(Wait([&]{return requests==3;}),"shutdown test has pending admission");
    session.Shutdown();complete({});
    Expect(!session.HasWork()&&fs::is_empty(root/"media"),"late authorization after shutdown never touches destroyed actor");
}
void DownloadQueue(const fs::path& base) {
    const auto root=base/"library";
    fs::create_directories(root);
    const auto source=base/"native.bmp";
    WriteNativeBitmap(source);
    lume::wallpaper::Library library(root.u8string());
    Expect(library.Load().ok,"load isolated application library");
    const auto cached=library.ImportLocal(source.u8string());
    Expect(cached.ok,"register a playable local wallpaper");

    lume::wallpaper::CatalogResult catalog;
    catalog.imageCatalogLoaded=true;
    for(const auto* id:{"queue-first","queue-second","queue-third"}) {
        catalog.items.push_back({id,id,lume::wallpaper::MediaKind::Image,
            "https://static.lumedesktop.com/lume/test.jpg","https://static.lumedesktop.com/lume/test.jpg",
            2,2,128,std::string(64,'a')});
    }
    lume::wallpaper::CatalogCache cache(root.u8string());
    Expect(cache.Save(catalog).ok,"seed offline catalog for queue verification");
    const auto displays=lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(),"queue fixture enumerates a display");
    const auto display=displays.front().id;
    const auto parent=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Wallpaper queue fixture",
        WS_POPUP,-30000,-30000,320,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Expect(parent!=nullptr,"create offscreen wallpaper queue parent");
    auto options=ImportOptions(root);
    options.verificationParent=parent;
    std::vector<std::string> admitted;
    std::function<void(std::string)> complete;
    options.authorizeDownload=[&](std::string id,std::string,std::function<void(std::string)> callback) {
        admitted.push_back(std::move(id));
        complete=std::move(callback);
    };
    try {
        Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
        Expect(session.Restore()&&Wait([&]{return !session.State().empty()&&!session.HasWork();}),
            "isolated actor restores before starting the queue");
        session.HandlePage({Action::Apply,"queue-first",display});
        Expect(Wait([&]{return admitted==std::vector<std::string>{"queue-first"};}),
            "first download-and-apply starts authorization");
        session.HandlePage({Action::Download,"queue-second"});
        session.HandlePage({Action::Apply,"queue-third",display});
        session.HandlePage({Action::Download,"queue-second"});
        session.HandlePage({Action::Download,"queue-first"});
        session.HandlePage({Action::Apply,cached.id,display});
        Expect(Wait([&]{
            const auto state=State(session);
            return state["downloadQueue"]==Json::array({"queue-second","queue-third"})&&
                state["download"]["id"]=="queue-first"&&state["download"]["status"]=="running"&&
                Screen(state,display).value("wallpaperId","")==cached.id;
        }),"cached wallpaper applies on the real actor while two unique requests wait behind an undisturbed download");
        Expect(admitted.size()==1,"waiting items consume no authorization");

        complete("WALLPAPER_DOWNLOAD_AUTHORIZATION");
        Expect(Wait([&]{const auto state=State(session);return admitted.size()==2&&
            admitted.back()=="queue-second"&&state["download"]["id"]=="queue-second"&&
            state["downloadQueue"]==Json::array({"queue-third"});}),
            "ordinary failure starts the next request in order");
        Expect(State(session)["error"]=="WALLPAPER_DOWNLOAD_AUTHORIZATION",
            "failure remains visible when the active download advances");
        complete("WALLPAPER_DOWNLOAD_QUOTA");
        Expect(Wait([&]{const auto state=State(session);return state["download"]["status"]=="failed"&&
            state["download"]["error"]=="WALLPAPER_DOWNLOAD_QUOTA"&&state["downloadQueue"].empty();}),
            "daily quota denial stops remaining requests and keeps its reason visible");
        Expect(admitted.size()==2,"quota exhausted queue never authorizes the last request");

        session.HandlePage({Action::Download,"queue-third"});
        Expect(Wait([&]{return admitted.size()==3&&admitted.back()=="queue-third";}),
            "a later manual retry starts normally");
        auto cancelledAdmission=complete;
        session.HandlePage({Action::Download,"queue-first"});
        session.HandlePage({Action::Download,"queue-second"});
        Expect(Wait([&]{return State(session)["downloadQueue"]==Json::array({"queue-first","queue-second"});}),
            "a new queue forms independently");
        session.HandlePage({Action::CancelDownload,"queue-second"});
        Expect(Wait([&]{const auto state=State(session);return state["download"]["id"]=="queue-third"&&
            state["download"]["status"]=="running"&&state["downloadQueue"]==Json::array({"queue-first"});}),
            "cancel a waiting wallpaper without affecting the active or other queued request");
        Expect(admitted.size()==3,"cancelling a waiting wallpaper does not request authorization for it");
        session.HandlePage({Action::CancelDownload,"queue-third"});
        Expect(Wait([&]{const auto state=State(session);return admitted.size()==4&&admitted.back()=="queue-first"&&
            state["download"]["id"]=="queue-first"&&state["download"]["status"]=="running";}),
            "cancelling the active wallpaper starts the next without waiting for late authorization");
        session.HandlePage({Action::Download,"queue-second"});
        Expect(Wait([&]{return State(session)["downloadQueue"]==Json::array({"queue-second"});}),
            "accept another request during the new active download");
        const auto revision=State(session)["revision"].get<std::uint64_t>();
        cancelledAdmission("WALLPAPER_DOWNLOAD_QUOTA");
        session.HandlePage({Action::Snapshot});
        Expect(Wait([&]{const auto state=State(session);return state["revision"]>revision&&
            state["download"]["id"]=="queue-first"&&state["download"]["status"]=="running"&&
            state["downloadQueue"]==Json::array({"queue-second"});}),
            "late authorization for the cancelled wallpaper cannot interfere with the new active request or pending queue");
        session.HandlePage({Action::Cancel});
        complete({});
        Expect(Wait([&]{const auto state=State(session);return state["download"]["status"]=="cancelled"&&
            state["downloadQueue"].empty();}),"cancelling clears waiting requests and rejects a late authorization");
        Expect(admitted.size()==4&&Screen(State(session),display).value("wallpaperId","")==cached.id,
            "cancellation leaves the newly applied local wallpaper active");
        session.Shutdown();
    } catch(...) {DestroyWindow(parent);throw;}
    DestroyWindow(parent);
}
void CatalogRefreshDuringWallpaperActions(const fs::path& root) {
    fs::create_directories(root);
    const lume::wallpaper::CatalogItem cachedImage{"cached-image","Cached image",lume::wallpaper::MediaKind::Image,
        "https://static.lumedesktop.com/lume/image-thumb.jpg","https://static.lumedesktop.com/lume/image.jpg",
        1920,1080,100,std::string(64,'a')};
    const lume::wallpaper::CatalogItem freshVideo{"fresh-video","Fresh video",lume::wallpaper::MediaKind::Video,
        "https://static.lumedesktop.com/lume/video-thumb.jpg","https://static.lumedesktop.com/lume/video.mp4",
        1920,1080,100,std::string(64,'a')};
    lume::wallpaper::CatalogCache cache(root.u8string());
    Expect(cache.Save({{cachedImage},{},true,false}).ok,"initial catalog contains an offline image");

    std::atomic<bool> finishCatalog{false},catalogCancelled{false};
    auto options=ImportOptions(root);
    options.verificationCatalogFetch=[&](const auto& cancelled,const auto& videosReady) {
        videosReady({{freshVideo},{},false,true});
        while(!finishCatalog&&!cancelled)Sleep(5);
        catalogCancelled=cancelled.load();
        return lume::wallpaper::CatalogResult{{freshVideo},{},true,true};
    };
    std::string requestedId;
    std::function<void(std::string)> complete;
    options.authorizeDownload=[&](std::string id,std::string,std::function<void(std::string)> callback) {
        requestedId=std::move(id);complete=std::move(callback);
    };

    Session session(GetModuleHandleW(nullptr),options,[](const auto&){});
    Expect(session.Restore()&&Wait([&]{return State(session).contains("catalog")&&!session.HasWork();}),
        "fixture opens with its cached catalog");
    session.HandlePage({Action::Refresh});
    Expect(Wait([&]{const auto state=State(session);return state["catalogStatus"]=="loading"&&
        state["status"]=="idle"&&state["catalog"].size()==2;})&&session.HasWork(),
        "cached and newly delivered items are usable while the catalog keeps the session alive");

    session.HandlePage({Action::ApplyAll,"fresh-video"});
    Expect(Wait([&]{return State(session)["error"]=="WALLPAPER_PLAYER_MISSING";})&&requestedId.empty(),
        "applying a video with no player explains the blocker before downloading");
    session.HandlePage({Action::Download,"fresh-video"});
    Expect(Wait([&]{return requestedId=="fresh-video";}),"a partial catalog video can be downloaded without a player");
    session.HandlePage({Action::Cancel});complete({});
    Expect(Wait([&]{const auto state=State(session);return state["download"]["status"]=="cancelled"&&
        state["status"]=="idle"&&state["catalogStatus"]=="loading";})&&!catalogCancelled,
        "cancelling a download leaves the catalog refresh active");

    session.HandlePage({Action::ApplyAll,"cached-image"});
    Expect(Wait([&]{return requestedId=="cached-image";}),"a cached image can be downloaded and applied during refresh");
    finishCatalog=true;
    Expect(Wait([&]{const auto state=State(session);return state["catalogStatus"]=="ready"&&
        state["catalog"].size()==1&&state["status"]=="busy";}),
        "the catalog can complete while download authorization is in progress");
    complete("WALLPAPER_DOWNLOAD_QUOTA");
    Expect(Wait([&]{return State(session)["download"]["error"]=="WALLPAPER_DOWNLOAD_QUOTA"&&!session.HasWork();}),
        "download completion releases its worker ownership after a catalog replacement");

    finishCatalog=false;
    session.HandlePage({Action::Refresh});
    Expect(Wait([&]{return State(session)["catalogStatus"]=="loading";}),"second refresh starts");
    session.Shutdown();
    Expect(catalogCancelled&&!session.HasWork(),"shutdown cancels and joins the catalog worker");
}
}
int main(int argc,char** argv) {
    const auto fixtureRoot=fs::current_path()/"wallpaper-session-fixture";
    const auto base=fixtureRoot/(std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    fs::create_directories(base);
    unsigned failures=0;
    const auto run=[&](const char* name,const std::function<void(const fs::path&)>& test) {
        const auto started=GetTickCount64();
        try {test(base/name);std::cout<<"PASS: "<<name<<'\n';}
        catch(const std::exception& error){++failures;std::cerr<<"FAIL: "<<name<<": "<<error.what()<<'\n';}
        std::cout<<"TIME: "<<name<<" "<<GetTickCount64()-started<<" ms"<<std::endl;
    };
    if(argc==2&&std::string_view(argv[1])=="--without-player") {
        run("session-lifecycle",SessionLifecycle);
        run("native-static",[](const auto& root){NativeStaticWithoutPlayer(root,false);});
        fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--coverage-only") {
        run("desktop-coverage",DesktopCoverage);
        run("fullscreen-performance",FullscreenPerformance);
        run("display-change-playback",DisplayChangePlayback);
        fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--folders-only") {
        run("desktop-coverage",DesktopCoverage);
        run("wallpaper-accent",WallpaperAccent);
        run("native-mounted-folder",[](const auto& root){NativeStaticWithoutPlayer(root,false,true);});
        run("mounted-project-video",[](const auto& root){MountedVideo(root);});
        run("engine-transfer",EngineTransfer);
        fs::remove_all(base);return failures?1:0;
    }
    if(argc==4&&std::string_view(argv[1])=="--folder-video") {
        run("mounted-real-video",[&](const auto& root){MountedVideo(root,fs::absolute(argv[2]),fs::absolute(argv[3]));});
        fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--download-admission-only") {
        run("download-admission",DownloadAdmission);fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--download-queue-only") {
        run("download-queue",DownloadQueue);fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--catalog-refresh-only") {
        run("catalog-refresh",CatalogRefreshDuringWallpaperActions);fs::remove_all(base);return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--sign-in-frame-cleanup-only") {
        run("sign-in-frame-cleanup",SignInFrameCleanup);
        Expect(fs::weakly_canonical(base).parent_path()==fs::weakly_canonical(fixtureRoot),
            "fixture cleanup remains inside this test's explicitly owned root");
        fs::remove_all(base);
        return failures?1:0;
    }
    if(argc==2&&std::string_view(argv[1])=="--import-limit-observation") {
        // Diagnostic only: the ordinary suite still requires its 10s deadline.
        // This records whether the same durable import eventually completes.
        run("import-limit-observation",[](const auto& root){ImportLimit(root,45000);});
        fs::remove_all(base);return failures?1:0;
    }
    run("session-lifecycle",SessionLifecycle);
    run("read-gate-contention",ReadGateContention);
    run("desktop-coverage",DesktopCoverage);
    run("sign-in-frame-cleanup",SignInFrameCleanup);
    run("multi-file-import",MultiFileImport);
    run("duplicate-paths",DuplicatePaths);
    run("invalid-files",InvalidFiles);
    run("import-limit",[](const auto& root){ImportLimit(root);});
    run("import-clears-error",ImportClearsError);
    run("cancel-queued-import",CancelQueuedImport);
    run("cancel-at-queue-limit",CancelAtQueueLimit);
    run("cancel-partial-import",[](const auto& root){CancelPartialImport(root,false);});
    run("cancel-keeps-first-error",[](const auto& root){CancelPartialImport(root,true);});
    run("completion-keeps-first-error",CompletionKeepsFirstError);
    run("shutdown-import",ShutdownImport);
    run("balanced-preferences",BalancedPreferences);
    run("download-admission",DownloadAdmission);
    run("download-queue",DownloadQueue);
    run("catalog-refresh",CatalogRefreshDuringWallpaperActions);
    run("balanced-during-restore",BalancedDuringRestore);
    run("balanced-confirmed-restore",BalancedConfirmedRestore);
    run("balanced-confirmed-full-queue",BalancedConfirmedFullQueue);
    run("balanced-request-order",BalancedRequestOrder);
    run("balanced-timeout",BalancedTimeout);
    run("balanced-shutdown",BalancedShutdown);
    run("balanced-playback",BalancedPlayback);
    run("ordered-performance-changes",OrderedPerformanceChanges);
    run("policy-playback-recovery",PolicyPlaybackRecovery);
    run("foreground-app-pauses-video-in-place",ForegroundApplicationPausesVideoInPlace);
    run("foreground-app-balanced-mode-off",ForegroundApplicationPolicyCanBeDisabled);
    run("fullscreen-performance",FullscreenPerformance);
    run("display-change-playback",DisplayChangePlayback);
    run("lock-resume-policy",[](const auto& root){LockResumePolicy(root,UnlockCase::Normal);});
    run("lock-resume-interleaved",[](const auto& root){LockResumePolicy(root,UnlockCase::DuringPoll);});
    run("lock-resume-immediate",[](const auto& root){LockResumePolicy(root,UnlockCase::ResumeAfter);});
    run("lock-apply-immediate",[](const auto& root){LockResumePolicy(root,UnlockCase::ApplyAfter);});
    run("lock-resume-before-unlock",[](const auto& root){LockResumePolicy(root,UnlockCase::ResumeBefore);});
    run("lock-apply-before-unlock",[](const auto& root){LockResumePolicy(root,UnlockCase::ApplyBefore);});
    run("lock-resume-rejected",[](const auto& root){LockResumePolicy(root,UnlockCase::RejectedResume);});
    run("lock-apply-rejected",[](const auto& root){LockResumePolicy(root,UnlockCase::RejectedApply);});
    run("lock-unlock-again",[](const auto& root){LockResumePolicy(root,UnlockCase::UnlockAgain);});
    run("lock-deferred-apply",[](const auto& root){DeferredUnlockApply(root,false);});
    run("lock-deferred-reapply",[](const auto& root){DeferredUnlockApply(root,true);});
    run("early-resume-playback",EarlyResumePlayback);
    run("failed-static-switch",FailedStaticSwitchKeepsSessionPlaying);
    run("native-static-no-player",[](const auto& root){NativeStaticWithoutPlayer(root,false);});
    run("native-mounted-folder",[](const auto& root){NativeStaticWithoutPlayer(root,false,true);});
    run("native-protected-no-player",[](const auto& root){NativeStaticWithoutPlayer(root,true);});
    run("balanced-playback-timeout",BalancedPlaybackTimeout);
    run("balanced-playback-shutdown",BalancedPlaybackShutdown);
    run("balanced-during-import",BalancedDuringImport);
    try {
        Expect(fs::weakly_canonical(base).parent_path()==fs::weakly_canonical(fixtureRoot),
            "fixture cleanup remains inside this test's explicitly owned root");
        fs::remove_all(base);
    }catch(const std::exception& error){++failures;std::cerr<<"FAIL: fixture-cleanup: "<<error.what()<<'\n';}
    std::cout<<"wallpaper session tests: "<<failures<<" failure(s)\n";
    return failures?1:0;
}
