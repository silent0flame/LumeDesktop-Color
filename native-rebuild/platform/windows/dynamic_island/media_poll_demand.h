#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace lume::platform::windows {

// A missing thumbnail may be published late, with or without another event.
// A different track or revision always gets a fresh attempt immediately.
struct ThumbnailRetry {
    std::wstring key;
    std::uint64_t after = 0;
    unsigned delay = 250;
    void Select(const std::wstring& id) {
        if (key != id) { key = id; after = 0; delay = 250; }
    }
    bool Due(const std::wstring& id, std::uint64_t now) const { return key != id || now >= after; }
    void Miss(const std::wstring& id, std::uint64_t now) {
        Select(id);
        after = now + delay;
        if (delay < 4000) delay *= 2;
    }
};

// The UI and the media worker access this state under their shared mutex.
class MediaPollDemand {
public:
    bool Request(std::uint64_t now) {
        const bool first = !lastRequest_;
        lastRequest_ = now;
        if (first) resume_ = true;
        return first;
    }

    std::optional<std::chrono::milliseconds> WaitInterval(std::chrono::milliseconds period) const {
        if (!lastRequest_) return {};
        return resume_ ? std::chrono::milliseconds::zero() : period;
    }

    template<class Interrupt>
    void Wait(std::condition_variable& wake, std::unique_lock<std::mutex>& lock,
              std::chrono::milliseconds period, Interrupt interrupt) const {
        const auto ready = [&] { return resume_ || interrupt(); };
        if (const auto interval = WaitInterval(period)) wake.wait_for(lock, *interval, ready);
        else wake.wait(lock, ready);
    }

    bool BeginPoll(std::uint64_t now) {
        resume_ = false;
        if (lastRequest_ && now - *lastRequest_ > 3000) lastRequest_.reset();
        return lastRequest_.has_value();
    }

private:
    std::optional<std::uint64_t> lastRequest_;
    bool resume_ = false;
};

}  // namespace lume::platform::windows
