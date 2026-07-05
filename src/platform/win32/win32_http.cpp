// HTTP(S) via WinHTTP: the OS handles TLS, certificates, proxies, and
// redirects, so yopp apps ship no networking dependencies at all.

#include "win32_util.hpp"

#include "yopp/async/dispatch.hpp"
#include "yopp/net/http.hpp"

#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <thread>

namespace yopp::net {

namespace {

using platform::win32::narrow;
using platform::win32::widen;

std::string winError(const char* stage) {
    return std::string(stage) + " failed (error " + std::to_string(GetLastError()) + ")";
}

struct HandleCloser {
    HINTERNET h;
    ~HandleCloser() {
        if (h) WinHttpCloseHandle(h);
    }
};

void parseHeaders(const std::wstring& raw,
                  std::vector<std::pair<std::string, std::string>>& out) {
    // Raw format: status line, then "Name: value\r\n" pairs.
    std::size_t pos = raw.find(L"\r\n");
    while (pos != std::wstring::npos) {
        const std::size_t lineStart = pos + 2;
        const std::size_t lineEnd = raw.find(L"\r\n", lineStart);
        if (lineEnd == std::wstring::npos || lineEnd == lineStart) break;
        const std::wstring line = raw.substr(lineStart, lineEnd - lineStart);
        const std::size_t colon = line.find(L':');
        if (colon != std::wstring::npos) {
            std::wstring value = line.substr(colon + 1);
            while (!value.empty() && value.front() == L' ') value.erase(value.begin());
            out.emplace_back(narrow(line.substr(0, colon)), narrow(value));
        }
        pos = lineEnd;
    }
}

} // namespace

std::string HttpResponse::header(const std::string& name) const {
    auto equalsIgnoreCase = [](const std::string& a, const std::string& b) {
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                   return std::tolower(std::uint8_t(x)) == std::tolower(std::uint8_t(y));
               });
    };
    for (const auto& [key, value] : headers) {
        if (equalsIgnoreCase(key, name)) return value;
    }
    return {};
}

HttpResponse fetchSync(const HttpRequest& request) {
    HttpResponse resp;

    const std::wstring url = widen(request.url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength =
        DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        resp.error = "invalid URL: " + request.url;
        return resp;
    }
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring pathAndQuery = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) +
                                std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (pathAndQuery.empty()) pathAndQuery = L"/";
    const bool secureScheme = uc.nScheme == INTERNET_SCHEME_HTTPS;

    HINTERNET session = WinHttpOpen(L"yopp/0.2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"yopp/0.2", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        resp.error = winError("WinHttpOpen");
        return resp;
    }
    HandleCloser closeSession{session};

    const int ms = int(request.timeout.count());
    WinHttpSetTimeouts(session, ms, ms, ms, ms);

    HINTERNET connection = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
    if (!connection) {
        resp.error = winError("WinHttpConnect");
        return resp;
    }
    HandleCloser closeConnection{connection};

    HINTERNET handle = WinHttpOpenRequest(
        connection, widen(request.method).c_str(), pathAndQuery.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        secureScheme ? WINHTTP_FLAG_SECURE : 0);
    if (!handle) {
        resp.error = winError("WinHttpOpenRequest");
        return resp;
    }
    HandleCloser closeRequest{handle};

    std::wstring headerBlock;
    for (const auto& [key, value] : request.headers) {
        headerBlock += widen(key) + L": " + widen(value) + L"\r\n";
    }

    const BOOL sent = WinHttpSendRequest(
        handle,
        headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str(),
        headerBlock.empty() ? 0 : DWORD(headerBlock.size()),
        request.body.empty() ? WINHTTP_NO_REQUEST_DATA
                             : const_cast<char*>(request.body.data()),
        DWORD(request.body.size()), DWORD(request.body.size()), 0);
    if (!sent) {
        resp.error = winError("send");
        return resp;
    }
    if (!WinHttpReceiveResponse(handle, nullptr)) {
        resp.error = winError("receive");
        return resp;
    }

    DWORD status = 0, statusSize = sizeof(status);
    WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                        WINHTTP_NO_HEADER_INDEX);
    resp.status = int(status);

    DWORD rawSize = 0;
    WinHttpQueryHeaders(handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                        WINHTTP_NO_OUTPUT_BUFFER, &rawSize, WINHTTP_NO_HEADER_INDEX);
    if (rawSize > 0) {
        std::wstring raw(rawSize / sizeof(wchar_t), L'\0');
        if (WinHttpQueryHeaders(handle, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &rawSize,
                                WINHTTP_NO_HEADER_INDEX)) {
            parseHeaders(raw, resp.headers);
        }
    }

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(handle, &available)) {
            resp.error = winError("read");
            return resp;
        }
        if (available == 0) break;
        const std::size_t offset = resp.body.size();
        resp.body.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(handle, resp.body.data() + offset, available, &read)) {
            resp.error = winError("read");
            return resp;
        }
        resp.body.resize(offset + read);
        if (read == 0) break;
    }

    return resp;
}

void fetch(const HttpRequest& request, std::function<void(HttpResponse)> onDone) {
    std::thread([request, onDone = std::move(onDone)]() mutable {
        HttpResponse resp = fetchSync(request);
        async::postToMainThread(
            [onDone = std::move(onDone), resp = std::move(resp)]() mutable {
                if (onDone) onDone(std::move(resp));
            });
    }).detach();
}

void fetch(const std::string& url, std::function<void(HttpResponse)> onDone) {
    HttpRequest req;
    req.url = url;
    fetch(req, std::move(onDone));
}

} // namespace yopp::net
