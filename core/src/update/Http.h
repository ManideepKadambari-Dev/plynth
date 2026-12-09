#pragma once

#include "plynth/core/Status.h"

#include <chrono>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// HTTPS for the updater, through Windows' WinHTTP, so core needs no TLS library.
namespace plynth::update_detail {

// One GET request.
struct HttpRequest {
    std::string url;
    std::string accept;
    long long maxBytes = 0;
    // The hosts this request and its redirects may reach. Empty: the environment's list, the updater's hosts.
    std::vector<std::string> allowedHosts;
    // Above 0: asks for the body from this byte on, to resume a download that was cut.
    long long from = 0;
    // How long the server may send nothing before the request fails. 0: the environment's stall limit.
    std::chrono::milliseconds stallLimit{0};
};

// The answer of a request. httpStatus is the last status the server gave, 0 when none came.
struct HttpResult {
    Status status;
    int httpStatus = 0;
    long long received = 0;
};

// The most redirects followed.
inline constexpr int kMaxRedirects = 5;

// Receives the body in pieces. A failed status ends the request with that status.
using HttpSink = std::function<Status(std::string_view piece)>;

// Told before the first piece where the body starts in the whole file (request.from when the server resumed,
// 0 when it sent the whole file again) and the length of the body to come (0 when not announced). A failed
// status ends the request with that status.
using HttpStart = std::function<Status(long long from, long long length)>;

// Sends a GET and passes the body to sink. onStart, when given, is called before the first piece. Refuses an address that is not https, has a user name, or names a host off the allow list
// (request.allowedHosts, else the environment's), for the first request and every redirect. NetworkFailed for
// every failure of the network or the server, a stall, a body that is short or too big, or a status other than
// 200 (or 206 for a resumed request whose range starts at request.from). Cancelled when stopped.
HttpResult httpGet(const HttpRequest& request, const HttpSink& sink, const HttpStart& onStart = {},
                   std::stop_token stop = {});

// The same, with the body collected into text.
HttpResult httpGetText(const HttpRequest& request, std::string& body, std::stop_token stop = {});

// How many connections this process opened for the updater, so a test can see that none was made.
long long httpConnectionCount();

// The hosts the shipped program may reach.
const std::vector<std::string>& defaultAllowedHosts();

}
