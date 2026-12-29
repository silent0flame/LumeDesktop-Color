#pragma once

#include "core/music/music_lyrics.h"
#include "core/music/music_types.h"

#include <functional>
#include <filesystem>

namespace lume::music {

// For the native profile's Lyrics folder. No paths supplied by a page.
LocalLyricsResult LoadLyricsFile(const std::filesystem::path&, double duration,
                                 const std::function<bool()>& cancelled = {}) noexcept;

// The caller must authorize this native track against the current import set.
// No page-supplied path is accepted by the session that calls this reader.
LocalLyricsResult LoadLocalLyrics(const Track& track,
    const std::function<bool()>& cancelled = {}) noexcept;

}  // namespace lume::music
