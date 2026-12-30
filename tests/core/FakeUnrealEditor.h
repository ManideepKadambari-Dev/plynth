#pragma once

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealConnection.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace plynth::test {

// What the fake editor does with a command: returns the output lines it prints, as (level, text) pairs.
using FakeEditorScript = std::function<std::vector<std::pair<std::string, std::string>>(const std::string& command)>;

// A stand in for a running Unreal Editor with Plynth Link loaded, on 127.0.0.1 only. It lists itself in the process
// file kUnrealProcessesVariable names (the test sets it), keeps its project in a folder beside that file with the
// project file, the plugin and Saved/PlynthLink/link.json, and answers pings and Python commands that carry its token,
// running each command through the script given. Its process id is its port.
class FakeUnrealEditor {
public:
    FakeUnrealEditor(int port, std::string project, FakeEditorScript script, bool pluginLoaded = true)
        : port_(port), project_(std::move(project)), script_(std::move(script)), token_("token-" + project_ + "-" + std::to_string(port))
    {
        wchar_t* list = nullptr;
        std::size_t size = 0;
        const std::wstring name(kUnrealProcessesVariable.begin(), kUnrealProcessesVariable.end());
        if (_wdupenv_s(&list, &size, name.c_str()) == 0 && list) processes_ = std::filesystem::path(list);
        free(list);
        const std::filesystem::path base = processes_.parent_path();
        root_ = base / "Projects" / pathFromUtf8(project_);
        engine_ = base / "UE_5.9";
        std::filesystem::create_directories(root_ / "Saved" / "PlynthLink");
        std::filesystem::create_directories(root_ / "Plugins" / "PlynthLink");
        std::filesystem::create_directories(engine_ / "Engine" / "Build");
        write(engine_ / "Engine" / "Build" / "Build.version", R"({"MajorVersion": 5, "MinorVersion": 9, "PatchVersion": 0})");
        write(root_ / pathFromUtf8(project_ + ".uproject"),
              R"({"FileVersion": 3, "EngineAssociation": "5.9", "Plugins": [{"Name": "PlynthLink", "Enabled": true}, {"Name": "PythonScriptPlugin", "Enabled": true}]})");
        write(root_ / "Plugins" / "PlynthLink" / "PlynthLink.uplugin", "{}");
        if (pluginLoaded) {
            write(root_ / "Saved" / "PlynthLink" / "link.json",
                  Json{{"format", "plynth-link-connection"}, {"version", 1}, {"pid", port_}, {"port", port_}, {"token", token_},
                       {"protocol", 1}, {"plugin_version", "0.7.0"}, {"engine_version", "5.9.0"}}.dump());
        }
        listProcess(true);
        WSADATA data{};
        started_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (started_ && pluginLoaded) listener_ = openListener();
        loaded_ = pluginLoaded;
        if (listener_ != INVALID_SOCKET) thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
    }
    ~FakeUnrealEditor()
    {
        thread_.request_stop();
        if (thread_.joinable()) thread_.join();
        if (listener_ != INVALID_SOCKET) closesocket(listener_);
        if (started_) WSACleanup();
        listProcess(false);
        std::error_code ec;
        std::filesystem::remove(root_ / "Saved" / "PlynthLink" / "link.json", ec);
    }
    FakeUnrealEditor(const FakeUnrealEditor&) = delete;
    FakeUnrealEditor& operator=(const FakeUnrealEditor&) = delete;

    // True when it listens, or it was made without the plugin.
    bool ready() const { return listener_ != INVALID_SOCKET || !loaded_; }
    // The folder of its project.
    std::filesystem::path projectRoot() const { return root_; }
    // Its id as the link lists it: its process id.
    std::string nodeId() const { return std::to_string(port_); }
    const std::string& token() const { return token_; }
    // How many commands it ran, and how many requests it refused for a wrong token.
    int commands() const { return commands_; }
    int refused() const { return refused_; }
    // The text of the last command it ran.
    std::string lastCommand()
    {
        std::lock_guard lock(mutex_);
        return lastCommand_;
    }
    // The node as the connection reaches it.
    UnrealEditorNode node() const
    {
        UnrealEditorNode n;
        n.nodeId = nodeId();
        n.projectRoot = root_;
        n.projectName = project_;
        n.engineVersion = "5.9.0";
        n.port = port_;
        n.token = token_;
        n.protocol = 1;
        return n;
    }

private:
    static void write(const std::filesystem::path& file, const std::string& text)
    {
        std::ofstream(file, std::ios::binary) << text;
    }

    // Adds itself to the process file, or takes itself out.
    void listProcess(bool add)
    {
        static std::mutex fileMutex;
        std::lock_guard lock(fileMutex);
        if (processes_.empty()) return;
        std::ifstream in(processes_, std::ios::binary);
        Json list = in ? Json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), nullptr, false) : Json::array();
        in.close();
        if (!list.is_array()) list = Json::array();
        Json kept = Json::array();
        for (const Json& entry : list) {
            if (entry.value("pid", 0) != port_) kept.push_back(entry);
        }
        if (add) {
            const std::string exe = pathToUtf8(engine_ / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe");
            const std::string uproject = pathToUtf8(root_ / pathFromUtf8(project_ + ".uproject"));
            kept.push_back(Json{{"pid", port_}, {"exe", exe}, {"command_line", "\"" + exe + "\" \"" + uproject + "\" -log"}});
        }
        write(processes_, kept.dump());
    }

    SOCKET openListener() const
    {
        SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == INVALID_SOCKET) return listener;
        const BOOL reuse = TRUE;
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(static_cast<u_short>(port_));
        inet_pton(AF_INET, "127.0.0.1", &at.sin_addr);
        if (bind(listener, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0 || listen(listener, 4) != 0) {
            closesocket(listener);
            return INVALID_SOCKET;
        }
        return listener;
    }

    static bool readableWithin(SOCKET target, std::chrono::milliseconds wait)
    {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(target, &readable);
        timeval limit{0, static_cast<long>(wait.count() * 1000)};
        return select(0, &readable, nullptr, nullptr, &limit) > 0;
    }

    static void sendLine(SOCKET target, const Json& message)
    {
        const std::string text = message.dump() + "\n";
        std::size_t at = 0;
        while (at < text.size()) {
            const int sent = send(target, text.data() + at, static_cast<int>(text.size() - at), 0);
            if (sent <= 0) return;
            at += static_cast<std::size_t>(sent);
        }
    }

    // Answers connections until stopped, one at a time.
    void run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            if (!readableWithin(listener_, std::chrono::milliseconds(50))) continue;
            SOCKET channel = accept(listener_, nullptr, nullptr);
            if (channel == INVALID_SOCKET) continue;
            serve(channel, stop);
            closesocket(channel);
        }
    }

    // Reads one request line and answers it.
    void serve(SOCKET channel, std::stop_token stop)
    {
        std::string text;
        char chunk[4096];
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (text.find('\n') == std::string::npos && !stop.stop_requested() && std::chrono::steady_clock::now() < until) {
            if (!readableWithin(channel, std::chrono::milliseconds(50))) continue;
            const int got = recv(channel, chunk, sizeof(chunk), 0);
            if (got <= 0) return;
            text.append(chunk, static_cast<std::size_t>(got));
        }
        const Json request = Json::parse(text.substr(0, text.find('\n')), nullptr, false);
        if (!request.is_object()) return;
        if (request.value("token", std::string()) != token_) {
            ++refused_;
            sendLine(channel, Json{{"type", "error"}, {"code", "bad_token"}, {"message", "The token does not match."}});
            return;
        }
        if (request.value("type", std::string()) == "ping") {
            sendLine(channel, Json{{"type", "pong"}, {"protocol", 1}, {"plugin_version", "0.7.0"}, {"engine_version", "5.9.0"},
                                   {"project_name", project_}, {"project_root", pathToUtf8(root_)}, {"pid", port_}, {"busy", false}});
            return;
        }
        const std::string command = request.value("command", std::string());
        {
            std::lock_guard lock(mutex_);
            lastCommand_ = command;
        }
        ++commands_;
        if (script_) {
            for (const auto& [level, line] : script_(command)) sendLine(channel, Json{{"type", "output"}, {"level", level}, {"text", line}});
        }
        sendLine(channel, Json{{"type", "result"}, {"success", true}, {"result", "None"}});
    }

    int port_;
    std::string project_;
    FakeEditorScript script_;
    std::string token_;
    std::filesystem::path processes_;
    std::filesystem::path root_;
    std::filesystem::path engine_;
    bool started_ = false;
    bool loaded_ = true;
    SOCKET listener_ = INVALID_SOCKET;
    std::mutex mutex_;
    std::string lastCommand_;
    std::atomic<int> commands_{0};
    std::atomic<int> refused_{0};
    std::jthread thread_;
};

}
