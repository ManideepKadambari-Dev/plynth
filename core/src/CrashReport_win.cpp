#include "plynth/core/CrashReport.h"

#include "CrashReportShared.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace plynth {

namespace {

using WriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                  PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

// Everything the handler needs is made when it is installed, so the crash itself does as little as it can.
struct HandlerState {
    std::wstring folder;
    std::string program;
    std::string version;
    WriteDumpFn writeDump = nullptr;
    bool printPath = false;
};

HandlerState& state()
{
    static HandlerState s;
    return s;
}

std::atomic_flag handling = ATOMIC_FLAG_INIT;

// The crash a helper thread writes the files for. A crashing thread may have no stack left (a stack overflow),
// so the dump is written from a thread made when the handler was installed.
struct PendingCrash {
    EXCEPTION_POINTERS* pointers = nullptr;
    const char* reason = "";
    DWORD threadId = 0;
    DWORD writerId = 0;
    HANDLE start = nullptr;
    HANDLE done = nullptr;
};

PendingCrash& pending()
{
    static PendingCrash p;
    return p;
}

// Writes UTF-8 text to an open file.
void writeText(HANDLE file, const std::string& text)
{
    DWORD written = 0;
    WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

// Turns a UTF-16 path into UTF-8 for the crash text and the CLI's message.
std::string narrow(const std::wstring& text)
{
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                         nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Picks a free base name such as C:\...\crashes\app-20261208-140533 (with -2, -3 when taken).
std::wstring freeBaseName(const SYSTEMTIME& now)
{
    const HandlerState& s = state();
    wchar_t stamp[32] = {};
    swprintf_s(stamp, L"%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
               now.wSecond);
    const std::wstring program(s.program.begin(), s.program.end());
    const std::wstring first = s.folder + L"\\" + program + L"-" + stamp;
    std::wstring base = first;
    for (int n = 2; n < 100; ++n) {
        if (GetFileAttributesW((base + L".dmp").c_str()) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW((base + L".txt").c_str()) == INVALID_FILE_ATTRIBUTES)
            break;
        base = first + L"-" + std::to_wstring(n);
    }
    return base;
}

// Writes the minidump and the text file for the crash of the given thread and prints the path for the CLI.
void writeCrashFilesNow(EXCEPTION_POINTERS* pointers, const std::string& reason, DWORD threadId)
{
    const HandlerState& s = state();
    if (s.folder.empty()) return;
    CreateDirectoryW(s.folder.substr(0, s.folder.find_last_of(L'\\')).c_str(), nullptr);
    CreateDirectoryW(s.folder.c_str(), nullptr);

    SYSTEMTIME now{};
    GetLocalTime(&now);
    const std::wstring base = freeBaseName(now);
    const std::wstring dumpPath = base + L".dmp";
    const std::wstring textPath = base + L".txt";

    bool dumped = false;
    if (s.writeDump) {
        HANDLE dump = CreateFileW(dumpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
        if (dump != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info{};
            info.ThreadId = threadId;
            info.ExceptionPointers = pointers;
            info.ClientPointers = FALSE;
            const auto type =
                static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory);
            dumped = s.writeDump(GetCurrentProcess(), GetCurrentProcessId(), dump, type, pointers ? &info : nullptr,
                                 nullptr, nullptr) != FALSE;
            CloseHandle(dump);
            if (!dumped) DeleteFileW(dumpPath.c_str());
        }
    }

    HANDLE text =
        CreateFileW(textPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (text != INVALID_HANDLE_VALUE) {
        char when[64] = {};
        sprintf_s(when, "%04d-%02d-%02d %02d:%02d:%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                  now.wSecond);
        std::string body = "Plynth " + s.program + " " + s.version + " closed unexpectedly on " + when + ".\r\n";
        body += "Reason: " + reason + "\r\n";
        if (pointers && pointers->ExceptionRecord) {
            char code[96] = {};
            sprintf_s(code, "Exception code 0x%08lX at address 0x%p\r\n", pointers->ExceptionRecord->ExceptionCode,
                      pointers->ExceptionRecord->ExceptionAddress);
            body += code;
        }
        body += dumped ? "Dump file: " + narrow(dumpPath) + "\r\n" : std::string("No dump file could be written.\r\n");
        body += "Nothing was sent anywhere. To report the crash, attach this file and the dump file to a new issue "
                "on the Plynth issue page.\r\n\r\nLast log lines:\r\n";
        writeText(text, body);
        for (const std::string& line : crash_detail::keptLogLines(false)) writeText(text, line + "\r\n");
        CloseHandle(text);
    }

    if (s.printPath) {
        const std::string message = "Plynth closed unexpectedly. The crash file is " + narrow(textPath) +
                                    ". Nothing was sent anywhere.\n";
        if (HANDLE err = GetStdHandle(STD_ERROR_HANDLE); err && err != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(err, message.data(), static_cast<DWORD>(message.size()), &written, nullptr);
        }
    }
}

// Waits for a crash and writes its files, on its own thread with a full stack.
DWORD WINAPI crashWriterThread(void*)
{
    PendingCrash& p = pending();
    WaitForSingleObject(p.start, INFINITE);
    writeCrashFilesNow(p.pointers, p.reason, p.threadId);
    SetEvent(p.done);
    return 0;
}

// Writes the crash files once per process. The first crashing thread hands the work to the helper thread and waits;
// any later crashing thread waits for good, so it cannot end the process while the files are being written.
void writeCrashFiles(EXCEPTION_POINTERS* pointers, const char* reason)
{
    // A crash while the files are being written lets the process end instead of waiting on itself.
    if (pending().writerId != 0 && GetCurrentThreadId() == pending().writerId) return;
    if (handling.test_and_set()) {
        Sleep(INFINITE);
    }
    PendingCrash& p = pending();
    if (p.start && p.done) {
        p.pointers = pointers;
        p.reason = reason;
        p.threadId = GetCurrentThreadId();
        SetEvent(p.start);
        WaitForSingleObject(p.done, INFINITE);
        return;
    }
    writeCrashFilesNow(pointers, reason, GetCurrentThreadId());
}

// Writes the crash files for a crash that came without exception details, using the current thread's state.
void writeCrashHere(const char* reason)
{
    CONTEXT context{};
    RtlCaptureContext(&context);
    EXCEPTION_RECORD record{};
    record.ExceptionCode = STATUS_NONCONTINUABLE_EXCEPTION;
#if defined(_M_X64)
    record.ExceptionAddress = reinterpret_cast<void*>(context.Rip);
#endif
    EXCEPTION_POINTERS pointers{&record, &context};
    writeCrashFiles(&pointers, reason);
}

// Ends the process at once, after the crash files are written.
[[noreturn]] void endProcess()
{
    TerminateProcess(GetCurrentProcess(), 3);
    std::_Exit(3);
}

// Called by Windows for a crash nothing else caught.
LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* pointers)
{
    writeCrashFiles(pointers, "an error the program did not catch");
    return EXCEPTION_EXECUTE_HANDLER;
}

// Called when a C++ error escapes or the program gives up.
void onTerminate()
{
    std::string reason = "the program stopped itself";
    if (std::exception_ptr error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            reason = std::string("an error the program did not catch: ") + e.what();
        } catch (...) {
            reason = "an error the program did not catch";
        }
    }
    writeCrashHere(reason.c_str());
    endProcess();
}

// Called when a C++ object is used after it was half taken apart.
void onPureCall()
{
    writeCrashHere("a pure virtual call");
    endProcess();
}

// Called when a C runtime function gets a value it cannot use.
void onInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
{
    writeCrashHere("a C runtime function got a value it cannot use");
    endProcess();
}

// Called when the program aborts.
void onAbort(int)
{
    writeCrashHere("the program aborted");
    endProcess();
}

}

// Prepares the crash files and installs every handler for this process.
void installCrashHandler(std::string_view program, std::string_view version)
{
    HandlerState& s = state();
    const fs::path folder = crashFolder();
    crash_detail::pruneCrashFiles(folder);
    s.folder = folder.wstring();
    while (!s.folder.empty() && (s.folder.back() == L'\\' || s.folder.back() == L'/')) s.folder.pop_back();
    for (wchar_t& c : s.folder)
        if (c == L'/') c = L'\\';
    s.program = std::string(program);
    s.version = std::string(version);
    s.printPath = program == "cli";
    if (HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll"))
        s.writeDump = reinterpret_cast<WriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump"));

    // Leaves room on the stack so a stack overflow can still write its files.
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
    SetUnhandledExceptionFilter(onUnhandledException);
    std::set_terminate(onTerminate);
    _set_purecall_handler(onPureCall);
    _set_invalid_parameter_handler(onInvalidParameter);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal(SIGABRT, onAbort);

    PendingCrash& p = pending();
    if (!p.start) {
        p.start = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        p.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE writer = (p.start && p.done) ? CreateThread(nullptr, 0, crashWriterThread, nullptr, 0, &p.writerId) : nullptr;
        if (writer) {
            CloseHandle(writer);
        } else {
            if (p.start) CloseHandle(p.start);
            if (p.done) CloseHandle(p.done);
            p.start = p.done = nullptr;
        }
    }
}

}
