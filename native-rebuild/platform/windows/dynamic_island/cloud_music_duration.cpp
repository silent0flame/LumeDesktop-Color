#include "platform/windows/dynamic_island/cloud_music_duration.h"
#include "platform/windows/text_util.h"
#include "vendor/nlohmann/json.hpp"
#include <shlobj.h>
#include <winsqlite/winsqlite3.h>
#include <cmath>
#include <memory>

namespace lume::platform::windows {
namespace {
bool HasArtist(std::string_view artists, std::string_view name) {
    if (name.empty()) return false;
    if (artists == name) return true;
    while (!artists.empty()) {
        const auto split = artists.find_first_of("/,;&");
        auto part = artists.substr(0, split);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        if (part == name) return true;
        if (split == artists.npos) break;
        artists.remove_prefix(split + 1);
    }
    return false;
}
}  // namespace

double MatchCloudMusicDuration(std::string_view json, std::string_view title, std::string_view artist) {
    if (title.empty() || artist.empty() || json.empty() || json.size() > 131072) return 0;
    const auto track = nlohmann::json::parse(json, nullptr, false);
    if (!track.is_object() || !track.contains("name") || !track["name"].is_string() ||
        track["name"].get_ref<const std::string&>() != title ||
        !track.contains("artists") || !track["artists"].is_array() ||
        !track.contains("duration") || !track["duration"].is_number()) return 0;
    const auto seconds = track["duration"].get<double>() / 1000.;
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 604800) return 0;
    for (const auto& item : track["artists"]) {
        if (item.is_object() && item.contains("name") && item["name"].is_string() &&
            HasArtist(artist, item["name"].get_ref<const std::string&>())) return seconds;
    }
    return 0;
}

double CloudMusicDuration(const std::wstring& title, const std::wstring& artist) {
    if (title.empty() || artist.empty() || title.size() > 512 || artist.size() > 512) return 0;
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &local))) return 0;
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(local, CoTaskMemFree);
    const auto file = text::Utf8(std::wstring(local) + LR"(\NetEase\CloudMusic\Library\webdb.dat)");
    sqlite3* raw = nullptr;
    const int opened = sqlite3_open_v2(file.c_str(), &raw, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    if (opened != SQLITE_OK) return 0;
    // No busy wait, writes or network calls. Bound the lookup even for a large library.
    sqlite3_limit(raw, SQLITE_LIMIT_LENGTH, 256 * 1024);
    sqlite3_exec(raw, "PRAGMA trusted_schema=OFF; PRAGMA query_only=ON;", nullptr, nullptr, nullptr);
    auto deadline = GetTickCount64() + 250;
    sqlite3_progress_handler(raw, 1000, [](void* context) -> int {
        return GetTickCount64() >= *static_cast<ULONGLONG*>(context);
    }, &deadline);
    const auto name = text::Utf8(title), singer = text::Utf8(artist);
    if (name.empty() || singer.empty()) return 0;
    const auto quoted = nlohmann::json(name).dump();
    sqlite3_stmt* statement = nullptr;
    const char query[] = "SELECT jsonStr FROM dbTrack WHERE instr(jsonStr,?1)>0 LIMIT 16";
    if (sqlite3_prepare_v2(raw, query, -1, &statement, nullptr) != SQLITE_OK) return 0;
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(statement, sqlite3_finalize);
    if (sqlite3_bind_text(statement, 1, quoted.c_str(), -1, SQLITE_STATIC) != SQLITE_OK) return 0;
    double duration = 0;
    int result = SQLITE_OK;
    while ((result = sqlite3_step(statement)) == SQLITE_ROW) {
        const auto* value = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
        if (!value) continue;
        const auto match = MatchCloudMusicDuration(
            {value, static_cast<std::size_t>(sqlite3_column_bytes(statement, 0))}, name, singer);
        if (match <= 0) continue;
        if (duration > 0 && std::abs(duration - match) > 1) return 0;
        duration = match;
    }
    return result == SQLITE_DONE ? duration : 0;
}
}  // namespace lume::platform::windows
