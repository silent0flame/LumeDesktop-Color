// Standalone Windows test. Uses WARP and event handles only, with no windows,
// desktop capture, material DLL, or shell process.
#include "platform/windows/material/glass-interaction.h"
#include "platform/windows/material/desktop-backdrop.h"
#include "platform/windows/material/glass-surface.h"
#include "platform/windows/material/context_mutex.h"
#include "platform/windows/material/widget_material_runtime.h"
#include <cstdlib>
#include <iostream>
#include <thread>

namespace {
using namespace lume_glass;
using Microsoft::WRL::ComPtr;
using Status = SurfaceFeed::Status;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

bool Signalled(const std::shared_ptr<WakeSignal>& signal) {
    return WaitForSingleObject(signal->Handle(), 0) == WAIT_OBJECT_0;
}

struct TestTexture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> back, copy, readback;
    ComPtr<ID3D11ShaderResourceView> view;

    TestTexture() {
        Check(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.GetAddressOf(), nullptr, context.GetAddressOf())), "create WARP device");
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        Check(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &back)) &&
              SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &copy)) &&
              SUCCEEDED(device->CreateShaderResourceView(copy.Get(), nullptr, &view)), "create feed textures");
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        Check(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &readback)), "create readback");
    }

    bool Copy(const SurfaceFeed* feed, std::uint32_t pixel, bool first = false) {
        context->UpdateSubresource(back.Get(), 0, nullptr, &pixel, sizeof(pixel), 0);
        return CopySurfaceIfNeeded(context.Get(), copy.Get(), back.Get(), feed, first);
    }

    void Draw(SurfaceFeed& feed, RECT bounds, std::uint32_t pixel, bool first = false) {
        Check(Copy(&feed, pixel, first), "copy a requested image");
        feed.Publish(bounds, view.Get());
        feed.Notify();
    }

    std::uint32_t Pixel(const SurfaceFeed& feed) {
        ComPtr<ID3D11Resource> resource;
        feed.View()->GetResource(&resource);
        context->CopyResource(readback.Get(), resource.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Check(SUCCEEDED(context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &mapped)), "read feed");
        const auto result = *static_cast<const std::uint32_t*>(mapped.pData);
        context->Unmap(readback.Get(), 0);
        return result;
    }
};

void TestFeed() {
    TestTexture texture;
    auto producer = std::make_shared<WakeSignal>();
    auto upper = std::make_shared<WakeSignal>();
    auto second = std::make_shared<WakeSignal>();
    const auto owner = reinterpret_cast<HWND>(1);
    SurfaceFeed feed(owner, 12, producer);
    RECT oldBounds{0, 0, 1, 1}, moved{30, 20, 31, 21}, bounds{};
    ULONGLONG revision = 0;
    Check(feed.Matches(owner, 12) && !feed.Matches(owner, 13) && !feed.Matches(nullptr, 12),
          "do not carry a feed across a device or owner change");
    texture.Draw(feed, oldBounds, 0xff00ff00, true);
    Check(!texture.Copy(&feed, 0xffaabbcc), "no ongoing demand after eager first frame");

    // The subscription arrives after the draw decision, before publication.
    auto lease = feed.Subscribe(upper);
    feed.Publish(moved, nullptr);
    Check(!feed.View() && feed.Read(100, bounds, revision) == Status::Pending,
          "never sample the stale first frame after a skipped copy");
    Check(Signalled(producer) && feed.RefreshRequested() && feed.NeedsCopy(),
          "first reader wakes the idle producer and the request outlives event consumption");
    auto other = feed.Subscribe(second);
    Check(feed.Read(349, bounds, revision) == Status::Pending && !Signalled(producer),
          "other readers coalesce without extending the handoff");
    Check(feed.Read(350, bounds, revision) == Status::Unavailable && !feed.View(),
          "bounded deferral never exposes stale pixels");
    texture.Draw(feed, moved, 0xff0000ff);
    Check(Signalled(upper) && Signalled(second) && !feed.RefreshRequested(),
          "a late publication wakes both consumers");
    Check(feed.Read(351, bounds, revision) == Status::Ready && revision == 2 &&
          EqualRect(&bounds, &moved) && texture.Pixel(feed) == 0xff0000ff, "fresh bounds and image");
    lease.reset();
    Check(feed.NeedsCopy(), "second consumer keeps the feed live");
    texture.Draw(feed, moved, 0xff123456);
    Check(!Signalled(upper) && Signalled(second) && feed.Read(352, bounds, revision) == Status::Ready &&
          revision == 3 && texture.Pixel(feed) == 0xff123456, "same SRV, new revision, live readers only");
    other.reset();
    feed.Notify();
    Check(!feed.NeedsCopy(), "expired subscriptions stop copies");

    auto rejoined = feed.Subscribe(upper);
    Check(feed.Read(353, bounds, revision) == Status::Ready && !Signalled(producer),
          "valid retained frame does not request another render");
    feed.Retire();
    Check(Signalled(upper) && !feed.Matches(owner, 12) &&
          feed.Read(354, bounds, revision) == Status::Retired, "retiring wakes the upper scene to rediscover");
    SurfaceFeed replacement(owner, 13, producer);
    Check(texture.Copy(nullptr, 0xffabcdef), "always copy a standby canvas before registration");
    replacement.Publish(oldBounds, texture.view.Get());
    Check(replacement.Read(355, bounds, revision) == Status::Ready && revision == 1 &&
          EqualRect(&bounds, &oldBounds) && texture.Pixel(replacement) == 0xffabcdef,
          "standby has an independent first image and revision");
}

