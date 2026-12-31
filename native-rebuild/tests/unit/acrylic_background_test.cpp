#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/glass_scope.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <future>
#include <iostream>

namespace {
using namespace lume::platform::windows;
bool passed = true;
void Check(bool result, const char* message) {
    if (result) return;
    passed = false;
    std::cerr << message << '\n';
}

void CheckPreviewLayers() {
    // At 96 x 96 the five blur stops have distinct radii 1..5.
    WidgetBitmap source{96, 96, std::vector<std::uint32_t>(96 * 96)};
    for (unsigned y = 0; y < 96; ++y) {
        for (unsigned x = 0; x < 96; ++x) {
            source.pixels[y * 96 + x] = 0xff000000u | (((13 * x + 7 * y) & 255) << 16) |
                (((5 * x + 19 * y) & 255) << 8) | ((9 * x + 3 * y) & 255);
        }
    }
    auto backdrop = PrepareAcrylicPreview(source);
    Check(backdrop != nullptr, "prepare a synthetic acrylic wallpaper");
    if (!backdrop) return;
    const auto scope = glass_scope::DynamicIsland;
    const auto render = [&](std::uint32_t id, unsigned blur) {
        const AcrylicSettings settings{0, 0, blur, 0};
        SetAcrylicSettings(id, &settings);
        return RenderAcrylicPreview(*backdrop, id, {0, 0, 96, 96}, 0);
    };
    const std::array<std::uint32_t, 6> corners{
        0xff6ce874, 0xff5fda6d, 0xff56cf66, 0xff4ec461, 0xff4bba5d, 0xff4fb057};
    std::array<WidgetBitmap, 6> stops;
    for (unsigned i = 0; i < stops.size(); ++i) {
        stops[i] = render(scope, i * 20);
        Check(stops[i].pixels.size() == source.pixels.size(), "preview size is unchanged");
        if (stops[i].pixels.size() != source.pixels.size()) return;
        Check(stops[i].pixels.back() == corners[i], "replicated edges match the original blur at each stop");
    }
    Check(stops[0].pixels == source.pixels, "preview at zero blur samples the original wallpaper");

    // Start both readers on a cold backdrop, then revisit non-adjacent
    // stops and interpolated pairs in different orders.
    std::weak_ptr<const AcrylicPreviewBackdrop> previous = backdrop;
    backdrop = PrepareAcrylicPreview(source);
    Check(previous.expired(), "closing a preview releases its visited stops");
    Check(backdrop != nullptr, "reopen the preview with a fresh backdrop");
    if (!backdrop) return;
    const auto verify = [&](std::uint32_t id, unsigned start) {
        for (unsigned n = 0; n <= 100; ++n) {
            const unsigned blur = (start + n * 37) % 101;
            const auto frame = render(id, blur);
            if (frame.pixels.size() != source.pixels.size()) return false;
            const auto& low = stops[blur / 20].pixels;
            const auto& high = stops[(blur + 19) / 20].pixels;
            const unsigned mix = blur % 20;
            for (std::size_t i = 0; i < frame.pixels.size(); ++i) {
                for (unsigned shift : {0u, 8u, 16u, 24u}) {
                    const auto a = (low[i] >> shift) & 255, b = (high[i] >> shift) & 255;
                    if (((frame.pixels[i] >> shift) & 255) != (a * (20 - mix) + b * mix) / 20) return false;
                }
            }
        }
        return true;
    };
    auto other = std::async(std::launch::async, verify, glass_scope::Clock, 53u);
    Check(verify(scope, 0), "blur interpolation and reuse preserve every pixel");
    Check(other.get(), "simultaneous preview readers preserve their own levels");
    for (auto& pixel : source.pixels) pixel = 0xff49256b;
    const auto replacement = PrepareAcrylicPreview(source);
    Check(replacement != nullptr, "prepare a replacement wallpaper");
    for (unsigned blur : {60u, 12u, 35u, 91u, 35u, 12u, 60u}) {
        const auto frame = render(scope, blur);
        if (replacement) {
            Check(RenderAcrylicPreview(*replacement, scope, {0, 0, 96, 96}, 0).pixels == source.pixels,
                "visited stops never leak into a different wallpaper");
        }
        Check(render(scope, blur).pixels == frame.pixels, "revisiting a slider stop preserves the first wallpaper");
    }
    SetAcrylicSettings(scope, nullptr);
    SetAcrylicSettings(glass_scope::Clock, nullptr);
}

void CheckPreviewRegions() {
    // The last column is deliberately a one-pixel tile. Check borders and
    // interior seams against an independent whole-image render.
    WidgetBitmap source{513, 299, std::vector<std::uint32_t>(513 * 299)};
    unsigned seed = 731;
    for (auto& pixel : source.pixels) {
        seed = seed * 1664525u + 1013904223u;
        pixel = 0xff000000u | (seed >> 8);
    }
    const auto whole = PrepareAcrylicPreview(source);
    const auto parts = PrepareAcrylicPreview(source);
    Check(whole && parts, "prepare independent acrylic preview regions");
    if (!whole || !parts) return;
    const auto scope = glass_scope::DynamicIsland;
    const RECT bounds{0, 0, 513, 299};
    for (unsigned blur : {12u, 35u, 91u, 60u}) {
        const AcrylicSettings settings{0, 0, blur, 0};
        SetAcrylicSettings(scope, &settings);
        const auto reference = RenderAcrylicPreview(*whole, scope, bounds, 0);
        Check(reference.pixels.size() == source.pixels.size(), "render the whole acrylic preview");
        if (reference.pixels.size() != source.pixels.size()) break;
        const auto verify = [&](RECT rect) {
            const auto piece = RenderAcrylicPreview(*parts, scope, rect, 0);
            if (piece.pixels.size() != static_cast<std::size_t>(rect.right - rect.left) * (rect.bottom - rect.top))
                return false;
            std::size_t index = 0;
            for (auto y = rect.top; y < rect.bottom; ++y)
                for (auto x = rect.left; x < rect.right; ++x)
                    if (piece.pixels[index++] != reference.pixels[y * source.width + x]) return false;
            return true;
        };
        auto other = std::async(std::launch::async, verify, RECT{254, 120, 392, 261});
        Check(verify({127, 121, 257, 160}), "first paint across tile boundaries matches the complete image");
        Check(other.get(), "overlapping acrylic readers publish complete regions");
        Check(verify({506, 291, 513, 299}) && verify({0, 0, 2, 2}), "clipped edge regions preserve replication");
        Check(verify(bounds), "expanding a partial preview fills every missing pixel on the same paint");
    }
    SetAcrylicSettings(scope, nullptr);
}

void CheckBlurChannels() {
    // At 1024 square the maximum radius is 56. Both sampled rows have
    // identical neighbours for two radii, so the vertical passes are exact
    // identities. Use plain integer division for the horizontal reference.
    constexpr int side = 1024, radius = 56;
    const std::uint32_t stripes[]{0xffffffff, 0xffff0000, 0xff00ff00, 0xff0000ff};
    WidgetBitmap source{side, side, std::vector<std::uint32_t>(side * side)};
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            source.pixels[y * side + x] = y < side / 2 ? stripes[x / 256] : (x % 2 ? 0xffff00ff : 0xff00ff00);
    const auto backdrop = PrepareAcrylicPreview(source);
    Check(backdrop != nullptr, "prepare maximum-radius acrylic preview");
    if (!backdrop) return;
    const auto scope = glass_scope::DynamicIsland;
    const AcrylicSettings settings{0, 0, 100, 0};
    SetAcrylicSettings(scope, &settings);
    for (int row : {128, 768}) {
        const auto begin = source.pixels.begin() + row * side;
        std::vector<std::uint32_t> expected(begin, begin + side);
        for (int pass = 0; pass < 2; ++pass) {
            const auto previous = expected;
            for (int x = 0; x < side; ++x) {
                expected[x] = 0xff000000;
                for (unsigned shift : {0u, 8u, 16u}) {
                    unsigned sum = 0;
                    for (int dx = -radius; dx <= radius; ++dx)
                        sum += (previous[std::clamp(x + dx, 0, side - 1)] >> shift) & 255;
                    expected[x] |= (sum / (2 * radius + 1)) << shift;
                }
            }
        }
        Check(RenderAcrylicPreview(*backdrop, scope, {0, row, side, row + 1}, 0).pixels == expected,
            "saturated and alternating channels match scalar blur across tile edges");
    }
    SetAcrylicSettings(scope, nullptr);
}
}

