#pragma once

#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// HTTP(S) client built on each OS's native stack — WinHTTP on Windows,
// NSURLSession on macOS/iOS, libcurl on Linux/Android — so apps ship with
// zero bundled TLS/certificate code.

namespace yopp::net {

struct HttpRequest {
    std::string method = "GET";
    std::string url; // http:// or https://
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::chrono::milliseconds timeout{30000};
};

struct HttpResponse {
    int status = 0;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::string error; // non-empty on transport failure (DNS, TLS, timeout, ...)

    bool ok() const { return error.empty() && status >= 200 && status < 300; }
    std::string header(const std::string& name) const; // case-insensitive, "" if absent
};

// Asynchronous fetch: runs on a background thread, `onDone` is invoked on the
// UI thread, so it can touch app state and call invalidate() directly.
void fetch(const HttpRequest& request, std::function<void(HttpResponse)> onDone);

// Convenience GET.
void fetch(const std::string& url, std::function<void(HttpResponse)> onDone);

// Blocking variant for worker threads and CLI tools. Never call on the UI thread.
HttpResponse fetchSync(const HttpRequest& request);

} // namespace yopp::net
