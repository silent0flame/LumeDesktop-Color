#include "platform/windows/dock/dock_explorer.h"
#include "platform/windows/dock/dock_sources.h"
#include <algorithm>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <wrl/client.h>
#include <cstdlib>
#include <iostream>

namespace {
using Microsoft::WRL::ComPtr;
void Require(bool ok, int line) {
    if (!ok) { std::cerr << "Dock identity failed at " << line << '\n'; std::exit(1); }
}
#define Check(expr) Require((expr), __LINE__)

namespace explorer = lume::platform::windows::dock_sources::explorer;
HANDLE entered, resume;
std::atomic<int> calls{0};
std::atomic<DWORD> workerId{0};
explorer::Locations BlockedQuery(const explorer::Request& request) {
    APTTYPE apartment{};
    APTTYPEQUALIFIER qualifier{};
    Check(SUCCEEDED(CoGetApartmentType(&apartment, &qualifier)));
    Check(apartment == APTTYPE_STA || apartment == APTTYPE_MAINSTA);
    workerId = GetCurrentThreadId();
    ++calls;
    const auto& first = *request.frames.begin();
    if (first.second.caption == L"old" || first.second.caption == L"closing") {
        SetEvent(entered);
        Check(WaitForSingleObject(resume, 5000) == WAIT_OBJECT_0);
        Check(request.Expired());
    }
    return {{first.first, {first.second, nullptr, {}, {}}}};
}

void LookupScenario(HWND window) {
    entered = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    resume = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Check(entered && resume);
    constexpr UINT ready = WM_APP + 53;
    explorer::Lookup lookup(BlockedQuery);
    const auto request = [&](const wchar_t* caption, bool invalidated = false) {
        SetWindowTextW(window, caption);
        return lookup.Submit({{window, explorer::Frame::Read(window)}}, window, ready, invalidated);
    };
    MSG msg{};
    const auto awaitReady = [&] {
        const auto until = GetTickCount64() + 3000;
        while (!PeekMessageW(&msg, window, ready, ready, PM_REMOVE)) {
            Check(GetTickCount64() < until);
            Sleep(1);
        }
    };
    Check(request(L"old"));
    Check(WaitForSingleObject(entered, 3000) == WAIT_OBJECT_0);
    Check(workerId != GetCurrentThreadId());
    const auto worker = OpenThread(SYNCHRONIZE, FALSE, workerId);
    Check(worker != nullptr);
    const auto original = explorer::Frame::Read(window);
    Check(original.Current(window));
    auto reused = original;
    ++reused.process;
    Check(!reused.Current(window));
    reused = original;
    ++reused.thread;
    Check(!reused.Current(window));
    for (int i = 0; i < 50; ++i) Check(!request(L"old"));
    Check(request(L"replaced"));
    Check(!original.Current(window));
    Check(request(L"latest"));
    for (int i = 0; i < 50; ++i) Check(!request(L"latest"));
    SetEvent(resume);
    awaitReady();
    Check(!request(L"latest")); // A scan raced the queued notification.
    auto result = lookup.Take();
    Check(result && result->locations.size() == 1 && calls == 2);
    Check(result->locations.at(window).frame.Current(window));
    Check(!result->locations.at(window).Current(window)); // No verified visible tab.
    Check(!lookup.Take());
    Check(!request(L"latest"));
    Check(request(L"latest", true)); // A different tab can have the same caption.
    awaitReady();
    Check(calls == 3);
    Check(request(L"changed")); // A ready but superseded result cannot escape.
    awaitReady();
    result = lookup.Take();
    Check(result && result->locations.at(window).frame.Current(window) && calls == 4);
    Check(request(L"late"));
    awaitReady();
    Sleep(static_cast<DWORD>(explorer::Request::MaxAge) + 50);
    Check(!lookup.Take()); // A delayed UI must not restart the freshness clock.
    Check(request(L"late"));
    awaitReady();
    Check(lookup.Take().has_value() && calls == 6);
    Check(request(L"closing"));
    Check(WaitForSingleObject(entered, 3000) == WAIT_OBJECT_0);
    Check(request(L"queued"));
    // Releasing only after Stop returns catches a join on the UI thread.
    lookup.Stop();
    SetEvent(resume);
    Check(WaitForSingleObject(worker, 3000) == WAIT_OBJECT_0);
    Check(calls == 7 && !lookup.Take() && !PeekMessageW(&msg, window, ready, ready, PM_REMOVE));
    CloseHandle(worker);
    Check(request(L"restart"));
    awaitReady();
    const auto restarted = OpenThread(SYNCHRONIZE, FALSE, workerId);
    Check(restarted && calls == 8);
    Check(!lookup.Submit({}, window, ready) && !lookup.Take());
    Check(WaitForSingleObject(restarted, 3000) == WAIT_OBJECT_0);
    CloseHandle(restarted);
    CloseHandle(entered);
    CloseHandle(resume);
    std::cout << "PASS Dock Explorer STA, coalescing, stale results, cancellation and restart\n";
}

void Set(IPropertyStore* store, REFPROPERTYKEY key, const wchar_t* text) {
    PROPVARIANT value{};
    if (text) {
        value.vt = VT_LPWSTR;
        value.pwszVal = const_cast<wchar_t*>(text);
    }
    Check(SUCCEEDED(store->SetValue(key, value)));
}

constexpr auto Fixture = L"silent0flame.verse.DockIdentityFixture";
constexpr UINT ChangeProfile = WM_APP + 62;

LRESULT CALLBACK FixtureProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == ChangeProfile || msg == WM_DESTROY) {
        ComPtr<IPropertyStore> store;
        Check(SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&store))));
        Set(store.Get(), PKEY_AppUserModel_ID, msg == WM_DESTROY ? nullptr : w ? L"Fixture.New" : L"Fixture.Old");
        if (msg == WM_DESTROY) PostQuitMessage(0);
        return 1;
    }
    if (msg == WM_TIMER) { DestroyWindow(window); return 0; }
    return DefWindowProcW(window, msg, w, l);
}

