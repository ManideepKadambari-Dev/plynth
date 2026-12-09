#include "UpdateInternals.h"

#include "plynth/core/ProjectFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace plynth::update_detail {

// The newer versions of a release list, highest first.
Status newerReleases(std::string_view listText, const Version& current, std::vector<Version>& out)
{
    out.clear();
    const nlohmann::json json = nlohmann::json::parse(listText, nullptr, false);
    if (json.is_discarded() || !json.is_array()) {
        return fail(ErrorCode::NetworkFailed, "The release server gave a release list that could not be read.");
    }
    const std::size_t count = std::min(json.size(), kMaxReleases);
    for (std::size_t i = 0; i < count; ++i) {
        const nlohmann::json& entry = json[i];
        if (!entry.is_object()) continue;
        if (const auto draft = entry.find("draft"); draft != entry.end() && (!draft->is_boolean() || draft->get<bool>())) {
            continue;
        }
        const auto tag = entry.find("tag_name");
        if (tag == entry.end() || !tag->is_string()) continue;
        const auto version = parseTag(tag->get<std::string>());
        if (version && *version > current) out.push_back(*version);
    }
    std::sort(out.begin(), out.end(), [](const Version& a, const Version& b) { return a > b; });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return {};
}

// The version of the mirror's latest.json when it is newer.
Status newerFromLatest(std::string_view latestText, const Version& current, std::vector<Version>& out)
{
    out.clear();
    const nlohmann::json json = nlohmann::json::parse(latestText, nullptr, false);
    const auto unreadable = [] {
        return fail(ErrorCode::NetworkFailed, "The release mirror gave a note of the newest release that could not be read.");
    };
    if (json.is_discarded() || !json.is_object()) return unreadable();
    const auto tag = json.find("tag");
    const auto version = json.find("version");
    if (tag == json.end() || !tag->is_string() || version == json.end() || !version->is_string()) return unreadable();
    const auto fromTag = parseTag(tag->get<std::string>());
    const auto fromVersion = parseVersion(version->get<std::string>());
    if (!fromTag || !fromVersion || *fromTag != *fromVersion) return unreadable();
    if (*fromTag > current) out.push_back(*fromTag);
    return {};
}

namespace {

// The addresses of a release file, the mirror's first.
std::vector<std::string> fileUrls(const Version& version, std::string_view file)
{
    std::vector<std::string> urls;
    if (std::string mirror = mirrorFileUrl(version, file); !mirror.empty()) urls.push_back(std::move(mirror));
    urls.push_back(releaseFileUrl(version, file));
    return urls;
}

}

}

namespace plynth {

// Asks GitHub for the releases and returns the newest one that may be installed.
UpdateCheck checkForUpdate(std::stop_token stop)
{
    using namespace update_detail;
    const UpdateEnvironment& env = environment();
    UpdateCheck result;
    const Installation installation = env.installation();
    result.current = installation.version;
    if (installation.kind != InstallKind::Installed) {
        result.status = fail(ErrorCode::UpdateNotInstalled, std::string(kNotInstalledMessage) + " " + std::string(kReleasesPage));
        return result;
    }
    if (env.keys.empty()) {
        result.status = fail(ErrorCode::UpdateNotAvailable, "This copy of Plynth has no update key built in, so it cannot update itself.");
        return result;
    }
    const auto current = parseVersion(installation.version);
    if (!current) {
        result.status = fail(ErrorCode::UpdateNotAvailable, "This copy of Plynth has no release version, so it cannot update itself.");
        return result;
    }
    UpdateStateFile state;
    if (Status s = readUpdateState(stateFile(), state); !s.ok()) {
        result.status = fail(s.code, s.message + " Delete " + pathToUtf8(stateFile()) + " to check again.", s.where);
        return result;
    }

    // GitHub's list names every release. When GitHub cannot be reached, the mirror's note of the newest release
    // stands in for it. Either way only a signature that verifies makes an offer.
    std::vector<Version> versions;
    std::string list;
    HttpRequest listRequest{releasesListUrl(), "application/vnd.github+json", kMaxReleaseListBytes};
    if (!env.mirrorBase.empty()) listRequest.stallLimit = env.hostStallLimit;
    HttpResult got = httpGetText(listRequest, list, stop);
    Status listed = got.status;
    if (listed.ok()) listed = newerReleases(list, *current, versions);
    if (!listed.ok() && listed.code != ErrorCode::Cancelled && !env.mirrorBase.empty()) {
        std::string latest;
        HttpRequest latestRequest{mirrorLatestUrl(), "application/json", kMaxLatestBytes};
        latestRequest.stallLimit = env.hostStallLimit;
        const HttpResult fromMirror = httpGetText(latestRequest, latest, stop);
        if (fromMirror.status.code == ErrorCode::Cancelled) {
            listed = fromMirror.status;
        } else if (fromMirror.status.ok() && newerFromLatest(latest, *current, versions).ok()) {
            listed = {};
        }
    }
    if (!listed.ok()) {
        result.status = listed;
        return result;
    }

    for (const Version& version : versions) {
        // The signature comes from the first host whose copy verifies. A release that a host does not have and no
        // host gave is skipped as not signed yet; when every host failed, the check fails.
        std::string text;
        CheckedSignature checked;
        Status verdict;
        Status problem;
        bool found = false;
        bool missing = false;
        for (const std::string& url : fileUrls(version, kSignatureName)) {
            HttpRequest request{url, "application/octet-stream", static_cast<long long>(kMaxSignatureBytes)};
            if (!env.mirrorBase.empty()) request.stallLimit = env.hostStallLimit;
            got = httpGetText(request, text, stop);
            if (got.status.code == ErrorCode::Cancelled) {
                result.status = got.status;
                return result;
            }
            if (!got.status.ok()) {
                if (got.status.code == ErrorCode::NetworkFailed && got.httpStatus == 404) {
                    missing = true;
                } else if (problem.ok()) {
                    problem = got.status;
                }
                continue;
            }
            found = true;
            verdict = checkSignature(text, env.keys, checked);
            if (verdict.ok() && checked.version != version) {
                verdict = fail(ErrorCode::SignatureInvalid, "The signed version is " + versionText(checked.version) +
                                                                ", not the version of the release.");
            }
            if (verdict.ok()) break;
        }
        if (!found) {
            if (missing) continue;
            result.status = problem;
            return result;
        }
        if (!verdict.ok()) {
            result.warnings.push_back({"signature_invalid", "Version " + versionText(version) +
                                                                " was skipped because its signature is not valid. " +
                                                                verdict.message});
            continue;
        }
        rememberSigned(stateFile(), version);
        if (state.highestSigned && version < *state.highestSigned) break;
        UpdateOffer offer;
        offer.version = versionText(version);
        offer.releaseUrl = releasePageUrl(version);
        offer.signature = text;
        offer.earlyPreview = version.major == 0;
        result.offer = std::move(offer);
        break;
    }
    return result;
}

// True only for an installed release, settings that could be read and the switch on.
bool shouldCheckAtStart(const Installation& installation, const SettingsLoad& settings)
{
    return installation.kind == InstallKind::Installed && settings.status.ok() && settings.settings.updateCheck;
}

}
