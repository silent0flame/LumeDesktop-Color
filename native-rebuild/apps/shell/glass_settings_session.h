#pragma once
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/material_api.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace lume::shell {

// Every component's surface settings (glass_scope.h): kept in
// glass-settings.json, handed to the material engine, and edited by the
// settings pages through the "glass-settings" page scope.
class GlassSettingsSession {
public:
    // Loads the file (Restore). An empty path keeps the settings in memory only.
    explicit GlassSettingsSession(std::string path);
    // Reads the file again and hands every set to the material engine.
    void Restore();
    // A reply for the page, or nothing when the message is not for this scope
    // or needs no answer (a value still being dragged).
    std::optional<std::wstring> Handle(std::wstring_view raw);
    std::wstring State(unsigned paletteId=0,bool paletteSaved=false) const;
    // The wallpaper color is a runtime overlay, never the user's stored tint.
    bool SetWallpaperColor(unsigned rgb);
    bool FollowsWallpaper() const {return follow_;}
    std::wstring AccentState(bool saved=true) const;
    std::optional<unsigned> AccentFor(std::string_view target) const;
    unsigned AccentStrength() const {return strength_;}
    // Back to the defaults; false for a key that names no component.
    bool Reset(std::string_view component);
    // The page names a component; with several widgets of that kind it means
    // the one its settings page shows. resolve maps a kind's scope to that
    // widget's (glass_scope::ForInstance); without one the kind's own is used.
    void SetResolver(std::function<uint32_t(uint32_t)> resolve) { resolve_=std::move(resolve); }
    // Forgets one widget's glass settings and corner radius (a reused slot).
    void ResetScope(uint32_t scope);
    // Gives one widget the glass settings and corner radius of another.
    void CopyScope(uint32_t from,uint32_t to);
    // Writes pending changes. False when the file could not be written.
    bool Flush();

private:
    enum class ResetTarget { All, Glass, Acrylic };
    bool Reset(std::string_view component, ResetTarget target);
    void ResetScope(uint32_t scope, ResetTarget target);
    void Apply(uint32_t scope) const;
    void ApplyAcrylic(uint32_t scope) const;
    void PublishAccent(const std::set<std::string>& previous);
    LumeStudioSettings Current(uint32_t scope) const;
    platform::windows::AcrylicSettings Acrylic(uint32_t scope) const;
    // The corner radius chosen for a component's widget, or the default.
    float Corner(uint32_t scope) const;
    std::string path_;
    std::map<uint32_t,LumeStudioSettings> settings_;  // Only the changed components.
    std::map<uint32_t,platform::windows::AcrylicSettings> acrylic_;
    std::map<uint32_t,float> corners_;                // Only the chosen radii (DIP).
    std::function<uint32_t(uint32_t)> resolve_;
    uint32_t Shown(uint32_t kind) const { return resolve_&&kind?resolve_(kind):kind; }
    bool dirty_=false;
    bool saveFailed_=false;
    bool follow_=false;
    unsigned strength_=45;
    std::set<std::string> targets_{"clock","dock","dynamicIsland","spectrum"};
    std::optional<unsigned> wallpaperColor_;
};

}  // namespace lume::shell
