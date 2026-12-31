#include "platform/windows/mpv_process_controller.h"
#include "vendor/nlohmann/json.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
using Json = nlohmann::json;
using Controller = lume::platform::windows::MpvProcessController;
using lume::wallpaper::MpvCommand;
int failures = 0;
void Expect(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

struct TemporaryMedia {
    std::filesystem::path root = std::filesystem::temp_directory_path() /
        (L"lume-mpv-controller-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
         std::to_wstring(GetTickCount64()));
    std::filesystem::path executable = root / L"not-a-player.exe";
    // Exercise UTF-8 IPC paths and their sidecar files even under an ASCII TEMP.
    std::filesystem::path media = root / L"壁纸.mp4";

    TemporaryMedia() {
        std::filesystem::create_directories(root);
        std::ofstream(executable) << "An existing file is not a working mpv player.";
        std::ofstream(media) << "Test media.";
    }
    ~TemporaryMedia() {
        std::error_code error;
        // This directory contains only this test's flat, generated fixtures.
        for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
            if (entry.is_regular_file(error)) std::filesystem::remove(entry.path(), error);
        }
        std::filesystem::remove(root, error);
    }
};

std::uint64_t Display() {
    const auto displays = lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(), "the controlled Win32 tests require one enumerated display");
    return displays.empty() ? 0 : displays.front().id;
}

struct VerificationWindow {
    HWND handle = CreateWindowExW(0, L"STATIC", L"Lume mpv controller verification",
                                  WS_POPUP, -30000, -30000, 320, 180, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    VerificationWindow() { Expect(handle != nullptr, "verification window created"); }
    ~VerificationWindow() { if (handle) DestroyWindow(handle); }
};

std::wstring ThisExecutable() {
    std::array<wchar_t, 32768> path{};
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    return std::wstring(path.data(), count);
}

std::vector<DWORD> ChildProcesses(HWND parent) {
    std::vector<DWORD> processes;
    EnumChildWindows(parent, [](HWND child, LPARAM context) -> BOOL {
        DWORD processId = 0;
        GetWindowThreadProcessId(child, &processId);
        auto& result = *reinterpret_cast<std::vector<DWORD>*>(context);
        if (processId != GetCurrentProcessId() &&
            std::find(result.begin(), result.end(), processId) == result.end()) result.push_back(processId);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&processes));
    return processes;
}

bool PipeWrite(HANDLE pipe, const Json& message) {
    const auto text = message.dump() + "\n";
    DWORD written = 0;
    return WriteFile(pipe, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
        written == text.size();
}

int RunControlledPlayer(const std::vector<std::string>& arguments) {
    std::string pipeName;
    HWND parent = nullptr;
    for (const auto& argument : arguments) {
        if (argument.find("--input-ipc-server=") == 0) pipeName = argument.substr(19);
        if (argument.find("--wid=") == 0)
            parent = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(std::stoull(argument.substr(6))));
    }
    if (pipeName.empty() || !IsWindow(parent)) return 2;
    bool hostVisibleBeforeFrame=IsWindowVisible(parent)!=FALSE;
    bool firstFrameReported=false;
    bool hostVisibleAtPlaybackProgress=false;
    if (const auto* output = _wgetenv(L"LUME_TEST_MPV_ARGUMENTS"); output && *output)
        std::ofstream(std::filesystem::path(output)) << Json(arguments).dump();
    const auto child = CreateWindowExW(0, L"STATIC", L"Controlled mpv",
                                      WS_CHILD | WS_VISIBLE, 0, 0, 320, 180,
                                      parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!child) return 3;
    const auto pipe = CreateNamedPipeA(pipeName.c_str(), PIPE_ACCESS_DUPLEX,
                                      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                      1, 65536, 65536, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return 4;
    if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        CloseHandle(pipe);
        return 5;
    }
    std::string input;
    std::string media;
    std::string pendingMedia;
    bool pause = false;
    bool mismatch = false;
    bool timelineFrozen = false;
    double timelineSeconds = 0;
    auto timelineTick = GetTickCount64();
    Json filters = Json::array({{{"name", "hflip"}, {"label", "fixture-other"}}});
    // Match the packaged MPV defaults so missing launch options remain visible.
    Json properties = {{"scale", "lanczos"}, {"cscale", ""},
        {"dscale", "hermite"}, {"tscale", "oversample"}, {"volume", 0},
        {"panscan", 1.0}, {"mute", true}, {"aid", "no"}};
    for (const auto& argument : arguments) {
        if (argument == "--vf-add=@lume-balanced:fps=30")
            filters.push_back({{"name", "fps"}, {"label", "lume-balanced"}, {"params", {{"fps", "30"}}}});
        for (const auto* property : {"scale", "cscale", "dscale", "tscale"}) {
            const auto prefix = std::string("--") + property + "=";
            if (argument.find(prefix) == 0) properties[property] = argument.substr(prefix.size());
        }
    }
    for (;;) {
        std::array<char, 4096> buffer{};
        DWORD read = 0;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) || !read) break;
        input.append(buffer.data(), read);
        while (input.find('\n') != std::string::npos) {
            const auto newline = input.find('\n');
            const auto line = input.substr(0, newline);
            input.erase(0, newline + 1);
            const auto request = Json::parse(line, nullptr, false);
            if (!request.is_object()) continue;
            const auto command = request.at("command");
            auto id = request.at("request_id").get<std::uint64_t>();
            if (mismatch) ++id;
            Json response{{"request_id", id}, {"error", "success"}};
            const auto name = command.at(0).get<std::string>();
            if(!firstFrameReported)hostVisibleBeforeFrame|=IsWindowVisible(parent)!=FALSE;
            const auto now = GetTickCount64();
            if (!pause && !timelineFrozen) timelineSeconds += static_cast<double>(now - timelineTick) / 1000;
            timelineTick = now;
            if (!media.empty() && media.find("http://") != 0) {
                const auto control = std::filesystem::u8path(media + ".control.json");
                if (std::filesystem::is_regular_file(control)) {
                    std::ifstream source(control);
                    const auto injected = Json::parse(source, nullptr, false);
                    source.close();std::filesystem::remove(control);
                    if (injected.is_object()) {
                        if (injected.contains("pause") && injected["pause"].is_boolean()) pause = injected["pause"].get<bool>();
                        if (injected.contains("frozen") && injected["frozen"].is_boolean()) timelineFrozen = injected["frozen"].get<bool>();
                    }
                }
            }
            bool quit = false;
            bool reject = false;
            bool finishLoad = false;
            if (!media.empty() && media.find("http://") != 0 &&
                (name == "vf" || name == "set" || name == "set_property" || name == "loadfile")) {
                const auto root = std::filesystem::u8path(media).parent_path();
                const auto failure = std::filesystem::u8path(media + ".reject-command.json");
                if (std::filesystem::is_regular_file(failure)) {
                    std::ifstream source(failure);
                    auto expected = Json::parse(source, nullptr, false);
                    const bool series = expected.is_array() && !expected.empty() && expected[0].is_array();
                    reject = (series ? expected[0] : expected) == command;
                    source.close();
                    if (reject) {
                        if (series && expected.size() > 1) {
                            expected.erase(expected.begin());
                            std::ofstream(failure) << expected.dump();
                        } else std::filesystem::remove(failure);
                    }
                }
                const bool pauseWrite = name == "set_property" && command.at(1) == "pause";
                const auto delay = pauseWrite ? std::filesystem::u8path(media + ".delay-pause") : root / "delay-balanced";
                if ((pauseWrite || name == "vf" || name == "set") && std::filesystem::is_regular_file(delay)) {
                    std::ifstream source(delay);
                    unsigned millis = 0; source >> millis; source.close();
                    std::filesystem::remove(delay);
                    if (!pauseWrite) std::ofstream(root / "balanced-entered") << "entered";
                    Sleep((std::min)(millis, 3000u));
                }
            }
            if (reject) {
                response["error"] = "controlled command failure";
            } else if (name == "loadfile") {
                const bool firstLoad = media.empty();
                const auto previousMedia = media;
                media = command.at(1).get<std::string>();
                const auto file = std::filesystem::u8path(media);
                if (firstLoad && std::filesystem::is_regular_file(file.parent_path() / "sampling.json")) {
                    std::ifstream source(file.parent_path() / "sampling.json");
                    properties.update(Json::parse(source));
                }
                if (file.filename() == "slow-load.mp4") Sleep(1000);
                if (file.filename() == "reject.mp4") {
                    response["error"] = "loading failed";
                } else if (file.filename() == "mismatch.mp4") {
                    mismatch = true;
                    ++id;
                    response["request_id"] = id;
                } else {
                    if (media.find("http://") != 0)
                        std::ofstream(file.parent_path() / "arguments.json") << Json(arguments).dump();
                    PipeWrite(pipe, {{"event", "start-file"}});
                    const auto deferred = std::filesystem::path(file.wstring() + L".defer-load");
                    if (!previousMedia.empty() && std::filesystem::is_regular_file(deferred)) {
                        std::filesystem::remove(deferred);
                        pendingMedia = media;
                        media = previousMedia;
                    } else PipeWrite(pipe, {{"event", "file-loaded"}});
                }
            } else if (name == "get_property") {
                const auto property = command.at(1).get<std::string>();
                if (property == "path") {
                    response["data"] = media;
                    finishLoad = !pendingMedia.empty();
                }
                else if (property == "pause") {
                    const auto failure = std::filesystem::u8path(media + ".reject-pause-read");
                    if (std::filesystem::is_regular_file(failure)) {
                        std::filesystem::remove(failure);
                        response["error"] = "controlled pause read failure";
                    } else response["data"] = pause;
                }
                else if (property == "time-pos") {
                    response["data"] = timelineSeconds;
                    if (timelineSeconds >= 0.12)
                        hostVisibleAtPlaybackProgress |= IsWindowVisible(parent) != FALSE;
                }
                else if (property == "vf") response["data"] = filters;
                else if (properties.contains(property)) response["data"] = properties[property];
                else if (property == "video-frame-info") {
                    response["data"] = Json{{"picture-type", "I"}};
                    firstFrameReported=true;
                }
                else response["error"] = "property not found";
            } else if (name == "set_property") {
                if (command.at(1) == "pause") {
                    if (std::filesystem::u8path(media).filename() == "slow-command.mp4" &&
                        command.at(2).get<bool>()) Sleep(1000);
                    pause = command.at(2).get<bool>();
                } else if (properties.contains(command.at(1).get<std::string>()))
                    properties[command.at(1).get<std::string>()] = command.at(2);
                else response["error"] = "property not found";
            } else if (name == "set" && properties.contains(command.at(1).get<std::string>())) {
                properties[command.at(1).get<std::string>()] = command.at(2);
            } else if (name == "vf") {
                const auto operation = command.at(1).get<std::string>();
                const auto value = command.at(2).get<std::string>();
                if (operation == "remove" && value == "@lume-balanced") {
                    const auto found = std::find_if(filters.begin(), filters.end(), [](const auto& filter) {
                        return filter.value("label", "") == "lume-balanced";
                    });
                    if (found == filters.end()) response["error"] = "filter not found";
                    else filters.erase(found);
                } else if (operation == "add" && value == "@lume-balanced:fps=30") {
                    filters.push_back({{"name", "fps"}, {"label", "lume-balanced"}, {"params", {{"fps", "30"}}}});
                } else response["error"] = "unsupported filter command";
            } else if (name == "quit") {
                quit = true;
            } else response["error"] = "unsupported command";
            if (!media.empty() && media.find("http://") != 0) {
                const auto file = std::filesystem::u8path(media);
                std::ofstream(file.parent_path() / "commands.jsonl", std::ios::app) << command.dump() << '\n';
                const auto statePath = file.wstring() + L".state.json";
                {
                    std::ofstream output(std::filesystem::path(statePath + L".tmp"));
                    output << Json{{"media", media}, {"running", !quit}, {"vf", filters},
                                   {"properties", properties}, {"pause", pause},
                                   {"time-pos", timelineSeconds},
                                   {"hostVisibleBeforeFrame",hostVisibleBeforeFrame},
                                   {"hostVisibleAtPlaybackProgress",hostVisibleAtPlaybackProgress}}.dump();
                }
                MoveFileExW((statePath + L".tmp").c_str(), statePath.c_str(), MOVEFILE_REPLACE_EXISTING);
                std::ofstream runtime(file.parent_path() / "runtime-state.json.tmp");
                runtime << Json{{"media", media}, {"running", !quit}, {"vf", filters},
                                {"properties", properties}, {"pause", pause}}.dump();
                runtime.close();
                MoveFileExW((file.parent_path() / "runtime-state.json.tmp").c_str(),
                            (file.parent_path() / "runtime-state.json").c_str(),
                            MOVEFILE_REPLACE_EXISTING);
            }
            if (!PipeWrite(pipe, response) || quit) {
                FlushFileBuffers(pipe);
                CloseHandle(pipe);
                DestroyWindow(child);
                return 0;
            }
            if (finishLoad) {
                media = pendingMedia;
                pendingMedia.clear();
                PipeWrite(pipe, {{"event", "file-loaded"}});
            }
        }
    }
    CloseHandle(pipe);
    DestroyWindow(child);
    return 0;
}

