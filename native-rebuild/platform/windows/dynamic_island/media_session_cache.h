#pragma once

#include <cstdint>
#include <cwchar>

namespace lume::platform::windows {

// A manager can keep returning the same stale session even after a successful
// command. NetEase 3.x also does this for changes made in the player itself.
// Renew on transport polls, and once per second while following NetEase. The
// short burst of ordinary post-confirmation polls can still share a manager.
template<class Manager>
class MediaSessionCache final {
public:
    template<class Acquire>
    auto Current(std::uint64_t now, bool transport, Acquire acquire) {
        if (!manager_ || transport || (cloudMusic_ && now - acquiredAt_ >= 1000)) {
            manager_ = acquire();
            acquiredAt_ = now;
        }
        auto session = manager_ ? manager_.GetCurrentSession() : nullptr;
        cloudMusic_ = session && _wcsicmp(session.SourceAppUserModelId().c_str(), L"cloudmusic.exe") == 0;
        return session;
    }

    void Reset() { manager_ = nullptr; }

private:
    Manager manager_{nullptr};
    std::uint64_t acquiredAt_ = 0;
    bool cloudMusic_ = false;
};

}  // namespace lume::platform::windows
