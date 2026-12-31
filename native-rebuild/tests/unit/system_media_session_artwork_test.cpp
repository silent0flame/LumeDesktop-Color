// Standalone worker-cache test. Include the private implementation so the
// fixture never has to start a Windows media manager or contact a player.
#include "platform/windows/dynamic_island/system_media_session.cpp"

#include <cstdlib>
#include <iostream>

namespace {
void Check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void TestTrackChange(std::size_t bytes) {
    using namespace lume::platform::windows;
    ThumbnailRetry retry;
    std::string artwork;
    const auto emptyCapacity = artwork.capacity();
    SelectThumbnail(retry, artwork, L"first");
    artwork = std::string(bytes, 'a');
    const auto* original = artwork.data();
    for (int i = 0; i < 10; ++i) {
        SelectThumbnail(retry, artwork, L"first");
        Check(artwork.size() == bytes && artwork.data() == original, "same track must reuse its cover");
    }
    // A control poll can change tracks without attempting a thumbnail read.
    SelectThumbnail(retry, artwork, L"second");
    Check(artwork.empty() && artwork.capacity() == emptyCapacity, "track change retained stale storage");
    Check(retry.Due(L"second", 100), "new track must be eligible immediately");
    retry.Miss(L"second", 100);
    SelectThumbnail(retry, artwork, L"second");
    Check(!retry.Due(L"second", 349) && retry.Due(L"second", 350), "late cover lost its backoff");
    artwork = std::string(bytes, 'b');
    const auto published = artwork;
    SelectThumbnail(retry, artwork);
    Check(artwork.empty() && artwork.capacity() == emptyCapacity, "stopped worker retained storage");
    Check(retry.key.empty() && retry.after == 0 && retry.delay == 250, "stopped worker retained retry state");
    Check(published.size() == bytes && (!bytes || published.front() == 'b'), "published cover changed");
    SelectThumbnail(retry, artwork);
    SelectThumbnail(retry, artwork, L"second");
    Check(retry.Due(L"second", 101), "resumed track must retry immediately");
}
}  // namespace

int main() {
    for (const auto bytes : {0u, 87479u, 2643383u}) TestTrackChange(bytes);
    std::cout << "PASS media worker cover reuse, deferred reads, invalidation and restart\n";
}
