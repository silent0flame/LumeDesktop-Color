#pragma once
#include <windows.h>
#include <filesystem>
#include <stdexcept>
#include <string>

// An application hive exists entirely inside this process's private test
// directory. Never create a temporary key under the interactive user's HKCU.
namespace verse::testing {
class IsolatedRegistry final {
    std::filesystem::path directory_;
    HKEY root_ = nullptr;
public:
    IsolatedRegistry() {
        directory_ = std::filesystem::temp_directory_path() /
            (L"verse-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        if (!std::filesystem::create_directory(directory_)) throw std::runtime_error("reserve test hive directory");
        if (RegLoadAppKeyW((directory_ / L"profile.hiv").c_str(), &root_, KEY_ALL_ACCESS, REG_PROCESS_APPKEY, 0)
            != ERROR_SUCCESS) throw std::runtime_error("create private test hive");
        if (RegOverridePredefKey(HKEY_CURRENT_USER, root_) != ERROR_SUCCESS) {
            RegCloseKey(root_);
            throw std::runtime_error("redirect test HKCU");
        }
    }
    IsolatedRegistry(const IsolatedRegistry&) = delete;
    IsolatedRegistry& operator=(const IsolatedRegistry&) = delete;
    HKEY Root() const { return root_; }
    ~IsolatedRegistry() {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        RegCloseKey(root_);
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
};
}
