#pragma once

#include <windows.h>
#include <objbase.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace lume::platform::windows::dock_sources::explorer {

// A frame may retain its HWND while its selected tab or location changes.
// The caption is only a freshness check. It never identifies a folder.
struct Frame {
    DWORD process = 0, thread = 0;
    std::wstring caption;
    static Frame Read(HWND window) {
        Frame value;
        value.thread = GetWindowThreadProcessId(window, &value.process);
        wchar_t text[512]{};
        const int length = GetWindowTextW(window, text, ARRAYSIZE(text));
        if (!length || length == static_cast<int>(ARRAYSIZE(text)) - 1) return {};
        value.caption = text;
        return value;
    }
    bool operator==(const Frame& other) const {
        return process == other.process && thread == other.thread && caption == other.caption;
    }
    bool Current(HWND window) const {
        return thread && process && *this == Read(window);
    }
};
using Frames = std::map<HWND, Frame>;
struct Location {
    Frame frame;
    HWND tab = nullptr;
    // An empty target denotes a positively identified ordinary folder.
    std::string target, name;
    bool operator==(const Location& other) const {
        return frame == other.frame && tab == other.tab && target == other.target && name == other.name;
    }
    bool Selected(HWND window) const {
        DWORD pid = 0;
        return tab && IsWindowVisible(tab) && GetAncestor(tab, GA_ROOT) == window &&
               GetWindowThreadProcessId(tab, &pid) && pid == frame.process;
    }
    bool Current(HWND window) const { return Selected(window) && frame.Current(window); }
};
using Locations = std::map<HWND, Location>;

struct Request {
    Request(Frames windows, HWND recipient, UINT ready)
        : frames(std::move(windows)), notify(recipient), message(ready) {}
    static constexpr ULONGLONG MaxAge = 2000;
    const Frames frames;
    const HWND notify;
    const UINT message;
    const ULONGLONG started = GetTickCount64();
    std::atomic_bool cancelled{false};
    bool Expired() const { return cancelled || GetTickCount64() - started >= MaxAge; }
};

struct Result {
    Locations locations;
    ULONGLONG started;
};

// One in-flight RPC and at most one replacement, even during event storms.
// The worker owns its apartment, event and mailbox. It never owns a session,
// COM proxy from another apartment or a pointer passed through a window message.
class Lookup final {
public:
    using Query = Locations (*)(const Request&);
    explicit Lookup(Query query) : query_(query) {}
    ~Lookup() { Stop(); }
    Lookup(const Lookup&) = delete;
    Lookup& operator=(const Lookup&) = delete;

    bool Submit(Frames frames, HWND notify, UINT message, bool invalidated = false) {
        if (frames.empty() || !notify) { Stop(); return false; }
        if (!state_) {
            auto state = std::make_shared<State>();
            if (!state->wake) return false;
            try {
                std::thread(Run, state, query_).detach();
            } catch (...) { return false; }
            state_ = std::move(state);
        }
        std::lock_guard<std::mutex> lock(state_->mutex);
        // Polling must not invalidate a slow matching RPC or a completion
        // already in the message queue. Keep the original age in both cases.
        auto& latest = state_->latest;
        if (!invalidated && latest && !latest->Expired() && latest->notify == notify && latest->message == message &&
            latest->frames == frames) {
            if (!state_->consumed || GetTickCount64() - latest->started < RefreshInterval) return false;
        }
        if (latest) latest->cancelled = true;
        state_->result.reset();
        latest = std::make_shared<Request>(std::move(frames), notify, message);
        state_->consumed = false;
        state_->pending = true;
        SetEvent(state_->wake);
        return true;
    }

    std::optional<Result> Take() {
        if (!state_) return {};
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (!state_->result) return {};
        if (state_->latest->Expired()) state_->result.reset();
        state_->consumed = true;
        return std::exchange(state_->result, std::nullopt);
    }

    void Stop() {
        auto state = std::move(state_);
        if (!state) return;
        std::lock_guard<std::mutex> lock(state->mutex);
        state->stopped = true;
        if (state->latest) state->latest->cancelled = true;
        SetEvent(state->wake);
        // No join on the UI thread. A stuck Explorer RPC may outlive the Dock.
    }

private:
    static constexpr ULONGLONG RefreshInterval = 1000;
    struct State {
        HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ~State() { if (wake) CloseHandle(wake); }
        std::mutex mutex;
        bool stopped = false, pending = false, consumed = false;
        std::shared_ptr<Request> latest;
        std::optional<Result> result;
    };
    static void Run(std::shared_ptr<State> state, Query query) {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (;;) {
            const auto wait = MsgWaitForMultipleObjectsEx(1, &state->wake, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (wait == WAIT_FAILED) break;
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            std::shared_ptr<Request> request;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (state->stopped) break;
                if (std::exchange(state->pending, false)) request = state->latest;
            }
            if (!request || request->Expired()) continue;
            Locations result;
            if (SUCCEEDED(initialized)) {
                try { result = query(*request); } catch (...) { result.clear(); }
            }
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->stopped) break;
            if (request != state->latest || request->Expired()) continue;
            state->result = Result{std::move(result), request->started};
            PostMessageW(request->notify, request->message, 0, 0);
        }
        if (SUCCEEDED(initialized)) CoUninitialize();
    }
    Query query_;
    std::shared_ptr<State> state_;
};
} // namespace lume::platform::windows::dock_sources::explorer
