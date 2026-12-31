#include "platform/windows/dynamic_island/system_media_session.h"
#include "platform/windows/dynamic_island/external_media_playback_intent.h"
#include "platform/windows/dynamic_island/media_session_cache.h"
#include "platform/windows/dynamic_island/media_poll_demand.h"
#include "platform/windows/dynamic_island/media_timeline.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <windows.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <wincrypt.h>
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lume::platform::windows {
namespace {
using namespace winrt::Windows::Media::Control;
std::wstring Safe(winrt::hstring value) { return value.c_str() ? std::wstring(value.c_str()) : std::wstring{}; }

// An empty key means there is no readable track. Keep the current thumbnail
// across pause/resume and repeated polls, including its late-artwork backoff.
void SelectThumbnail(ThumbnailRetry& retry, std::string& artwork, const std::wstring& key = {}) {
    if (key == retry.key) return;
    if (key.empty()) retry = {};
    else retry.Select(key);
    // Thumbnail returns a new string, so the previous allocation cannot be
    // reused. clear() would keep it while stopped or awaiting a control poll.
    std::string{}.swap(artwork);
}

std::string Thumbnail(GlobalSystemMediaTransportControlsSessionMediaProperties const& properties) {
    try {
        auto reference = properties.Thumbnail();
        if (!reference) return {};
        auto stream = reference.OpenReadAsync().get();
        // Some players report Size() 0 for their thumbnail stream; read in chunks.
        auto reader = winrt::Windows::Storage::Streams::DataReader(stream.GetInputStreamAt(0));
        reader.InputStreamOptions(winrt::Windows::Storage::Streams::InputStreamOptions::Partial);
        std::vector<std::uint8_t> bytes;
        for (;;) {
            const auto count = reader.LoadAsync(64 * 1024).get();
            if (!count) break;
            const auto offset = bytes.size();
            if (offset + count > 2 * 1024 * 1024) return {};
            bytes.resize(offset + count);
            reader.ReadBytes(winrt::array_view<std::uint8_t>(bytes.data() + offset, bytes.data() + offset + count));
        }
        if (bytes.size() < 8) return {};
        DWORD encoded = 0;
        if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                  nullptr, &encoded))
            return {};
        std::string text(encoded, '\0');
        if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                  text.data(), &encoded))
            return {};
        text.resize(encoded);
        const bool png = bytes[0] == 0x89 && bytes[1] == 'P';
        return std::string(png ? "data:image/png;base64," : "data:image/jpeg;base64,") + text;
    } catch (...) { return {}; }
}
}  // namespace

// Windows media sessions are queried on a private MTA worker: the WinRT calls
// block, and must never stall the UI thread or a game's input.
struct SystemMediaSession::Impl {
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<dynamic_island::Media> latest;
    using Command = ExternalMediaPlaybackIntent::Command;
    std::deque<dynamic_island::Action> controls;
    ExternalMediaPlaybackIntent playbackIntent;
    // After a control the player changes state within a few hundred ms:
    // read every 100 ms for a while so the island confirms it at once.
    ULONGLONG fastUntil = 0;
    bool stop = false, done = false;
    // Queries run only while the island asks for snapshots (it is enabled).
    MediaPollDemand demand;
    ULONGLONG latestAt = 0;  // when latest was read

