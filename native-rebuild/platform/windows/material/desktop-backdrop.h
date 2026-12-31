#pragma once

#include "../wallpaper/static_image.h"
#include <d3d11.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <memory>

namespace lume_glass {
namespace wallpaper = lume::platform::windows::wallpaper;

// Only files selected by Windows for this monitor. Never open shares,
// placeholders, or links to a different volume from a material worker.
inline bool LocalWallpaper(const std::wstring& path) {
  if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
      path.find_first_of(L"/:", 2) != path.npos ||
      GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) return false;
  for (size_t start = 3; start < path.size();) {
    const auto end = path.find(L'\\', start);
    const auto part = path.substr(start, end - start);
    if (part.empty() || part == L"." || part == L"..") return false;
    const auto attributes = GetFileAttributesW(path.substr(0, end).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE))) return false;
    if (end == path.npos) return !(attributes & FILE_ATTRIBUTE_DIRECTORY);
    start = end + 1;
  }
  return false;
}

inline std::vector<std::uint32_t> MonitorPixels(const std::wstring& path, RECT monitor,
    RECT desktop, DESKTOP_WALLPAPER_POSITION mode, COLORREF background) {
  if (!LocalWallpaper(path) || IsRectEmpty(&monitor)) return {};
  const RECT area = mode == DWPOS_SPAN ? desktop : monitor;
  const int width = monitor.right - monitor.left, height = monitor.bottom - monitor.top;
  if (IsRectEmpty(&area) || width > 16384 || height > 16384 ||
      static_cast<std::uint64_t>(width) * height > 64u * 1024 * 1024) return {};
  wallpaper::StaticImage image;
  std::string error;
  const bool cover = mode == DWPOS_FILL || mode == DWPOS_SPAN;
  if (wallpaper::LoadStaticImage(path, nullptr, area.right - area.left, area.bottom - area.top,
      cover, nullptr, image, error) != wallpaper::StaticImageLoad::Loaded) return {};
  if (cover && EqualRect(&monitor, &area)) return std::move(image.pixels);

  // Span is one crop in virtual desktop coordinates, not a new fit per screen.
  const bool native = mode == DWPOS_CENTER || mode == DWPOS_TILE;
  const int w = native ? image.sourceWidth : mode == DWPOS_STRETCH ? width : image.width;
  const int h = native ? image.sourceHeight : mode == DWPOS_STRETCH ? height : image.height;
  const int left = mode == DWPOS_TILE ? monitor.left : area.left + (area.right - area.left - w) / 2;
  const int top = mode == DWPOS_TILE ? monitor.top : area.top + (area.bottom - area.top - h) / 2;
  const auto colour = 0xff000000u | (GetRValue(background) << 16) | (GetGValue(background) << 8) | GetBValue(background);
  std::vector<std::uint32_t> pixels(static_cast<size_t>(width) * height, colour);
  for (int y = 0; y < height; ++y) {
    const int v = mode == DWPOS_TILE ? y % h : monitor.top + y - top;
    if (v < 0 || v >= h) continue;
    const size_t row = static_cast<size_t>(v) * image.height / h * image.width;
    auto* dest = pixels.data() + static_cast<size_t>(y) * width;
    const int offset = monitor.left - left;
    if (w == static_cast<int>(image.width) && offset >= 0 && offset + width <= w) {
      std::copy_n(image.pixels.data() + row + offset, width, dest);
      continue;
    }
    for (int x = 0; x < width; ++x) {
      const int u = mode == DWPOS_TILE ? x % w : offset + x;
      if (u >= 0 && u < w) dest[x] = image.pixels[row + static_cast<size_t>(u) * image.width / w];
    }
  }
  return pixels;
}

using WallpaperView = Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>;

// Owned by one GlassScene. A display/settings change must invalidate even an
// unchanged monitor rectangle. An unreadable file must not stall every frame.
class DesktopBackdrop {
  std::uint64_t generation_ = 0;
  ULONGLONG retryAt_ = 0;
public:
  RECT bounds{};
  WallpaperView view;
  struct Host {
    HWND window = nullptr;
    DWORD process = 0, thread = 0;
    bool Matches(const Host& other) const {
      return window && process && thread && window == other.window &&
          process == other.process && thread == other.thread;
    }
  } rejected;

  bool CanWait(const Host& candidate, bool started, bool failed) const {
    return view && started && !failed && rejected.Matches(candidate);
  }

  template<class Load>
  bool Update(const RECT* monitor, std::uint64_t generation, ULONGLONG now, Load&& load) {
    if (!monitor) {
      const bool changed = view != nullptr;
      view.Reset();
      rejected = {};
      retryAt_ = 0;
      return changed;
    }
    if (EqualRect(&bounds, monitor) && generation_ == generation && (view || now < retryAt_)) return false;
    bounds = *monitor;
    generation_ = generation;
    view = load(bounds);
    retryAt_ = view ? 0 : now + 5000;
    return true;
  }
};

inline WallpaperView LoadMonitorWallpaper(ID3D11Device* device, const RECT& monitor) noexcept try {
  Microsoft::WRL::ComPtr<IDesktopWallpaper> system;
  if (FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&system)))) return {};
  UINT count = 0;
  DESKTOP_WALLPAPER_POSITION mode{};
  if (FAILED(system->GetMonitorDevicePathCount(&count)) || FAILED(system->GetPosition(&mode))) return {};
  for (UINT i = 0; i < count; ++i) {
    LPWSTR id = nullptr, path = nullptr;
    if (FAILED(system->GetMonitorDevicePathAt(i, &id)) || !id) continue;
    RECT rect{};
    const bool match = SUCCEEDED(system->GetMonitorRECT(id, &rect)) && EqualRect(&monitor, &rect);
    const HRESULT result = match ? system->GetWallpaper(id, &path) : E_FAIL;
    CoTaskMemFree(id);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> file(path, CoTaskMemFree);
    if (FAILED(result) || !file) continue;
    COLORREF background{};
    system->GetBackgroundColor(&background);
    const LONG x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const RECT desktop{x,y,x + GetSystemMetrics(SM_CXVIRTUALSCREEN),y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    const auto pixels = MonitorPixels(file.get(), monitor, desktop, mode, background);
    if (pixels.empty()) return {};
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = monitor.right - monitor.left;
    desc.Height = monitor.bottom - monitor.top;
    desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), desc.Width * 4, 0};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    WallpaperView view;
    if (FAILED(device->CreateTexture2D(&desc, &data, &texture)) ||
        FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &view))) return {};
    return view;
  }
  return {};
} catch (...) { return {}; }
} // namespace lume_glass
