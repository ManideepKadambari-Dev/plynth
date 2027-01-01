#include "plynth/core/UnrealConnection.h"
#include "plynth/core/ProjectFiles.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr milliseconds kSlice{100};
constexpr std::size_t kReceiveChunk = 8192;
constexpr const wchar_t* kEditorProgram = L"unrealeditor.exe";

// Starts Windows sockets for one call and stops them again at the end.
struct WinsockSession {
    bool ok = false;
    WinsockSession()
    {
        WSADATA data{};
        ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WinsockSession()
    {
        if (ok) WSACleanup();
    }
    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;
};

// Owns one socket and closes it when it goes away.
class Socket {
public:
    explicit Socket(SOCKET handle = INVALID_SOCKET) : socket_(handle) {}
    ~Socket() { reset(); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    SOCKET get() const { return socket_; }
    // Closes the socket it holds and takes another.
    void reset(SOCKET handle = INVALID_SOCKET)
    {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        socket_ = handle;
    }
    SOCKET release() { return std::exchange(socket_, INVALID_SOCKET); }

private:
    SOCKET socket_;
};

// Owns a Windows handle.
struct Handle {
    HANDLE h = nullptr;
    explicit Handle(HANDLE handle) : h(handle) {}
    ~Handle()
    {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

std::string readFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::wstring lowered(std::wstring text)
{
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

std::wstring widen(const std::string& text)
{
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

// The command line of another process, through the ProcessCommandLineInformation class of NtQueryInformationProcess
// (Windows 8.1 and later). Empty when it cannot be read.
std::wstring commandLineOf(HANDLE process)
{
    using Query = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static const auto query = reinterpret_cast<Query>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    if (!query) return {};
    constexpr ULONG kCommandLineInformation = 60;
    struct Text {
        USHORT length;
        USHORT maximum;
        PWSTR buffer;
    };
    ULONG size = 0;
    query(process, kCommandLineInformation, nullptr, 0, &size);
    if (size < sizeof(Text) || size > 1024 * 1024) return {};
    std::vector<unsigned char> buffer(size);
    if (query(process, kCommandLineInformation, buffer.data(), size, &size) < 0) return {};
    const auto* text = reinterpret_cast<const Text*>(buffer.data());
    if (!text->buffer) return {};
    return std::wstring(text->buffer, text->length / sizeof(wchar_t));
}

// The processes the test file lists, for kUnrealProcessesVariable.
std::vector<UnrealProcess> processesFromFile(const fs::path& file)
{
    std::vector<UnrealProcess> out;
    const Json list = Json::parse(readFile(file), nullptr, false);
    if (!list.is_array()) return out;
    for (const Json& entry : list) {
        if (!entry.is_object()) continue;
        UnrealProcess process;
        process.pid = entry.value("pid", 0UL);
        process.exe = pathFromUtf8(entry.value("exe", std::string()));
        process.commandLine = widen(entry.value("command_line", std::string()));
        out.push_back(std::move(process));
    }
    return out;
}

bool sendAll(const Socket& channel, const std::string& text)
{
    std::size_t at = 0;
    while (at < text.size()) {
        const int sent = send(channel.get(), text.data() + at, static_cast<int>(text.size() - at), 0);
        if (sent == SOCKET_ERROR || sent == 0) return false;
        at += static_cast<std::size_t>(sent);
    }
    return true;
}

int waitReadable(const Socket& target, milliseconds wait)
{
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(target.get(), &readable);
    const long long ms = std::max<long long>(0, wait.count());
    timeval limit{static_cast<long>(ms / 1000), static_cast<long>((ms % 1000) * 1000)};
    const int ready = select(0, &readable, nullptr, nullptr, &limit);
    if (ready == SOCKET_ERROR) return -1;
    return ready > 0 ? 1 : 0;
}

// Connects to the plugin of one editor on 127.0.0.1, waiting at most wait.
Status connectTo(const UnrealEditorNode& editor, milliseconds wait, Socket& out)
{
    if (editor.port <= 0 || editor.port > 65535 || editor.token.empty()) {
        return fail(ErrorCode::EngineNotFound, "Plynth Link is not loaded in the Unreal editor of " + editor.projectName + ".");
    }
    Socket channel(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (channel.get() == INVALID_SOCKET) return fail(ErrorCode::NetworkFailed, "A socket could not be opened.");
    u_long nonBlocking = 1;
    ioctlsocket(channel.get(), FIONBIO, &nonBlocking);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<u_short>(editor.port));
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    connect(channel.get(), reinterpret_cast<const sockaddr*>(&to), sizeof(to));
    fd_set writable;
    fd_set failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(channel.get(), &writable);
    FD_SET(channel.get(), &failed);
    const long long ms = std::max<long long>(1, wait.count());
    timeval limit{static_cast<long>(ms / 1000), static_cast<long>((ms % 1000) * 1000)};
    if (select(0, nullptr, &writable, &failed, &limit) <= 0 || FD_ISSET(channel.get(), &failed)) {
        return fail(ErrorCode::EngineNotFound, "Plynth Link in the Unreal editor of " + editor.projectName + " did not answer.");
    }
    u_long blocking = 0;
    ioctlsocket(channel.get(), FIONBIO, &blocking);
    out.reset(channel.release());
    return {};
}

// Reads lines from a connection, one JSON object each.
class LineReader {
public:
    explicit LineReader(const Socket& channel) : channel_(channel) {}

    // The next message, or a failed status. Gives up at deadline or when stop is asked.
    Status next(Json& out, Clock::time_point deadline, std::stop_token stop, const std::string& timeoutMessage)
    {
        std::array<char, kReceiveChunk> chunk{};
        while (true) {
            const std::size_t end = buffer_.find('\n');
            if (end != std::string::npos) {
                const std::string line = buffer_.substr(0, end);
                buffer_.erase(0, end + 1);
                out = Json::parse(line, nullptr, false);
                if (!out.is_object() || !out.contains("type") || !out["type"].is_string()) {
                    return fail(ErrorCode::EngineFailed, "Plynth Link sent an answer that is not readable.");
                }
                return {};
            }
            if (buffer_.size() > kUnrealMaxMessageBytes) {
                return fail(ErrorCode::EngineFailed, "An answer of Plynth Link is larger than " +
                                                         std::to_string(kUnrealMaxMessageBytes / (1024 * 1024)) + " MB, so it was not read.");
            }
            if (stop.stop_requested()) return fail(ErrorCode::Cancelled, "The command to the Unreal editor was stopped.");
            if (Clock::now() >= deadline) return fail(ErrorCode::EngineFailed, timeoutMessage);
            const auto left = std::chrono::duration_cast<milliseconds>(deadline - Clock::now());
            const int ready = waitReadable(channel_, std::clamp(left, milliseconds{1}, kSlice));
            if (ready < 0) return fail(ErrorCode::EngineFailed, "The connection to the Unreal editor broke.");
            if (ready == 0) continue;
            const int got = recv(channel_.get(), chunk.data(), static_cast<int>(chunk.size()), 0);
            if (got == 0) return fail(ErrorCode::EngineFailed, "The Unreal editor closed the connection before it answered.");
            if (got < 0) return fail(ErrorCode::EngineFailed, "The connection to the Unreal editor broke.");
            buffer_.append(chunk.data(), static_cast<std::size_t>(got));
        }
    }

private:
    const Socket& channel_;
    std::string buffer_;
};

// A refusal of the plugin in plain words.
Status refusal(const Json& message)
{
    const std::string code = message.value("code", std::string());
    if (code == "bad_token") {
        return fail(ErrorCode::EngineFailed, "Plynth Link refused the connection because the session token did not match. Send again.");
    }
    if (code == "busy") return fail(ErrorCode::EngineFailed, "Plynth Link is busy with another command. Wait for it to end, then send again.");
    return fail(ErrorCode::EngineFailed, "Plynth Link refused the command: " + message.value("message", code));
}

std::string secondsText(long long seconds)
{
    return std::to_string(seconds) + (seconds == 1 ? " second" : " seconds");
}

}

std::vector<UnrealProcess> runningUnrealProcesses()
{
    std::vector<UnrealProcess> out;
    std::array<wchar_t, 1024> variable{};
    const std::wstring name(kUnrealProcessesVariable.begin(), kUnrealProcessesVariable.end());
    const DWORD length = GetEnvironmentVariableW(name.c_str(), variable.data(), static_cast<DWORD>(variable.size()));
    if (length > 0 && length < variable.size()) return processesFromFile(fs::path(std::wstring(variable.data(), length)));

    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snapshot.h == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot.h, &entry); more; more = Process32NextW(snapshot.h, &entry)) {
        if (lowered(entry.szExeFile) != kEditorProgram) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        if (!process.h) continue;
        std::array<wchar_t, 4096> image{};
        DWORD imageSize = static_cast<DWORD>(image.size());
        UnrealProcess found;
        found.pid = entry.th32ProcessID;
        if (QueryFullProcessImageNameW(process.h, 0, image.data(), &imageSize)) found.exe = fs::path(std::wstring(image.data(), imageSize));
        found.commandLine = commandLineOf(process.h);
        out.push_back(std::move(found));
    }
    return out;
}

fs::path uprojectFromCommandLine(std::wstring_view line)
{
    std::vector<std::wstring> args;
    std::wstring current;
    bool quoted = false;
    bool any = false;
    for (const wchar_t c : line) {
        if (c == L'"') {
            quoted = !quoted;
            any = true;
        } else if ((c == L' ' || c == L'\t') && !quoted) {
            if (any) args.push_back(std::move(current));
            current.clear();
            any = false;
        } else {
            current += c;
            any = true;
        }
    }
    if (any) args.push_back(std::move(current));
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::wstring low = lowered(args[i]);
        if (low.size() > 9 && low.ends_with(L".uproject")) return fs::path(args[i]).lexically_normal();
    }
    return {};
}

std::string engineVersionOfEditor(const fs::path& exe)
{
    const fs::path root = exe.parent_path().parent_path().parent_path().parent_path();
    const Json info = Json::parse(readFile(root / "Engine" / "Build" / "Build.version"), nullptr, false);
    if (!info.is_object() || !info.contains("MajorVersion") || !info.contains("MinorVersion")) return {};
    const auto number = [&](const char* key) {
        return info.contains(key) && info[key].is_number_integer() ? std::to_string(info[key].get<int>()) : std::string("0");
    };
    return number("MajorVersion") + "." + number("MinorVersion") + "." + number("PatchVersion");
}

UnrealLinkFile readUnrealLinkFile(const fs::path& projectRoot)
{
    UnrealLinkFile out;
    const fs::path file = projectRoot / "Saved" / "PlynthLink" / "link.json";
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        out.status = fail(ErrorCode::NotFound, "Plynth Link is not running in this project.");
        return out;
    }
    const Json json = Json::parse(readFile(file), nullptr, false);
    if (!json.is_object() || json.value("format", std::string()) != kUnrealLinkFileFormat || !json.contains("port") ||
        !json["port"].is_number_integer() || !json.contains("token") || !json["token"].is_string() || !json.contains("pid") ||
        !json["pid"].is_number_integer()) {
        out.status = fail(ErrorCode::BadFile, "The file " + pathToUtf8(file) + " is not a Plynth Link connection file.");
        return out;
    }
    out.pid = json["pid"].get<unsigned long>();
    out.port = json["port"].get<int>();
    out.token = json["token"].get<std::string>();
    return out;
}

std::vector<UnrealEditorNode> unrealEditorsFromProcesses(const std::vector<UnrealProcess>& processes)
{
    std::vector<UnrealEditorNode> out;
    for (const UnrealProcess& process : processes) {
        const fs::path uproject = uprojectFromCommandLine(process.commandLine);
        if (uproject.empty()) continue;
        UnrealEditorNode node;
        node.nodeId = std::to_string(process.pid);
        node.engineVersion = engineVersionOfEditor(process.exe);
        if (!process.exe.empty()) node.engineRoot = process.exe.parent_path().parent_path().parent_path().parent_path();
        node.projectRoot = uproject.parent_path();
        node.projectName = pathToUtf8(uproject.stem());
        const UnrealLinkFile link = readUnrealLinkFile(node.projectRoot);
        if (link.status.ok() && link.pid == process.pid) {
            node.port = link.port;
            node.token = link.token;
        }
        out.push_back(std::move(node));
    }
    return out;
}

Status pingUnrealEditor(UnrealEditorNode& editor, std::chrono::milliseconds wait, std::stop_token stop)
{
    WinsockSession winsock;
    if (!winsock.ok) return fail(ErrorCode::NetworkFailed, "Windows sockets could not be started.");
    const auto deadline = Clock::now() + wait;
    Socket channel;
    if (Status status = connectTo(editor, wait, channel); !status.ok()) return status;
    if (!sendAll(channel, Json{{"type", "ping"}, {"token", editor.token}}.dump() + "\n")) {
        return fail(ErrorCode::EngineFailed, "The connection to the Unreal editor broke.");
    }
    LineReader reader(channel);
    Json answer;
    if (Status status = reader.next(answer, deadline, stop, "Plynth Link did not answer."); !status.ok()) return status;
    if (answer["type"] == "error") return refusal(answer);
    if (answer["type"] != "pong" || !answer.contains("protocol") || !answer["protocol"].is_number_integer()) {
        return fail(ErrorCode::EngineFailed, "Plynth Link sent an answer that is not readable.");
    }
    editor.protocol = answer["protocol"].get<int>();
    editor.pluginVersion = answer.value("plugin_version", std::string());
    if (answer.contains("engine_version") && answer["engine_version"].is_string() && editor.engineVersion.empty()) {
        editor.engineVersion = answer["engine_version"].get<std::string>();
    }
    return {};
}

UnrealDiscovery findUnrealEditors(std::chrono::milliseconds wait, std::stop_token stop)
{
    UnrealDiscovery out;
    out.editors = unrealEditorsFromProcesses(runningUnrealProcesses());
    for (UnrealEditorNode& editor : out.editors) {
        if (stop.stop_requested()) {
            out.status = fail(ErrorCode::Cancelled, "Looking for Unreal editors was stopped.");
            return out;
        }
        if (editor.port == 0) continue;
        if (!pingUnrealEditor(editor, std::min(wait, milliseconds{3000}), stop).ok()) {
            editor.port = 0;
            editor.token.clear();
        }
    }
    return out;
}

std::string_view unrealExecModeName(UnrealExecMode mode)
{
    switch (mode) {
    case UnrealExecMode::ExecuteFile: return "ExecuteFile";
    case UnrealExecMode::ExecuteStatement: return "ExecuteStatement";
    case UnrealExecMode::EvaluateStatement: return "EvaluateStatement";
    }
    return "ExecuteFile";
}

UnrealCommandResult runUnrealCommand(const UnrealEditorNode& editor, std::string_view command, UnrealExecMode mode,
                                     std::chrono::seconds timeout, std::stop_token stop,
                                     const std::function<void(const std::string&)>& onOutput)
{
    UnrealCommandResult out;
    WinsockSession winsock;
    if (!winsock.ok) {
        out.status = fail(ErrorCode::NetworkFailed, "Windows sockets could not be started.");
        return out;
    }
    Socket channel;
    out.status = connectTo(editor, milliseconds{5000}, channel);
    if (!out.status.ok()) return out;
    const Json request = {{"type", "python"}, {"token", editor.token}, {"mode", std::string(unrealExecModeName(mode))},
                          {"command", std::string(command)}};
    if (!sendAll(channel, request.dump() + "\n")) {
        out.status = fail(ErrorCode::EngineFailed, "The connection to the Unreal editor broke.");
        return out;
    }
    const auto deadline = Clock::now() + timeout;
    const std::string late = "The Unreal editor gave no answer within " + secondsText(timeout.count()) + ".";
    LineReader reader(channel);
    while (true) {
        Json message;
        out.status = reader.next(message, deadline, stop, late);
        if (!out.status.ok()) return out;
        const std::string type = message["type"].get<std::string>();
        if (type == "output") {
            const std::string line = message.value("level", std::string("Info")) + ": " + message.value("text", std::string());
            out.output.push_back(line);
            if (onOutput) onOutput(line);
        } else if (type == "result") {
            if (!message.contains("success") || !message["success"].is_boolean()) {
                out.status = fail(ErrorCode::EngineFailed, "Plynth Link sent a result that is not readable.");
                return out;
            }
            out.success = message["success"].get<bool>();
            out.result = message.value("result", std::string());
            return out;
        } else if (type == "error") {
            out.status = refusal(message);
            return out;
        }
    }
}

}