Json PlayerState(const std::filesystem::path& media) {
    std::ifstream source(std::filesystem::path(media.wstring() + L".state.json"));
    return Json::parse(source, nullptr, false);
}

// A per-media snapshot can outlive a switch. Check the last actual load when
// testing rollback and recovery, and close the file before the next IPC.
Json RuntimeState(const TemporaryMedia& files) {
    std::ifstream source(files.root / "runtime-state.json");
    return Json::parse(source, nullptr, false);
}

bool HasOnlyFixtureFilter(const Json& state) {
    return state.is_object() && state.contains("vf") &&
        state["vf"] == Json::array({{{"name", "hflip"}, {"label", "fixture-other"}}});
}

bool HasOriginalSampling(const Json& state) {
    if (!state.is_object() || !state.contains("properties") || !state["properties"].is_object()) return false;
    const auto& properties = state["properties"];
    return properties.value("scale", "") == "bilinear" &&
        properties.value("cscale", "") == "bilinear" &&
        properties.value("dscale", "") == "mitchell" &&
        properties.value("tscale", "") == "oversample";
}

bool HasOriginalLaunchOptions(const Json& arguments) {
    if (!arguments.is_array()) return false;
    for (const std::string option : {"--scale=bilinear", "--cscale=bilinear",
                                    "--dscale=mitchell", "--tscale=oversample"}) {
        const auto prefix = option.substr(0, option.find('=') + 1);
        if (std::count(arguments.begin(), arguments.end(), Json(option)) != 1 ||
            std::count_if(arguments.begin(), arguments.end(), [&](const Json& argument) {
                return argument.get<std::string>().find(prefix) == 0;
            }) != 1) return false;
    }
    return std::none_of(arguments.begin(), arguments.end(), [](const auto& argument) {
        const auto value = argument.template get<std::string>();
        return value.find("fps=") != std::string::npos || value.find("lume-balanced") != std::string::npos;
    });
}

bool HasOriginalLaunchOptions(const TemporaryMedia& files) {
    std::ifstream source(files.root / "arguments.json");
    return HasOriginalLaunchOptions(Json::parse(source, nullptr, false));
}

bool HasOriginalPolicy(const Json& state) {
    return HasOnlyFixtureFilter(state) && HasOriginalSampling(state);
}

bool PlayingMedia(const Json& state, const std::filesystem::path& media) {
    return HasOriginalPolicy(state) && state.value("running", false) &&
        state.value("media", "") == media.u8string();
}

bool PlayingMedia(const TemporaryMedia& files, const std::filesystem::path& media) {
    return PlayingMedia(RuntimeState(files), media);
}

bool HasNoSamplingCommands(const TemporaryMedia& files) {
    std::ifstream log(files.root / "commands.jsonl");
    if (!log || log.peek() == std::ifstream::traits_type::eof()) return false;
    std::string line;
    while (std::getline(log, line)) {
        const auto command = Json::parse(line, nullptr, false);
        if (!command.is_array() || command.empty() || command[0] == "vf") return false;
        if (command.size() > 1 && (command[0] == "set" || command[0] == "set_property" ||
                                   command[0] == "get_property")) {
            for (const auto* property : {"vf", "scale", "cscale", "dscale", "tscale"}) {
                if (command[1] == property) return false;
            }
        }
    }
    return log.eof();
}

void TestUnbalancedStartup() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    Expect(controller.SetBalancedMode(false), "initial disabled mode is accepted without a player");
    Expect(controller.Start(display, files.media.u8string()), "initial unbalanced player starts");
    const auto state = PlayerState(files.media);
    Expect(HasOriginalSampling(state), "initial unbalanced player applies original sampling instead of MPV defaults");
    Expect(HasOnlyFixtureFilter(state), "initial unbalanced player has no balanced filter");
    Expect(HasOriginalLaunchOptions(files), "initial unbalanced launch explicitly sets all four samplers without a frame cap");
}

void TestUnbalancedRecoveryAndRestart() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    Expect(controller.SetBalancedMode(true) && controller.Start(display, files.media.u8string()) &&
        HasOriginalLaunchOptions(files) && PlayingMedia(files, files.media),
        "legacy enable keeps the same launch options before disabled-mode recovery");
    Expect(controller.SetBalancedMode(false), "disable mode before recovery");
    const auto disabled = PlayerState(files.media);
    Expect(HasOriginalSampling(disabled) && HasOnlyFixtureFilter(disabled), "disabled player confirms original sampling");
    Expect(controller.Recover(display), "recover the disabled player");
    const auto recovered = PlayerState(files.media);
    Expect(HasOriginalSampling(recovered), "disabled recovery retains all four confirmed samplers");
    Expect(HasOnlyFixtureFilter(recovered), "disabled recovery does not restore a frame cap");
    Expect(HasOriginalLaunchOptions(files), "disabled recovery explicitly sets sampling before the first frame");
    controller.Stop(display);
    Expect(controller.Start(display, files.media.u8string()), "start a new player after disabling and stopping");
    const auto restarted = PlayerState(files.media);
    Expect(HasOriginalSampling(restarted) && HasOnlyFixtureFilter(restarted),
        "later unbalanced starts retain confirmed sampling without a frame cap");
    Expect(HasOriginalLaunchOptions(files), "later unbalanced starts explicitly set all four samplers");
}