    void Run() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        {
            using Manager = GlobalSystemMediaTransportControlsSessionManager;
            MediaSessionCache<Manager> sessions;
            CloudMusicProgress progress;
            ThumbnailRetry thumbnail;
            std::string artwork;
            for (;;) {
                std::deque<dynamic_island::Action> pending;
                std::optional<ExternalMediaPlaybackIntent::Request> intent;
                {
                    std::unique_lock lock(mutex);
                    const auto interval = GetTickCount64() < fastUntil ? std::chrono::milliseconds(100) : std::chrono::milliseconds(1000);
                    demand.Wait(wake, lock, interval, [this] { return stop || !controls.empty() || playbackIntent.Queued(); });
                    if (stop) break;
                    pending.swap(controls);
                    intent = playbackIntent.Pending();
                    const bool active = demand.BeginPoll(GetTickCount64());
                    if (!intent && pending.empty() && !active) { latest.reset(); continue; }
                }
                try {
                    // Renew before dispatch AND on confirmation. Otherwise a
                    // stale pause can swallow the next pause after a real play.
                    const auto session = sessions.Current(GetTickCount64(), intent.has_value() || !pending.empty(),
                        [] { return Manager::RequestAsync().get(); });
                    for (const auto action : pending) {
                        if (!session) break;
                        if (action == dynamic_island::Action::Previous) session.TrySkipPreviousAsync().get();
                        else if (action == dynamic_island::Action::Next) session.TrySkipNextAsync().get();
                    }
                    GlobalSystemMediaTransportControlsSessionPlaybackInfo info{nullptr};
                    auto media = Read(session, thumbnail, artwork, info, intent.has_value());
                    if (!media) SelectThumbnail(thumbnail, artwork);
                    bool canToggle = false, canSet = false;
                    if (intent && media && info) {
                        const auto buttons = info.Controls();
                        if (buttons) {
                            canToggle = buttons.IsPlayPauseToggleEnabled();
                            canSet = intent->playing ? buttons.IsPlayEnabled() : buttons.IsPauseEnabled();
                        }
                    }
                    Command command = Command::None;
                    const char* outcome = nullptr;
                    {
                        std::lock_guard lock(mutex);
                        if (stop) break;
                        latestAt = GetTickCount64();
                        if (media && _stricmp(media->app.c_str(), "cloudmusic.exe") == 0) {
                            const bool same = latest && latest->app == media->app &&
                                latest->title == media->title && latest->artist == media->artist;
                            media->estimatedPosition = progress.Update(same, media->playing,
                                {media->position, media->duration, media->positionKnown}, latestAt);
                        }
                        latest = std::move(media);
                        if (!pending.empty()) fastUntil = latestAt + 1500;
                        if (intent) {
                            const auto target = latest ? std::optional<ExternalMediaTarget>(Target(*latest)) : std::nullopt;
                            const auto active = playbackIntent.Pending();
                            command = playbackIntent.Observe(*intent, target, latest && latest->playing,
                                canToggle, canSet, latestAt);
                            if (active && active->revision == intent->revision && !playbackIntent.Pending()) {
                                if (!target || *target != intent->target) outcome = "Playback target changed or unavailable";
                                else if (latest->playing != intent->playing) outcome = "Playback command timed out without a matching player state";
                                else outcome = intent->playing ? "Playback confirmed playing" : "Playback confirmed paused";
                            }
                        }
                    }
                    if (outcome) diag::Log("media", outcome);
                    if (intent && command != Command::None) {
                        const bool accepted = ExternalMediaPlaybackIntent::Send(session, command);
                        if (!accepted) diag::Log("media", command == Command::Toggle ? "Player rejected toggle" :
                            command == Command::Play ? "Player rejected play" : "Player rejected pause");
                        std::lock_guard lock(mutex);
                        const auto now = GetTickCount64();
                        playbackIntent.Complete(*intent, command, accepted, now);
                        fastUntil = now + 1500;
                    }
                } catch (...) {
                    sessions.Reset();
                    SelectThumbnail(thumbnail, artwork);
                    if (intent) diag::Log("media", "Playback session query failed");
                    std::lock_guard lock(mutex);
                    latest.reset();
                    if (intent) playbackIntent.Observe(*intent, std::nullopt, false, false, false, GetTickCount64());
                }
            }
        }
        winrt::uninit_apartment();
    }

    static std::optional<dynamic_island::Media> Read(const GlobalSystemMediaTransportControlsSession& session,
            ThumbnailRetry& thumbnail, std::string& artwork, GlobalSystemMediaTransportControlsSessionPlaybackInfo& info,
            bool controlling) {
        if (!session) return {};
        using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
        info = session.GetPlaybackInfo();
        if (!info) return {};
        const auto status = info.PlaybackStatus();
        if (status != Status::Playing && status != Status::Paused) return {};
        const auto properties = session.TryGetMediaPropertiesAsync().get();
        const auto timeline = session.GetTimelineProperties();
        dynamic_island::Media media;
        const auto app = Safe(session.SourceAppUserModelId());
        media.session = std::hash<std::wstring>{}(app);
        if (!app.empty() && app.size() < 1024) {
            const int bytes = WideCharToMultiByte(CP_UTF8, 0, app.data(), static_cast<int>(app.size()), nullptr, 0, nullptr, nullptr);
            media.app.resize(bytes > 0 ? static_cast<std::size_t>(bytes) : 0);
            if (bytes > 0)
                WideCharToMultiByte(CP_UTF8, 0, app.data(), static_cast<int>(app.size()), media.app.data(), bytes, nullptr, nullptr);
        }
        media.title = Safe(properties.Title());
        media.artist = Safe(properties.Artist());
        media.available = !media.title.empty();
        if (!media.available) return {};
        media.id = "system:" + std::to_string(media.session) + ":" + std::to_string(std::hash<std::wstring>{}(media.title));
        // Artwork is read once per track (players may publish it late, so retry while missing).
        const auto key = app + L"\n" + media.title + L"\n" + media.artist;
        // Missing artwork can take much longer to open than a transport
        // request. Retry on the first ordinary poll instead of blocking it.
        SelectThumbnail(thumbnail, artwork, key);
        if (artwork.empty() && !controlling && thumbnail.Due(key, GetTickCount64())) {
            artwork = Thumbnail(properties);
            if (artwork.empty()) thumbnail.Miss(key, GetTickCount64());
        }
        media.artwork = artwork;
        media.playing = status == Status::Playing;
        const auto reading = ReadMediaTimeline(
            std::chrono::duration<double>(timeline.EndTime() - timeline.StartTime()).count(),
            std::chrono::duration<double>(timeline.Position() - timeline.StartTime()).count(),
            std::chrono::duration<double>(winrt::clock::now() - timeline.LastUpdatedTime()).count(),
            timeline.LastUpdatedTime().time_since_epoch().count() > 0, media.playing);
        media.duration = reading.duration;
        media.position = reading.position;
        media.positionKnown = reading.known;
        return media;
    }

    static ExternalMediaTarget Target(const dynamic_island::Media& media) {
        return ExternalMediaTargetOf(media.session, media.id);
    }

    // Called under mutex for both polling and the immediate click response.
    // Metadata lookups only queue work here; never open a file on the UI thread.
    std::optional<dynamic_island::Media> Projected(PlayerPosition& position, ULONGLONG now) const {
        auto media = latest;
        if (!media || !media->available) return media;
        const double age = static_cast<double>(now - latestAt) / 1000;
        if (media->playing && media->positionKnown)
            media->position = std::min(media->duration > 0 ? media->duration : 604800.0, media->position + age);
        if (_stricmp(media->app.c_str(), "cloudmusic.exe") == 0) {
            if (media->duration <= 0) media->duration = position.NetEaseDuration(media->title, media->artist);
            if (media->playing && media->estimatedPosition) *media->estimatedPosition += age;
        } else if (!media->positionKnown) {
            if (const auto reading = position.Read(media->app, media->title, media->playing)) {
                media->position = reading->position;
                media->duration = reading->duration;
                media->positionKnown = true;
            }
        }
        media->playing = playbackIntent.Project(Target(*media), media->playing, now);
        return media;
    }
};

