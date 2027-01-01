#pragma once

#include "Status.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Talking to a running Unreal Editor through the Plynth Link plugin (issue 337). Nothing but the plugin is needed in
// the project: no remote execution, no multicast. Windows sockets, no extra library.
//
// Finding editors: every running UnrealEditor.exe. Its command line names the .uproject it has open, and the engine
// folder around the program has Engine/Build/Build.version with the engine version. An editor whose project holds
// Saved/PlynthLink/link.json with that editor's process id has the plugin loaded; the file gives the port and the
// token of the session:
//   {"format": "plynth-link-connection", "version": 1, "pid": 1234, "port": 6790, "token": "<64 hex>",
//    "protocol": 1, "plugin_version": "0.7.0", "engine_version": "5.9.0"}
// Connection: TCP to 127.0.0.1:<port> (the plugin listens on 127.0.0.1 only and refuses any other peer). One UTF-8 JSON
// object per line, at most kUnrealMaxMessageBytes. Every request carries "token"; a wrong one is answered with
// {"type": "error", "code": "bad_token", "message"} and the connection is closed.
//   {"type": "ping", "token"} -> {"type": "pong", "protocol", "plugin_version", "engine_version", "project_name",
//                                 "project_root", "pid", "busy"}
//   {"type": "python", "token", "mode": "ExecuteFile" | "ExecuteStatement" | "EvaluateStatement", "command"}
//        -> any number of {"type": "output", "level": "Info" | "Warning" | "Error", "text"} while it runs, then
//           {"type": "result", "success": bool, "result": <text>}
//   While a command runs, another request gets {"type": "error", "code": "busy", "message"}.

inline constexpr std::size_t kUnrealMaxMessageBytes = 4 * 1024 * 1024;
inline constexpr std::string_view kUnrealLinkFileFormat = "plynth-link-connection";
inline constexpr int kUnrealLinkFileVersion = 1;

// For tests and screenshots only: a JSON file with the editor processes to use instead of the real process list,
// [{"pid": 7001, "exe": "<path of UnrealEditor.exe>", "command_line": "<its command line>"}, ...].
inline constexpr std::string_view kUnrealProcessesVariable = "PLYNTH_UNREAL_PROCESSES";

// One running editor program.
struct UnrealProcess {
    unsigned long pid = 0;
    std::filesystem::path exe;
    std::wstring commandLine;
};

// The running UnrealEditor.exe programs, or the ones the kUnrealProcessesVariable file lists.
std::vector<UnrealProcess> runningUnrealProcesses();

// The .uproject a command line opens: the first argument after the program that ends in .uproject. Empty when none.
std::filesystem::path uprojectFromCommandLine(std::wstring_view commandLine);

// The engine version of an editor program, "5.9.0", from Engine/Build/Build.version of its engine. Empty when unknown.
std::string engineVersionOfEditor(const std::filesystem::path& exe);

// What Saved/PlynthLink/link.json of a project says. NotFound when there is none, BadFile when it is broken.
struct UnrealLinkFile {
    Status status;
    unsigned long pid = 0;
    int port = 0;
    std::string token;
};
UnrealLinkFile readUnrealLinkFile(const std::filesystem::path& projectRoot);

// One running editor with a project.
struct UnrealEditorNode {
    std::string nodeId;               // the editor's process id as text
    std::string user;
    std::string machine;
    std::string engineVersion;        // for example "5.9.0"
    std::filesystem::path engineRoot;
    std::filesystem::path projectRoot;
    std::string projectName;
    // The Plynth Link session; port 0 when the plugin is not loaded in this editor.
    int port = 0;
    std::string token;
    int protocol = 0;                 // the link bundle version the loaded plugin reads
    std::string pluginVersion;

    bool operator==(const UnrealEditorNode&) const = default;
};

// The editors of a process list: each with a .uproject on its command line, with the session of its link.json when
// the file names that process. Nothing is asked over the network.
std::vector<UnrealEditorNode> unrealEditorsFromProcesses(const std::vector<UnrealProcess>& processes);

struct UnrealDiscovery {
    Status status; // ok also when none is open; Cancelled with what was found until then
    std::vector<UnrealEditorNode> editors;
};

// The open editors with a project. Each one with a link.json is asked over its connection, waiting at most wait;
// one that does not answer counts as not having the plugin loaded. Blocks.
UnrealDiscovery findUnrealEditors(std::chrono::milliseconds wait, std::stop_token stop = {});

// Asks one editor's plugin for its pong and fills protocol and pluginVersion. EngineNotFound when the node has no
// session or nothing answers, EngineFailed for a refusal or a broken answer.
Status pingUnrealEditor(UnrealEditorNode& editor, std::chrono::milliseconds wait, std::stop_token stop = {});

// How the editor runs a command. ExecuteFile runs a .py file; the command is the quoted file path followed by its
// quoted arguments.
enum class UnrealExecMode { ExecuteFile, ExecuteStatement, EvaluateStatement };

std::string_view unrealExecModeName(UnrealExecMode mode);

struct UnrealCommandResult {
    // Ok when the editor answered, whatever success says. EngineNotFound when the node has no session or could not be
    // reached, EngineFailed when the plugin refused (wrong token, busy), the connection broke, an answer was larger
    // than kUnrealMaxMessageBytes or not readable, or no result came within the timeout, Cancelled.
    Status status;
    bool success = false;            // the editor's own answer
    std::string result;
    std::vector<std::string> output; // each output line as "<Level>: <text>"
};

// Runs one Python command in the editor through its plugin and reads the output lines as they come, then the result.
// onOutput, when given, gets every output line as it arrives. Blocks.
UnrealCommandResult runUnrealCommand(const UnrealEditorNode& editor, std::string_view command, UnrealExecMode mode,
                                     std::chrono::seconds timeout, std::stop_token stop = {},
                                     const std::function<void(const std::string&)>& onOutput = {});

}
