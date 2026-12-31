#include "platform/windows/application_settings/application_settings_ports.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <vector>

namespace lume::platform::windows {
namespace {
using namespace application_settings;
// The independent archive has no installer channel.
class UpdateTransport final : public IUpdateTransport {
    bool verification_;
public:
    explicit UpdateTransport(bool verification) : verification_(verification) {}
    ManifestResponse Fetch(const Cancellation& cancellation) override {
        if (cancellation.cancelled) return {{}, "update-cancelled"};
        return {{}, verification_ ? "update-verification" : "update-disabled"};
    }
};
class Sha256 {
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<unsigned char> storage_;
public:
    Sha256() {
        DWORD length = 0, count = 0;
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&length), sizeof(length), &count, 0) < 0) return;
        storage_.resize(length);
        if (BCryptCreateHash(algorithm_, &hash_, storage_.data(), length, nullptr, 0, 0) < 0) hash_ = nullptr;
    }
    ~Sha256() { if (hash_) BCryptDestroyHash(hash_); if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0); }
    bool Add(const void* data, DWORD size) {
        return hash_ && BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<void*>(data)), size, 0) >= 0;
    }
    std::string Finish() {
        std::array<unsigned char, 32> hash{};
        if (!hash_ || BCryptFinishHash(hash_, hash.data(), static_cast<ULONG>(hash.size()), 0) < 0) return {};
        const char hex[] = "0123456789abcdef";
        std::string text;
        for (const auto value : hash) { text += hex[value >> 4]; text += hex[value & 15]; }
        return text;
    }
};
struct NativeFile {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~NativeFile() { Close(); }
    void Close() { if (value != INVALID_HANDLE_VALUE) { CloseHandle(value); value = INVALID_HANDLE_VALUE; } }
};
bool CheckFile(HANDLE file, const ManifestResult& release) {
    LARGE_INTEGER length{}, start{};
    if (!GetFileSizeEx(file, &length) || static_cast<std::uint64_t>(length.QuadPart) != release.installer.size ||
        !SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) return false;
    Sha256 hash;
    std::array<char, 65536> buffer{};
    DWORD count = 0;
    for (;;) {
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) return false;
        if (!count) break;
        if (!hash.Add(buffer.data(), count)) return false;
    }
    auto expected = release.installer.sha256;
    std::transform(expected.begin(), expected.end(), expected.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'A' && c <= 'F' ? c + ('a' - 'A') : c);
    });
    const auto actual = hash.Finish();
    return actual.size() == 64 && actual == expected;
}
class UpdateInstaller final : public IUpdateInstaller {
    bool verification_;
public:
    explicit UpdateInstaller(bool verification) : verification_(verification) {}
    PreparedUpdate Download(const ManifestResult&, const Cancellation&,
                            const std::function<void(int)>&) override {
        return {{}, verification_ ? "update-verification" : "update-disabled"};
    }
    std::string Launch(const PreparedUpdate&, const ManifestResult&, const std::wstring&) override {
        return verification_ ? "update-verification" : "update-disabled";
    }
};
}
std::shared_ptr<application_settings::IUpdateTransport> CreateApplicationUpdateTransport(bool verification) {
    return std::make_shared<UpdateTransport>(verification);
}
std::shared_ptr<application_settings::IUpdateInstaller> CreateApplicationUpdateInstaller(bool verification) {
    return std::make_shared<UpdateInstaller>(verification);
}
bool VerifyApplicationUpdateFile(const std::wstring& path, const application_settings::ManifestResult& release) {
    NativeFile file;
    file.value = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return file.value != INVALID_HANDLE_VALUE && CheckFile(file.value, release);
}
}
