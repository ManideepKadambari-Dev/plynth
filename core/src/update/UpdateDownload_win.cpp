#include "UpdateInternals.h"

#include "plynth/core/ProjectFiles.h"

#include <sodium.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace plynth {

// Takes over the file of another installer.
VerifiedInstaller::VerifiedInstaller(VerifiedInstaller&& other) noexcept
    : handle_(other.handle_), file_(std::move(other.file_)), version_(std::move(other.version_)), size_(other.size_)
{
    other.handle_ = nullptr;
}

// Takes over the file of another installer, closing this one's first.
VerifiedInstaller& VerifiedInstaller::operator=(VerifiedInstaller&& other) noexcept
{
    if (this != &other) {
        if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = other.handle_;
        file_ = std::move(other.file_);
        version_ = std::move(other.version_);
        size_ = other.size_;
        other.handle_ = nullptr;
    }
    return *this;
}

// Closes the file, which lets other programs change it again.
VerifiedInstaller::~VerifiedInstaller()
{
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
}

}

namespace plynth::update_detail {

namespace fs = std::filesystem;

namespace {

constexpr long long kSpaceMargin = 64LL * 1024 * 1024;

// Says whether a path is a link of any kind.
bool isLink(const fs::path& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

// A fresh download folder name: 32 random lower case hex digits.
std::wstring randomName()
{
    if (sodium_init() < 0) return {};
    unsigned char bytes[16];
    randombytes_buf(bytes, sizeof bytes);
    static const wchar_t digits[] = L"0123456789abcdef";
    std::wstring name;
    for (const unsigned char b : bytes) {
        name += digits[b >> 4];
        name += digits[b & 0x0f];
    }
    return name;
}

// The free bytes for the current user on the drive of a folder.
std::optional<long long> freeBytes(const fs::path& folder)
{
    const UpdateEnvironment& env = environment();
    if (env.freeSpace) return env.freeSpace(folder);
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(folder.c_str(), &available, nullptr, nullptr)) return std::nullopt;
    return static_cast<long long>(available.QuadPart);
}

// Marks an open file to be deleted when its handle closes, then closes it.
void deleteAndClose(HANDLE handle)
{
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof disposition);
    CloseHandle(handle);
}

// Renames an open file within its folder through its handle.
bool renameOpen(HANDLE handle, const fs::path& target)
{
    const std::wstring name = target.wstring();
    const std::size_t bytes = sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t);
    std::vector<unsigned char> buffer(bytes, 0);
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->ReplaceIfExists = FALSE;
    info->RootDirectory = nullptr;
    info->FileNameLength = static_cast<DWORD>(name.size() * sizeof(wchar_t));
    std::copy(name.begin(), name.end(), info->FileName);
    return SetFileInformationByHandle(handle, FileRenameInfo, info, static_cast<DWORD>(bytes)) != 0;
}

// Removes a download folder that failed: its known files, then the folder if it is empty.
void removeFailed(const fs::path& folder)
{
    for (const wchar_t* name : {L"PlynthSetup.exe.part", L"PlynthSetup.exe"}) {
        const fs::path file = folder / name;
        if (!isLink(file)) DeleteFileW(file.c_str());
    }
    RemoveDirectoryW(folder.c_str());
}

// Reads the whole of an open file through a read only view, for the hash and the version.
struct FileView {
    HANDLE mapping = nullptr;
    const char* data = nullptr;
    std::size_t size = 0;

    FileView(HANDLE file, long long length)
    {
        if (length <= 0) return;
        mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (mapping) data = static_cast<const char*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        if (data) size = static_cast<std::size_t>(length);
    }
    ~FileView()
    {
        if (data) UnmapViewOfFile(data);
        if (mapping) CloseHandle(mapping);
    }
    FileView(const FileView&) = delete;
    FileView& operator=(const FileView&) = delete;
};

using Clock = std::chrono::steady_clock;

// One server the installer can come from.
struct Host {
    UpdateSource source = UpdateSource::GitHub;
    std::string url;
    std::string name;
    bool gone = false; // the server does not have the file, so it is not asked again
    bool slow = false; // the server was left once for starting slowly
};