void TestBalancedMode() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto display = Display();
    Controller controller(ThisExecutable(), window.handle);
    Expect(controller.Start(display, files.media.u8string()), "balanced fixture starts");
    if (!controller.IsRunning(display)) return;
    Expect(controller.SetVolume(display, 27) && controller.SetFit(display, false) &&
        controller.Command(display, MpvCommand::Pause), "seed independent playback options");
    const auto log = files.root / "commands.jsonl";
    const auto processes = ChildProcesses(window.handle);
    const auto unchanged = [&](bool enabled) {
        const auto length = std::filesystem::file_size(log);
        Expect(controller.SetBalancedMode(enabled) && controller.LastError().empty(),
            "legacy mode is accepted on the actor thread");
        Expect(std::filesystem::file_size(log) == length, "mode changes and repeats send no IPC");
        const auto state = PlayerState(files.media);
        Expect(HasOriginalPolicy(state), "mode retains all four samplers and only the unrelated filter");
        Expect(ChildProcesses(window.handle) == processes && state.is_object() && state["pause"] == true &&
            state["properties"]["volume"] == 27 && state["properties"]["panscan"] == 0.0,
            "mode leaves the active player, pause, volume and fit intact");
    };
    unchanged(true);
    unchanged(true);
    bool wrongThread = true;
    const auto length = std::filesystem::file_size(log);
    std::thread other([&] { wrongThread = controller.SetBalancedMode(false); });
    other.join();
    Expect(!wrongThread && controller.LastError() == "MPV_WRONG_THREAD" &&
        std::filesystem::file_size(log) == length && HasOriginalPolicy(PlayerState(files.media)),
        "wrong-thread mode update cannot touch MPV");
    unchanged(false);
    unchanged(false);
    controller.Stop(display);
    Expect(controller.SetBalancedMode(true) && controller.Start(display, files.media.u8string()) &&
        HasOriginalLaunchOptions(files) && HasOriginalPolicy(PlayerState(files.media)),
        "mode set while idle starts video with fixed sampling and no frame cap");
    Expect(controller.SetVolume(display, 27) && controller.SetFit(display, false) &&
        controller.Command(display, MpvCommand::Pause), "seed recovery options");
    const auto previous = ChildProcesses(window.handle);
    Expect(controller.Recover(display), "recover with the legacy flag enabled");
    const auto restarted = ChildProcesses(window.handle);
    const auto recovered = PlayerState(files.media);
    Expect(restarted.size() == 1 && restarted != previous && HasOriginalLaunchOptions(files) &&
        HasOriginalPolicy(recovered), "replacement player starts with fixed sampling and no frame cap");
    Expect(recovered.is_object() && recovered["pause"] == true && recovered["properties"]["volume"] == 27 &&
        recovered["properties"]["panscan"] == 0.0, "recovery reapplies pause, volume and fit");
    Expect(HasNoSamplingCommands(files), "no runtime sampler or filter commands on start or recovery");
}

void TestDisplayIsolationAndRollback() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto displays = lume::platform::windows::EnumerateMpvDisplays();
    Controller controller(ThisExecutable(), window.handle);
    const Json sampling = {{"scale", "lanczos"}, {"cscale", "spline36"},
        {"dscale", "catmull_rom"}, {"tscale", "oversample"}};
    std::ofstream(files.root / "sampling.json") << sampling.dump();
    std::vector<std::pair<std::uint64_t, std::filesystem::path>> started;
    for (const auto& display : displays) {
        const auto media = files.root / (std::to_string(display.id) + ".mp4");
        std::ofstream(media) << "Rollback fixture";
        Expect(controller.Start(display.id, media.u8string()), "rollback display starts");
        started.push_back({display.id, media});
    }
    Expect(!started.empty(), "display isolation requires an enumerated display");
    if (started.empty()) return;
    const auto processes = ChildProcesses(window.handle);
    const auto log = files.root / "commands.jsonl";
    const auto& target = started.back();
    for (const bool enabled : {true, false}) {
        const auto before = std::filesystem::file_size(log);
        Expect(controller.SetBalancedMode(enabled) && std::filesystem::file_size(log) == before,
            "legacy mode sends no IPC to any display");
        const auto failure = std::filesystem::path(files.media.wstring() + L".reject-command.json");
        std::ofstream(failure) << Json::array({"set_property", "pause", false}).dump();
        Expect(!controller.Start(target.first, files.media.u8string()) &&
            controller.LastError() == "MPV_COMMAND_REJECTED" && !std::filesystem::exists(failure),
            "last display rejects the post-load pause command");
        const auto runtime = RuntimeState(files);
        Expect(runtime.is_object() && runtime.value("running", false) &&
            runtime.value("media", "") == target.second.u8string() &&
            ChildProcesses(window.handle) == processes, "rollback restores the last display in place");
        for (const auto& item : started) {
            const auto state = PlayerState(item.second);
            Expect(controller.IsRunning(item.first) && HasOnlyFixtureFilter(state) &&
                state["properties"]["scale"] == sampling["scale"] &&
                state["properties"]["cscale"] == sampling["cscale"] &&
                state["properties"]["dscale"] == sampling["dscale"] &&
                state["properties"]["tscale"] == sampling["tscale"],
                "mode and failed switch preserve exact prior samplers on every display");
        }
    }
    std::filesystem::remove(files.root / "sampling.json");
    for (const auto& item : started)
        Expect(controller.Recover(item.first) && PlayingMedia(files, item.second) &&
            HasOriginalLaunchOptions(files), "each display recovers its own media with fixed launch options");
    Expect(controller.Start(target.first, files.media.u8string()) && controller.LastError().empty() &&
        PlayingMedia(files, files.media),
        "last display can retry the switch after rollback");
    controller.Stop(target.first);
    Expect(!controller.IsRunning(target.first) && controller.ActiveDisplays().size() == started.size() - 1,
        "explicit release stops only the selected display");
    for (const auto& item : started) {
        if (item.first != target.first)
            Expect(controller.EnsureAttached(item.first), "other displays remain attached after release");
    }
    Expect(HasNoSamplingCommands(files), "switch, rollback and recovery leave display samplers alone");
    std::cout << "Display isolation and rollback exercised on " << started.size() << " display(s)\n";
}

void TestBalancedCancellation() {
    TemporaryMedia files;
    VerificationWindow window;
    std::atomic<bool> cancelled{false};
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    controller.SetCancellation(&cancelled);
    Expect(controller.Start(display, files.media.u8string()), "balanced cancellation fixture starts");
    const auto log = files.root / "commands.jsonl";
    const auto length = std::filesystem::file_size(log);
    const auto processes = ChildProcesses(window.handle);
    cancelled = true;
    const auto before = GetTickCount64();
    for (const bool enabled : {true, false})
        Expect(!controller.SetBalancedMode(enabled) && controller.LastError() == "MPV_CANCELLED",
            "cancelled actor rejects either legacy mode");
    Expect(GetTickCount64() - before < 3000 && std::filesystem::file_size(log) == length &&
        ChildProcesses(window.handle) == processes && HasOriginalPolicy(PlayerState(files.media)),
        "cancelled mode returns promptly without touching the player");
    cancelled = false;
    Expect(controller.SetBalancedMode(true) && controller.LastError().empty() &&
        controller.Recover(display) && HasOriginalPolicy(PlayerState(files.media)) &&
        HasOriginalLaunchOptions(files), "cancelled mode cannot leak into retry or recovery");
}

void TestFailedPauseConfirmationAndRollback() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto next = files.root / "next.mp4";
    std::ofstream(next) << "video fixture";
    Expect(controller.Start(display, files.media.u8string()) &&
        controller.Command(display, MpvCommand::Pause), "paused video rollback fixture starts");
    const auto rejectNext = std::filesystem::path(next.wstring() + L".reject-pause-read");
    const auto rejectRestore = std::filesystem::path(files.media.wstring() + L".reject-pause-read");
    std::ofstream(rejectNext) << "reject switch confirmation";
    std::ofstream(rejectRestore) << "reject rollback confirmation";
    const auto before = GetTickCount64();
    Expect(!controller.Start(display, next.u8string()) && controller.LastError() == "MPV_COMMAND_REJECTED" &&
        GetTickCount64() - before < 4000, "rejected pause confirmations bound the failed switch and rollback");
    Expect(!std::filesystem::exists(rejectNext) && !std::filesystem::exists(rejectRestore) &&
        PlayerState(next)["pause"] == true, "both confirmation failures occurred after the pause was applied");
    Expect(!controller.IsRunning(display) && controller.ActiveDisplays().empty() &&
        GetWindow(window.handle, GW_CHILD) == nullptr,
        "a player refusing rollback is stopped instead of playing inconsistent media");
    Expect(controller.Recover(display) && PlayingMedia(files, files.media) &&
        PlayerState(files.media)["pause"] == true,
        "failed rollback preserves the last confirmed video and pause for recovery");
}

void TestUnavailableMpv() {
    lume::platform::windows::MpvProcessController controller(L"missing-mpv.exe");
    Expect(!controller.Start(1, "wallpaper.mp4"), "missing mpv rejected");
    Expect(!controller.Command(1, lume::wallpaper::MpvCommand::Pause), "missing command rejected");
}

