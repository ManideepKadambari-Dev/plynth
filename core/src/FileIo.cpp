#include "FileIo.h"

#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace plynth::fileio {

namespace fs = std::filesystem;

namespace {

// A name next to path that no other process, thread or earlier call uses: the process, the thread and a counter.
fs::path uniqueTempName(const fs::path& path)
{
    static std::atomic<unsigned long long> counter{0};
#ifdef _WIN32
    const unsigned long long pid = GetCurrentProcessId();
#else
    const unsigned long long pid = static_cast<unsigned long long>(getpid());
#endif
    const unsigned long long thread = std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xffffffffULL;
    fs::path tmp = path;
    tmp += "." + std::to_string(pid) + "." + std::to_string(thread) + "." + std::to_string(counter.fetch_add(1)) + ".tmp";
    return tmp;
}

// Writes the bytes to a new file and asks the system to put them on the disk before returning.
bool writeAndFlush(const fs::path& file, const std::string& text)
{
#ifdef _WIN32
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    std::size_t done = 0;
    while (ok && done < text.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(text.size() - done, 1u << 24));
        DWORD written = 0;
        ok = WriteFile(handle, text.data() + done, chunk, &written, nullptr) != 0 && written > 0;
        done += written;
    }
    if (ok) ok = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
    return ok;
#else
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    return static_cast<bool>(out);
#endif
}

// Moves tmp over target in one step, and on Windows waits for the move to reach the disk.
bool moveOver(const fs::path& tmp, const fs::path& target)
{
#ifdef _WIN32
    return MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code ec;
    fs::rename(tmp, target, ec);
    return !ec;
#endif
}

}

// Writes text to a new temporary file next to path, named so that no other writer can pick the same name.
Status writeTemp(const fs::path& path, const std::string& text, fs::path& tmp)
{
    const std::string name = pathToUtf8(path.filename());
    tmp = uniqueTempName(path);
    if (!writeAndFlush(tmp, text)) {
        std::error_code ignore;
        fs::remove(tmp, ignore);
        return fail(ErrorCode::CannotWrite, name + " could not be written.");
    }
    return {};
}

// Renames tmp over target, trying again for a while when the target is in use.
Status renameOver(const fs::path& tmp, const fs::path& target)
{
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (moveOver(tmp, target)) return {};
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    std::error_code ignore;
    fs::remove(tmp, ignore);
    return fail(ErrorCode::CannotWrite, pathToUtf8(target.filename()) + " could not be replaced.");
}

// Writes text to a temporary file and renames it over the target.
Status writeAtomic(const fs::path& path, const std::string& text)
{
    fs::path tmp;
    if (Status s = writeTemp(path, text, tmp); !s.ok()) return s;
    return renameOver(tmp, path);
}

}