// The name of the server of an address, for the progress.
std::string hostName(const std::string& url)
{
    const std::size_t scheme = url.find("://");
    const std::size_t start = scheme == std::string::npos ? 0 : scheme + 3;
    const std::size_t end = url.find_first_of(":/", start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// Works out the speed over the last few seconds from the bytes done so far.
class SpeedMeter {
public:
    // Forgets the samples, for a new request.
    void reset()
    {
        samples_.clear();
        speed_ = 0;
    }
    // Adds the bytes done now and returns the speed in bytes per second.
    long long add(long long done)
    {
        const Clock::time_point now = Clock::now();
        samples_.emplace_back(now, done);
        while (samples_.size() > 2 && now - samples_.front().first > std::chrono::seconds(5)) samples_.pop_front();
        const double seconds = std::chrono::duration<double>(now - samples_.front().first).count();
        if (seconds >= 0.25) speed_ = static_cast<long long>(static_cast<double>(done - samples_.front().second) / seconds);
        return speed_;
    }

private:
    std::deque<std::pair<Clock::time_point, long long>> samples_;
    long long speed_ = 0;
};

// Waits for a while, or less when a stop comes. False when stopped.
bool waitUnlessStopped(std::chrono::milliseconds wait, std::stop_token stop)
{
    std::mutex lock;
    std::condition_variable_any wake;
    std::unique_lock guard(lock);
    static_cast<void>(wake.wait_for(guard, stop, wait, [] { return false; }));
    return !stop.stop_requested();
}

// Empties the file being written, for a server that sends the whole file again.
bool truncateFile(HANDLE out)
{
    LARGE_INTEGER zero{};
    return SetFilePointerEx(out, zero, nullptr, FILE_BEGIN) && SetEndOfFile(out);
}

// Downloads the installer into out, the mirror first and GitHub next. A cut request resumes from the bytes
// already saved, on the same server or the other one. A server that sends nothing for the host stall limit,
// fails, or starts slower than the slow start speed is left for the next one. Stops after the set number of
// attempts, or at once for a stop, a full drive or a write that fails.
Status fetchInstaller(const Version& version, HANDLE out, const fs::path& folder,
                      const std::function<void(const UpdateProgress&)>& progress, std::stop_token stop)
{
    const UpdateEnvironment& env = environment();
    std::vector<Host> hosts;
    if (std::string url = mirrorFileUrl(version, kInstallerName); !url.empty()) {
        hosts.push_back({UpdateSource::Mirror, url, hostName(url)});
    }
    const std::string github = releaseFileUrl(version, kInstallerName);
    hosts.push_back({UpdateSource::GitHub, github, hostName(github)});

    long long done = 0;
    long long total = 0;
    SpeedMeter meter;
    Status last = fail(ErrorCode::NetworkFailed, "The installer could not be downloaded.");
    std::size_t at = 0;
    for (int attempt = 0; attempt < std::max(1, env.downloadAttempts);) {
        if (stop.stop_requested()) return fail(ErrorCode::Cancelled, "The update was stopped.");
        Host& host = hosts[at];
        const Clock::time_point started = Clock::now();
        long long thisRequest = 0;
        bool judged = false;
        bool leftSlow = false;
        meter.reset();
        const auto report = [&](long long speed) {
            if (progress) progress({done, total, speed, host.source, host.name});
        };
        const auto otherFast = [&] {
            for (const Host& other : hosts) {
                if (&other != &host && !other.gone && !other.slow) return true;
            }
            return false;
        };

        const auto onStart = [&](long long from, long long length) -> Status {
            if (from == 0 && done > 0) {
                if (!truncateFile(out)) return fail(ErrorCode::CannotWrite, "The installer could not be saved.");
                done = 0;
            }
            const long long whole = length > 0 ? from + length : 0;
            if (whole > 0) {
                if (total > 0 && whole != total) {
                    host.gone = true;
                    return fail(ErrorCode::NetworkFailed, "The installer on " + host.name +
                                                              " has a different size, so that server is not used.");
                }
                total = whole;
                const auto available = freeBytes(folder);
                if (available && *available < whole - done + kSpaceMargin) {
                    return fail(ErrorCode::CannotWrite, "There is not enough free space on the drive of " +
                                                            pathToUtf8(folder) + " for the installer.");
                }
            }
            report(0);
            return {};
        };
        const auto sink = [&](std::string_view piece) -> Status {
            DWORD written = 0;
            if (!WriteFile(out, piece.data(), static_cast<DWORD>(piece.size()), &written, nullptr) || written != piece.size()) {
                return fail(ErrorCode::CannotWrite, "The installer could not be saved. The drive may be full.");
            }
            done += static_cast<long long>(piece.size());
            thisRequest += static_cast<long long>(piece.size());
            report(meter.add(done));
            const auto elapsed = Clock::now() - started;
            if (!judged && elapsed >= env.slowStartWindow) {
                judged = true;
                const double seconds = std::chrono::duration<double>(elapsed).count();
                if (!host.slow && otherFast() &&
                    static_cast<double>(thisRequest) / seconds < static_cast<double>(env.slowStartBytesPerSecond)) {
                    host.slow = true;
                    leftSlow = true;
                    return fail(ErrorCode::NetworkFailed, host.name + " was too slow, so the download moved on.");
                }
            }
            return {};
        };

        HttpRequest request{host.url, "application/octet-stream", std::max<long long>(1, env.maxInstallerBytes - done)};
        request.from = done;
        request.stallLimit = env.hostStallLimit;
        const HttpResult got = httpGet(request, sink, onStart, stop);
        if (got.status.ok()) return {};
        if (got.status.code != ErrorCode::NetworkFailed) return got.status;
        last = got.status;
        if (got.httpStatus == 404 || got.httpStatus == 403 || got.httpStatus == 410) host.gone = true;
        if (got.httpStatus == 416) {
            // The server will not resume here, so the next request starts again from the first byte.
            if (!truncateFile(out)) return fail(ErrorCode::CannotWrite, "The installer could not be saved.");
            done = 0;
        }
        if (!leftSlow) ++attempt;

        std::optional<std::size_t> next;
        for (std::size_t step = 1; step <= hosts.size() && !next; ++step) {
            const std::size_t i = (at + step) % hosts.size();
            if (!hosts[i].gone) next = i;
        }
        if (!next) return last;
        const bool same = *next == at;
        at = *next;
        if (same && attempt < env.downloadAttempts && !waitUnlessStopped(env.retryPause, stop)) {
            return fail(ErrorCode::Cancelled, "The update was stopped.");
        }
    }
    return last;
}

}

// Makes a VerifiedInstaller from an open handle.
VerifiedInstaller InstallerAccess::make(void* handle, fs::path file, std::string version, long long size)
{
    VerifiedInstaller installer;
    installer.handle_ = handle;
    installer.file_ = std::move(file);
    installer.version_ = std::move(version);
    installer.size_ = size;
    return installer;
}

// The open handle of a VerifiedInstaller.
void* InstallerAccess::handle(const VerifiedInstaller& installer)
{
    return installer.handle_;
}

// Opens a file read only with no write or delete sharing, refusing links and anything but a plain file.
void* openLocked(const fs::path& file, bool forRename)
{
    const DWORD access = forRename ? GENERIC_READ | DELETE : GENERIC_READ;
    const HANDLE handle = CreateFileW(file.c_str(), access, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return nullptr;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) || info.nNumberOfLinks != 1) {
        CloseHandle(handle);
        return nullptr;
    }
    return handle;
}

