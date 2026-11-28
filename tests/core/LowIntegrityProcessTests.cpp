#include "FetchTestSupport.h"

#include <plynth/core/Process.h>

#include <catch2/catch_test_macros.hpp>

#include <aclapi.h>
#include <sddl.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// Runs the probe program and returns its lines.
std::vector<std::string> probe(std::vector<std::string> arguments, bool low, bool endChildren = false,
                               std::vector<std::string> removed = {})
{
    ProcessSpec spec;
    spec.program = PLYNTH_INTEGRITY_PROBE;
    spec.arguments = std::move(arguments);
    spec.lowIntegrity = low;
    spec.endChildren = endChildren;
    spec.removeEnvironment = std::move(removed);
    spec.timeout = std::chrono::seconds(60);
    std::vector<std::string> lines;
    const ProcessResult result = runProcess(spec, [&](std::string_view line) { lines.emplace_back(line); });
    INFO(result.status.message);
    REQUIRE(result.status.ok());
    return lines;
}

// The line that starts with a word, or empty.
std::string lineOf(const std::vector<std::string>& lines, const std::string& start)
{
    for (const std::string& line : lines) {
        if (line.rfind(start, 0) == 0) return line;
    }
    return {};
}

// The integrity level of another process as its relative id, or 0.
unsigned long levelOf(unsigned long pid)
{
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return 0;
    HANDLE token = nullptr;
    unsigned long rid = 0;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        DWORD size = 0;
        GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
        std::vector<char> buffer(size);
        if (GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), size, &size)) {
            const auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer.data());
            rid = *GetSidSubAuthority(label->Label.Sid, *GetSidSubAuthorityCount(label->Label.Sid) - 1);
        }
        CloseHandle(token);
    }
    CloseHandle(process);
    return rid;
}

}

TEST_CASE("a low integrity program writes only to a folder labelled for it", "[core][process][low_integrity]")
{
    plynth::test::IsolatedUser user("li");
    const fs::path labelled = user.tmp.path() / "low";
    plynth::test::requireOk(makeLowIntegrityFolder(labelled));
    const fs::path normal = user.tmp.path() / "profile" / "probe.txt";
    const std::string key = "Software\\PlynthLowProbe" + std::to_string(GetCurrentProcessId());
    const auto lines = probe({"--level", "--write", pathToUtf8(labelled / "probe.txt"), "--write", pathToUtf8(normal), "--reg", key}, true);
    RegDeleteKeyW(HKEY_CURRENT_USER, plynth::test::widenUtf8(key).c_str());
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == "level:1000");
    CHECK(lines[1] == "write:ok");
    CHECK(lines[2] == "write:denied");
    CHECK(lines[3] == "reg:denied");
    CHECK_FALSE(fs::exists(normal));
    CHECK(probe({"--level"}, false).at(0) != "level:1000");
}

TEST_CASE("a program started by a low integrity program is low too, and endChildren ends it", "[core][process][low_integrity]")
{
    const auto ended = probe({"--spawn", "30"}, true, true);
    const std::string child = lineOf(ended, "child:");
    REQUIRE_FALSE(child.empty());
    const unsigned long pid = std::stoul(child.substr(6));
    CHECK_FALSE(plynth::test::processRunning(pid));
    plynth::test::endProcess(pid);

    // Without endChildren runProcess does not wait for the child, and the child still ends soon after. The
    // child is held for five seconds so that waiting would show.
    ProcessSpec spec;
    spec.program = PLYNTH_INTEGRITY_PROBE;
    spec.arguments = {"--spawn", "30", "--level", "--sleep", "1"};
    spec.lowIntegrity = true;
    spec.timeout = std::chrono::seconds(60);
    std::unique_ptr<plynth::test::HoldExit> hold;
    unsigned long second = 0;
    unsigned long secondLevel = 0;
    const auto began = std::chrono::steady_clock::now();
    const ProcessResult result = runProcess(spec, [&](std::string_view line) {
        if (line.rfind("child:", 0) == 0 && !hold) {
            second = std::stoul(std::string(line.substr(6)));
            secondLevel = levelOf(second);
            hold = std::make_unique<plynth::test::HoldExit>(second, std::chrono::seconds(5));
        }
    });
    const auto took = std::chrono::steady_clock::now() - began;
    plynth::test::requireOk(result.status);
    REQUIRE(hold);
    REQUIRE(hold->attached());
    CHECK(secondLevel == 0x1000);
    CHECK(took < std::chrono::seconds(4));
    hold.reset();
    bool gone = false;
    for (int i = 0; i < 100 && !gone; ++i) {
        gone = !plynth::test::processRunning(second);
        if (!gone) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    CHECK(gone);
    plynth::test::endProcess(second);
}

TEST_CASE("the test's hold keeps an ended process from going away until it lets go", "[core][process][test_tool]")
{
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    std::wstring line = plynth::test::widenUtf8(std::string("\"") + PLYNTH_INTEGRITY_PROBE + "\" --sleep 30");
    REQUIRE(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info));
    CloseHandle(info.hThread);
    {
        plynth::test::HoldExit hold(info.dwProcessId, std::chrono::seconds(3));
        REQUIRE(hold.attached());
        TerminateProcess(info.hProcess, 1);
        CHECK(WaitForSingleObject(info.hProcess, 1000) == WAIT_TIMEOUT);
    }
    CHECK(WaitForSingleObject(info.hProcess, 10000) == WAIT_OBJECT_0);
    CloseHandle(info.hProcess);
}

