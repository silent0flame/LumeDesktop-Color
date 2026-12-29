#pragma once
#include "core/dynamic_island/island_model.h"
#include "core/music/music_lyrics.h"
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace lume::shell {

// The line whose time contains position; a gap shorter than a few seconds
// keeps the previous line instead of blinking empty.
std::wstring LyricLineAt(const std::vector<music::LyricLine>& lines, double position);
// The island's timed form of lyric lines (empty lines kept as gaps).
dynamic_island::LyricCues LyricCuesOf(const std::vector<music::LyricLine>& lines);

// Lyrics for music another program plays (QQ Music, NetEase Cloud Music, ...).
// Windows hands over only title, artist and, from some players, the position:
// prefer the user's profile Lyrics folder. The existing catalogue fallback
// runs only with a measured clock. Approximate NetEase playback can display
// local cues, and never starts a catalogue request.
class ExternalLyrics final {
public:
    explicit ExternalLyrics(std::filesystem::path folder = {});
    ~ExternalLyrics();
    ExternalLyrics(const ExternalLyrics&) = delete;
    ExternalLyrics& operator=(const ExternalLyrics&) = delete;
    // Adds the lyrics to the snapshot (none while loading, without lyrics, or
    // when the position is unknown). Never changes the playback position.
    // Call from one thread.
    void Apply(dynamic_island::Media& media);
    void Clear();
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    std::thread worker_;
};

}  // namespace lume::shell
