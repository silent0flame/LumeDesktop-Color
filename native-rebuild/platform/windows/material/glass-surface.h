#pragma once

#include "glass-wake.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>

namespace lume_glass {

// One registration of a native canvas. Only the owning graphics context may
// read or change the image, its bounds and its revision. Window discovery,
// subscription, retirement and the producer's idle check need no context.
class SurfaceFeed {
  const HWND owner_;
  const std::uint64_t device_;
  const std::shared_ptr<WakeSignal> producer_;
  FrameNotifications consumers_;
  std::atomic<bool> retired_{false}, refresh_{false};
  ULONGLONG requestedAt_ = 0, revision_ = 0;
  RECT bounds_{};
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;

public:
  SurfaceFeed(HWND owner, std::uint64_t device, std::shared_ptr<WakeSignal> producer)
      : owner_(owner), device_(device), producer_(std::move(producer)) {}

  bool Matches(HWND owner, std::uint64_t device) const {
    return owner_ == owner && device_ == device && !retired_;
  }
  auto Subscribe(const std::shared_ptr<WakeSignal>& consumer) {
    return consumers_.Subscribe(consumer);
  }
  void Notify() { consumers_.Notify(); }
  void Retire() {
    retired_ = true;
    Notify();  // Rediscover the replacement even if its WinEvent was filtered.
  }
  bool RefreshRequested() const { return refresh_.load(); }
  bool NeedsCopy() const { return RefreshRequested() || consumers_.MayHaveSubscribers(); }

  // Called under the context lock after a successful presentation, or on an
  // unpublished standby canvas. A skipped copy invalidates the previous SRV:
  // the flip chain has advanced, so a new reader must request a fresh draw.
  void Publish(const RECT& bounds, ID3D11ShaderResourceView* view) {
    view_ = view;
    if (!view) return;
    bounds_ = bounds;
    ++revision_;
    refresh_ = false;
  }

  enum class Status { Ready, Pending, Unavailable, Retired };
  // Subscribe before calling this under the context lock. A reader racing a
  // skipped copy either sees the current picture or leaves a durable request.
  // Never wait on a producer, which may itself depend on another surface.
  Status Read(ULONGLONG now, RECT& bounds, ULONGLONG& revision) {
    if (retired_) return Status::Retired;
    if (view_) {
      bounds = bounds_;
      revision = revision_;
      return Status::Ready;
    }
    if (!RefreshRequested()) {
      requestedAt_ = now;
      refresh_ = true;
      producer_->Notify();
    }
    // Keep the last committed scene during a short handoff. A covered or
    // stalled producer must not indefinitely block healthy background layers.
    return now - requestedAt_ < 250 ? Status::Pending : Status::Unavailable;
  }
  ID3D11ShaderResourceView* View() const { return view_.Get(); }
};

// Run before Present with the context held. The first image of each buffer
// allocation and any unregistered standby canvas must be ready for handoff.
inline bool CopySurfaceIfNeeded(ID3D11DeviceContext* context, ID3D11Texture2D* destination,
    ID3D11Texture2D* backbuffer, const SurfaceFeed* feed, bool firstFrame) {
  if (feed && !firstFrame && !feed->NeedsCopy()) return false;
  context->CopyResource(destination, backbuffer);
  return true;
}

}  // namespace lume_glass
