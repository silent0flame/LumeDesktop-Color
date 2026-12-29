#include "core/dynamic_island/island_model.h"
#include <algorithm>
#include <cmath>
#include <utility>
namespace lume::dynamic_island {
std::size_t LyricCue::HighlightedEnd(double position) const {
    const auto next = std::upper_bound(words.begin(), words.end(), position,
        [](double time, const Word& word) { return time < word.start; });
    return next == words.begin() ? 0 : (next - 1)->textEnd;
}
bool Model::Update(Media media) {
    media.title.resize(std::min<std::size_t>(media.title.size(), 512));
    media.artist.resize(std::min<std::size_t>(media.artist.size(), 512));
    if (!media.available || media.id.empty() || media.id.size()>1024 || !media.session) media = {};
    if (!std::isfinite(media.duration) || media.duration < 0) media.duration = 0;
    media.duration = std::min(media.duration,604800.0);
    if (!std::isfinite(media.position)) media.position = 0;
    const bool measured = media.positionKnown || (media.app.empty() && media.duration > 0);
    media.position = std::clamp(media.position, 0.0, measured ? (media.duration > 0 ? media.duration : 604800.0) : 0.0);
    if (measured || !media.estimatedPosition || !std::isfinite(*media.estimatedPosition))
        media.estimatedPosition.reset();
    else
        media.estimatedPosition = std::clamp(*media.estimatedPosition, 0.0, media.duration > 0 ? media.duration : 604800.0);
    if (!measured && !(media.localLyrics && media.estimatedPosition)) media.lyrics.reset();
    if (!media.lyrics) media.localLyrics = false;
    media.energy = std::isfinite(media.energy) ? std::clamp(media.energy, 0.0f, 1.0f) : 0.0f;
    for (auto& value : media.spectrum)
        value = std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    // Compare the normalized values before replacing the current track. Copying
    // the old Media just for this comparison also copied its encoded artwork.
    const bool changed=media_.session!=media.session||media_.id!=media.id||
        media_.playing!=media.playing||media_.available!=media.available||
        media_.energy!=media.energy||media_.spectrum!=media.spectrum||
        static_cast<std::uint64_t>(media_.position)!=static_cast<std::uint64_t>(media.position)||
        (media.lyrics && media.position < media_.position)||
        media_.estimatedPosition.has_value()!=media.estimatedPosition.has_value()||
        static_cast<unsigned>(media_.estimatedPosition.value_or(0))!=static_cast<unsigned>(media.estimatedPosition.value_or(0))||
        media_.duration!=media.duration||media_.positionKnown!=media.positionKnown||
        media_.lyrics!=media.lyrics||media_.localLyrics!=media.localLyrics||media_.title!=media.title||media_.artist!=media.artist||
        media_.app!=media.app||media_.artwork!=media.artwork;
    media_ = std::move(media);
    return changed;
}
void Model::StartFocus(std::uint64_t now) {
    deadline_ = now + 25ULL * 60 * 1000;
    remaining_ = 25 * 60;
    finished_ = false;
}
void Model::CancelFocus() { deadline_ = 0; remaining_ = 0; finished_ = false; }
bool Model::Tick(std::uint64_t now) {
    if (!deadline_) return false;
    const auto before = remaining_;
    if (now >= deadline_) { deadline_ = 0; remaining_ = 0; finished_ = true; }
    else remaining_ = static_cast<unsigned>((deadline_ - now + 999) / 1000);
    return before != remaining_;
}
}
