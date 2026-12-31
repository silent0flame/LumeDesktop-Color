#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <string_view>
#include "platform/windows/ui_integrity.h"
#include "apps/shell/desktop_application.h"
int RunShell(int argc, wchar_t** argv) {
    (void)argc; (void)argv;
#ifdef LUME_NATIVE_TESTING
    return 0;
#else
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) return 1;
    using namespace lume::platform::windows;
    const bool verifyOnly = argc == 2 && std::wstring_view(argv[1]) == L"--verify-package";
    // Finish read-only validation before touching the instance lock, settings,
    // shell registration, WebView, network or the interactive desktop.
    try {
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(nullptr, path, 32768);
        if (!length || length >= 32768) return 3;
        const auto root = std::filesystem::path(path).parent_path();
        const std::vector<UiIntegrityEntry> components{
#include "verse_component_manifest.h"
        };
        if (!VerifyBundledFiles(root, components)) {
            if (!verifyOnly) MessageBoxW(nullptr, L"组件缺失或版本不匹配，请将完整的 verse 压缩包解压到新目录。",
                                        L"verse", MB_OK | MB_ICONERROR);
            return 3;
        }
        if (verifyOnly) return VerifyBundledFiles(root / L"ui", BuiltUiManifest()) ? 0 : 4;
    } catch (...) { return 3; }
    SetCurrentProcessExplicitAppUserModelID(L"silent0flame.verse");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    return RunDesktopApplication(GetModuleHandleW(nullptr));
#endif
}
#ifndef LUME_NATIVE_TESTING
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    const int result = RunShell(argc, argv);
    LocalFree(argv);
    return result;
}
#endif
