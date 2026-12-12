#pragma once

#include "plynth/core/Status.h"

#include <chrono>
#include <filesystem>
#include <string>

namespace plynth {

// The name of the lock file a writer holds in a project folder while it loads, changes and saves the plan.
inline constexpr const char* kProjectWriteLockFileName = ".plynth-write.lock";

// How long a writer waits for another writer before it gives up.
inline constexpr std::chrono::milliseconds kProjectWriteLockWait{30000};

// Holds the write lock of one project folder, so two commands (two threads or two programs) never load, edit
// and save the same plan at the same time and lose each other's edits. The lock is an open file the system
// frees when the holder ends, even when it crashes, so it can never go stale. The same thread may take it
// again while it holds it; the inner holders share the outer one.
class ProjectWriteLock {
public:
    // Waits up to wait for the lock. Check status() before going on.
    explicit ProjectWriteLock(const std::filesystem::path& folder, std::chrono::milliseconds wait = kProjectWriteLockWait);
    ~ProjectWriteLock();
    ProjectWriteLock(const ProjectWriteLock&) = delete;
    ProjectWriteLock& operator=(const ProjectWriteLock&) = delete;

    // Ok when the lock is held (or the folder cannot hold a lock file at all, for example a read only folder, in
    // which case the write that follows fails on its own). Locked when another writer kept it for the whole wait.
    const Status& status() const { return status_; }

private:
    std::string key_;
    void* handle_ = nullptr;
    bool owner_ = false;
    Status status_;
};

}
