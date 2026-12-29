#include "apps/shell/external_lyrics.h"
#include "platform/windows/music_online_provider.h"
#include "platform/windows/music_local_lyrics.h"
#include "platform/windows/text_util.h"
#include "core/music/music_online_lyrics.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <map>
#include <mutex>
#include <optional>

namespace lume::shell {

std::wstring LyricLineAt(const std::vector<music::LyricLine>& lines, double position) {
    const music::LyricLine* current = nullptr;
    for (const auto& line : lines) { if (line.startTime > position + .15) break; current = &line; }
    if (!current) return {};
    const auto end = current->endTime > current->startTime ? current->endTime : current->startTime + 8;
    if (position > end + 3) return {};
    return text::Wide(current->fullText);
}

dynamic_island::LyricCues LyricCuesOf(const std::vector<music::LyricLine>& lines) {
    if (lines.empty()) return nullptr;
    auto cues = std::make_shared<std::vector<dynamic_island::LyricCue>>();
    cues->reserve(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        const double next = i + 1 < lines.size() ? lines[i + 1].startTime : line.startTime + 8;
        cues->push_back({line.startTime, line.endTime > line.startTime ? line.endTime : next, text::Wide(line.fullText)});
        auto& cue = cues->back();
        cue.words.reserve(line.words.size());
        std::size_t end = 0;
        for (const auto& word : line.words) {
            end += text::Wide(word.text).size();
            cue.words.push_back({word.startTime, word.endTime, end});
        }
        if (end != cue.text.size()) cue.words.clear();
    }
    return cues;
}

namespace {
using music::auth::Json;
using music::auth::Provider;

// Ignore typography, but keep version remarks: live, accompaniment and studio
// recordings have different timing even when the song and singer are the same.
std::wstring Normal(std::wstring_view value) {
    std::wstring result;
    for (const wchar_t c : value) {
        if (std::iswspace(c) || std::iswpunct(c) || c == L'·' || c == L'・' || c == L'、' ||
            c == L'（' || c == L'）' || c == L'【' || c == L'】' || c == L'《' || c == L'》') continue;
        result.push_back(static_cast<wchar_t>(std::towlower(c)));
    }
    return result;
}
std::vector<std::wstring> Artists(std::wstring_view value) {
    std::vector<std::wstring> result;
    std::wstring part;
    std::wstring all(value);
    all.push_back(L'/');
    for (const wchar_t c : all) {
        if (c == L'/' || c == L',' || c == L'，' || c == L'、' || c == L'&' || c == L';') {
            if (auto n = Normal(part); !n.empty()) result.push_back(std::move(n));
            part.clear();
        } else part.push_back(c);
    }
    return result;
}

struct Request {
    std::string key;
    std::wstring title, artist;
    double duration = 0;
    std::uint64_t generation = 0;
    bool measured = true;
};

// Metadata from another player supplies a file name only, never a path.
std::wstring FilePart(std::wstring value) {
    for (auto& c : value)
        if (c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos) c = L'_';
    return value;
}

struct LocalFile {
    std::filesystem::path path;
    FILETIME modified{};
    double duration = 0;
    dynamic_island::LyricCues cues;
};

LocalFile LocalLyrics(const std::filesystem::path& folder, const Request& request, const LocalFile& previous,
                      const std::function<bool()>& cancelled) {
    if (folder.empty() || request.title.empty() || request.title.size() > 251) return {};
    const auto root = folder.root_path().wstring();
    if (!folder.is_absolute() || root.size() != 3 || root[1] != L':' || GetDriveTypeW(root.c_str()) == DRIVE_REMOTE) return {};
    const auto attrs = GetFileAttributesW(folder.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
    const auto title = FilePart(request.title);
    std::vector<std::wstring> names;
    if (!request.artist.empty() && request.artist.size() + title.size() + 3 <= 251) {
        const auto artist = FilePart(request.artist);
        names.push_back(artist + L" - " + title);
        names.push_back(title + L" - " + artist);
    }
    names.push_back(title);
    for (const auto& name : names) {
        if (cancelled()) break;
        const auto path = folder / (name + L".lrc");
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) continue;
        if (previous.path == path && previous.duration == request.duration &&
            CompareFileTime(&previous.modified, &info.ftLastWriteTime) == 0) return previous;
        auto local = music::LoadLyricsFile(path, request.duration, cancelled);
        // Empty cues mark instrumental gaps. A file made entirely of gaps
        // should not mask a usable alternative file or the catalogue.
        if (std::any_of(local.lines.begin(), local.lines.end(), [](const auto& line) {
                return line.fullText.find_first_not_of(" \t\r\n") != std::string::npos;
            })) return {path, info.ftLastWriteTime, request.duration, LyricCuesOf(local.lines)};
    }
    return {};
}

// Require the recording's title and a named artist. Do not fall back to a
// different singer when the requested recording is absent from a catalogue.
struct Candidate { Provider provider = Provider::Netease; std::string id; double length = 0, score = 0; };
std::optional<Candidate> Match(const Json& page, const Request& request) {
    if (!page.is_object() || !page.contains("tracks") || !page["tracks"].is_array()) return {};
    const auto title = Normal(request.title);
    const auto artists = Artists(request.artist);
    std::optional<Candidate> best;
    for (const auto& item : page["tracks"]) {
        if (!item.is_object() || !item.contains("id") || !item["id"].is_string() || !item.contains("title") ||
            !item["title"].is_string()) continue;
        const auto raw = text::Wide(item["title"].get<std::string>());
        if (title.empty() || Normal(raw) != title) continue;
        double score = 0;
        if (!artists.empty()) {
            const auto candidate = Artists(text::Wide(item.value("artist", std::string{})));
            bool shared = false;
            for (const auto& x : artists) for (const auto& y : candidate)
                if (x == y || (x == L"jay" && y == L"周杰伦") || (y == L"jay" && x == L"周杰伦")) shared = true;
            if (!shared) continue;
        }
        if (raw.find_first_of(L"(（[【") != raw.npos && request.title.find_first_of(L"(（[【") == std::wstring::npos) score += 20;
        const double length = item.value("duration", 0.0);
        if (request.duration > 1 && length > 1) {
            const double gap = std::abs(length - request.duration);
            if (gap > 8) continue;
            score += gap;
        }
        if (!best || score < best->score) best = Candidate{{}, item["id"].get<std::string>(), length, score};
    }
    return best;
}
}  // namespace

struct ExternalLyrics::Impl {
    std::filesystem::path folder;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> stop{false};
    bool done = false;
    std::optional<Request> pending;
    std::atomic<std::uint64_t> generation{0};
    // Results by track, oldest first out. A network failure retries after a minute.
    struct Entry {
        LocalFile local;
        dynamic_island::LyricCues catalog;
        std::optional<ULONGLONG> checked;
        ULONGLONG nextLookup = 0;
    };
    std::map<std::string, Entry> cache;
    std::deque<std::string> order;

