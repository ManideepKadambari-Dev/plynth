#include "UpdateTestSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>

using namespace plynth;
using namespace plynth::test::update;
using namespace plynth::update_detail;

namespace {

const std::string kMirrorInstaller = "/r2/releases/v0.2.0/PlynthSetup.exe";
const std::string kGitHubInstaller = "/download/v0.2.0/PlynthSetup.exe";
const std::string kMirrorSignature = "/r2/releases/v0.2.0/PlynthSetup.exe.minisig";
const std::string kGitHubSignature = "/download/v0.2.0/PlynthSetup.exe.minisig";

// The entries of a folder, none when it is missing.
std::vector<fs::path> entries(const fs::path& folder)
{
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) found.push_back(it->path());
    return found;
}

// The value of a request header, ignoring the case of its name. Empty when it is not there.
std::string header(const httplib::Headers& headers, const std::string& name)
{
    for (const auto& [key, value] : headers) {
        if (_stricmp(key.c_str(), name.c_str()) == 0) return value;
    }
    return {};
}

// The Range headers the server was sent for paths that end with this text.
std::vector<std::string> ranges(ReleaseServer& server, const std::string& ending)
{
    std::vector<std::string> found;
    for (const ReleaseServer::Seen& s : server.seen()) {
        if (s.path.size() < ending.size() || s.path.compare(s.path.size() - ending.size(), ending.size(), ending) != 0) {
            continue;
        }
        if (std::string range = header(s.headers, "Range"); !range.empty()) found.push_back(range);
    }
    return found;
}

// Checks the offer of a release served for the test and returns it.
UpdateOffer offerFrom(const std::string& version)
{
    const UpdateCheck check = checkForUpdate();
    plynth::test::requireOk(check.status);
    REQUIRE(check.offer);
    REQUIRE(check.offer->version == version);
    return *check.offer;
}

// Answers the installer on the mirror with the first half of it, then waits and cuts the connection. Requests
// that ask for a range are left to the normal answer.
ReleaseServer::Custom cutMirrorInstaller(const std::string& bytes, std::chrono::milliseconds wait)
{
    return [bytes, wait](const httplib::Request& request, httplib::Response& response) {
        if (request.path != kMirrorInstaller || request.has_header("Range")) return false;
        response.set_content_provider(bytes.size(), "application/octet-stream",
                                      [bytes, wait](std::size_t offset, std::size_t, httplib::DataSink& sink) {
                                          if (offset == 0) sink.write(bytes.data(), bytes.size() / 2);
                                          std::this_thread::sleep_for(wait);
                                          return false;
                                      });
        return true;
    };
}

}

TEST_CASE("the installer and its signature come from the mirror first", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-first");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);
    server.publishMirror(key, "0.2.0", bytes);

    std::vector<UpdateSource> sources;
    long long lastDone = -1, lastTotal = -1;
    UpdateDownload download = downloadUpdate(offerFrom("0.2.0"), [&](const UpdateProgress& step) {
        sources.push_back(step.source);
        lastDone = step.done;
        lastTotal = step.total;
        CHECK(step.host == "127.0.0.1");
        CHECK(step.bytesPerSecond >= 0);
    });
    plynth::test::requireOk(download.status);
    REQUIRE(download.installer);
    CHECK(lastDone == static_cast<long long>(bytes.size()));
    CHECK(lastTotal == static_cast<long long>(bytes.size()));
    REQUIRE_FALSE(sources.empty());
    for (const UpdateSource source : sources) CHECK(source == UpdateSource::Mirror);
    CHECK(server.count(kMirrorSignature) == 1);
    CHECK(server.count(kGitHubSignature) == 0);
    CHECK(server.count(kMirrorInstaller) == 1);
    CHECK(server.count(kGitHubInstaller) == 0);
    CHECK(server.count("/r2/latest.json") == 0);
}