void TestExistingFileIsNotAPlayer() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(files.executable.wstring(), window.handle);
    const auto display = Display();
    Expect(!controller.Start(display, files.media.u8string()),
           "an existing non-executable file must not report successful playback");
    Expect(controller.LastError() == "MPV_PROCESS_START_FAILED", "invalid executable fails at process creation");
    Expect(!controller.Command(display, MpvCommand::Pause),
           "a failed startup must not leave a commandable player");
    controller.Stop(display);
    controller.Stop(display);
    Expect(!controller.Command(display, MpvCommand::Resume),
           "stopping twice must leave the player stopped");
    Expect(controller.ActiveDisplays().empty(), "failed startup owns no live display");
    Expect(GetWindow(window.handle, GW_CHILD) == nullptr, "failed startup destroys its native container");
    const auto fake = files.root / L"mpv.exe";
    std::ofstream(fake) << "untrusted";
    std::ofstream(files.root / L"lume-mpv-stream.dll") << "fixture";
    std::ofstream(files.root / L"d3dcompiler_43.dll") << "untrusted";
    Controller tampered(fake.wstring(), window.handle);
    Expect(!tampered.Start(display, files.media.u8string()) &&
           tampered.LastError() == "MPV_EXECUTABLE_NOT_FOUND" && !GetWindow(window.handle, GW_CHILD),
           "unverified runtime fails before creating any player window or process");
    Controller relative(L"mpv.exe", window.handle);
    Expect(!relative.Start(display, files.media.u8string()) &&
           relative.LastError() == "MPV_EXECUTABLE_NOT_FOUND", "no current-directory player lookup");
}

void TestCommandRequiresStartedPlayer() {
    TemporaryMedia files;
    lume::platform::windows::MpvProcessController controller(files.executable.wstring());
    Expect(!controller.Command(1, lume::wallpaper::MpvCommand::Pause),
           "commands must fail before any player has started");
    Expect(!controller.Recover(1),
           "recovery must fail when there is no owned display or remembered media");
}

void ExpectWallpaperHostInputSafety(HWND parent) {
    const auto host = GetWindow(parent, GW_CHILD);
    DWORD process = 0;
    if (host) GetWindowThreadProcessId(host, &process);
    Expect(host && process == GetCurrentProcessId() && GetParent(host) == parent,
        "wallpaper host stays embedded in its owned verification parent");
    if (!host || process != GetCurrentProcessId()) return;
    const auto style = GetWindowLongPtrW(host, GWL_STYLE);
    const auto extended = GetWindowLongPtrW(host, GWL_EXSTYLE);
    Expect((style & WS_CHILD) && !(style & WS_POPUP) &&
           (extended & WS_EX_NOACTIVATE) && !(extended & WS_EX_TOPMOST),
        "wallpaper host is a nonactivating child without global topmost");
    const auto active = GetActiveWindow(), focus = GetFocus(), capture = GetCapture();
    Expect(SendMessageW(host, WM_NCHITTEST, 0, MAKELPARAM(-30000, -30000)) == HTTRANSPARENT,
        "actual wallpaper host declines mouse hit testing");
    Expect(SendMessageW(host, WM_MOUSEACTIVATE, reinterpret_cast<WPARAM>(parent),
                       MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATE,
        "actual wallpaper host declines pointer activation");
    Expect(GetActiveWindow() == active && GetFocus() == focus && GetCapture() == capture,
        "wallpaper pointer queries do not take activation focus or capture");
}

void TestControlledPlayerLifecycle() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto display = Display();
    Controller controller(ThisExecutable(), window.handle);
    Expect(controller.Start(display, files.media.u8string()), "controlled player reports a loaded frame");
    if (!controller.IsRunning(display)) {
        std::cerr << "player startup detail: " << controller.LastError() << '\n';
        return;
    }
    const auto processes = ChildProcesses(window.handle);
    Expect(processes.size() == 1, "player is embedded only in the owned verification window");
    ExpectWallpaperHostInputSafety(window.handle);
    const auto process = processes.empty() ? nullptr : OpenProcess(SYNCHRONIZE, FALSE, processes.front());
    Expect(controller.EnsureAttached(display), "healthy player attachment is verified");
    ExpectWallpaperHostInputSafety(window.handle);
    Expect(controller.Command(display, MpvCommand::Pause), "pause response and actual pause state verified");
    Expect(controller.SetVolume(display, 30), "explicit positive volume enables an audio track");
    Expect(controller.SetVolume(display, 0), "zero volume disables audio decoding");
    Expect(controller.SetFit(display, false), "contain fit is commandable");
    const auto second = files.root / L"second.mp4";
    std::ofstream(second) << "Another controlled media fixture.";
    Expect(controller.Start(display, second.u8string()) && PlayingMedia(files, second),
        "same display switches the loaded media");
    Expect(ChildProcesses(window.handle) == processes, "switching media reuses the owned player process");
    Expect(controller.Command(display, MpvCommand::Resume), "resume response and actual pause state verified");
    Expect(!controller.SetVolume(display, 101), "invalid volume is rejected");
    Expect(!controller.Start(0, files.media.u8string()), "unknown displays are rejected");
    Expect(controller.IsRunning(display), "invalid requests do not stop the existing display");
    std::ifstream recorded(files.root / L"arguments.json");
    const auto arguments = Json::parse(recorded, nullptr, false);
    Expect(arguments.is_array(), "controlled process records its real launch arguments");
    if (arguments.is_array()) {
        const auto contains = [&](const char* value) {
            return std::find(arguments.begin(), arguments.end(), Json(value)) != arguments.end();
        };
        Expect(contains("--audio=no") && contains("--hwdec=auto-safe"), "original silent hardware-decoded defaults retained");
        Expect(contains("--d3d11va-zero-copy=yes"), "ordinary local video retains zero-copy");
        Expect(contains("--access-references=no") && contains("--load-scripts=no"), "external references and scripts disabled");
        Expect(contains("--cursor-autohide=no") && contains("--input-cursor=no") &&
               contains("--input-default-bindings=no") && contains("--no-window-dragging") && contains("--no-osc"),
            "actual player launch disables automatic cursor hiding and wallpaper input controls");
        for (const auto& argument : arguments) {
            Expect(argument.get<std::string>().find("fps=") == std::string::npos, "no implicit frame-rate downgrade");
        }
    }
    controller.Stop(display);
    controller.Stop(display);
    Expect(!controller.IsRunning(display) && controller.ActiveDisplays().empty(), "stop reclaims the owned player");
    if (process) {
        Expect(WaitForSingleObject(process, 1000) == WAIT_OBJECT_0, "stopped process has really exited");
        CloseHandle(process);
    }
    Expect(GetWindow(window.handle, GW_CHILD) == nullptr, "stop destroys the verification container");
}

void TestStartupPresentationGate() {
    TemporaryMedia files;
    VerificationWindow window;
    // Show only the offscreen test parent so IsWindowVisible observes the
    // child's real effective visibility, not a hidden-ancestor false positive.
    ShowWindow(window.handle,SW_SHOWNOACTIVATE);
    const auto display=Display();
    Controller controller(ThisExecutable(),window.handle);
    for(int cycle=0;cycle<2;++cycle){
        Expect(controller.Start(display,files.media.u8string()),"startup visibility fixture obtains a decoded frame");
        const auto state=PlayerState(files.media);
        Expect(state.is_object()&&state.contains("hostVisibleBeforeFrame")&&
               !state["hostVisibleBeforeFrame"].get<bool>(),
               "wallpaper host stays hidden until the first decoded frame is ready");
        Expect(state.is_object()&&state.contains("hostVisibleAtPlaybackProgress")&&
               !state["hostVisibleAtPlaybackProgress"].get<bool>(),
               "video host stays hidden until playback has advanced");
        const auto host=GetWindow(window.handle,GW_CHILD);
        Expect(host&&IsWindowVisible(host),"ready wallpaper is visible after startup");
        controller.Stop(display);
        Expect(!GetWindow(window.handle,GW_CHILD),"startup and stop remove the owned wallpaper host");
    }
    const auto rejected=files.root/L"reject.mp4";
    std::ofstream(rejected)<<"rejected first frame fixture";
    Expect(!controller.Start(display,rejected.u8string()),"first-frame load failure is returned");
    const auto failed=PlayerState(rejected);
    Expect(failed.is_object()&&failed.contains("hostVisibleBeforeFrame")&&
           !failed["hostVisibleBeforeFrame"].get<bool>(),"failed startup never exposes a blank wallpaper host");
    Expect(!GetWindow(window.handle,GW_CHILD),"failed startup cleans its hidden host");

    const auto stalled=files.root/L"stalled.mp4";
    std::ofstream(stalled)<<"stalled playback fixture";
    std::ofstream(std::filesystem::path(stalled.wstring()+L".control.json"))
        <<Json{{"frozen",true}}.dump();
    Expect(!controller.Start(display,stalled.u8string()),
           "video with a decoded frame but a stalled timeline is rejected");
    if(controller.LastError()!="MPV_FIRST_PRESENTATION_STALLED")
        std::cerr<<"stalled first presentation error: "<<controller.LastError()<<'\n';
    Expect(controller.LastError()=="MPV_FIRST_PRESENTATION_STALLED",
           "stalled first presentation has a distinct failure");
    const auto stalledState=PlayerState(stalled);
    Expect(stalledState.is_object()&&stalledState.contains("hostVisibleBeforeFrame")&&
           !stalledState["hostVisibleBeforeFrame"].get<bool>(),
           "stalled first presentation never exposes the wallpaper host");
    Expect(!GetWindow(window.handle,GW_CHILD),
           "stalled first presentation cleans its hidden host");
}