SystemMediaSession::SystemMediaSession() : impl_(std::make_shared<Impl>()) {
    worker_ = std::thread([state = impl_] {
        state->Run();
        { std::lock_guard lock(state->mutex); state->done = true; }
        state->wake.notify_all();
    });
}
SystemMediaSession::~SystemMediaSession() {
    std::unique_lock lock(impl_->mutex);
    impl_->stop = true;
    impl_->wake.notify_all();
    // WinRT media calls have no timeout. If the media service hangs, leave the
    // worker (it owns its state) rather than stall exit.
    const bool finished = impl_->wake.wait_for(lock, std::chrono::milliseconds(1500), [this] { return impl_->done; });
    lock.unlock();
    if (finished) worker_.join();
    else worker_.detach();
}
std::optional<dynamic_island::Media> SystemMediaSession::Snapshot() {
    std::lock_guard lock(impl_->mutex);
    const auto now = GetTickCount64();
    if (impl_->demand.Request(now)) impl_->wake.notify_one();
    return impl_->Projected(position_, now);
}
void SystemMediaSession::Control(dynamic_island::Action action) {
    if (action == dynamic_island::Action::Toggle) return;
    { std::lock_guard lock(impl_->mutex);
      if(impl_->stop||impl_->controls.size()>=32)return;
      impl_->playbackIntent.Cancel();
      impl_->controls.push_back(action);
      impl_->demand.Request(GetTickCount64()); }
    impl_->wake.notify_all();
}
std::optional<dynamic_island::Media> SystemMediaSession::SetPlaying(
    std::uint64_t session, std::string_view id, bool playing) {
    std::optional<dynamic_island::Media> result;
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->stop || !impl_->latest || !impl_->latest->available || impl_->latest->app.empty() ||
            GetTickCount64() - impl_->latestAt > 3000) return {};
        const auto target = ExternalMediaTargetOf(session, id);
        const auto observed = Impl::Target(*impl_->latest);
        if (target != observed) return {};

        if (!impl_->controls.empty()) return {};
        const auto now = GetTickCount64();
        const auto intent = impl_->playbackIntent.Set(target, observed, playing, now);
        if (!intent) return {};
        impl_->fastUntil = now + 1500;
        impl_->demand.Request(now);

        result = impl_->Projected(position_, now);
    }
    impl_->wake.notify_all();
    return result;
}
}
