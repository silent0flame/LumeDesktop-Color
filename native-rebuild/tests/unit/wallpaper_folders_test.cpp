#include "platform/windows/wallpaper/folder_library.h"
#include <windows.h>
#include <winhttp.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace lume::platform::windows::wallpaper;
namespace {
void Check(bool ok,const char* note){if(!ok)throw std::runtime_error(note);}
bool ReadPreview(const std::string& url,const std::string& expected={}) {
    if(url.find("http://127.0.0.1:")!=0)return false;
    const auto slash=url.find('/',17);
    const auto port=static_cast<INTERNET_PORT>(std::stoul(url.substr(17,slash-17)));
    const auto path=std::wstring(url.begin()+static_cast<std::ptrdiff_t>(slash),url.end());
    const auto client=WinHttpOpen(L"Lume folder test",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0);
    const auto server=WinHttpConnect(client,L"127.0.0.1",port,0);
    const auto request=WinHttpOpenRequest(server,L"GET",path.c_str(),nullptr,nullptr,nullptr,0);
    char buffer[6]{};DWORD size=0;
    const bool result=request&&WinHttpSendRequest(request,L"Range: bytes=0-5\r\n",static_cast<DWORD>(-1),nullptr,0,0,0)&&
        WinHttpReceiveResponse(request,nullptr)&&WinHttpReadData(request,buffer,sizeof(buffer),&size)&&size==sizeof(buffer)&&
        (expected.empty()||std::string(buffer,size)==expected);
    if(request)WinHttpCloseHandle(request);
    if(server)WinHttpCloseHandle(server);
    if(client)WinHttpCloseHandle(client);
    return result;
}
void Write(const fs::path& path,const char* data="sample") {
    fs::create_directories(path.parent_path());
    std::ofstream(path,std::ios::binary)<<data;
}
}
int main(int argc,char** argv) {
    std::atomic<bool> stop{false};
    FolderPreferences prefs;
    FolderLibrary library;
    if(argc==2&&std::string(argv[1])=="--inspect") {
        library.Scan(prefs,stop,false);
        std::map<std::string,int> counts;
        std::set<std::string> checked;
        for(const auto& pair:library.entries) {
            const auto& item=pair.second;
            if(checked.insert(item.kind).second) {
                if(!item.thumbnail.empty())Check(ReadPreview(item.thumbnail),"real poster range");
                if(!item.url.empty())Check(ReadPreview(item.url),"real media range");
            }
            ++counts[item.kind];
            if(!item.thumbnail.empty())++counts["poster"];
            if(!item.url.empty())++counts["playablePreview"];
        }
        std::cout<<nlohmann::json(counts).dump()<<" skipped="<<library.skipped<<" engine="<<library.engineRunning
                 <<" mapped="<<library.engineLocations.size()<<"\n";
        return 0;
    }
    auto config=nlohmann::json::parse(R"({"account":{"general":{
        "user":{"monitordetection":"managed","monitormap":{
            "//?/display#left":{"location":1},"//?/display#right":{"location":0},"//./Display1":{"location":0}}},
        "wallpaperconfig":{"selectedwallpapers":{"Monitor0":{},"Monitor1":{}}}}}})");
    const std::vector<EngineDisplay> screens{{24,"//./DISPLAY1",{R"(\\?\DISPLAY#left)"}},
                                            {99,"//./DISPLAY2",{"//?/DISPLAY#right"}}};
    const auto matched=MatchEngineLocations(config,screens);
    Check(matched==EngineLocations{{24,1},{99,0}},
        "match physical interfaces before legacy GDI names, independent of list order");
    Check(EngineTarget(24,1,matched,matched)==L" -location Monitor1","use the managed WE identifier");
    Check(EngineTarget(24,0,{},{})==L" -monitor 0","explicit manual assignment");
    Check(!EngineTarget(24,0,matched,matched)&&!EngineTarget(24,1,matched,{})&&
        !EngineTarget(24,0,matched,{{24,0}}),"reject mismatched, missing or changed screen mapping");
    config["account"]["general"]["user"]["monitormap"]["//?/display#left"]["location"]=0;
    Check(MatchEngineLocations(config,screens).empty(),"never guess between duplicate locations");
    config["account"]["general"]["user"]["monitordetection"]="other";
    Check(MatchEngineLocations(config,screens).empty(),"ignore inactive managed mappings");
    const auto temp=fs::temp_directory_path()/("lume-folders-"+std::to_string(GetCurrentProcessId()));
    Check(fs::create_directory(temp),"unique fixture");
    const auto root=temp/L"本地 壁纸";
    Write(root/"pics"/L"海岸.PNG");
    Write(root/"nested"/"sample.WeBm");
    Write(root/"nested"/"file.exe");
    Write(root/"video"/"project.json",R"({"type":"Video","file":"film.mp4","preview":"cover.gif","title":"<test>"})");
    Write(root/"video"/"film.mp4");Write(root/"video"/"cover.gif");
    Write(root/"scene"/"project.json",R"({"type":"scene","file":"scene.json","preview":"../video/cover.gif"})");
    Write(root/"scene"/"scene.pkg");
    Write(root/"web"/"project.json",R"({"type":"web","file":"site/index.html"})");
    Write(root/"web"/"site"/"index.html");Write(root/"web"/"site"/"ignore.png");
    Write(root/"bad"/"project.json",R"({"type":"video","file":"../video/film.mp4"})");
    Write(root/"bad"/"preview.png");Write(root/"broken"/"project.json","{");
    Write(root/"app"/"project.json",R"({"type":"application","file":"bad.exe"})");
    Write(root/"app"/"bad.exe");Write(root/"missing"/"project.json",R"({"type":"video","file":"lost.mp4"})");
    for(unsigned i=0;i<140;++i)Write(root/"bulk"/(std::to_string(i)+".jpg"));
    prefs.roots={root.u8string(),(root/"pics").u8string(),(root/"offline").u8string()};
    prefs.discover=false;
    library.Scan(prefs,stop,true);
    Check(library.entries.size()==145&&library.skipped==4&&!library.truncated,"deduplication and validation");
    Check(library.roots.size()==3&&!library.roots[2].at("online").get<bool>(),"offline root retained");
    Check(library.RevealFile("mount-unknown",true)=="WALLPAPER_LIBRARY_NOT_FOUND","unknown reveal ID");
    for(const auto& pair:library.entries) {
        const auto& item=pair.second;
        Check(library.RevealFile(item.id,true)=="WALLPAPER_REVEAL_DISABLED",
            "all scanned media kinds can be located without opening Explorer in verification");
        if(item.Playable()) {
            Check(library.Available(item.id)&&!item.url.empty(),"all pages get preview leases");
            if(item.kind=="image")Check(item.url==item.thumbnail,"image preview");
            if(!item.project.empty()) {
                Check(!item.thumbnail.empty()&&item.title=="<test>","project poster");
                prefs.recent={item.id};prefs.favorites.insert(item.id);
            }
        }else Check(!library.Find(item.id)&&item.thumbnail.empty()&&item.url.empty(),"no HTML or escaping poster exposed");
    }
    Check(library.Items().dump().find(root.u8string())==std::string::npos,"paths stay native");
    Check(!prefs.recent.empty(),"project indexed");
    const auto id=prefs.recent.front();
    Check(ReadPreview(library.entries.at(id).url,"sample"),"media bytes served from external project file");
    Check(ReadPreview(library.entries.at(id).thumbnail,"sample"),"poster bytes served from external project file");
    prefs.rotations[12]=15;
    Check(prefs.Save(temp.u8string()),"save preferences");
    FolderPreferences loaded;
    Check(loaded.Load(temp.u8string())&&loaded.recent==prefs.recent&&loaded.favorites==prefs.favorites&&
        loaded.rotations==prefs.rotations&&loaded.roots==prefs.roots&&!loaded.discover,"restore");
    fs::remove(root/"video"/"film.mp4");
    Check(!library.Available(id),"detect removed media before apply");
    Check(library.RevealFile(id,true)=="WALLPAPER_LIBRARY_NOT_FOUND","missing media cannot reveal a poster or manifest");
    loaded.roots.clear();
    FolderLibrary disconnected;
    disconnected.Scan(loaded,stop,true);
    Check(disconnected.entries.empty()&&fs::exists(root/"video"/"project.json"),"disconnect leaves files alone");
    fs::remove_all(temp);
    return 0;
}