void TestFailuresAndRecovery() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto display = Display();
    const auto rejected = files.root / L"reject.mp4";
    const auto mismatch = files.root / L"mismatch.mp4";
    std::ofstream(rejected) << "Rejected fixture.";
    std::ofstream(mismatch) << "Wrong request id fixture.";
    Controller controller(ThisExecutable(), window.handle);
    Expect(!controller.Start(display, rejected.u8string()), "negative load response cannot mean success");
    Expect(controller.ActiveDisplays().empty(), "negative response reclaims the player");
    const auto started = GetTickCount64();
    Expect(!controller.Start(display, mismatch.u8string()), "wrong response request id cannot satisfy a command");
    Expect(GetTickCount64() - started < 5000, "mismatched request has a bounded timeout");
    Expect(controller.ActiveDisplays().empty(), "timed out startup reclaims the player");
    Expect(controller.Start(display, files.media.u8string()), "valid startup still works after failures");
    const auto children = ChildProcesses(window.handle);
    if (!children.empty()) {
        const auto child = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, children.front());
        Expect(child != nullptr, "test obtains only its own controlled child's process");
        if (child) {
            TerminateProcess(child, 9);
            WaitForSingleObject(child, 1000);
            CloseHandle(child);
            Expect(!controller.IsRunning(display), "child exit is observed");
            Expect(controller.Recover(display), "recovery relaunches only remembered owned media");
            Expect(controller.EnsureAttached(display), "recovered attachment is healthy");
        }
    }
    controller.Stop(display);
    Expect(!controller.Recover(display), "explicit stop forgets the display");
}

void TestPlaybackHealthAndPauseDrift() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto displays = lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(), "playback health requires a display snapshot");
    if (displays.empty()) return;
    const auto& current = displays.front();
    const auto display = current.id;
    Controller controller(ThisExecutable(), window.handle);
    Expect(controller.Start(display, files.media.u8string()) && PlayingMedia(files, files.media),
        "playback health fixture starts with the UTF-8 media path");
    if (!controller.IsRunning(display)) return;
    const auto processes = ChildProcesses(window.handle);
    const auto control = std::filesystem::path(files.media.wstring() + L".control.json");
    const auto inject = [&](const Json& state) {
        std::ofstream(control) << state.dump();
        Expect(std::filesystem::is_regular_file(control), "health control file created beside the video");
    };
    auto wrong = current;
    wrong.id ^= 1;
    Expect(!controller.EnsurePlayback(display, true, &wrong) &&
        controller.LastError() == "MPV_DISPLAY_NOT_FOUND" && PlayerState(files.media)["pause"] == false,
        "an unrelated snapshot cannot reattach or pause this display");
    Expect(controller.EnsurePlayback(display, false, &current), "snapshot check starts the playback health baseline");
    Sleep(80);
    Expect(controller.EnsurePlayback(display, false), "advancing playback remains healthy");
    inject({{"pause", true}});
    Expect(controller.EnsurePlayback(display, false, &current) && !std::filesystem::exists(control) &&
        PlayerState(files.media)["pause"] == false,
        "an external pause is corrected when desktop playback is expected");
    inject({{"pause", false}});
    Expect(controller.EnsurePlayback(display, true, &current) && !std::filesystem::exists(control) &&
        PlayerState(files.media)["pause"] == true,
        "manual pause remains authoritative when the player drifts to playing");
    Expect(controller.EnsurePlayback(display, false), "desktop return resumes expected playback");
    // mpv can apply set_property before the confirming read fails. Its actual
    // pause must still be reconciled even though the cached flag stayed false.
    const auto reject = std::filesystem::path(files.media.wstring() + L".reject-pause-read");
    std::ofstream(reject) << "fail once";
    Expect(!controller.Command(display, MpvCommand::Pause) && controller.LastError() == "MPV_COMMAND_REJECTED" &&
        !std::filesystem::exists(reject) && PlayerState(files.media)["pause"] == true,
        "a rejected confirming read can leave the actual player paused");
    Expect(controller.EnsurePlayback(display, false) && PlayerState(files.media)["pause"] == false,
        "desktop playback recovers after a pause applied without acknowledgement");
    inject({{"frozen", true}});
    Expect(controller.EnsurePlayback(display, false), "a single stationary sample is not a stalled player");
    const auto before = GetTickCount64();
    while (GetTickCount64() - before < 12200) Sleep(20);
    Expect(!controller.EnsurePlayback(display, false, &current) && controller.LastError() == "MPV_PLAYBACK_STALLED",
        "a live IPC player with no timeline progress for twelve seconds is stalled");
    Expect(controller.IsRunning(display) && ChildProcesses(window.handle) == processes,
        "health detection reports the owned frozen player without creating duplicates");
    Expect(controller.EnsurePlayback(display, true), "pausing a frozen timeline clears its progress baseline");
    Expect(controller.EnsurePlayback(display, false), "resuming clears the old stall before observing new progress");
    inject({{"frozen", false}});
    Sleep(80);
    Expect(controller.EnsurePlayback(display, false), "new timeline progress clears the frozen sample");
    Expect(controller.Recover(display) && controller.EnsurePlayback(display, false),
        "player recovery starts a new timeline baseline");
    controller.Stop(display);
    Expect(controller.ActiveDisplays().empty() && GetWindow(window.handle, GW_CHILD) == nullptr,
        "health tests reclaim only their own player and container");
}

void TestUrlCapabilityAndDestructor() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto display = Display();
    HANDLE process = nullptr;
    {
        Controller controller(ThisExecutable(), window.handle);
        Expect(!controller.AllowMediaUrlPrefix("http://localhost:1234/abcdefghijklmnop/"), "DNS loopback aliases are not accepted");
        Expect(!controller.AllowMediaUrlPrefix("http://127.0.0.1:1234/"), "non-capability root prefixes are not accepted");
        Expect(controller.AllowMediaUrlPrefix("http://127.0.0.1:1234/abcdefghijklmnop/"), "opaque loopback capability is accepted");
        Expect(controller.AllowMediaUrlPrefix("http://127.0.0.1:1234/qrstuvwxyz012345/"), "second opaque media capability is accepted");
        Expect(!controller.Start(display, "http://127.0.0.1:1234/other-token/movie.mp4"), "URLs outside the registered capability rejected");
        Expect(!controller.Start(display, "http://127.0.0.1:1234/abcdefghijklmnop/../movie.mp4"), "URL traversal rejected");
        Expect(!controller.Start(display, "http://127.0.0.1:1234/abcdefghijklmnop/movie.mp4?next=x"), "URL query redirects rejected");
        Expect(!controller.Start(display, "\\\\server\\share\\movie.mp4"), "UNC media cannot trigger network access");
        Expect(controller.Start(display, "http://127.0.0.1:1234/abcdefghijklmnop/media.mp4"),
               "earlier registered media capability remains allowed");
        Expect(controller.Start(display, "http://127.0.0.1:1234/qrstuvwxyz012345/media.mp4"),
               "different registered media capability can reuse the player");
        controller.Stop(display);
        controller.RevokeMediaUrlPrefix("http://127.0.0.1:1234/abcdefghijklmnop/");
        Expect(!controller.Start(display,"http://127.0.0.1:1234/abcdefghijklmnop/media.mp4"),
               "released media capability cannot be reused for a later launch");
        bool recycled=true;
        for(unsigned cycle=0;cycle<4200&&recycled;++cycle){
            const auto prefix="http://127.0.0.1:1234/abcdefghijklmnop"+std::to_string(cycle)+"/";
            recycled=controller.AllowMediaUrlPrefix(prefix);
            controller.RevokeMediaUrlPrefix(prefix);
        }
        Expect(recycled,"released capabilities do not accumulate toward a session lifetime limit");
        Expect(controller.Start(display, files.media.u8string()), "player starts for destructor cleanup");
        const auto children = ChildProcesses(window.handle);
        if (!children.empty()) process = OpenProcess(SYNCHRONIZE, FALSE, children.front());
    }
    if (process) {
        Expect(WaitForSingleObject(process, 1000) == WAIT_OBJECT_0, "destructor terminates its job-owned child");
        CloseHandle(process);
    }
    Expect(GetWindow(window.handle, GW_CHILD) == nullptr, "destructor destroys the owned container");
}

void TestProtectedVideoUsesVideoPolicy() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto launchArguments = files.root / "protected-video-arguments.json";
    const auto prefix = "http://127.0.0.1:1234/abcdefghijklmnop/";
    const auto url = std::string(prefix) + "media.mp4";
    _wputenv_s(L"LUME_TEST_MPV_ARGUMENTS", launchArguments.c_str());
    Expect(controller.AllowMediaUrlPrefix(prefix), "protected video capability is accepted");
    Expect(controller.SetBalancedMode(true), "legacy mode is accepted before protected video starts");
    Expect(controller.Start(display, url), "protected video starts through the controlled player");
    std::ifstream launchSource(launchArguments);
    const auto arguments = Json::parse(launchSource, nullptr, false);
    Expect(HasOriginalLaunchOptions(arguments),
        "protected video receives all four fixed samplers without a frame-rate filter");
    Expect(arguments.is_array() &&
        std::find(arguments.begin(), arguments.end(), "--d3d11va-zero-copy=yes") == arguments.end(),
        "protected video does not inherit the local-file zero-copy option");
    controller.Stop(display);
    _wputenv_s(L"LUME_TEST_MPV_ARGUMENTS", L"");
}