TEST_CASE("with endChildren a child that cannot be ended for a minute gives CannotRead", "[core][process][end_children]")
{
    ProcessSpec spec;
    spec.program = PLYNTH_INTEGRITY_PROBE;
    spec.arguments = {"--spawn", "120", "--sleep", "1"};
    spec.endChildren = true;
    spec.timeout = std::chrono::seconds(300);
    std::unique_ptr<plynth::test::HoldExit> hold;
    unsigned long child = 0;
    const auto began = std::chrono::steady_clock::now();
    const ProcessResult result = runProcess(spec, [&](std::string_view line) {
        if (line.rfind("child:", 0) == 0 && !hold) {
            child = std::stoul(std::string(line.substr(6)));
            hold = std::make_unique<plynth::test::HoldExit>(child, std::chrono::seconds(75));
        }
    });
    const auto took = std::chrono::steady_clock::now() - began;
    REQUIRE(hold);
    REQUIRE(hold->attached());
    CHECK(result.status.code == ErrorCode::CannotRead);
    CHECK(result.status.message == "Programs that the program started could not all be ended.");
    CHECK(took >= std::chrono::seconds(55));
    CHECK(took < std::chrono::seconds(75));
    hold.reset();
    plynth::test::endProcess(child);
}

TEST_CASE("removeEnvironment takes variables out by name, ignoring case", "[core][process]")
{
    const plynth::test::ScopedEnv a("PlynthRemoveMe", "secret");
    const plynth::test::ScopedEnv b("PLYNTH_KEEP_ME", "kept");
    const auto lines = probe({"--env", "PLYNTHREMOVEME", "--env", "PLYNTH_KEEP_ME"}, false, false, {"plynthremoveme"});
    CHECK(lines.at(0) == "env:PLYNTHREMOVEME=<unset>");
    CHECK(lines.at(1) == "env:PLYNTH_KEEP_ME=kept");
}

namespace {

const char* const kNotSetUp = "Plynth's fetch folder is not set up as expected. Delete it and try again.";

// Makes a folder with an explicit medium integrity label, which is not the low one a fetch folder needs.
// The label is given as the folder is made, because changing it later needs a right some drives do not give.
bool makeMediumFolder(const fs::path& folder)
{
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"S:(ML;OICI;NW;;;ME)", SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const BOOL made = CreateDirectoryW(folder.c_str(), &attributes);
    LocalFree(descriptor);
    if (!made) return false;
    // Read back, so the test never runs on a folder that silently got no label at all.
    PACL sacl = nullptr;
    PSECURITY_DESCRIPTOR read = nullptr;
    std::wstring name = folder.wstring();
    if (GetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, &sacl,
                              &read) != ERROR_SUCCESS) {
        return false;
    }
    bool medium = false;
    void* ace = nullptr;
    if (sacl && sacl->AceCount == 1 && GetAce(sacl, 0, &ace) &&
        static_cast<ACE_HEADER*>(ace)->AceType == SYSTEM_MANDATORY_LABEL_ACE_TYPE) {
        const PSID sid = &static_cast<SYSTEM_MANDATORY_LABEL_ACE*>(ace)->SidStart;
        medium = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1) == SECURITY_MANDATORY_MEDIUM_RID;
    }
    LocalFree(read);
    return medium;
}

// Makes a folder that only this user may use, with every right except taking ownership, which changing
// a label needs. Some drives give folders no more than that.
bool makeFolderWithoutOwnership(const fs::path& folder)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> buffer(size);
    LPWSTR sidText = nullptr;
    const bool named = size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size) &&
                       ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &sidText);
    CloseHandle(token);
    if (!named) return false;
    const std::wstring sddl = L"D:P(A;OICI;0x1701FF;;;" + std::wstring(sidText) + L")";
    LocalFree(sidText);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return false;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const BOOL made = CreateDirectoryW(folder.c_str(), &attributes);
    LocalFree(descriptor);
    return made != FALSE;
}