TEST_CASE("GitHub is used when the mirror fails", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-fallback");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);

    SECTION("the mirror does not have the release") {}
    SECTION("the mirror answers with an error") {
        server.publishMirror(key, "0.2.0", bytes);
        server.setCustom([](const httplib::Request& request, httplib::Response& response) {
            if (request.path.rfind("/r2/", 0) != 0) return false;
            response.status = 500;
            return true;
        });
    }

    std::vector<UpdateSource> sources;
    UpdateDownload download = downloadUpdate(offerFrom("0.2.0"), [&](const UpdateProgress& step) {
        sources.push_back(step.source);
    });
    plynth::test::requireOk(download.status);
    REQUIRE(download.installer);
    CHECK(download.installer->size() == static_cast<long long>(bytes.size()));
    REQUIRE_FALSE(sources.empty());
    CHECK(sources.back() == UpdateSource::GitHub);
    CHECK(server.count(kMirrorSignature) == 1);
    CHECK(server.count(kGitHubSignature) == 1);
    CHECK(server.count(kMirrorInstaller) >= 1);
    CHECK(server.count(kGitHubInstaller) == 1);
}

TEST_CASE("a cut download resumes from the bytes already saved", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-resume");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);
    server.publishMirror(key, "0.2.0", bytes);
    server.setCustom(cutMirrorInstaller(bytes, std::chrono::milliseconds(300)));

    long long lastDone = -1;
    UpdateDownload download = downloadUpdate(offerFrom("0.2.0"), [&](const UpdateProgress& step) {
        lastDone = step.done;
    });
    plynth::test::requireOk(download.status);
    REQUIRE(download.installer);
    CHECK(lastDone == static_cast<long long>(bytes.size()));

    // The request after the cut asks only for the rest, and the whole file still verifies.
    std::vector<std::string> asked = ranges(server, "/PlynthSetup.exe");
    REQUIRE(asked.size() == 1);
    CHECK(asked[0].rfind("bytes=", 0) == 0);
    CHECK(asked[0] != "bytes=0-");
    CHECK(asked[0].back() == '-');
    const long long from = std::stoll(asked[0].substr(6));
    CHECK(from > 0);
    CHECK(from <= static_cast<long long>(bytes.size() / 2));
}

TEST_CASE("a mirror that stalls is left for GitHub, which resumes", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-stall");
    ReleaseServer server;
    const TestKey key = makeKey();
    UpdateEnvironment settings = mirrorEnvironment(server, {key}, tmp.path());
    settings.hostStallLimit = std::chrono::milliseconds(500);
    const ScopedUpdateEnvironment env(settings);
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);
    server.publishMirror(key, "0.2.0", bytes);
    const UpdateOffer offer = offerFrom("0.2.0");
    server.setCustom(cutMirrorInstaller(bytes, std::chrono::seconds(3)));

    std::vector<UpdateSource> sources;
    const auto started = std::chrono::steady_clock::now();
    UpdateDownload download = downloadUpdate(offer, [&](const UpdateProgress& step) {
        if (sources.empty() || sources.back() != step.source) sources.push_back(step.source);
    });
    const auto took = std::chrono::steady_clock::now() - started;
    plynth::test::requireOk(download.status);
    REQUIRE(download.installer);
    CHECK(took < std::chrono::milliseconds(2500));
    REQUIRE(sources.size() == 2);
    CHECK(sources[0] == UpdateSource::Mirror);
    CHECK(sources[1] == UpdateSource::GitHub);
    CHECK(server.count(kGitHubInstaller) == 1);
    // When part of the file came before the stall, GitHub is asked only for the rest. On a busy machine the
    // mirror may stall before any byte arrives; GitHub then sends the whole file, which is right too. Resuming
    // itself is checked by the test above.
    const std::vector<std::string> asked = ranges(server, kGitHubInstaller);
    CHECK(asked.size() <= 1);
    if (!asked.empty()) CHECK(asked[0] != "bytes=0-");
}

TEST_CASE("a changed installer from the mirror is refused and deleted", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-changed");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);
    server.publishMirror(key, "0.2.0", bytes);
    std::string changed = bytes;
    changed[changed.size() / 2] = static_cast<char>(changed[changed.size() / 2] ^ 0x01);
    server.setMirrorFile("v0.2.0", "PlynthSetup.exe", changed);

    const UpdateDownload download = downloadUpdate(offerFrom("0.2.0"));
    CHECK(download.status.code == ErrorCode::SignatureInvalid);
    CHECK_FALSE(download.installer);
    CHECK(entries(tmp.path() / "updates").empty());
    CHECK(server.count(kMirrorInstaller) == 1);
}

