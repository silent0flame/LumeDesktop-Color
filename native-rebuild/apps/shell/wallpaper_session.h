#pragma once
#include "core/application_settings/application_settings.h"
#include "core/ui/wallpaper_page_protocol.h"
#include "core/wallpaper/catalog.h"
#include <windows.h>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lume::shell {
namespace detail {
// Top-to-bottom visible window candidates after filtering hidden/cloaked and
// non-application windows. Kept separate so desktop visibility is testable
// without moving windows on the user's desktop.
struct WallpaperCoverageWindow {
    RECT bounds{};
    bool desktop=false;
    // A recognized shell surface is exempt only on displays it fully covers.
    bool shellOverlay=false;
    bool maximized=false;
};
// The same Z order can be evaluated against multiple display rectangles.
struct WallpaperWindowSnapshot {
    std::vector<WallpaperCoverageWindow> windows;
    std::optional<RECT> foregroundDesktop;
    bool DesktopForeground(const RECT& display)const;
    bool Fullscreen(const RECT& display)const;
    bool GridCovered(const RECT& display)const;
};
bool WallpaperDisplayCovered(const RECT& display,const std::vector<WallpaperCoverageWindow>& windows,
                             bool desktopForeground=false);
bool WallpaperDisplayGridCovered(const RECT& display,const std::vector<WallpaperCoverageWindow>& windows,
                                 bool desktopForeground=false);
bool WallpaperForegroundWindowIntersectsDisplay(const RECT& window,const RECT& display);
// Read-only native window enumeration shared by production and explicit
// fullscreen fixtures; does not move windows or alter input/desktop state.
bool WallpaperDisplayCoveredNative(const RECT& display);
bool WallpaperDisplayGridCoveredNative(const RECT& display);
// Preserve per-display shell overlay filtering while enumerating Z order once.
std::vector<bool> WallpaperCoverageNative(const std::vector<RECT>& displays,bool grid,
                                         decltype(&EnumWindows) enumerate=&EnumWindows);
bool WallpaperFullscreenWindowNative(const RECT& display,bool foregroundOnly);
// True while a normal external application owns the foreground; desktop and
// recognized Windows shell overlays are deliberately excluded.
bool WallpaperExternalApplicationForegroundNative(HWND activeWindow);
bool WallpaperForegroundApplicationEligible(bool visible,bool iconic,bool sameProcess,bool shellSurface,DWORD exStyle);
}
struct WallpaperSessionOptions {
    // Required library root; verification callers must supply an isolated fixture root.
    std::string root;
    std::wstring executable;
    bool verification=false;
    HWND verificationParent=nullptr;
    // Supply the restored playback policy before Restore starts any player.
    application_settings::Preferences::PerformanceSettings performanceSettings;
    // Legacy verification compatibility. Runtime policy uses performanceSettings.
    bool balancedMode=false;
    // UI-thread notification after an official download is successfully registered.
    std::function<void(std::string id,std::string sourceUrl)> downloadCompleted;
    // UI-thread admission; completion is delivered on that same UI thread.
    std::function<void(std::string id,std::string sourceUrl,std::function<void(std::string)> completed)> authorizeDownload;
    // Actor-thread memory probe for isolated watchdog tests only. Ignored unless
    // verification and an owned verificationParent are both supplied.
    std::function<std::uint64_t(std::uint64_t display)> verificationPrivateBytes;
    // Isolated playback tests only; ignored outside an owned verification parent.
    std::function<bool(std::uint64_t display)> verificationFullscreen;
    // Isolated playback tests only; ignored without an owned verification parent.
    std::function<bool()> verificationForegroundApplication;
    // Optional per-display foreground policy for multi-monitor playback tests.
    // When absent, the legacy callback applies to every display.
    std::function<bool(std::uint64_t display)> verificationForegroundApplicationOnDisplay;
    // Scales recovery intervals in isolated tests, never player IPC.
    unsigned verificationRecoveryMilliseconds=0;
    // Explicit isolated diagnostics fixture, ignored without an owned parent.
    std::string verificationResourceHistoryDirectory;
    unsigned verificationResourceHistoryIntervalMilliseconds=60000;
    // Isolated catalog fixtures can pause between the video and image lists.
    std::function<lume::wallpaper::CatalogResult(const std::atomic<bool>&,
        const std::function<void(const lume::wallpaper::CatalogResult&)>&)> verificationCatalogFetch;
    // Isolated cleanup fixtures supply Windows' wallpaper references without changing them.
    std::function<std::optional<std::vector<std::wstring>>()> verificationSystemWallpaperPaths;
    // Only an isolated actor with an owned parent can simulate an engine acknowledgement.
    std::function<std::optional<bool>(std::uint64_t,unsigned)> verificationEngineCompletion;
    // Actor thread, 0xRRGGBB. No notification on failure. Post to the UI asynchronously.
    std::function<void(unsigned)> wallpaperAccent;
    // Isolated actor tests may deliver a window notification during a poll.
    std::function<void()> verificationAfterResumeSample;
};
class WallpaperSession final {
public:
    using Notify=std::function<void(const std::wstring&)>;
    WallpaperSession(HINSTANCE,WallpaperSessionOptions,Notify);
    ~WallpaperSession();
    WallpaperSession(const WallpaperSession&)=delete;
    WallpaperSession& operator=(const WallpaperSession&)=delete;
    bool Restore();
    // Request a fresh sample, even when the active wallpaper has not changed.
    void RefreshAccent();
    void SetGameIdle(bool idle);  // UI thread, transient across all displays
    // Call from a background settings worker, not the UI/actor thread.
    // An actor-confirmed unchanged policy need not wait for restored players.
    // Changes stay ordered and expire after 2s in the queue. Success confirms
    // the policy. The actor reconciles playback and reports errors per display.
    // A rejected or expired request cannot change the policy later.
    bool SetPerformanceSettings(const application_settings::Preferences::PerformanceSettings& settings);
    // Compatibility entry point. Only fullscreenBehavior changes.
    bool SetBalancedMode(bool enabled);
    void HandlePage(const ui::WallpaperPageCommand&,HWND owner=nullptr);
    // Batch-local path deduplication, at most 32 successful imports, first error retained.
    // Verification permits explicit file imports, but does not enable system playback.
    void HandleDroppedFiles(std::vector<std::wstring> paths);
    std::wstring State()const;
    bool IsOfficialId(std::string_view id)const;
    std::wstring MediaDirectory()const;
    bool HasWork()const;
    void Shutdown();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