// Says whether a folder's permissions are its own and not taken from the folder above it.
bool permissionsProtected(const fs::path& folder)
{
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PACL dacl = nullptr;
    std::wstring name = folder.wstring();
    if (GetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr,
                              &descriptor) != ERROR_SUCCESS) {
        return false;
    }
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    const bool isProtected = GetSecurityDescriptorControl(descriptor, &control, &revision) && (control & SE_DACL_PROTECTED);
    LocalFree(descriptor);
    return isProtected;
}

// Whether a low integrity program can write a file in a folder.
bool lowCanWrite(const fs::path& folder)
{
    const auto lines = probe({"--write", pathToUtf8(folder / "probe.txt")}, true);
    return lines.at(0) == "write:ok";
}

}

TEST_CASE("checkLowIntegrityFolder accepts a kept folder whose client folder low programs wrote", "[core][process][check_folder]")
{
    plynth::test::TempDir tmp("ck");
    const fs::path folder = tmp.path() / "fetch";
    plynth::test::requireOk(makeLowIntegrityFolder(folder));
    fs::create_directories(folder / "client" / "bin");
    REQUIRE(lowCanWrite(folder / "client" / "bin"));
    plynth::test::requireOk(checkLowIntegrityFolder(folder));
    CHECK(lowCanWrite(folder / "client"));
}

TEST_CASE("checkLowIntegrityFolder refuses a folder with another label and changes nothing", "[core][process][check_folder]")
{
    plynth::test::TempDir tmp("cm");
    const fs::path folder = tmp.path() / "fetch";
    REQUIRE(makeMediumFolder(folder));
    fs::create_directories(folder / "client");
    const Status status = checkLowIntegrityFolder(folder);
    CHECK(status.code == ErrorCode::CannotWrite);
    CHECK(status.message == kNotSetUp);
    CHECK_FALSE(lowCanWrite(folder));
}

TEST_CASE("checkLowIntegrityFolder refuses a junction in the folder's place", "[core][process][check_folder]")
{
    plynth::test::TempDir tmp("cj");
    const fs::path target = tmp.path() / "target";
    plynth::test::requireOk(makeLowIntegrityFolder(target));
    const fs::path folder = tmp.path() / "fetch";
    REQUIRE(plynth::test::makeJunction(folder, target));
    const Status status = checkLowIntegrityFolder(folder);
    CHECK(status.code == ErrorCode::CannotWrite);
    CHECK(status.message == kNotSetUp);
    CHECK(status.message.find(pathToUtf8(folder)) == std::string::npos);
    RemoveDirectoryW(folder.c_str());
}

TEST_CASE("checkLowIntegrityFolder refuses an older empty folder without a label and does not label it", "[core][process][check_folder]")
{
    plynth::test::TempDir tmp("ce");
    const fs::path folder = tmp.path() / "fetch";
    fs::create_directories(folder);
    const Status status = checkLowIntegrityFolder(folder);
    CHECK(status.code == ErrorCode::CannotWrite);
    CHECK(status.message == kNotSetUp);
    CHECK_FALSE(lowCanWrite(folder));
    CHECK(checkLowIntegrityFolder(tmp.path() / "missing").code == ErrorCode::NotFound);
}

