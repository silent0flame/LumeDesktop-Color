#pragma once

#include <windows.h>
#include "../lume_window_ids.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace lume_glass {

class WakeSignal {
  HANDLE event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  std::atomic<bool> framesEnabled_{true};
public:
  WakeSignal() { if (!event_) throw std::runtime_error("Cannot create glass wake event"); }
  ~WakeSignal() { CloseHandle(event_); }
  WakeSignal(const WakeSignal&) = delete;
  WakeSignal& operator=(const WakeSignal&) = delete;
  HANDLE Handle() const { return event_; }
  void Notify() const { SetEvent(event_); }
  // Only capture frames can be skipped. Show, parameter changes and shutdown
  // must still reach a hidden surface sharing the same capture as a visible one.
  void EnableFrames(bool enabled) { framesEnabled_.store(enabled, std::memory_order_relaxed); }
  void NotifyFrame() const { if (framesEnabled_.load(std::memory_order_relaxed)) Notify(); }
};

// A layer owns its subscription. A capture callback owns only this fanout, so
// callbacks cannot retain a scene or touch a destroyed capture/window object.
class FrameNotifications {
public:
  struct Subscription { std::shared_ptr<WakeSignal> signal; };
private:
  std::mutex mutex_;
  std::vector<std::weak_ptr<Subscription>> subscribers_;
  std::atomic<bool> mayHaveSubscribers_{false};
public:
  std::shared_ptr<Subscription> Subscribe(const std::shared_ptr<WakeSignal>& signal) {
    auto subscription = std::make_shared<Subscription>();
    subscription->signal = signal;
    std::lock_guard<std::mutex> lock(mutex_);
    subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
        [](const auto& subscriber) { return subscriber.expired(); }), subscribers_.end());
    subscribers_.push_back(subscription);
    mayHaveSubscribers_ = true;
    return subscription;
  }
  bool MayHaveSubscribers() const { return mayHaveSubscribers_.load(); }
  void Notify() {
    if (!MayHaveSubscribers()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = subscribers_.begin(); it != subscribers_.end();) {
      if (auto subscription = it->lock()) { subscription->signal->NotifyFrame(); ++it; }
      else it = subscribers_.erase(it);
    }
    if (subscribers_.empty()) mayHaveSubscribers_ = false;
  }
};

class WindowEvents {
  inline static thread_local WindowEvents* current_ = nullptr;
  HWINEVENTHOOK structure_ = nullptr, location_ = nullptr;
  static bool IsDesktopIconWindow(HWND window) {
    for (HWND current = window; current; current = GetParent(current)) {
      wchar_t name[64]{};
      GetClassNameW(current, name, ARRAYSIZE(name));
      if (wcscmp(name, L"SHELLDLL_DefView") == 0 ||
          wcscmp(name, L"SysListView32") == 0 ||
          wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0)
        return true;
    }
    return false;
  }
  std::shared_ptr<WakeSignal> signal_;
  static void CALLBACK OnEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object,
      LONG child, DWORD, DWORD) {
    if (!current_) return;
    if (event != EVENT_OBJECT_CREATE && event != EVENT_OBJECT_DESTROY &&
        event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_HIDE &&
        event != EVENT_OBJECT_REORDER && event != EVENT_OBJECT_LOCATIONCHANGE) return;
    const bool wholeWindowEvent = object == OBJID_WINDOW && child == CHILDID_SELF;
    const bool desktopIconEvent = object == OBJID_CLIENT && IsDesktopIconWindow(window);
    if (!wholeWindowEvent && !desktopIconEvent) return;
    if (window && GetPropW(window, lume::window_ids::GlassSurfaceOwnerProp)) return;
    current_->signal_->Notify();
  }
public:
  explicit WindowEvents(std::shared_ptr<WakeSignal> signal) : signal_(std::move(signal)) {
    current_ = this;
    // Avoid queuing focus, selection and state changes on every glass thread.
    structure_ = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_REORDER, nullptr,
        OnEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    location_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
        OnEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
  }
  ~WindowEvents() {
    if (location_) UnhookWinEvent(location_);
    if (structure_) UnhookWinEvent(structure_);
    current_ = nullptr;
  }
  WindowEvents(const WindowEvents&) = delete;
  WindowEvents& operator=(const WindowEvents&) = delete;
  bool Available() const { return structure_ && location_; }
};

}  // namespace lume_glass
