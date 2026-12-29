#pragma once
#include "core/wallpaper/library.h"
#include "platform/windows/wallpaper/media_server.h"
#include "vendor/nlohmann/json.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>

namespace lume::platform::windows::wallpaper {
struct EngineDisplay {
    std::uint64_t id;
    std::string device;
    std::vector<std::string> interfaces;
};
using EngineLocations=std::map<std::uint64_t,unsigned>;
EngineLocations MatchEngineLocations(const nlohmann::json& config,const std::vector<EngineDisplay>& displays);
std::optional<std::wstring> EngineTarget(std::uint64_t display,unsigned monitor,
    const EngineLocations& scanned,const EngineLocations& current);
using EngineCompletion=std::function<std::optional<bool>()>;
struct FolderPreferences {
    bool discover=true;
    std::vector<std::string> roots;
    std::set<std::string> favorites;
    std::vector<std::string> recent;
    std::map<std::uint64_t,unsigned> rotations;
    bool Load(const std::string& root);
    bool Save(const std::string& root) const;
};

struct FolderEntry {
    std::string id,rootId,title,kind,thumbnail,url;
    std::uint64_t bytes=0,modified=0;
    std::filesystem::path file,project,poster;
    bool Playable() const {return kind=="image"||kind=="video";}
};

// Each scan owns its preview leases. No source file belongs to the managed
// download/import library, including when an external folder is disconnected.
struct FolderLibrary {
    static constexpr std::size_t MaxItems=2048;
    std::map<std::string,FolderEntry> entries;
    nlohmann::json roots=nlohmann::json::array();
    WallpaperMediaServer previews{"https://lume.local",WallpaperMediaServer::Usage::FolderPreviews};
    bool truncated=false,engineRunning=false;
    EngineLocations engineLocations;
    unsigned skipped=0;
    void Scan(const FolderPreferences&,const std::atomic<bool>& stopping,bool verification);
    nlohmann::json Items() const;
    std::optional<lume::wallpaper::LibraryEntry> Find(const std::string& id) const;
    bool Available(const std::string& id) const;
    std::string RevealFile(const std::string& id,bool verification) const;
    std::string OpenEngine(const std::string& id,std::uint64_t display,unsigned monitor,EngineCompletion& completion) const;
};
std::string FolderId(const std::string& path);
bool ValidFolder(const std::string& path);
}