void FixtureWindow() {
    wchar_t desktop[128]{};
    DWORD bytes = 0;
    Check(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desktop, sizeof(desktop), &bytes));
    Check(std::wstring(desktop).find(L"silent0flame.verse.DockIdentity-") == 0);
    WNDCLASSW wc{};
    wc.lpfnWndProc = FixtureProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = Fixture;
    Check(RegisterClassW(&wc) != 0);
    auto window = CreateWindowExW(WS_EX_APPWINDOW, Fixture, Fixture, WS_OVERLAPPEDWINDOW,
        0, 0, 320, 200, nullptr, nullptr, wc.hInstance, nullptr);
    Check(window && SetTimer(window, 1, 6000, nullptr));
    SendMessageW(window, ChangeProfile, 0, 0);
    const auto tab = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 16, 16,
                                     window, nullptr, wc.hInstance, nullptr);
    Check(tab != nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const explorer::Location selected{explorer::Frame::Read(window), tab, {}, {}};
    Check(selected.Current(window));
    ShowWindow(tab, SW_HIDE);
    Check(!selected.Current(window) && selected.frame.Current(window));
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
}

void InventoryScenario() {
    using namespace lume::platform::windows::dock_sources;
    auto name = L"silent0flame.verse.DockIdentity-" + std::to_wstring(GetCurrentProcessId());
    auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    Check(desktop != nullptr);
    wchar_t executable[32768]{};
    Check(GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable)) != 0);
    auto command = std::wstring(L"\"") + executable + L"\" --fixture";
    STARTUPINFOW startup{sizeof(STARTUPINFOW)};
    startup.lpDesktop = name.data();
    PROCESS_INFORMATION child{};
    Check(CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                         nullptr, nullptr, &startup, &child));
    std::thread ui([&] {
        Check(SetThreadDesktop(desktop) && SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
        const auto until = GetTickCount64() + 3000;
        HWND window = nullptr;
        while (!IsWindowVisible(window = FindWindowW(Fixture, Fixture))) {
            Check(GetTickCount64() < until);
            Sleep(5);
        }
        DWORD pid = 0;
        Check(GetWindowThreadProcessId(window, &pid) && pid == child.dwProcessId);
        WindowInventory inventory;
        inventory.Scan(nullptr, 0);
        const auto apps = inventory.RunningApps();
        const auto handle = reinterpret_cast<std::uint64_t>(window);
        const auto found = std::find_if(apps.begin(), apps.end(),
            [&](const auto& app) { return app.frontWindow == handle; });
        Check(found != apps.end());
        const auto& app = *found;
        Check(inventory.ProgramWindowsFor(app.executable).size() == 1);
        Check(SendMessageW(window, ChangeProfile, 1, 0) == 1);
        // Same HWND, PID, thread, title and executable. Only the app ID changed.
        Check(inventory.ProgramWindowsFor(app.executable).empty());
        Check(!inventory.ActivateWindow(handle, app.executable, false));
        Check(!inventory.CloseProgram(app.executable));
        Check(IsWindowVisible(window) && !IsIconic(window));
        inventory.Clear();
        Check(inventory.RunningApps().empty());
        inventory.Scan(nullptr, 0);
        Check(inventory.CloseProgram(app.executable));
        CoUninitialize();
    });
    ui.join();
    Check(WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0);
    DWORD result = 1;
    Check(GetExitCodeProcess(child.hProcess, &result) && result == 0);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    Check(CloseDesktop(desktop));
    std::cout << "PASS Dock inventory rejects stale preview, activation and close on a reused frame\n";
}

} // namespace

int main(int argc, char**) {
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    if (argc == 2) FixtureWindow();
    else {
        HWND window = CreateWindowExW(0, L"STATIC", L"lookup", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                      nullptr, GetModuleHandleW(nullptr), nullptr);
        Check(window != nullptr);
        LookupScenario(window);
        DestroyWindow(window);
        InventoryScenario();
    }
    CoUninitialize();
}