// Says whether a name is that of a download folder.
bool isDownloadFolderName(std::wstring_view name)
{
    if (name.size() != 32) return false;
    for (const wchar_t c : name) {
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
    }
    return true;
}

// Removes old download folders, touching only plain files inside folders with a download folder's name.
void removeOldDownloads(const fs::path& root, const fs::path& keep)
{
    if (root.empty() || isLink(root)) return;
    std::error_code ec;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path folder = it->path();
        if (!isDownloadFolderName(folder.filename().wstring()) || isLink(folder)) continue;
        const DWORD attributes = GetFileAttributesW(folder.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!keep.empty() && sameFolder(folder, keep)) continue;
        folders.push_back(folder);
    }
    for (const fs::path& folder : folders) {
        std::vector<fs::path> files;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const DWORD attributes = GetFileAttributesW(it->path().c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) continue;
            if (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) continue;
            files.push_back(it->path());
        }
        ec.clear();
        for (const fs::path& file : files) DeleteFileW(file.c_str());
        RemoveDirectoryW(folder.c_str());
    }
}

}

namespace plynth {

// Downloads the installer of an offer into a fresh folder, then checks it through a handle no one can change.
UpdateDownload downloadUpdate(const UpdateOffer& offer, const std::function<void(const UpdateProgress&)>& progress,
                              std::stop_token stop)
{
    using namespace update_detail;
    const UpdateEnvironment& env = environment();
    UpdateDownload result;
    const Installation installation = env.installation();
    if (installation.kind != InstallKind::Installed) {
        result.status = fail(ErrorCode::UpdateNotInstalled, std::string(kNotInstalledMessage) + " " + std::string(kReleasesPage));
        return result;
    }
    if (env.keys.empty()) {
        result.status = fail(ErrorCode::UpdateNotAvailable, "This copy of Plynth has no update key built in, so it cannot update itself.");
        return result;
    }
    CheckedSignature checked;
    if (Status s = checkSignature(offer.signature, env.keys, checked); !s.ok()) {
        result.status = s;
        return result;
    }
    const auto offered = parseVersion(offer.version);
    if (!offered || checked.version != *offered) {
        result.status = fail(ErrorCode::SignatureInvalid, "The signature is not one for version " + offer.version + ".");
        return result;
    }
    const auto current = parseVersion(installation.version);
    if (!current || !(*offered > *current)) {
        result.status = fail(ErrorCode::UpdateNotAvailable, "Version " + offer.version + " is not newer than this copy.");
        return result;
    }
    UpdateStateFile state;
    if (Status s = readUpdateState(stateFile(), state); !s.ok()) {
        result.status = s;
        return result;
    }
    if (state.highestSigned && *offered < *state.highestSigned) {
        result.status = fail(ErrorCode::UpdateNotAvailable, "Version " + versionText(*state.highestSigned) +
                                                                " was seen before, so the older " + offer.version +
                                                                " is not installed.");
        return result;
    }

    const fs::path root = downloadRoot();
    std::error_code ec;
    if (!root.empty()) fs::create_directories(root, ec);
    if (root.empty() || ec || isLink(root)) {
        result.status = fail(ErrorCode::CannotWrite, "The updates folder " + pathToUtf8(root) + " cannot be used.");
        return result;
    }
    const std::wstring name = randomName();
    const fs::path folder = root / name;
    if (name.empty() || !CreateDirectoryW(folder.c_str(), nullptr)) {
        result.status = fail(ErrorCode::CannotWrite, "A download folder could not be made in " + pathToUtf8(root) + ".");
        return result;
    }
    const fs::path part = folder / L"PlynthSetup.exe.part";
    const fs::path installerFile = folder / L"PlynthSetup.exe";

    HANDLE out = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        removeFailed(folder);
        result.status = fail(ErrorCode::CannotWrite, "The installer could not be saved in " + pathToUtf8(folder) + ".");
        return result;
    }
    const Status fetched = fetchInstaller(*offered, out, folder, progress, stop);
    const bool flushed = FlushFileBuffers(out) != 0;
    CloseHandle(out);
    if (!fetched.ok() || !flushed) {
        removeFailed(folder);
        result.status = fetched.ok() ? fail(ErrorCode::CannotWrite, "The installer could not be saved.") : fetched;
        return result;
    }