void TestFailedMediaSwitchKeepsPreviousPlayer() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto previous = files.root / "previous.webp";
    const auto next = files.root / "next.mp4";
    std::ofstream(previous) << "previous static wallpaper";
    std::ofstream(next) << "next video wallpaper";
    const auto rejection = std::filesystem::path(next.wstring() + L".reject-command.json");
    std::ofstream(rejection) << Json::array({"set_property", "pause", false}).dump();
    Expect(controller.SetBalancedMode(true), "legacy mode is accepted before the switch");
    Expect(controller.Start(display, previous.u8string()) && PlayingMedia(files, previous),
        "previous static wallpaper starts");
    const auto processes = ChildProcesses(window.handle);
    Expect(!controller.Start(display, next.u8string()) && !std::filesystem::exists(rejection) &&
        PlayingMedia(PlayerState(next), next), "the new video loads before its pause command rejects the switch");
    Expect(controller.IsRunning(display) && ChildProcesses(window.handle) == processes,
        "failed media switch keeps the previous player alive");
    Expect(controller.LastError() == "MPV_COMMAND_REJECTED",
        "failed media switch keeps the original switch error");
    Expect(PlayingMedia(files, previous), "failed media switch restores the previous wallpaper");
    controller.Stop(display);
}

void TestMediaKindSwitchesAndRecovery() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto image = files.root / "static.WEBP";
    std::ofstream(image) << "static fixture";
    Expect(controller.Start(display, image.u8string()) && PlayingMedia(files, image), "static policy fixture starts");
    Expect(controller.SetVolume(display, 23) && controller.SetFit(display, false) &&
        controller.Command(display, MpvCommand::Pause), "seed media switch playback options");
    const auto processes = ChildProcesses(window.handle);
    const auto checkPlayback = [&](const std::filesystem::path& expected, const char* message) {
        const auto state = RuntimeState(files);
        Expect(PlayingMedia(state, expected) && state["pause"] == true &&
            state["properties"]["volume"] == 23 && state["properties"]["panscan"] == 0.0, message);
    };
    Expect(processes.size() == 1, "media switch fixture owns exactly one player");
    for (const bool enabled : {true, false, true}) {
        Expect(controller.SetBalancedMode(enabled), "static media accepts either legacy mode");
        Expect(PlayingMedia(files, image), "mode changes keep the static image without a frame-rate filter");
        Expect(controller.Start(display, files.media.u8string()), "static media switches to video");
        checkPlayback(files.media, "player shows the requested video with fixed sampling, pause, volume and fit");
        Expect(ChildProcesses(window.handle) == processes, "video switch reuses the existing player");
        Expect(controller.Start(display, image.u8string()), "video switches back to a static image");
        checkPlayback(image, "player shows the requested image with fixed sampling, pause, volume and fit");
        Expect(ChildProcesses(window.handle) == processes, "image switch reuses the existing player");
    }
    Expect(controller.Recover(display) && HasOriginalLaunchOptions(files),
        "static recovery keeps fixed sampling without a frame cap");
    const auto restarted = ChildProcesses(window.handle);
    Expect(restarted.size() == 1 && restarted != processes, "recovery replaces the media switch player");
    checkPlayback(image, "replacement player restores the image with pause, volume and fit");
    Expect(HasNoSamplingCommands(files), "media kind switches send no sampler or filter IPC");
}

void TestMediaSwitchTimeoutAndFailedRestore() {
    for (const bool rejectRestore : {false, true}) {
        TemporaryMedia files;
        VerificationWindow window;
        Controller controller(ThisExecutable(), window.handle);
        const auto display = Display();
        const auto image = files.root / "previous.webp";
        std::ofstream(image) << "previous static fixture";
        Expect(controller.SetBalancedMode(true) && controller.Start(display, image.u8string()),
            "static timeout fixture starts");
        const auto delay = std::filesystem::path(files.media.wstring() + L".delay-pause");
        const auto failure = std::filesystem::path(files.media.wstring() + L".reject-command.json");
        std::ofstream(delay) << 1500;
        if (rejectRestore)
            std::ofstream(failure) << Json::array({"loadfile", image.u8string(), "replace"}).dump();
        const auto before = GetTickCount64();
        Expect(!controller.Start(display, files.media.u8string()) &&
            GetTickCount64() - before < 4000, "late pause acknowledgement has a bounded failed switch");
        Expect(controller.LastError() == "MPV_IPC_TIMEOUT" && !std::filesystem::exists(delay),
            "restore preserves the original pause timeout");
        if (rejectRestore) {
            Expect(!std::filesystem::exists(failure) && !controller.IsRunning(display) &&
                controller.ActiveDisplays().empty() && GetWindow(window.handle, GW_CHILD) == nullptr,
                "rejected compensating load stops the inconsistent player");
        } else {
            Expect(controller.IsRunning(display) && PlayingMedia(files, image),
                "late pause reply does not prevent restoring the previous static image");
        }
        Expect(controller.Recover(display) && PlayingMedia(files, image) && HasOriginalLaunchOptions(files),
            "recovery remembers the old image even if a post-load switch rollback failed");
    }
}

void TestMediaSwitchLoadRejectionAndCancellation() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto image = files.root / "next.webp";
    std::ofstream(image) << "next static fixture";
    Expect(controller.SetBalancedMode(true) && controller.Start(display, files.media.u8string()),
        "video load rejection fixture starts");
    const auto processes = ChildProcesses(window.handle);
    const auto failure = std::filesystem::path(files.media.wstring() + L".reject-command.json");
    std::ofstream(failure) << Json::array({"loadfile", image.u8string(), "replace"}).dump();
    Expect(!controller.Start(display, image.u8string()) && !std::filesystem::exists(failure) &&
        controller.LastError() == "MPV_COMMAND_REJECTED", "rejected media load preserves its failure");
    Expect(controller.IsRunning(display) && ChildProcesses(window.handle) == processes &&
        PlayingMedia(files, files.media) && !std::filesystem::exists(image.wstring() + L".state.json"),
        "failed load retains the previous video without presenting the image");
    std::atomic<bool> cancelled{false};
    controller.SetCancellation(&cancelled);
    const auto delay = std::filesystem::path(image.wstring() + L".delay-pause");
    std::ofstream(delay) << 1500;
    std::thread trigger([&] {
        const auto until = GetTickCount64() + 3000;
        while (std::filesystem::is_regular_file(delay) && GetTickCount64() < until) Sleep(5);
        cancelled = true;
    });
    const auto before = GetTickCount64();
    const auto switched = controller.Start(display, image.u8string());
    trigger.join();
    Expect(!switched && !std::filesystem::exists(delay) && controller.LastError() == "MPV_CANCELLED" &&
        GetTickCount64() - before < 1200, "cancelled switch stops promptly without starting a long restoration");
    Expect(!controller.IsRunning(display) && controller.ActiveDisplays().empty() &&
        GetWindow(window.handle, GW_CHILD) == nullptr, "cancelled switch leaves no uncertain active media");
    cancelled = false;
    Expect(controller.Recover(display) && PlayingMedia(files, files.media) && HasOriginalLaunchOptions(files),
        "cancelled switch retains the previously confirmed video for recovery");
    controller.SetCancellation(nullptr);
}

void TestDelayedRestoreAfterPauseTimeout() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto image = files.root / "previous.webp";
    const auto deferred = std::filesystem::path(image.wstring() + L".defer-load");
    std::ofstream(image) << "previous static fixture";
    Expect(controller.SetBalancedMode(true) && controller.Start(display, image.u8string()),
        "delayed restoration starts with the previous static image");
    Expect(controller.SetVolume(display, 23) && controller.SetFit(display, false) &&
        controller.Command(display, MpvCommand::Pause), "seed delayed restoration playback options");
    const auto processes = ChildProcesses(window.handle);
    std::ofstream(deferred) << "acknowledge before publishing the restored path";
    std::ofstream(std::filesystem::path(files.media.wstring() + L".delay-pause")) << 1500;
    Expect(!controller.Start(display, files.media.u8string()) &&
        controller.LastError() == "MPV_IPC_TIMEOUT", "delayed restoration retains the original switch timeout");
    Expect(!std::filesystem::exists(deferred), "restoration exercised the deferred load response");
    Expect(controller.IsRunning(display) && ChildProcesses(window.handle) == processes,
        "a pending restored path must not reuse the old timeout and stop the player");
    const auto state = RuntimeState(files);
    Expect(state.is_object() && state.value("running", false) && HasOriginalPolicy(state) &&
        state.value("media", std::string{}) == image.u8string() && state["pause"] == true &&
        state["properties"]["volume"] == 23 && state["properties"]["panscan"] == 0.0,
        "deferred restoration preserves the old image and independent playback options");
}

