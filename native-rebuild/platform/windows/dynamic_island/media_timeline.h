#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace lume::platform::windows {
struct MediaTimelineReading {
    double position = 0, duration = 0;
    bool known = false;
};

// Count only intervals we observed playing. Keep the display estimate separate
// from the OS timeline, and re-anchor immediately if the player publishes one.
class CloudMusicProgress final {
public:
    std::optional<double> Update(bool sameTrack, bool playing, const MediaTimelineReading& timeline,
                                 std::uint64_t now) {
        if (!sameTrack) elapsed_.reset();
        if (timeline.known) elapsed_ = timeline.position;
        else if (elapsed_ && wasPlaying_ && now >= sampledAt_ && now - sampledAt_ <= 4000)
            *elapsed_ += static_cast<double>(now - sampledAt_) / 1000;
        else if (!elapsed_ && playing) elapsed_ = 0;
        wasPlaying_ = playing;
        sampledAt_ = now;
        return timeline.known ? std::nullopt : elapsed_;
    }
private:
    bool wasPlaying_ = false;
    std::uint64_t sampledAt_ = 0;
    std::optional<double> elapsed_;
};

// SMTC's default timestamp is the Windows epoch, not the start of a song.
// Total length alone does not make that an advancing playback timeline.
inline MediaTimelineReading ReadMediaTimeline(double duration, double position,
    double timestampAge, bool timestampPresent, bool playing) {
    MediaTimelineReading result;
    if (std::isfinite(duration) && duration > 0 && duration <= 604800) result.duration = duration;
    if (!timestampPresent || !std::isfinite(timestampAge) || timestampAge < -1 ||
        !std::isfinite(position) || position < 0 || position > 604800) return result;
    if (playing) position += (std::max)(0.0, timestampAge);
    if (!std::isfinite(position) || position > 604800) return result;
    result.position = result.duration > 0 ? (std::min)(position, result.duration) : position;
    result.known = true;
    return result;
}
}