int main() {
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment)) return 1;
    const auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
        37, 46, 96, 96, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) {
        CoUninitialize();
        return 1;
    }

    const auto kind = glass_scope::Weather;
    const auto instance = glass_scope::ForInstance(kind, 2);
    AcrylicSettings settings{0x406080, 50, 0, 0};
    SetAcrylicSettings(kind, &settings);
    Check(AcrylicSettingsFor(instance).color == settings.color, "a widget instance inherits its kind's acrylic settings");

    auto canvas = std::make_unique<WidgetCanvas>();
    const auto dpi = GetDpiForWindow(window);
    const auto paint = [&](float innerRadius = 0) {
        WidgetBitmap bitmap;
        Check(canvas->Begin(64, 64, dpi), "start acrylic paint");
        PaintAcrylic(*canvas, window, instance, {0, 0, 64, 64}, 32, nullptr, innerRadius);
        Check(canvas->Finish(bitmap), "finish acrylic paint");
        return bitmap;
    };
    const auto sample = [](const WidgetBitmap& frame, unsigned x, unsigned y) {
        if (frame.pixels.empty()) return 0u;
        return frame.pixels[(frame.height * y / 64) * frame.width + frame.width * x / 64];
    };
    const auto tinted = paint();
    Check(sample(tinted, 32, 32) == 0x7f203040u, "a tinted pane is usable with wallpaper blur disabled");
    Check(sample(tinted, 0, 0) == 0, "acrylic preserves transparent corners");
    const auto ring = paint(16);
    Check(sample(ring, 32, 32) == 0 && sample(ring, 32, 8) > 0, "annular acrylic preserves the center cutout");

    settings = {0x803020, 80, 0, 100};
    SetAcrylicSettings(instance, &settings);
    MSG repaint{};
    Check(PeekMessageW(&repaint, window, LumeAcrylicChangedMessage, LumeAcrylicChangedMessage, PM_REMOVE) != 0,
        "an acrylic setting change requests a repaint for the current window");
    const auto grain = paint();
    Check(sample(grain, 32, 32) >> 24 == 204 && sample(grain, 32, 32) != sample(grain, 28, 32),
        "the instance settings apply the opacity and vary the grain");
    Check(paint().pixels == grain.pixels, "the grain does not flicker between unchanged frames");
    Check(!GetModuleHandleW(L"verseGlass.dll"), "acrylic does not attach the glass capture module");
    canvas.reset();
    ForgetAcrylicWindow(window);
    SetAcrylicSettings(instance, nullptr);
    SetAcrylicSettings(kind, nullptr);
    DestroyWindow(window);
    CheckPreviewLayers();
    CheckPreviewRegions();
    CheckBlurChannels();
    CoUninitialize();
    return passed ? 0 : 1;
}
