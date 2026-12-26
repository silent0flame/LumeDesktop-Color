#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace lume::platform::windows {

struct ExternalMediaTarget {
    std::uint64_t session = 0;
    std::string id;

    bool Valid() const { return session != 0 && !id.empty() && id.size() <= 1024; }
    bool operator==(const ExternalMediaTarget& other) const {
        return session == other.session && id == other.id;
    }
    bool operator!=(const ExternalMediaTarget& other) const {
        return !(*this == other);
    }
};

// Shares one optimistic play/pause intent across every UI that controls the
// current Windows media session. An intent belongs to one exact track and is
// retired when the player confirms it, the target changes, or it times out.
class ExternalMediaPlaybackIntent final {
public:
    enum class Command { None, Toggle, Play, Pause };
    struct Request {
        std::uint64_t revision = 0;
        ExternalMediaTarget target;
        bool playing = false;
    };

    std::optional<Request> Set(const ExternalMediaTarget& target,
        const ExternalMediaTarget& observed, bool playing,
        std::uint64_t now,
        std::uint64_t timeoutMs = 2500) {
        if (!target.Valid() || target != observed) return {};
        // A fast second click can arrive before the first command has
        // changed Windows' reported status. Wait for that command to settle
        // before treating the old status as confirmation of the second one.
        const bool reversing = pending_ && pending_->sent && pending_->request.target == target &&
            pending_->request.playing != playing && now < pending_->expiresAt;
        Request request{++revision_, target, playing};
        pending_ = PendingState{request, now + timeoutMs, reversing ? now + 750 : 0};
        return request;
    }

    bool IsCurrent(const Request& request, std::uint64_t now) const {
        if (!pending_ || pending_->request.revision != request.revision ||
            pending_->request.target != request.target || now >= pending_->expiresAt ||
            pending_->request.playing != request.playing) return false;
        return true;
    }

    bool Queued() const { return pending_ && !pending_->polled; }
    void Cancel() { pending_.reset(); }

    // Only the worker calls this, with the request captured BEFORE reading
    // the player. A cached UI snapshot cannot acknowledge a newer click.
    Command Observe(const Request& request, const std::optional<ExternalMediaTarget>& target,
        bool playing, bool canToggle, bool canSet, std::uint64_t now) {
        if (!pending_ || request.revision != pending_->request.revision) return Command::None;
        if (!IsCurrent(request, now) || !target || *target != request.target) {
            Cancel();
            return Command::None;
        }
        auto& state = *pending_;
        state.polled = true;
        if (playing == request.playing) {
            if (state.sent || now >= state.settleUntil) Cancel();
            return Command::None;
        }
        if (state.sent) {
            if (!state.retryAt || now < state.retryAt || !canSet) return Command::None;
            state.retryAt = 0;
        } else {
            state.sent = true;
            if (canToggle) return Command::Toggle;
        }
        // An explicit play/pause is idempotent even if a late toggle
        // succeeds between this poll and dispatch. Never toggle twice.
        return request.playing ? Command::Play : Command::Pause;
    }

    void Complete(const Request& request, Command command, bool accepted, std::uint64_t now) {
        if (!IsCurrent(request, now)) return;
        if (command == Command::Toggle)
            pending_->retryAt = accepted ? now + 700 : now;
        else if (!accepted)
            Cancel();
    }

    // Run only on the media worker, outside the snapshot mutex. Some players
    // advertise a transport action but reject it asynchronously.
    template<class Session>
    static bool Send(const Session& session, Command command) {
        try {
            if (command == Command::Toggle) return session.TryTogglePlayPauseAsync().get();
            if (command == Command::Play) return session.TryPlayAsync().get();
            if (command == Command::Pause) return session.TryPauseAsync().get();
        } catch (...) {}
        return false;
    }

    bool Project(const ExternalMediaTarget& target, bool playing,
        std::uint64_t now) const {
        if (!pending_ || pending_->request.target != target || now >= pending_->expiresAt)
            return playing;
        return pending_->request.playing;
    }

    std::optional<Request> Pending() const {
        return pending_ ? std::optional<Request>(pending_->request) : std::nullopt;
    }

private:
    struct PendingState {
        Request request;
        std::uint64_t expiresAt = 0;
        std::uint64_t settleUntil = 0;
        std::uint64_t retryAt = 0;
        bool polled = false;
        bool sent = false;
    };

    std::uint64_t revision_ = 0;
    std::optional<PendingState> pending_;
};

inline ExternalMediaTarget ExternalMediaTargetOf(std::uint64_t session,
    std::string_view id) {
    return {session, std::string(id)};
}

}  // namespace lume::platform::windows