    // Key belongs to the UI thread. The mutex guards requests and the cache.
    std::string key;
    bool requested = false;

    std::vector<music::LyricLine> Find(const Request& request) {
        const auto cancelled = [this, g = request.generation] { return stop || generation.load() != g; };
        const auto query = text::Utf8(request.artist.empty() ? request.title : request.title + L" " + request.artist);
        if (query.empty()) return {};
        // Another catalogue may have the exact recording when the first one
        // only lists covers. Never use a cover as an approximate lyric match.
        std::vector<Candidate> found;
        for (const auto provider : {Provider::Netease, Provider::Kugou, Provider::QQ}) {
            try {
                const auto page = music::online::Execute(provider, "search", {{"query", query}, {"limit", 10}}, nullptr, cancelled);
                auto match = Match(page, request);
                if (!match) continue;
                match->provider = provider;
                found.push_back(*match);
                if (match->score < 100) break;
            } catch (...) {
                if (cancelled()) throw;
            }
        }
        std::stable_sort(found.begin(), found.end(), [](const Candidate& x, const Candidate& y) { return x.score < y.score; });
        for (const auto& match : found) {
            try {
                const auto raw = music::online::Execute(match.provider, "lyrics", {{"id", match.id}}, nullptr, cancelled);
                auto result = music::ParseOnlineLyrics(match.provider, raw, match.length);
                if (result.error.empty() && !result.lines.empty() && music::ValidateLyrics(result.lines)) return std::move(result.lines);
            } catch (...) {
                if (cancelled()) throw;
            }
        }
        return {};
    }
    void Run() {
        for (;;) {
            Request request;
            Entry entry;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [this] { return stop || pending; });
                if (stop) return;
                request = std::move(*pending);
                pending.reset();
                if (const auto found = cache.find(request.key); found != cache.end()) entry = found->second;
            }
            try {
                const auto cancelled = [this, g = request.generation] { return stop || generation.load() != g; };
                entry.local = LocalLyrics(folder, request, entry.local, cancelled);
                if (!entry.local.cues && !entry.catalog && request.measured && !cancelled() &&
                    GetTickCount64() >= entry.nextLookup) {
                    entry.nextLookup = GetTickCount64() + 60000;
                    entry.catalog = LyricCuesOf(Find(request));
                }
            } catch (...) {}
            // A lookup cut short by a newer track is not a result.
            entry.checked = GetTickCount64();
            std::lock_guard lock(mutex);
            if (stop) return;
            if (generation.load() != request.generation) continue;
            requested = false;
            if (!cache.count(request.key)) {
                order.push_back(request.key);
                while (order.size() > 32) { cache.erase(order.front()); order.pop_front(); }
            }
            cache[request.key] = std::move(entry);
        }
    }
};