TEST_CASE("makeLowIntegrityFolder makes an empty folder again when its label cannot be changed", "[core][process][check_folder]")
{
    plynth::test::TempDir tmp("cw");
    const fs::path folder = tmp.path() / "fetch";
    REQUIRE(makeFolderWithoutOwnership(folder));
    REQUIRE(permissionsProtected(folder));
    const HANDLE owning = CreateFileW(folder.c_str(), WRITE_OWNER, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (owning != INVALID_HANDLE_VALUE) {
        CloseHandle(owning);
        SKIP("this account may take ownership of any folder, so the label is never refused");
    }
    plynth::test::requireOk(makeLowIntegrityFolder(folder));
    plynth::test::requireOk(checkLowIntegrityFolder(folder));
    CHECK_FALSE(permissionsProtected(folder));
    CHECK(lowCanWrite(folder));

    const fs::path full = tmp.path() / "full";
    REQUIRE(makeFolderWithoutOwnership(full));
    plynth::test::writeBytes(full / "keep.txt", "keep");
    CHECK(makeLowIntegrityFolder(full).code == ErrorCode::CannotWrite);
    CHECK(plynth::test::readTextFile(full / "keep.txt") == "keep");
    CHECK(permissionsProtected(full));
}

// S-R 7, real Blender, hidden. Run alone on the owner's PC with PLYNTH_TEST_BLENDER naming blender.exe:
//   plynth_core_tests "[s_r_7]"
TEST_CASE("Blender in background works at low integrity and writes only its labelled folder", "[.blender][s_r_7]")
{
    char* value = nullptr;
    std::size_t size = 0;
    _dupenv_s(&value, &size, "PLYNTH_TEST_BLENDER");
    const std::string blender = value ? value : "";
    free(value);
    if (blender.empty()) SKIP("set PLYNTH_TEST_BLENDER to blender.exe");

    plynth::test::IsolatedUser user("sr");
    const fs::path low = user.tmp.path() / "low";
    plynth::test::requireOk(makeLowIntegrityFolder(low));
    const fs::path outside = user.tmp.path() / "profile" / "outside.txt";
    const fs::path script = fs::path(PLYNTH_SOURCE_DIR) / "blender" / "tests" / "scratch" / "sr7_low_integrity.py";

    ProcessSpec spec;
    spec.program = pathFromUtf8(blender);
    spec.arguments = {"-b", "-t", "6", "--offline-mode", "--factory-startup", "-noaudio", "--python-exit-code", "3",
                      "--python", pathToUtf8(script), "--", pathToUtf8(low), pathToUtf8(outside), PLYNTH_FAKE_STORE_HELPER};
    // Every folder a variable names is made before the start, inside the labelled folder so it carries its
    // label: a program that finds its TEMP missing may stop at once, which would hide what is tested.
    const auto give = [&](const char* name, const fs::path& folder) {
        fs::create_directories(folder);
        spec.environment.emplace_back(name, pathToUtf8(folder));
    };
    for (const char* name : {"BLENDER_USER_RESOURCES", "BLENDER_USER_CONFIG", "BLENDER_USER_SCRIPTS",
                             "BLENDER_USER_EXTENSIONS", "BLENDER_USER_DATAFILES"}) {
        give(name, low / name);
    }
    give("TEMP", low / "tmp");
    give("TMP", low / "tmp");
    give("HOME", low / "home");
    REQUIRE(lowCanWrite(low / "tmp"));
    spec.lowIntegrity = true;
    spec.endChildren = true;
    spec.timeout = std::chrono::seconds(120);
    std::vector<std::string> lines;
    const ProcessResult result = runProcess(spec, [&](std::string_view line) { lines.emplace_back(line); });
    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    INFO(all);

    // The tray icon is not required: its outcome is only printed. The helper must answer after it, take one
    // fake download to its end, and be gone once the job has ended.
    const std::vector<std::string> expected = {"SR7 python: ok", "SR7 inside: ok", "SR7 outside: denied", "SR7 socket: ok",
                                               "SR7 helper: ok", "SR7 after icon: ok", "SR7 download: ok"};
    const std::string icon = lineOf(lines, "SR7 icon: ");
    const std::string pidLine = lineOf(lines, "SR7 helper pid: ");
    const unsigned long helperPid = pidLine.empty() ? 0 : std::stoul(pidLine.substr(16));
    const bool helperGone = helperPid != 0 && !plynth::test::processRunning(helperPid);
    WARN("SR7 tray icon outcome: " << (icon.empty() ? std::string("not printed") : icon.substr(10)));
    bool passed = result.status.ok() && result.exitCode == 0 && !fs::exists(outside) && !icon.empty() && helperGone;
    for (const std::string& want : expected) passed = passed && lineOf(lines, want.substr(0, want.find(':') + 1)) == want;
    if (!passed) {
        // The labelled folder is copied out of the test's folder, which is removed when the test ends, so the
        // helper's log, stderr and files can be read afterwards.
        const fs::path kept = user.tmp.path().parent_path() / ("plynth-sr7-kept-" + std::to_string(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(kept, ec);
        fs::copy(low, kept, fs::copy_options::recursive, ec);
        WARN("SR7 kept the labelled folder at " << pathToUtf8(kept) << (ec ? ", copy incomplete: " + ec.message() : std::string()));
    }

    INFO(result.status.message);
    REQUIRE(result.status.ok());
    CHECK(result.exitCode == 0);
    for (const std::string& want : expected) CHECK(lineOf(lines, want.substr(0, want.find(':') + 1)) == want);
    CHECK_FALSE(fs::exists(outside));
    CHECK_FALSE(icon.empty());
    REQUIRE(helperPid != 0);
    if (!helperGone) plynth::test::endProcess(helperPid);
    CHECK(helperGone);
}