void TestCancellation() {
    TemporaryMedia files;
    VerificationWindow window;
    const auto display = Display();
    const auto slowLoad = files.root / L"slow-load.mp4";
    const auto slowCommand = files.root / L"slow-command.mp4";
    std::ofstream(slowLoad) << "Controlled slow first-load fixture.";
    std::ofstream(slowCommand) << "Controlled slow command fixture.";
    std::atomic<bool> cancelled{false};
    Controller controller(ThisExecutable(), window.handle);
    controller.SetCancellation(&cancelled);
    auto trigger = std::thread([&] { Sleep(80); cancelled = true; });
    auto before = GetTickCount64();
    Expect(!controller.Start(display, slowLoad.u8string()), "cancellation interrupts startup");
    Expect(GetTickCount64() - before < 600, "cancelled startup returns without waiting for the IPC timeout");
    Expect(controller.LastError() == "MPV_CANCELLED", "startup cancellation has a distinct error");
    trigger.join();
    controller.Stop(display);
    Expect(controller.ActiveDisplays().empty() && GetWindow(window.handle, GW_CHILD) == nullptr,
           "cancelled startup leaves no process or window");
    cancelled = false;
    Expect(controller.Start(display, slowCommand.u8string()), "uncancelled controlled player still starts");
    trigger = std::thread([&] { Sleep(80); cancelled = true; });
    before = GetTickCount64();
    Expect(!controller.Command(display, MpvCommand::Pause), "cancellation interrupts an in-flight IPC command");
    Expect(GetTickCount64() - before < 500, "cancelled IPC returns promptly");
    Expect(controller.LastError() == "MPV_CANCELLED", "IPC cancellation has a distinct error");
    trigger.join();
    before = GetTickCount64();
    controller.Stop(display);
    Expect(GetTickCount64() - before < 1000, "Stop still performs bounded cleanup with cancellation set");
    Expect(controller.ActiveDisplays().empty() && GetWindow(window.handle, GW_CHILD) == nullptr,
           "Stop after cancellation reclaims process and native container");
}

constexpr std::uint32_t kRed = 0xff0000u, kBlue = 0x0000ffu;

// 4x2 24-bit BMP: left half red, right half blue.
std::string SplitBmp() {
    const std::uint32_t width = 4, height = 2, stride = 12, pixels = stride * height;
    std::string data(54 + pixels, '\0');
    const auto put = [&](std::size_t offset, std::uint32_t value, int bytes) {
        for (int index = 0; index < bytes; ++index)
            data[offset + index] = static_cast<char>((value >> (8 * index)) & 0xffu);
    };
    data[0] = 'B'; data[1] = 'M';
    put(2, 54 + pixels, 4); put(10, 54, 4); put(14, 40, 4);
    put(18, width, 4); put(22, height, 4); put(26, 1, 2); put(28, 24, 2); put(34, pixels, 4);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x)
            put(54 + y * stride + x * 3, x < width / 2 ? kRed : kBlue, 3);
    }
    return data;
}

std::filesystem::path WriteSplitBmp(const std::filesystem::path& path) {
    std::ofstream(path, std::ios::binary) << SplitBmp();
    return path;
}

HWND OwnHost(HWND parent) {
    const auto host = GetWindow(parent, GW_CHILD);
    DWORD process = 0;
    if (host) GetWindowThreadProcessId(host, &process);
    return process == GetCurrentProcessId() ? host : nullptr;
}

// Reads one painted RGB pixel of the native host via WM_PRINTCLIENT.
std::uint32_t HostPixel(HWND parent, int x, int y) {
    const auto host = OwnHost(parent);
    RECT bounds{};
    if (!host || !GetClientRect(host, &bounds) || x >= bounds.right || y >= bounds.bottom) return 0x1000000u;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = bounds.right;
    info.bmiHeader.biHeight = -bounds.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const auto dc = CreateCompatibleDC(nullptr);
    std::uint32_t result = 0x1000000u;
    if (bitmap && dc && bits) {
        const auto old = SelectObject(dc, bitmap);
        std::fill_n(static_cast<std::uint32_t*>(bits),
                    static_cast<std::size_t>(bounds.right) * bounds.bottom, 0x00ff00ffu);
        SendMessageW(host, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
        GdiFlush();
        result = static_cast<const std::uint32_t*>(bits)[y * bounds.right + x] & 0xffffffu;
        SelectObject(dc, old);
    }
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    return result;
}

bool CoverPixels(HWND parent) {
    return HostPixel(parent, 10, 2) == kRed && HostPixel(parent, 310, 177) == kBlue;
}

bool ContainPixels(HWND parent) {
    return HostPixel(parent, 10, 90) == kRed && HostPixel(parent, 310, 90) == kBlue &&
        HostPixel(parent, 160, 2) == 0 && HostPixel(parent, 160, 177) == 0;
}

void TestWallpaperLayerOrder() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto displays = lume::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(), "layer fixture needs a display snapshot");
    if (displays.empty()) return;
    const auto display = displays.front().id;
    const auto image = WriteSplitBmp(files.root / L"layer.bmp");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"WPEDesktopDX11Window";
    Expect(RegisterClassW(&wc) != 0, "fixture registers a local desktop peer");
    const auto makePeer = [&](int left) {
        const auto peer = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, wc.lpszClassName, L"",
            WS_CHILD | WS_VISIBLE, left, 0, 320, 180, window.handle, nullptr, wc.hInstance, nullptr);
        Expect(peer && SetLayeredWindowAttributes(peer, 0, 255, LWA_ALPHA), "layered sibling created");
        return peer;
    };
    const auto host = [&] { return FindWindowExW(window.handle, nullptr, L"silent0flame.verse.WallpaperHost", nullptr); };
    const auto opaque = [&] {
        BYTE alpha = 0;
        DWORD flags = 0;
        return host() && GetLayeredWindowAttributes(host(), nullptr, &alpha, &flags) &&
            (flags & LWA_ALPHA) && alpha == 255;
    };
    const auto place = [](HWND child, HWND after, int left) {
        Expect(SetWindowPos(child, after, left, 0, 320, 180, SWP_NOACTIVATE) != FALSE, "arrange desktop fixture");
    };
    const auto peer = makePeer(330);
    Expect(controller.Start(display, image.u8string()), "start with a peer on a different screen");
    const auto firstHost = host();
    Expect(firstHost && !(GetWindowLongPtrW(firstHost, GWL_EXSTYLE) & WS_EX_LAYERED),
        "unaffected screen keeps ordinary rendering");
    place(peer, HWND_BOTTOM, 0);
    auto other = displays.front();
    other.id = 0;
    Expect(!controller.EnsurePlayback(display, false, &other) && controller.LastError() == "MPV_DISPLAY_NOT_FOUND" &&
        host() == firstHost && !(GetWindowLongPtrW(firstHost, GWL_EXSTYLE) & WS_EX_LAYERED),
        "a different display snapshot cannot move or change a live host");
    Expect(controller.EnsurePlayback(display, false, &displays.front()) && host() == firstHost && opaque() && CoverPixels(window.handle),
        "a peer below an existing GDI host still requires opaque layered composition");
    const auto outgoing = CreateWindowExW(WS_EX_NOACTIVATE, L"silent0flame.verse.WallpaperHost", L"",
        WS_CHILD | WS_VISIBLE, 0, 0, 320, 180, window.handle, nullptr, wc.hInstance, nullptr);
    place(outgoing, HWND_TOP, 0);
    Expect(outgoing && controller.EnsureAttached(display) && GetTopWindow(window.handle) == firstHost &&
        GetWindow(firstHost, GW_HWNDNEXT) == outgoing && GetWindow(outgoing, GW_HWNDNEXT) == peer,
        "an outgoing Lume surface cannot clip the new image while both are above Wallpaper Engine");
    DestroyWindow(outgoing);
    const auto tool = CreateWindowExW(0, L"STATIC", L"Desktop tool", WS_CHILD | WS_VISIBLE,
        0, 0, 10, 10, window.handle, nullptr, wc.hInstance, nullptr);
    place(tool, HWND_TOP, 0);
    place(peer, tool, 0);
    Expect(controller.EnsureAttached(display) && GetWindow(firstHost, GW_HWNDPREV) == tool &&
        GetWindow(firstHost, GW_HWNDNEXT) == peer && opaque(), "raise only Lume above the competing wallpaper");
    Expect(controller.EnsurePlayback(display, true) && GetWindow(firstHost, GW_HWNDPREV) == tool &&
        GetWindow(firstHost, GW_HWNDNEXT) == peer && (GetWindowLongPtrW(peer, GWL_STYLE) & WS_VISIBLE),
        "paused checks preserve order and leave the peer visible");
    DestroyWindow(tool);
    DestroyWindow(peer);
    Expect(controller.EnsureAttached(display) && host() == firstHost &&
        !(GetWindowLongPtrW(firstHost, GWL_EXSTYLE) & WS_EX_LAYERED) && CoverPixels(window.handle),
        "recover ordinary rendering in place when the peer exits");
    const auto replacement = makePeer(0);
    Expect(controller.Start(display, files.media.u8string()) && opaque() &&
        GetWindow(host(), GW_HWNDNEXT) == replacement, "video starts above an existing layered wallpaper");
    const auto video = host();
    place(replacement, HWND_TOP, 0);
    Expect(controller.EnsurePlayback(display, false, &displays.front()) && host() == video && GetWindow(video, GW_HWNDNEXT) == replacement,
        "video playback repairs stacking without relaunching the player");
    ShowWindow(replacement, SW_HIDE);
    Expect(controller.EnsureAttached(display) && !(GetWindowLongPtrW(video, GWL_EXSTYLE) & WS_EX_LAYERED),
        "hidden peers do not force layered rendering");
    ShowWindow(replacement, SW_SHOWNA);
    Expect(controller.EnsureAttached(display) && host() == video && opaque(),
        "a late peer activates composition without restarting the video");
    controller.Stop(display);
    Expect(!host() && GetTopWindow(window.handle) == replacement && (GetWindowLongPtrW(replacement, GWL_STYLE) & WS_VISIBLE),
        "stopping Lume uncovers the original wallpaper");
    DestroyWindow(replacement);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

