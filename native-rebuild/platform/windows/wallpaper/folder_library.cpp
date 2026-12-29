#include "platform/windows/wallpaper/folder_library.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/display_monitors.h"
#include "platform/windows/text_util.h"
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <memory>
#include <stdexcept>

namespace lume::platform::windows::wallpaper {
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
using lume::text::Utf8;
using lume::text::Wide;
constexpr std::size_t SettingsLimit=1024*1024;
std::string Lower(std::string s) {
    for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
std::string Key(const fs::path& path) {
    auto name=path.lexically_normal().wstring();
    while(name.size()>3&&name.back()==L'\\')name.pop_back();
    CharLowerBuffW(name.data(),static_cast<DWORD>(name.size()));
    std::uint64_t hash=14695981039346656037ULL;
    for(auto ch:name)hash=(hash^ch)*1099511628211ULL;
    return std::to_string(hash);
}
bool Plain(const fs::path& path,bool folder) {
    const auto flags=GetFileAttributesW(path.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_REPARSE_POINT)&&
        ((flags&FILE_ATTRIBUTE_DIRECTORY)!=0)==folder;
}
bool Accessible(fs::path path,bool folder=false) {
    if(!path.is_absolute()||path.root_name().native().size()!=2||!Plain(path,folder))return false;
    while(path.has_relative_path()) {
        path=path.parent_path();
        if(!Plain(path,true))return false;
    }
    return true;
}
fs::path Child(const fs::path& directory,const std::string& name) {
    if(name.empty()||name.size()>1024||name.find_first_of(":\"*?<>|")!=name.npos||
        std::any_of(name.begin(),name.end(),[](unsigned char c){return c<32;}))return {};
    const auto path=fs::u8path(name);
    if(path.has_root_path())return {};
    for(const auto& part:path) {
        if(part==L".")continue;
        if(part.empty()||part.native().back()==L'.'||part.native().back()==L' ')return {};
    }
    return (directory/path).lexically_normal();
}
std::string Mime(const fs::path& path) {
    static const std::map<std::string,std::string> types={
        {".jpg","image/jpeg"},{".jpeg","image/jpeg"},{".webp","image/webp"},{".bmp","image/bmp"},
        {".gif","image/gif"},{".png","image/png"},{".mp4","video/mp4"},{".m4v","video/mp4"},
        {".webm","video/webm"},{".mkv","video/x-matroska"},{".mov","video/mp4"},{".avi","application/octet-stream"}};
    const auto found=types.find(Lower(path.extension().u8string()));
    return found==types.end()?std::string{}:found->second;
}
bool IsImage(const fs::path& path) {return Mime(path).find("image/")==0;}
std::string Lease(WallpaperMediaServer& server,const fs::path& path,const std::string& id) {
    if(path.empty()||!Accessible(path))return {};
    std::error_code ec;
    const auto bytes=fs::file_size(path,ec);
    if(ec||!bytes||Mime(path).empty())return {};
    WallpaperMediaSource source;
    source.bytes=bytes;
    source.contentType=Mime(path);
    source.extension=Lower(path.extension().u8string()).substr(1);
    source.read=[path,bytes](std::uint64_t offset,char* buffer,std::size_t capacity,std::size_t& read) {
        if(offset>=bytes||capacity>bytes-offset||capacity>MAXDWORD)return false;
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        // A junction may have replaced an ancestor since the scan.
        std::wstring finalName(path.native().size()+8,L'\0');
        const auto length=GetFinalPathNameByHandleW(file,finalName.data(),static_cast<DWORD>(finalName.size()),0);
        LARGE_INTEGER pos{};pos.QuadPart=static_cast<LONGLONG>(offset);
        DWORD got=0;
        const bool ok=length&&length<finalName.size()&&!_wcsicmp(finalName.c_str(),(L"\\\\?\\"+path.wstring()).c_str())&&
            SetFilePointerEx(file,pos,nullptr,FILE_BEGIN)&&ReadFile(file,buffer,static_cast<DWORD>(capacity),&got,nullptr);
        CloseHandle(file);read=got;return ok;
    };
    return server.Register(id,std::move(source));
}
fs::path RunningEngine() {
    const auto processes=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(processes==INVALID_HANDLE_VALUE)return {};
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    fs::path result;
    for(BOOL more=Process32FirstW(processes,&entry);more;more=Process32NextW(processes,&entry)) {
        if(_wcsicmp(entry.szExeFile,L"wallpaper32.exe")&&_wcsicmp(entry.szExeFile,L"wallpaper64.exe"))continue;
        const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID);
        if(!process)continue;
        std::wstring name(32768,L'\0');DWORD size=static_cast<DWORD>(name.size());
        const auto ok=QueryFullProcessImageNameW(process,0,name.data(),&size);
        CloseHandle(process);
        if(!ok)continue;
        name.resize(size);
        const fs::path exe(name);
        if(!_wcsicmp(exe.parent_path().filename().c_str(),L"wallpaper_engine")&&
            !_wcsicmp(exe.filename().c_str(),entry.szExeFile)&&Accessible(exe)){result=exe;break;}
    }
    CloseHandle(processes);return result;
}
std::vector<fs::path> Discover(const fs::path& engine) {
    std::vector<fs::path> paths;
    const auto steam=[&](const fs::path& apps){
        paths.push_back(apps/"workshop"/"content"/"431960");
        paths.push_back(apps/"common"/"wallpaper_engine"/"projects"/"myprojects");
    };
    if(!engine.empty())steam(engine.parent_path().parent_path().parent_path());
    const auto drives=GetLogicalDrives();
    for(unsigned i=0;i<26;++i)if(drives&(1u<<i)) {
        std::wstring volume=L"A:\\";volume[0]=static_cast<wchar_t>(L'A'+i);
        if(GetDriveTypeW(volume.c_str())==DRIVE_FIXED)steam(fs::path(volume)/"SteamLibrary"/"steamapps");
    }
    wchar_t value[32768]{};DWORD size=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Valve\\Steam",L"SteamPath",RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS) {
        const auto apps=fs::path(value).lexically_normal()/"steamapps";
        steam(apps);
        std::string vdf;
        if(LocalSettingsFileStore{}.ReadBounded((apps/"libraryfolders.vdf").u8string(),SettingsLimit,vdf)) {
            std::size_t pos=0;
            while(paths.size()<128&&(pos=vdf.find("\"path\"",pos))!=vdf.npos) {
                const auto begin=vdf.find('"',pos+6);
                if(begin==vdf.npos)break;
                pos=vdf.find('"',begin+1);
                if(pos==vdf.npos)break;
                const auto raw=Wide(vdf.substr(begin+1,pos-begin-1));
                if(raw.size()>2&&raw[1]==L':')steam(fs::path(raw).lexically_normal()/"steamapps");
                ++pos;
            }
        }
    }
    if(GetModuleFileNameW(nullptr,value,32768)>0) {
        const auto install=fs::path(value).parent_path();
        // The parent can hold shared originals alongside versioned installs.
        // <install>/Wallpapers is Lume's private import and download cache.
        const auto shared=install.parent_path()/"Wallpapers";
        if(!Plain(shared/"library.json",false))paths.push_back(shared);
        for(const auto& base:{install,install.parent_path()}) {
            paths.push_back(base/"Wallpaper");
            paths.push_back(base/"431960");
            paths.push_back(base/"wallpaper_engine"/"projects"/"myprojects");
        }
    }
    return paths;
}
Json ReadJson(const fs::path& file,std::size_t maxBytes) {
    std::string data;
    if(!Accessible(file)||!LocalSettingsFileStore{}.ReadBounded(file.u8string(),maxBytes,data))return {};
    return Json::parse(data,[](int depth,Json::parse_event_t,Json&){
        if(depth>48)throw std::runtime_error("nested metadata");
        return true;
    },false);
}
std::string DeviceKey(std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    return Lower(std::move(name));
}
EngineLocations ReadEngineLocations(const fs::path& exe) {
    try {
        const auto config=ReadJson(exe.parent_path()/"config.json",8*1024*1024);
        if(!config.is_object())return {};
        std::vector<EngineDisplay> displays;
        for(const auto& monitor:ConnectedDisplayMonitors()) {
            EngineDisplay display{monitor.id,Utf8(monitor.device),{}};
            for(DWORD index=0;index<32;++index) {
                DISPLAY_DEVICEW target{};target.cb=sizeof(target);
                if(!EnumDisplayDevicesW(monitor.device.c_str(),index,&target,EDD_GET_DEVICE_INTERFACE_NAME))break;
                if((target.StateFlags&DISPLAY_DEVICE_ACTIVE)&&target.DeviceID[0])
                    display.interfaces.push_back(Utf8(target.DeviceID));
            }
            displays.push_back(std::move(display));
        }
        return MatchEngineLocations(config,displays);
    }catch(...){return {};}
}
bool ParseProject(const fs::path& manifest,FolderEntry& item,fs::path& poster) {
    const auto json=ReadJson(manifest,4*1024*1024);
    if(!json.is_object())return false;
    const auto type=Lower(json.value("type",""));
    auto file=Child(manifest.parent_path(),json.value("file",""));
    if(file.empty())return false;
    const auto ext=Lower(file.extension().u8string());
    if(type=="video"&&!Mime(file).empty()&&!IsImage(file))item.kind="video";
    else if(type=="scene"&&(ext==".json"||ext==".pkg")) {
        item.kind="scene";
        if(!Plain(file,false))file=manifest.parent_path()/"scene.pkg";
    }else if(type=="web"&&(ext==".html"||ext==".htm"))item.kind="web";
    else return false;
    if(!Accessible(file))return false;
    item.file=file;
    item.project=manifest;
    item.title=json.value("title","");
    if(item.title.empty()||item.title.size()>512)item.title=manifest.parent_path().filename().u8string();
    const auto preview=Child(manifest.parent_path(),json.value("preview",""));
    if(IsImage(preview)&&Accessible(preview))poster=preview;
    return true;
}
std::string Config(const std::string& root){return (fs::u8path(root)/"folders.json").u8string();}
}
EngineLocations MatchEngineLocations(const Json& config,const std::vector<EngineDisplay>& displays) {
    // Lume sorts by stable ID. WE's managed locations can have a different
    // order and may include disconnected hardware or several user profiles.
    std::map<std::uint64_t,std::set<unsigned>> candidates;
    for(const auto& profile:config) {
        if(!profile.contains("general"))continue;
        const auto& general=profile.at("general");
        if(!general.contains("user")||!general.contains("wallpaperconfig"))continue;
        const auto& user=general.at("user");
        const auto& wallpapers=general.at("wallpaperconfig");
        if(!user.contains("monitordetection")||user.at("monitordetection")!="managed"||
            !user.contains("monitormap")||!user.at("monitormap").is_object()||
            !wallpapers.contains("selectedwallpapers"))continue;
        std::map<std::string,unsigned> byDevice;
        for(const auto& pair:user.at("monitormap").items()) {
            if(!pair.value().contains("location"))continue;
            const auto& value=pair.value().at("location");
            if(!value.is_number_integer()||value<0||value>=32)continue;
            const auto n=value.get<unsigned>();
            if(wallpapers.at("selectedwallpapers").contains("Monitor"+std::to_string(n)))
                byDevice[DeviceKey(pair.key())]=n;
        }
        for(const auto& display:displays) {
            std::set<unsigned> matches;
            for(const auto& path:display.interfaces) {
                const auto exact=byDevice.find(DeviceKey(path));
                if(exact!=byDevice.end())matches.insert(exact->second);
            }
            const auto legacy=byDevice.find(DeviceKey(display.device));
            if(matches.empty()&&legacy!=byDevice.end())matches.insert(legacy->second);
            candidates[display.id].insert(matches.begin(),matches.end());
        }
    }
    std::map<unsigned,unsigned> owners;
    for(const auto& pair:candidates)for(const auto location:pair.second)++owners[location];
    EngineLocations result;
    for(const auto& pair:candidates)if(pair.second.size()==1&&owners[*pair.second.begin()]==1)
        result[pair.first]=*pair.second.begin();
    return result;
}
std::optional<std::wstring> EngineTarget(std::uint64_t display,unsigned monitor,
    const EngineLocations& scanned,const EngineLocations& current) {
    if(!display||monitor>=32)return {};
    const auto location=current.find(display);
    const auto before=scanned.find(display);
    if(before!=scanned.end()&&(location==current.end()||before->second!=location->second))return {};
    if(location!=current.end()&&location->second!=monitor)return {};
    // Use only the validated integer in the argument, never raw configuration text.
    return (location==current.end()?L" -monitor ":L" -location Monitor")+std::to_wstring(monitor);
}
std::string FolderId(const std::string& path){return "folder-"+Key(fs::u8path(path));}
bool ValidFolder(const std::string& path) {
    const auto directory=fs::u8path(path).lexically_normal();
    if(path.find('\0')!=path.npos||!directory.is_absolute()||directory.root_name().native().size()!=2||
        !directory.has_relative_path())return false;
    const auto drive=GetDriveTypeW(directory.root_path().c_str());
    return (drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE||drive==DRIVE_RAMDISK||drive==DRIVE_CDROM)&&
        Accessible(directory,true);
}
bool FolderPreferences::Load(const std::string& root) {
    if(!LocalSettingsFileStore{}.Exists(Config(root)))return true;
    try {
        const auto data=ReadJson(fs::u8path(Config(root)),SettingsLimit);
        if(!data.is_object()||data.value("version",0)!=1)return false;
        FolderPreferences next;
        next.discover=data.at("discover").get<bool>();
        data.at("roots").get_to(next.roots);
        data.at("favorites").get_to(next.favorites);
        data.at("recent").get_to(next.recent);
        if(next.roots.size()>32||next.favorites.size()>4096||next.recent.size()>60)return false;
        const auto valid=[](const auto& id){return id.size()>6&&id.size()<=26&&id.find("mount-")==0&&
            id.find_first_not_of("0123456789",6)==id.npos;};
        if(!std::all_of(next.favorites.begin(),next.favorites.end(),valid)||
           !std::all_of(next.recent.begin(),next.recent.end(),valid))return false;
        for(const auto& row:data.at("rotations")) {
            const auto display=row.at("display").get<std::uint64_t>();
            const auto minutes=row.at("minutes").get<unsigned>();
            if(!display||(minutes!=5&&minutes!=15&&minutes!=30&&minutes!=60))return false;
            next.rotations.emplace(display,minutes);
        }
        *this=std::move(next);
        return true;
    }catch(...){return false;}
}
bool FolderPreferences::Save(const std::string& root) const {
    try {
        Json timers=Json::array();
        for(const auto& pair:rotations)timers.push_back({{"display",pair.first},{"minutes",pair.second}});
        const auto data=Json{{"version",1},{"discover",discover},{"roots",roots},{"favorites",favorites},
            {"recent",recent},{"rotations",timers}}.dump();
        LocalSettingsFileStore store;
        const auto name=Config(root);
        return data.size()<=SettingsLimit&&store.Write(name+".tmp",data)&&store.Rename(name+".tmp",name);
    }catch(...){return false;}
}