void TestIdleHandoff() {
    TestTexture texture;
    auto producer = std::make_shared<WakeSignal>();
    auto consumer = std::make_shared<WakeSignal>();
    SurfaceFeed feed(nullptr, 31, producer);
    lume::material::ContextMutex context;
    const RECT moved{1, 2, 2, 3};
    std::thread reader([&] {
        auto lease = feed.Subscribe(consumer);
        RECT bounds{};
        ULONGLONG revision = 0;
        {
            std::lock_guard lock(context);
            Check(feed.Read(0, bounds, revision) == Status::Pending, "reader requests absent image");
        }
        Check(WaitForSingleObject(consumer->Handle(), 3000) == WAIT_OBJECT_0, "reader wakes after publication");
        std::lock_guard lock(context);
        Check(feed.Read(20, bounds, revision) == Status::Ready && EqualRect(&moved, &bounds) &&
              revision == 1 && texture.Pixel(feed) == 0xff987654, "reader receives requested pixels");
    });
    Check(WaitForSingleObject(producer->Handle(), 3000) == WAIT_OBJECT_0 && feed.RefreshRequested(),
          "first subscription wakes a sleeping producer");
    {
        std::lock_guard lock(context);
        Check(texture.Copy(&feed, 0xff987654), "forced refresh copies while idle");
        feed.Publish(moved, texture.view.Get());
    }
    feed.Notify();
    reader.join();
}

void TestDesktopBackdrop() {
    TestTexture texture;
    DesktopBackdrop backdrop;
    const RECT left{-2560,-169,0,1431}, right{0,0,2560,1440};
    int calls = 0;
    const auto load = [&](const RECT&) { ++calls; return texture.view; };
    Check(!backdrop.Update(nullptr, 0, 0, load) && !calls, "healthy WGC needs no wallpaper");
    Check(backdrop.Update(&left, 0, 0, load) && backdrop.view && calls == 1, "rejected desktop has a backdrop");
    const DesktopBackdrop::Host shell{reinterpret_cast<HWND>(1), 30, 40};
    Check(!backdrop.CanWait(shell, true, false), "no handoff before a rejected host is identified");
    backdrop.rejected = shell;
    Check(backdrop.CanWait(shell, true, false) && !backdrop.Update(&left, 0, 330, load) &&
          backdrop.view && calls == 1, "same started desktop retains its background beyond 250 ms");
    Check(!backdrop.CanWait(shell, false, false) && !backdrop.CanWait(shell, true, true),
          "failed and unstarted leases cannot inherit the static backdrop");
    Check(!backdrop.CanWait({reinterpret_cast<HWND>(2), 30, 40}, true, false) &&
          !backdrop.CanWait({shell.window, 31, 40}, true, false) &&
          !backdrop.CanWait({shell.window, 30, 41}, true, false), "desktop identity must still match");
    Check(!backdrop.Update(&left, 0, 1, load) && calls == 1, "drag within monitor reuses wallpaper");
    Check(backdrop.Update(&right, 0, 2, load) && EqualRect(&right, &backdrop.bounds) && calls == 2,
          "crossing monitors changes the physical sampling origin");
    Check(backdrop.Update(&right, 1, 3, load) && calls == 3, "settings change replaces the same-size wallpaper");
    Check(backdrop.Update(nullptr, 1, 4, load) && !backdrop.view && calls == 3, "live recovery releases the static layer");
    Check(!backdrop.CanWait(shell, true, false), "successful handoff forgets prior rejection");
    Check(backdrop.Update(&right, 1, 5, [](const RECT&) { return WallpaperView{}; }) && !backdrop.view,
          "missing wallpaper never revives old pixels");
    Check(!backdrop.Update(&right, 1, 6, load) && !backdrop.view, "bound missing file retries");
    Check(backdrop.Update(&right, 1, 5005, load) && backdrop.view, "retry after wallpaper becomes available");
}

void TestInteraction() {
    using lume::platform::windows::material::SameMaterialUpdate;
    LumeMaterialParameters current{};
    current.size = sizeof(current);
    for (const unsigned mode : {0u, 1u, 2u, 3u}) {
        current.frosted = mode;
        auto next = current;
        next.contactX = -.2f;
        next.contactY = .8f;
        next.pressed = 1;
        Check(SameMaterialUpdate(current, next) == (mode == 1 || mode == 2),
              "ignore pointer changes only for explicit frost");
        next.reducedMotion = 1;
        Check(!SameMaterialUpdate(current, next), "keep wallpaper animation policy");
        next.reducedMotion = 0;
        next.opacity = .5f;
        Check(!SameMaterialUpdate(current, next), "keep opacity changes");
        next.opacity = 0;
        next.timelineCount = 2;
        Check(!SameMaterialUpdate(current, next), "keep timeline updates");
    }
    current.frosted = 1;
    current.timelineCount = 1;
    auto nextFrame = current;
    nextFrame.contactX = .2f;
    Check(!SameMaterialUpdate(current, nextFrame), "preserve external animation payloads");
    GlassInteraction interaction;
    InteractionInput press{true, false, .4f, .6f};
    Check(!interaction.Step({}, .016f, 0, 0, 1, true), "static frost ignores the highlight spring");
    Check(interaction.Step(press, .016f, 3, 5, 1, false) && interaction.pressure.value > 0,
          "liquid press still animates");
    Check(!interaction.Step(press, .016f, 3, 5, 1, true) && interaction.pressure.value == 0,
          "switching to frost clears a press without dirtying the material");
    Check(interaction.Step(press, .016f, 3, 5, 1, false), "liquid animation resumes");
}
}  // namespace

int main() {
    TestDesktopBackdrop();
    TestInteraction();
    TestFeed();
    TestIdleHandoff();
    std::cout << "PASS: material surface feed and interaction\n";
}