void TestNativeStaticWithoutPlayer() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller((files.root / L"missing-mpv.exe").wstring(), window.handle);
    const auto display = Display();
    const auto image = WriteSplitBmp(files.root / L"split.bmp");
    Expect(controller.Start(display, image.u8string()), "a decodable BMP starts without any mpv executable");
    Expect(controller.IsRunning(display) && controller.ActiveDisplays().size() == 1,
        "the native static host counts as an active display");
    Expect(OwnHost(window.handle) && ChildProcesses(window.handle).empty(),
        "native static wallpaper uses an in-process host and no player process");
    Expect(CoverPixels(window.handle), "native host paints the cover-fitted image");
    Expect(controller.EnsureAttached(display) && CoverPixels(window.handle),
        "native attachment check does not need IPC");
    Expect(controller.EnsurePlayback(display, false) && controller.EnsurePlayback(display, true) &&
        ChildProcesses(window.handle).empty(), "native static images need no moving timeline or IPC health sample");
    Expect(controller.Command(display, MpvCommand::Pause) && controller.Command(display, MpvCommand::Resume),
        "pause and resume are accepted as remembered state");
    Expect(controller.SetVolume(display, 30) && !controller.SetVolume(display, 101),
        "native volume keeps range validation");
    Expect(controller.SetFit(display, false) && ContainPixels(window.handle), "contain re-fits the bitmap");
    Expect(controller.SetBalancedMode(true), "balanced mode with a native image needs no IPC");
    Expect(controller.Recover(display) && ContainPixels(window.handle) && ChildProcesses(window.handle).empty(),
        "recovery restores the native image with the remembered fit");
    const auto corrupt = files.root / L"corrupt.png";
    std::ofstream(corrupt) << "not a png";
    Expect(!controller.Start(display, corrupt.u8string()) &&
        controller.LastError() == "STATIC_IMAGE_DECODE_FAILED", "corrupt PNG fails as corrupt, not as missing mpv");
    Expect(controller.IsRunning(display) && ContainPixels(window.handle), "failed image switch keeps the old image");
    Expect(!controller.Start(display, files.media.u8string()) &&
        controller.LastError() == "MPV_EXECUTABLE_NOT_FOUND", "video still requires the player");
    Expect(controller.IsRunning(display) && ContainPixels(window.handle), "failed video switch keeps the old image");
    controller.Stop(display);
    Expect(!controller.IsRunning(display) && controller.ActiveDisplays().empty() &&
        GetWindow(window.handle, GW_CHILD) == nullptr, "stop destroys the native host");
}

void TestNativeStaticCallbackSource() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller((files.root / L"missing-mpv.exe").wstring(), window.handle);
    const auto display = Display();
    const auto bytes = std::make_shared<std::string>(SplitBmp());
    const auto outOfRange = std::make_shared<bool>(false);
    lume::platform::windows::wallpaper::StaticImageSource source;
    source.bytes = bytes->size();
    source.read = [bytes, outOfRange](std::uint64_t offset, char* output, std::size_t size, std::size_t& read) {
        if (offset > bytes->size() || size > bytes->size() - offset) *outOfRange = true;
        if (offset >= bytes->size()) { read = 0; return true; }
        read = (std::min)(size, static_cast<std::size_t>(bytes->size() - offset));
        std::copy_n(bytes->data() + offset, read, output);
        return true;
    };
    const std::string prefix = "http://127.0.0.1:1234/abcdefghijklmnop/";
    const auto url = prefix + "image.bmp";
    Expect(!controller.AllowStaticImageSource(url, source), "a reader needs a registered capability");
    Expect(controller.AllowMediaUrlPrefix(prefix), "static image capability accepted");
    Expect(!controller.AllowStaticImageSource(prefix + "video.mp4", source), "video URLs cannot register readers");
    Expect(!controller.AllowStaticImageSource(prefix + "../image.bmp", source), "traversal URLs cannot register readers");
    Expect(!controller.AllowStaticImageSource(url, {}), "an empty reader is rejected");
    Expect(controller.AllowStaticImageSource(url, source), "registered static image reader accepted");
    Expect(controller.Start(display, url) && OwnHost(window.handle) && ChildProcesses(window.handle).empty(),
        "registered encrypted image starts natively without mpv");
    Expect(CoverPixels(window.handle) && !*outOfRange, "callback decode stays inside the declared bytes");
    controller.RevokeMediaUrlPrefix(prefix);
    Expect(controller.SetFit(display, false) && ContainPixels(window.handle),
        "a running native host keeps its reader for re-fitting after revocation");
    Expect(!controller.Start(display, url) && controller.IsRunning(display),
        "revoked capability rejects new starts and keeps the current image");
    Expect(controller.AllowMediaUrlPrefix(prefix) && !controller.Start(display, url) &&
        controller.LastError() == "MPV_EXECUTABLE_NOT_FOUND",
        "revocation removed the reader, so the URL falls back to the missing player");
    controller.Stop(display);
}

void TestNativeAndPlayerSwitches() {
    TemporaryMedia files;
    VerificationWindow window;
    Controller controller(ThisExecutable(), window.handle);
    const auto display = Display();
    const auto image = WriteSplitBmp(files.root / L"split.bmp");
    Expect(controller.SetBalancedMode(true) && controller.Start(display, image.u8string()) &&
        ChildProcesses(window.handle).empty(), "native image starts with a player available");
    Expect(controller.SetVolume(display, 23) && controller.SetFit(display, false) &&
        controller.Command(display, MpvCommand::Pause), "seed options on the native image");
    Expect(controller.Start(display, files.media.u8string()), "native image switches to video");
    const auto processes = ChildProcesses(window.handle);
    const auto state = PlayerState(files.media);
    Expect(processes.size() == 1 && state.is_object() && state["pause"] == true &&
        state["properties"]["volume"] == 23 && state["properties"]["panscan"] == 0.0 && HasOriginalPolicy(state) &&
        HasOriginalLaunchOptions(files),
        "video inherits options remembered by the native image");
    const auto process = processes.empty() ? nullptr : OpenProcess(SYNCHRONIZE, FALSE, processes.front());
    Expect(controller.Start(display, image.u8string()) && ContainPixels(window.handle),
        "video switches back to a native image with the remembered fit");
    Expect(ChildProcesses(window.handle).empty(), "native switch stops the player");
    if (process) {
        Expect(WaitForSingleObject(process, 1000) == WAIT_OBJECT_0, "previous player process exits");
        CloseHandle(process);
    }
    const auto compat = files.root / L"compat.webp";
    std::ofstream(compat) << "no system decoder recognizes this";
    Expect(controller.Start(display, compat.u8string()) && ChildProcesses(window.handle).size() == 1,
        "images without a usable decoder keep the player compatibility path");
    const auto compatState = PlayerState(compat);
    Expect(compatState.is_object() && HasOriginalPolicy(compatState) && compatState["pause"] == true,
        "compatibility image keeps static policy and remembered pause");
    controller.Stop(display);
    Expect(controller.ActiveDisplays().empty() && GetWindow(window.handle, GW_CHILD) == nullptr,
        "stop reclaims the compatibility player");
}
}
int main(int argc, char** argv) {
    std::vector<std::string> arguments;
    for (auto index = 1; index < argc; ++index) arguments.emplace_back(argv[index]);
    if (std::any_of(arguments.begin(), arguments.end(), [](const auto& argument) {
        return argument.find("--input-ipc-server=") == 0;
    })) return RunControlledPlayer(arguments);
    if(arguments==std::vector<std::string>{"--layer-order-only"}){
        TestWallpaperLayerOrder();
        std::cout<<"wallpaper layer order: "<<failures<<" failure(s)\n";
        return failures?1:0;
    }
    if(arguments==std::vector<std::string>{"--startup-visibility-only"}){
        TestStartupPresentationGate();
        std::cout<<"startup presentation gate: "<<failures<<" failure(s)\n";
        return failures?1:0;
    }
    if(arguments==std::vector<std::string>{"--health-only"}){
        TestPlaybackHealthAndPauseDrift();
        TestNativeStaticWithoutPlayer();
        std::cout<<"playback health: "<<failures<<" failure(s)\n";
        return failures?1:0;
    }
    TestStartupPresentationGate();
    TestUnavailableMpv();
    TestExistingFileIsNotAPlayer();
    TestCommandRequiresStartedPlayer();
    TestControlledPlayerLifecycle();
    TestFailuresAndRecovery();
    TestPlaybackHealthAndPauseDrift();
    TestUrlCapabilityAndDestructor();
    TestProtectedVideoUsesVideoPolicy();
    TestFailedMediaSwitchKeepsPreviousPlayer();
    TestMediaKindSwitchesAndRecovery();
    TestMediaSwitchTimeoutAndFailedRestore();
    TestMediaSwitchLoadRejectionAndCancellation();
    TestDelayedRestoreAfterPauseTimeout();
    TestCancellation();
    TestWallpaperLayerOrder();
    TestNativeStaticWithoutPlayer();
    TestNativeStaticCallbackSource();
    TestNativeAndPlayerSwitches();
    TestUnbalancedStartup();
    TestUnbalancedRecoveryAndRestart();
    TestBalancedMode();
    TestDisplayIsolationAndRollback();
    TestBalancedCancellation();
    TestFailedPauseConfirmationAndRollback();
    std::cout << "mpv process controller tests: " << failures << " failure(s)\n";
    return failures == 0 ? 0 : 1;
}
