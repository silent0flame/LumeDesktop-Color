#pragma once
#include <string>
#include <string_view>

namespace lume::platform::windows {

// Local metadata only. A track's disc position is NOT elapsed playback time.
double CloudMusicDuration(const std::wstring& title, const std::wstring& artist);
double MatchCloudMusicDuration(std::string_view json, std::string_view title, std::string_view artist);

}  // namespace lume::platform::windows