    void* locked = openLocked(part, true);
    if (!locked) {
        removeFailed(folder);
        result.status = fail(ErrorCode::SignatureInvalid, "The downloaded installer could not be opened for the check.");
        return result;
    }
    const HANDLE handle = static_cast<HANDLE>(locked);
    LARGE_INTEGER length{};
    GetFileSizeEx(handle, &length);
    Status verdict;
    FileHash checkedHash{};
    {
        const FileView view(handle, length.QuadPart);
        if (!view.data) {
            verdict = fail(ErrorCode::SignatureInvalid, "The downloaded installer could not be read for the check.");
        } else {
            const std::string_view bytes(view.data, view.size);
            const auto ownVersion = programVersion(bytes);
            checkedHash = hashBytes(bytes);
            if (!fileMatches(checked, checkedHash)) {
                verdict = fail(ErrorCode::SignatureInvalid, "The downloaded installer does not match its signature, so it is not used.");
            } else if (!ownVersion || *ownVersion != *offered) {
                verdict = fail(ErrorCode::SignatureInvalid, "The downloaded installer is not version " + offer.version +
                                                                ", so it is not used.");
            }
        }
    }
    if (verdict.ok() && !renameOpen(handle, installerFile)) {
        verdict = fail(ErrorCode::CannotWrite, "The checked installer could not be named PlynthSetup.exe.");
    }
    if (!verdict.ok()) {
        deleteAndClose(handle);
        removeFailed(folder);
        result.status = verdict;
        return result;
    }
    // The handle with delete access is swapped for a read only one, so the installer can open itself. The file is
    // hashed again through the new handle, which covers the moment between the two.
    CloseHandle(handle);
    void* kept = openLocked(installerFile);
    Status again;
    LARGE_INTEGER keptLength{};
    if (!kept || !GetFileSizeEx(static_cast<HANDLE>(kept), &keptLength) || keptLength.QuadPart != length.QuadPart) {
        again = fail(ErrorCode::SignatureInvalid, "The checked installer changed before it could be kept, so it is not used.");
    } else {
        const FileView view(static_cast<HANDLE>(kept), keptLength.QuadPart);
        const std::string_view bytes = view.data ? std::string_view(view.data, view.size) : std::string_view();
        const auto ownVersion = programVersion(bytes);
        if (!view.data || hashBytes(bytes) != checkedHash || !ownVersion || *ownVersion != *offered) {
            again = fail(ErrorCode::SignatureInvalid, "The checked installer changed before it could be kept, so it is not used.");
        }
    }
    if (!again.ok()) {
        if (kept) CloseHandle(static_cast<HANDLE>(kept));
        removeFailed(folder);
        result.status = again;
        return result;
    }
    result.installer = InstallerAccess::make(kept, installerFile, offer.version, keptLength.QuadPart);
    return result;
}

}
