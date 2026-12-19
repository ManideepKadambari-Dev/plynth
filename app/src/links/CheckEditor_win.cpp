#include "CheckEditor.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealConnection.h>
#include <plynth/core/UnrealPlugin.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <thread>

namespace plynth::app {

namespace {

constexpr int kCheckPort = 6868;
constexpr const char* kCheckToken = "check-editor-token";

namespace fs = std::filesystem;

void write(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

bool readableWithin(SOCKET target, std::chrono::milliseconds wait)
{
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(target, &readable);
    timeval limit{0, static_cast<long>(wait.count() * 1000)};
    return select(0, &readable, nullptr, nullptr, &limit) > 0;
}

}

struct CheckEditor::State {
    std::string project;
    fs::path folder;
    bool started = false;
    bool ok = false;
    SOCKET listener = INVALID_SOCKET;
    std::jthread thread;

    // Answers each ping that carries the token with a pong until stopped.
    void run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            if (!readableWithin(listener, std::chrono::milliseconds(50)))
                continue;
            SOCKET channel = accept(listener, nullptr, nullptr);
            if (channel == INVALID_SOCKET)
                continue;
            std::string text;
            char chunk[4096];
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (text.find('\n') == std::string::npos && std::chrono::steady_clock::now() < until) {
                if (!readableWithin(channel, std::chrono::milliseconds(50)))
                    continue;
                const int got = recv(channel, chunk, sizeof(chunk), 0);
                if (got <= 0)
                    break;
                text.append(chunk, static_cast<std::size_t>(got));
            }
            const Json request = Json::parse(text.substr(0, text.find('\n')), nullptr, false);
            Json answer = Json{{"type", "error"}, {"code", "bad_token"}, {"message", "The token does not match."}};
            if (request.is_object() && request.value("token", std::string()) == kCheckToken)
                answer = Json{{"type", "pong"}, {"protocol", 1}, {"plugin_version", "0.7.0"}, {"engine_version", "5.9.0"},
                              {"project_name", project}, {"pid", kCheckPort}, {"busy", false}};
            const std::string line = answer.dump() + "\n";
            send(channel, line.data(), static_cast<int>(line.size()), 0);
            closesocket(channel);
        }
    }
};

// Writes the project, the process file and the plugin of the state asked for, then listens when the plugin is loaded.
CheckEditor::CheckEditor(std::string projectName, std::string pluginState) : d_(std::make_unique<State>())
{
    d_->project = std::move(projectName);
    d_->folder = fs::temp_directory_path() / ("plynth-check-editor-" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(d_->folder, ec);
    const fs::path processes = d_->folder / "unreal-processes.json";
    _wputenv_s(std::wstring(kUnrealProcessesVariable.begin(), kUnrealProcessesVariable.end()).c_str(), processes.wstring().c_str());
    if (d_->project.empty()) {
        write(processes, "[]");
        d_->ok = true;
        return;
    }
    const fs::path engine = d_->folder / "UE_5.9";
    const fs::path root = d_->folder / "Unreal Projects" / pathFromUtf8(d_->project);
    const fs::path uproject = root / pathFromUtf8(d_->project + ".uproject");
    write(engine / "Engine" / "Build" / "Build.version", R"({"MajorVersion": 5, "MinorVersion": 9, "PatchVersion": 0})");
    write(uproject, R"({"FileVersion": 3, "EngineAssociation": "5.9"})");
    const std::string exe = pathToUtf8(engine / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe");
    write(processes, Json::array({Json{{"pid", kCheckPort}, {"exe", exe}, {"command_line", "\"" + exe + "\" \"" + pathToUtf8(uproject) + "\""}}}).dump());
    if (pluginState == "missing") {
        d_->ok = true;
        return;
    }
    if (!installUnrealPlugin(root, "5.9.0").status.ok())
        return;
    if (pluginState != "loaded") {
        d_->ok = true;
        return;
    }
    write(root / "Saved" / "PlynthLink" / "link.json",
          Json{{"format", "plynth-link-connection"}, {"version", 1}, {"pid", kCheckPort}, {"port", kCheckPort}, {"token", kCheckToken}}.dump());
    WSADATA data{};
    d_->started = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    if (!d_->started)
        return;
    d_->listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<u_short>(kCheckPort));
    inet_pton(AF_INET, "127.0.0.1", &at.sin_addr);
    if (d_->listener == INVALID_SOCKET || bind(d_->listener, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0 ||
        listen(d_->listener, 4) != 0)
        return;
    State* state = d_.get();
    d_->thread = std::jthread([state](std::stop_token stop) { state->run(stop); });
    d_->ok = true;
}

// Stops answering and removes its folder.
CheckEditor::~CheckEditor()
{
    d_->thread.request_stop();
    if (d_->thread.joinable())
        d_->thread.join();
    if (d_->listener != INVALID_SOCKET)
        closesocket(d_->listener);
    if (d_->started)
        WSACleanup();
    std::error_code ec;
    fs::remove_all(d_->folder, ec);
}

bool CheckEditor::ready() const
{
    return d_->ok;
}

}