void FolderLibrary::Scan(const FolderPreferences& prefs,const std::atomic<bool>& stopping,bool verification) {
    const auto engine=verification?fs::path{}:RunningEngine();
    engineRunning=!engine.empty();
    if(engineRunning)engineLocations=ReadEngineLocations(engine);
    auto sources=prefs.roots;
    if(!verification&&prefs.discover)for(const auto& path:Discover(engine))
        if(ValidFolder(path.u8string()))sources.push_back(path.u8string());
    std::set<std::string> knownRoots,visited;
    std::size_t inspected=0;
    for(std::size_t i=0;i<sources.size()&&!stopping;++i) {
        const auto root=fs::u8path(sources[i]).lexically_normal();
        const auto id=FolderId(sources[i]);
        if(!knownRoots.insert(id).second)continue;
        const bool online=ValidFolder(sources[i]);
        const auto before=entries.size();
        const auto insert=[&](FolderEntry item,const fs::path& poster) {
            item.id="mount-"+Key(item.project.empty()?item.file:item.project);
            if(entries.count(item.id))return;
            std::error_code ec;
            item.bytes=fs::file_size(item.file,ec);
            if(ec||!item.bytes||item.bytes>9007199254740991ULL){++skipped;return;}
            WIN32_FILE_ATTRIBUTE_DATA data{};
            if(GetFileAttributesExW(item.file.c_str(),GetFileExInfoStandard,&data)) {
                const auto time=data.ftLastWriteTime;
                item.modified=((static_cast<std::uint64_t>(time.dwHighDateTime)<<32)|time.dwLowDateTime)/10000;
            }
            item.rootId=id;
            item.poster=poster;
            if(item.Playable())item.url=Lease(previews,item.file,item.id);
            item.thumbnail=item.kind=="image"?item.url:Lease(previews,poster,item.id+"-poster");
            const auto key=item.id;
            entries.emplace(key,std::move(item));
        };
        std::vector<std::pair<fs::path,unsigned>> pending;
        if(online)pending.emplace_back(root,0);
        while(!pending.empty()&&!stopping&&!truncated) {
            const auto [dir,depth]=pending.back();pending.pop_back();
            if(!visited.insert(Key(dir)).second||!Plain(dir,true))continue;
            const auto manifest=dir/"project.json";
            // A project is one unit. Never turn its preview or bundled assets
            // into separate wallpapers, even if it is incomplete or unsupported.
            if(GetFileAttributesW(manifest.c_str())!=INVALID_FILE_ATTRIBUTES) {
                try {
                    FolderEntry item;fs::path poster;
                    if(ParseProject(manifest,item,poster))insert(std::move(item),poster);
                    else ++skipped;
                }catch(...){++skipped;}
                if(entries.size()>=MaxItems)truncated=true;
                continue;
            }
            std::error_code ec;
            for(fs::directory_iterator it(dir,ec),end;it!=end&&!ec&&!stopping;it.increment(ec)) {
                if(++inspected>50000||entries.size()>=MaxItems){truncated=true;break;}
                const auto& path=it->path();
                const auto flags=GetFileAttributesW(path.c_str());
                if(flags==INVALID_FILE_ATTRIBUTES||(flags&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_SYSTEM)))continue;
                if(flags&FILE_ATTRIBUTE_DIRECTORY) {
                    if(depth<12)pending.emplace_back(path,depth+1);
                    else ++skipped;
                }else if(!Mime(path).empty()) {
                    FolderEntry item;
                    item.file=path;item.title=path.stem().u8string();item.kind=IsImage(path)?"image":"video";
                    insert(std::move(item),{});
                }else if(Lower(path.extension().u8string())==".mpkg")++skipped;
            }
            if(ec)++skipped;
        }
        auto name=root.filename().u8string();
        if(name=="431960")name="Steam Workshop · 431960";
        roots.push_back({{"id",id},{"name",name},{"automatic",i>=prefs.roots.size()},
            {"online",online},{"count",entries.size()-before}});
    }
}
Json FolderLibrary::Items() const {
    Json items=Json::array();
    for(const auto& pair:entries) {
        const auto& item=pair.second;
        items.push_back({{"id",item.id},{"rootId",item.rootId},{"title",item.title},{"kind",item.kind},
            {"engine",!item.project.empty()},{"thumbnail",item.thumbnail},{"url",item.url},
            {"bytes",item.bytes},{"modified",item.modified}});
    }
    return items;
}
std::optional<lume::wallpaper::LibraryEntry> FolderLibrary::Find(const std::string& id) const {
    const auto found=entries.find(id);
    if(found==entries.end()||!found->second.Playable())return {};
    const auto& item=found->second;
    lume::wallpaper::CatalogItem record;
    record.id=id;record.title=item.title;record.sizeBytes=item.bytes;
    record.kind=item.kind=="video"?lume::wallpaper::MediaKind::Video:lume::wallpaper::MediaKind::Image;
    return lume::wallpaper::LibraryEntry{std::move(record),item.file.u8string(),true,false};
}
bool FolderLibrary::Available(const std::string& id) const {
    const auto found=entries.find(id);
    return found!=entries.end()&&found->second.Playable()&&Accessible(found->second.file);
}
std::string FolderLibrary::RevealFile(const std::string& id,bool verification) const {
    const auto found=entries.find(id);
    if(found==entries.end())return "WALLPAPER_LIBRARY_NOT_FOUND";
    const auto& file=found->second.file;
    if(!Accessible(file))return "WALLPAPER_LIBRARY_NOT_FOUND";
    if(verification)return "WALLPAPER_REVEAL_DISABLED";

    const auto apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(apartment)&&apartment!=RPC_E_CHANGED_MODE)return "WALLPAPER_REVEAL_FAILED";
    PIDLIST_ABSOLUTE item=nullptr;
    auto result=SHParseDisplayName(file.c_str(),nullptr,&item,0,nullptr);
    // With zero children, the Shell opens the parent and selects this absolute item.
    if(SUCCEEDED(result))result=SHOpenFolderAndSelectItems(item,0,nullptr,0);
    CoTaskMemFree(item);
    if(SUCCEEDED(apartment))CoUninitialize();
    return SUCCEEDED(result)?std::string{}:"WALLPAPER_REVEAL_FAILED";
}
std::string FolderLibrary::OpenEngine(const std::string& id,std::uint64_t display,unsigned monitor,
                                      EngineCompletion& completion) const {
    try {
        const auto found=entries.find(id);
        if(found==entries.end()||found->second.project.empty()||monitor>=32)return "WALLPAPER_LIBRARY_NOT_FOUND";
        const auto& item=found->second;
        FolderEntry current;fs::path poster;
        if(!ParseProject(item.project,current,poster)||current.file!=item.file||current.kind!=item.kind)
            return "WALLPAPER_FILE_MISSING";
        const auto exe=RunningEngine();
        if(exe.empty())return "WALLPAPER_ENGINE_OFFLINE";
        const auto target=EngineTarget(display,monitor,engineLocations,ReadEngineLocations(exe));
        if(!target)return "WALLPAPER_ENGINE_DISPLAY_CHANGED";
        std::wstring line=L"\""+exe.wstring()+L"\" -control openWallpaper -file \""+item.project.wstring()+
            L"\""+*target;
        STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
        if(!CreateProcessW(exe.c_str(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
            exe.parent_path().c_str(),&startup,&process))return "WALLPAPER_ENGINE_OFFLINE";
        CloseHandle(process.hThread);
        const std::shared_ptr<void> request(process.hProcess,CloseHandle);
        completion=[request]()->std::optional<bool>{
            if(WaitForSingleObject(request.get(),0)==WAIT_TIMEOUT)return std::nullopt;
            DWORD code=0;
            return GetExitCodeProcess(request.get(),&code)&&code==0&&!RunningEngine().empty();
        };
        return {};
    }catch(...){return "WALLPAPER_FILE_MISSING";}
}
}