ExternalLyrics::ExternalLyrics(std::filesystem::path folder) : impl_(std::make_shared<Impl>()) {
    impl_->folder = std::move(folder);
    worker_ = std::thread([state = impl_] {
        state->Run();
        std::lock_guard lock(state->mutex);
        state->done = true;
        state->wake.notify_all();
    });
}
ExternalLyrics::~ExternalLyrics() {
    std::unique_lock lock(impl_->mutex);
    impl_->stop = true;
    ++impl_->generation;
    impl_->wake.notify_all();
    // A lookup blocked on the network must not stall exit; the worker owns its state.
    const bool finished = impl_->wake.wait_for(lock, std::chrono::milliseconds(1500), [this] { return impl_->done; });
    lock.unlock();
    if (finished) worker_.join();
    else worker_.detach();
}

void ExternalLyrics::Clear() {
    auto& s = *impl_;
    if (!s.key.empty()) ++s.generation;
    s.key.clear();
    std::lock_guard lock(s.mutex);
    s.requested = false;
    s.pending.reset();
}

void ExternalLyrics::Apply(dynamic_island::Media& media) {
    auto& s = *impl_;
    const auto now = GetTickCount64();
    media.lyrics.reset();
    media.localLyrics = false;
    const bool approximate = !media.positionKnown && !s.folder.empty() &&
        _stricmp(media.app.c_str(), "cloudmusic.exe") == 0 && media.estimatedPosition &&
        std::isfinite(*media.estimatedPosition) && *media.estimatedPosition >= 0;
    if (!media.available || media.title.empty() || (!media.positionKnown && !approximate)) { Clear(); return; }
    const auto key = media.app + "\n" + text::Utf8(media.title) + "\n" + text::Utf8(media.artist) +
        (approximate ? "\nestimated" : "\nmeasured");
    std::lock_guard lock(s.mutex);
    const bool changed = key != s.key;
    if (changed) {
        ++s.generation;
        s.key = key;
        s.requested = false;
        s.pending.reset();
    }
    const auto found = s.cache.find(key);
    bool refresh = found == s.cache.end();
    if (!refresh) {
        auto& entry = found->second;
        // On returning to a recording, recheck the local file before
        // displaying a cached result. It may have been added or deleted.
        if (!s.folder.empty() && changed) entry.checked.reset();
        if (entry.checked) {
            media.localLyrics = !!entry.local.cues;
            media.lyrics = media.localLyrics ? entry.local.cues : entry.catalog;
        }
        refresh = !entry.checked || (!s.folder.empty() && now >= *entry.checked + 10000) ||
                  (media.localLyrics && entry.local.duration != media.duration) ||
                  (!media.lyrics && media.positionKnown && now >= entry.nextLookup);
    }
    if (!s.requested && refresh) {
        s.requested = true;
        s.pending = Request{key, media.title, media.artist, media.duration, ++s.generation, media.positionKnown};
        s.wake.notify_all();
    }
}

}  // namespace lume::shell
