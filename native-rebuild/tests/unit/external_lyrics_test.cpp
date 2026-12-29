// Exercise the real matcher/cache with a deterministic provider, never a network.
#include "apps/shell/external_lyrics.cpp"
#include "platform/windows/dynamic_island/media_timeline.h"
#include <iostream>
#include <fstream>
#include <limits>

namespace {
std::atomic<unsigned> lookups{0};
unsigned failures = 0;
void Check(bool value, const char* reason) {
    if (!value) { ++failures; std::cerr << "FAIL: " << reason << '\n'; }
}
}

namespace lume::music::online {
Json Execute(auth::Provider, std::string_view action, const Json&, const Json&,
    const auth::Cancelled& cancelled, const auth::Exchange&) {
    if (cancelled && cancelled()) throw std::runtime_error("cancelled");
    ++lookups;
    if (action == "search") return Json{{"tracks", Json::array({{
        {"id", "fixture"}, {"title", "Song"}, {"artist", "Singer"}, {"duration", 180}
    }})}};
    return Json{{"lrc", {{"lyric", "[00:01]one\n[00:10]two\n[00:30]three"}}}};
}
}

int main() {
    using namespace lume;
    using platform::windows::ReadMediaTimeline;
    const auto absent = ReadMediaTimeline(0, 0, 13438700000.0, false, true);
    Check(!absent.known && absent.position == 0, "NetEase default SMTC timestamp is unknown, never thirteen billion seconds");
    const auto incomplete = ReadMediaTimeline(0, 35, .25, true, true);
    Check(incomplete.known && incomplete.position == 35.25 && incomplete.duration == 0,
        "a real position can advance without a reported total length");
    Check(ReadMediaTimeline(180, 35, 100, true, false).position == 35, "pause does not advance an old timestamp");
    Check(ReadMediaTimeline(180, 179.5, 1, true, true).position == 180, "known total bounds playing position");
    Check(!ReadMediaTimeline(180, 0, 0, false, true).known, "length without an update timestamp is not a measured position");
    Check(!ReadMediaTimeline(0, std::numeric_limits<double>::infinity(), 0, true, true).known,
        "nonfinite position is rejected");
    Check(!ReadMediaTimeline(0, 35, -10, true, true).known, "future timestamp is rejected");
    Check(ReadMediaTimeline(0, 35, -.1, true, true).position == 35, "small timestamp skew does not move backward");

    dynamic_island::Model model;
    dynamic_island::Media media;
    media.available = media.playing = true;
    media.session = 1; media.id = "track"; media.app = "cloudmusic.exe";
    media.title = L"Song"; media.artist = L"Singer";
    media.position = 35.25; media.positionKnown = true;
    const auto cues = std::make_shared<const std::vector<dynamic_island::LyricCue>>(
        std::vector<dynamic_island::LyricCue>{{1,10,L"one"},{10,30,L"two"},{30,180,L"three"}});
    media.lyrics = cues;
    for (int i = 0; i < 5; ++i) {
        media.position = 35.25 + i;
        model.Update(media);
        Check(model.Playback().position == media.position && model.Playback().lyrics == cues,
            "successive snapshots with unknown total never reset the lyric position to zero");
    }
    media.positionKnown = false;
    model.Update(media);
    Check(model.Playback().position == 0 && !model.Playback().lyrics, "unknown position cannot present timed lyrics");
    media.app.clear(); media.duration = 180; media.position = 35;
    model.Update(media);
    Check(model.Playback().position == 35 && model.Playback().lyrics == cues, "internal player retains its existing timeline contract");

    const auto page = [](const char* title, const char* artist, double duration = 180) {
        return music::auth::Json{{"tracks", music::auth::Json::array({{
            {"id", "one"}, {"title", title}, {"artist", artist}, {"duration", duration}
        }})}};
    };
    const shell::Request request{"key", L"Song", L"Singer", 180, 1};
    Check(shell::Match(page("Song", "Singer"), request).has_value(), "same recording is accepted");
    Check(!shell::Match(page("Song", "Cover Singer"), request), "another singer is not a lyric fallback");
    Check(!shell::Match(page("Song (Live)", "Singer"), request), "live version cannot match the studio title");
    Check(!shell::Match(page("Song", "Singer", 195), request), "different recording length is rejected");
    Check(shell::Match(page("Song", "Jay"), {"key", L"Song", L"周杰伦", 180, 1}).has_value(),
        "known catalogue artist alias remains accepted");
    Check(shell::Normal(L"Song（Live）") == shell::Normal(L"Song (Live)"), "bracket typography preserves version text");

    shell::ExternalLyrics lyrics;
    media.app = "cloudmusic.exe"; media.duration = 0; media.position = 45; media.positionKnown = false;
    lyrics.Apply(media);
    Check(!media.lyrics && media.position == 45 && lookups == 0, "unknown position neither starts a guessed clock nor a lyric search");
    media.positionKnown = true;
    const auto until = GetTickCount64() + 3000;
    do { lyrics.Apply(media); if (media.lyrics) break; Sleep(5); } while (GetTickCount64() < until);
    Check(media.lyrics && media.position == 45 && lookups == 2, "real unknown-length timeline receives actual parsed lyrics");
    const auto cached = media.lyrics;
    media.position = 12; lyrics.Apply(media);
    Check(media.lyrics == cached && media.position == 12 && lookups == 2, "backward seek keeps the same cue set and player position");
    media.playing = false; media.position = 30; lyrics.Apply(media);
    Check(media.lyrics == cached && media.position == 30, "pause preserves the exact player reading");
    media.positionKnown = false; lyrics.Apply(media);
    Check(!media.lyrics && media.position == 30, "loss of timeline clears stale synchronized lyrics without inventing progress");
    media.title = L"Next song"; lyrics.Apply(media);
    Check(!media.lyrics && lookups == 2, "track changes with no timeline do not start an approximate lyric clock");
    const auto folder = std::filesystem::temp_directory_path() /
        (L"lume-cues-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(folder)) return 1;
    const auto specific = folder / L"Singer - Song.lrc", generic = folder / L"Song.lrc";
    const auto blank = folder / L"Other - Song.lrc", reverse = folder / L"Song - Other.lrc";
    std::ofstream(specific) << "[00:01]<00:01.2>甲<00:02>乙<00:03>\n[00:04]plain\n";
    std::ofstream(blank) << "[00:02]\n[00:03] \n";
    std::ofstream(reverse) << "[00:02]reverse\n";
    std::ofstream(generic) << "[00:01]generic\n";
    {
        shell::ExternalLyrics local(folder);
        media.title = L"Song"; media.position = 0; media.playing = true; media.estimatedPosition = 1.25;
        const auto load = [&] {
            const auto deadline = GetTickCount64() + 2000;
            do { local.Apply(media); if (media.lyrics) break; Sleep(5); } while (GetTickCount64() < deadline);
            model.Update(media);
        };
        load();
        Check(model.Playback().localLyrics && !model.Playback().positionKnown && model.Playback().position == 0 &&
            model.Playback().estimatedPosition == 1.25 && lookups == 2, "NetEase estimate only drives local files");
        if (media.lyrics && media.lyrics->size() == 2) {
            const auto& cue = media.lyrics->front();
            Check(cue.text == L"甲乙" && cue.HighlightedEnd(1.1) == 0 && cue.HighlightedEnd(1.2) == 1 &&
                cue.HighlightedEnd(2.5) == 2 && cue.HighlightedEnd(1.5) == 1 && media.lyrics->back().words.empty(),
                "artist-specific file, syllable boundaries, reverse seek and plain line fallback");
        } else Check(false, "local enhanced cues were read");
        media.positionKnown = true; media.position = 2.5;
        load();
        Check(model.Playback().localLyrics && !model.Playback().estimatedPosition && lookups == 2,
            "measured clock overrides estimate and local file precedes catalogue");
        media.position = 2.25;
        Check(model.Update(media), "a backward seek within one second reanchors timed words immediately");
        media.artist = L"Other"; load();
        Check(media.lyrics && media.lyrics->front().text == L"reverse" && lookups == 2,
            "empty cues do not block the reverse artist filename");
        std::filesystem::remove(reverse);
        media.artist = L"Singer"; load();
        media.artist = L"Other"; load();
        Check(media.lyrics && media.lyrics->front().text == L"generic" && lookups == 2,
            "returning to a track rechecks files before showing stale cached cues");
        media.positionKnown = false; media.estimatedPosition.reset(); local.Apply(media);
        Check(!media.lyrics && !media.localLyrics, "losing both clocks clears local lyrics");
        Check(shell::FilePart(L"../x:y\\z") == L".._x_y_z" &&
            music::LoadLyricsFile(folder / L".." / L"Song.lrc", 0).error == "not-local",
            "track metadata cannot select a directory or stream");
    }
    std::filesystem::remove(blank);
    std::filesystem::remove(specific);
    std::filesystem::remove(generic);
    std::filesystem::remove(folder);
    std::cout << (failures ? "FAIL" : "PASS") << " external lyric recording, measured timeline and seek/pause regression\n";
    return failures ? 1 : 0;
}
