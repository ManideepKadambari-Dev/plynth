#include "plynth/core/ProjectLock.h"

#include "plynth/core/ProjectFiles.h"

#include <map>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace plynth {

namespace {

// How many locks of each folder the current thread holds.
std::map<std::string, int>& heldByThread()
{
    thread_local std::map<std::string, int> held;
    return held;
}

}

ProjectWriteLock::ProjectWriteLock(const std::filesystem::path& folder, std::chrono::milliseconds wait)
{
    std::error_code ec;
    key_ = pathToUtf8(std::filesystem::weakly_canonical(folder, ec));
    if (ec) key_ = pathToUtf8(folder);

    auto& held = heldByThread();
    if (auto it = held.find(key_); it != held.end() && it->second > 0) {
        ++it->second;
        owner_ = true;
        return;
    }

#ifdef _WIN32
    const std::filesystem::path file = folder / pathFromUtf8(kProjectWriteLockFileName);
    const auto until = std::chrono::steady_clock::now() + wait;
    for (;;) {
        const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                          FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            handle_ = handle;
            break;
        }
        const DWORD error = GetLastError();
        // A busy file is another writer. A delete that is still pending clears in a moment. Anything else (no
        // folder, no rights) means no lock can be had here, so the write is left to fail or work on its own.
        const bool busy = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
        if (!busy || (error == ERROR_ACCESS_DENIED && !std::filesystem::exists(file, ec))) return;
        if (std::chrono::steady_clock::now() >= until) {
            status_ = fail(ErrorCode::Locked, "Another Plynth command is changing this project. Try again in a moment.");
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
#else
    (void)wait;
#endif
    heldByThread()[key_] = 1;
    owner_ = true;
}

ProjectWriteLock::~ProjectWriteLock()
{
    if (!owner_) return;
    auto& held = heldByThread();
    auto it = held.find(key_);
    if (it != held.end() && --it->second > 0) return;
    if (it != held.end()) held.erase(it);
#ifdef _WIN32
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
#endif
}

}
