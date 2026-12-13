#include "FileIo.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectLock.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;
using plynth::test::TempDir;
using plynth::test::readTextFile;
using plynth::test::requireOk;

namespace {

// Counts the leftover temporary files in a folder.
int countTmp(const fs::path& folder)
{
    int n = 0;
    for (const auto& entry : fs::directory_iterator(folder)) {
        if (entry.path().extension() == ".tmp") ++n;
    }
    return n;
}

// A project folder with the files a project needs.
fs::path makeProject(const TempDir& tmp)
{
    Project project = makeNewProject();
    const fs::path folder = tmp.path() / "p";
    requireOk(saveProject(project, folder, {}));
    return folder;
}

}

TEST_CASE("several threads writing one file never share a temporary and never fail", "[core][fileio]") {
    const TempDir dir("fileio-threads");
    const fs::path file = dir.path() / "shared.json";
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            const std::string text = std::string(20000, static_cast<char>('a' + t)) + "\n";
            for (int i = 0; i < 60; ++i) {
                if (!fileio::writeAtomic(file, text).ok()) ++failures;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    CHECK(failures == 0);
    const std::string content = readTextFile(file);
    REQUIRE(content.size() == 20001);
    CHECK(content.find_first_not_of(content[0]) == 20000);
    CHECK(countTmp(dir.path()) == 0);
}

TEST_CASE("two temporaries for the same file have different names", "[core][fileio]") {
    const TempDir dir("fileio-names");
    fs::path a;
    fs::path b;
    requireOk(fileio::writeTemp(dir.path() / "x.json", "one", a));
    requireOk(fileio::writeTemp(dir.path() / "x.json", "two", b));
    CHECK(a != b);
    CHECK(a.extension() == ".tmp");
    CHECK(readTextFile(a) == "one");
    CHECK(readTextFile(b) == "two");
}

TEST_CASE("a write to a file another program holds open fails and leaves the old file and no temporary", "[core][fileio]") {
    const TempDir dir("fileio-held");
    const fs::path file = dir.path() / "held.json";
    requireOk(fileio::writeAtomic(file, "old"));
    const HANDLE holder = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(holder != INVALID_HANDLE_VALUE);
    const Status status = fileio::writeAtomic(file, "new");
    CloseHandle(holder);
    CHECK_FALSE(status.ok());
    CHECK(readTextFile(file) == "old");
    CHECK(countTmp(dir.path()) == 0);
}

TEST_CASE("the project write lock makes two threads take turns", "[core][fileio][lock]") {
    const TempDir dir("lock-turns");
    const fs::path counter = dir.path() / "counter.txt";
    requireOk(fileio::writeAtomic(counter, "0"));
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 2; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 40; ++i) {
                const ProjectWriteLock hold(dir.path());
                if (!hold.status().ok()) {
                    ++failures;
                    continue;
                }
                const int value = std::stoi(readTextFile(counter));
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (!fileio::writeAtomic(counter, std::to_string(value + 1)).ok()) ++failures;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    CHECK(failures == 0);
    CHECK(std::stoi(readTextFile(counter)) == 80);
    CHECK_FALSE(fs::exists(dir.path() / kProjectWriteLockFileName));
}

TEST_CASE("a second holder gives up with locked after its wait, and the same thread may take it again", "[core][fileio][lock]") {
    const TempDir dir("lock-wait");
    const ProjectWriteLock outer(dir.path());
    REQUIRE(outer.status().ok());
    {
        const ProjectWriteLock inner(dir.path());
        CHECK(inner.status().ok());
    }
    // The inner holder going away must not free the outer lock.
    Status other;
    std::thread([&] {
        const ProjectWriteLock blocked(dir.path(), std::chrono::milliseconds(150));
        other = blocked.status();
    }).join();
    CHECK(other.code == ErrorCode::Locked);
}

TEST_CASE("a lock left by a program that ended does not block anyone", "[core][fileio][lock]") {
    const TempDir dir("lock-stale");
    // A plain leftover file with the lock's name, as a crash would leave behind on a system without delete on close.
    std::ofstream(dir.path() / kProjectWriteLockFileName) << "12345";
    const ProjectWriteLock hold(dir.path(), std::chrono::milliseconds(200));
    CHECK(hold.status().ok());
}

TEST_CASE("a refresh that waited on the lock does not bring back a session that ended", "[core][session][lock]") {
    const TempDir dir("session-ended");
    const fs::path folder = makeProject(dir);
    SessionLock lock;
    lock.pid = 7;
    lock.tool = "test";
    lock.started = sessionNow();
    lock.lastActivity = sessionNow();
    requireOk(writeSession(folder, lock));

    std::thread refresher;
    {
        const ProjectWriteLock hold(folder);
        refresher = std::thread([&] { allowCliCommand(folder, sessionNow(), true); });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        requireOk(removeSession(folder));
    }
    refresher.join();
    CHECK_FALSE(fs::exists(folder / "session.lock"));
}

TEST_CASE("a refresh does not touch a session that another begin replaced", "[core][session][lock]") {
    const TempDir dir("session-replaced");
    const fs::path folder = makeProject(dir);
    SessionLock first;
    first.pid = 7;
    first.tool = "first";
    first.started = sessionNow() - std::chrono::seconds(60);
    first.lastActivity = sessionNow() - std::chrono::seconds(30);
    requireOk(writeSession(folder, first));

    SessionLock second = first;
    second.pid = 8;
    second.tool = "second";
    second.started = sessionNow() - std::chrono::seconds(10);
    second.lastActivity = sessionNow() - std::chrono::seconds(10);

    std::thread refresher;
    {
        const ProjectWriteLock hold(folder);
        refresher = std::thread([&] { allowCliCommand(folder, sessionNow(), true); });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        requireOk(writeSession(folder, second));
    }
    refresher.join();
    const SessionRead read = readSession(folder, sessionNow());
    REQUIRE(read.status.ok());
    CHECK(read.lock == second);
}

TEST_CASE("a refresh of the same session moves its last activity forward", "[core][session][lock]") {
    const TempDir dir("session-same");
    const fs::path folder = makeProject(dir);
    SessionLock lock;
    lock.pid = 7;
    lock.tool = "test";
    lock.started = sessionNow() - std::chrono::seconds(100);
    lock.lastActivity = sessionNow() - std::chrono::seconds(50);
    requireOk(writeSession(folder, lock));
    requireOk(allowCliCommand(folder, sessionNow(), true));
    const SessionRead read = readSession(folder, sessionNow());
    CHECK(read.lock.started == lock.started);
    CHECK(read.lock.lastActivity > lock.lastActivity);
}
