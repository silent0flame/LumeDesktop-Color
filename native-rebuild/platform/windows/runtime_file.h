#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace lume::platform::windows::runtime_file {
inline bool NoReparse(const std::filesystem::path& path) {
    if (!path.is_absolute()) return false;
    auto current = path.root_path();
    for (const auto& component : path.relative_path()) {
        if (component == L".." || component == L".") return false;
        current /= component;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
inline bool HashMatches(const std::filesystem::path& path, const char* expected, std::streamoff maximum = 32 * 1024 * 1024) {
    if (!NoReparse(path)) return false;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length < 0 || length > maximum) return false;
    input.seekg(0);
    BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    DWORD size = 0, copied = 0;
    bool ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size),
                               sizeof(size), &copied, 0) >= 0;
    std::vector<unsigned char> object(ok ? size : 0);
    if (ok) ok = BCryptCreateHash(algorithm, &hash, object.data(), size, nullptr, 0, 0) >= 0;
    std::array<char, 65536> bytes{};
    while (ok && input) {
        input.read(bytes.data(), bytes.size());
        if (input.gcount() > 0)
            ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(bytes.data()),
                                static_cast<ULONG>(input.gcount()), 0) >= 0;
    }
    if (!input.eof()) ok = false;
    std::array<unsigned char, 32> digest{};
    if (ok) ok = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return false;
    std::string actual; actual.reserve(64);
    for (const auto value : digest) {
        actual.push_back("0123456789ABCDEF"[value >> 4]);
        actual.push_back("0123456789ABCDEF"[value & 15]);
    }
    return actual == expected;
}
}  // namespace lume::platform::windows::runtime_file