TEST_CASE("a signature on the mirror that fails is passed over for GitHub's", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-bad-signature");
    ReleaseServer server;
    const TestKey key = makeKey();
    const TestKey stranger = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.setList(releaseList({{"v0.2.0"}}));
    server.publish(key, "0.2.0", bytes);
    server.publishMirror(stranger, "0.2.0", bytes);

    const UpdateCheck check = checkForUpdate();
    plynth::test::requireOk(check.status);
    REQUIRE(check.offer);
    CHECK(check.offer->signature == sign(key, bytes, commentFor("0.2.0")));
    CHECK(check.warnings.empty());
    CHECK(server.count(kMirrorSignature) == 1);
    CHECK(server.count(kGitHubSignature) == 1);
}

TEST_CASE("the mirror's latest.json stands in when GitHub's list fails", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-latest");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    const std::string bytes = fakeInstaller();
    server.publishMirror(key, "0.2.0", bytes);
    server.setCustom([](const httplib::Request& request, httplib::Response& response) {
        if (request.path.rfind("/api/", 0) != 0) return false;
        response.status = 503;
        return true;
    });

    SECTION("a newer release is offered") {
        server.setLatest(R"({"version":"0.2.0","tag":"v0.2.0","files":[]})");
        const UpdateCheck check = checkForUpdate();
        plynth::test::requireOk(check.status);
        REQUIRE(check.offer);
        CHECK(check.offer->version == "0.2.0");
        CHECK(server.count("/r2/latest.json") == 1);
        CHECK(server.count(kMirrorSignature) == 1);
    }
    SECTION("a release that is not newer means no offer") {
        server.setLatest(R"({"version":"0.1.0","tag":"v0.1.0","files":[]})");
        const UpdateCheck check = checkForUpdate();
        plynth::test::requireOk(check.status);
        CHECK_FALSE(check.offer);
    }
    SECTION("without a note GitHub's failure is reported") {
        const UpdateCheck check = checkForUpdate();
        CHECK(check.status.code == ErrorCode::NetworkFailed);
        CHECK(check.status.message.find("503") != std::string::npos);
    }
    SECTION("a note that cannot be read leaves GitHub's failure") {
        server.setLatest(R"({"version":"0.3.0","tag":"v0.2.0"})");
        const UpdateCheck check = checkForUpdate();
        CHECK(check.status.code == ErrorCode::NetworkFailed);
        CHECK(check.status.message.find("503") != std::string::npos);
    }
}

TEST_CASE("the mirror is not asked for the list when GitHub answers", "[update][mirror]") {
    plynth::test::TempDir tmp("update-mirror-list");
    ReleaseServer server;
    const TestKey key = makeKey();
    const ScopedUpdateEnvironment env(mirrorEnvironment(server, {key}, tmp.path()));
    server.setList(releaseList({{"v0.1.0"}}));
    server.setLatest(R"({"version":"0.2.0","tag":"v0.2.0","files":[]})");
    const UpdateCheck check = checkForUpdate();
    plynth::test::requireOk(check.status);
    CHECK_FALSE(check.offer);
    CHECK(server.count("/r2/latest.json") == 0);
}

TEST_CASE("latest.json is read strictly", "[update][mirror]") {
    std::vector<Version> found;
    plynth::test::requireOk(newerFromLatest(R"({"version":"1.2.3","tag":"v1.2.3"})", v("1.2.2"), found));
    REQUIRE(found.size() == 1);
    CHECK(found[0] == v("1.2.3"));
    plynth::test::requireOk(newerFromLatest(R"({"version":"1.2.3","tag":"v1.2.3"})", v("1.2.3"), found));
    CHECK(found.empty());
    CHECK_FALSE(newerFromLatest(R"({"version":"1.2.3","tag":"v1.2.4"})", v("1.0.0"), found).ok());
    CHECK_FALSE(newerFromLatest(R"({"version":"1.2","tag":"v1.2"})", v("1.0.0"), found).ok());
    CHECK_FALSE(newerFromLatest(R"(["v1.2.3"])", v("1.0.0"), found).ok());
    CHECK_FALSE(newerFromLatest("not json", v("1.0.0"), found).ok());
    CHECK(found.empty());
}

TEST_CASE("the shipped program knows the mirror and may reach it", "[update][mirror]") {
    const UpdateEnvironment shipped{};
    CHECK(shipped.mirrorBase == "https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev");
    const auto& hosts = defaultAllowedHosts();
    CHECK(std::find(hosts.begin(), hosts.end(), "pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev") != hosts.end());
    CHECK(shipped.hostStallLimit == std::chrono::milliseconds(15000));
}
