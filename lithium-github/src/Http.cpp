#include "Http.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <winhttp.h>

#include <memory>

namespace li {
namespace {
struct InternetCloser {
    using pointer = HINTERNET;
    void operator()(HINTERNET h) const {
        if (h) WinHttpCloseHandle(h);
    }
};
using UniqueInternet = std::unique_ptr<void, InternetCloser>;
}  // namespace

std::optional<std::string> HttpsGet(const wchar_t* host, const wchar_t* path, size_t maxBytes) {
    UniqueInternet session(WinHttpOpen(L"lithium-offset-fetch/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return std::nullopt;
    WinHttpSetTimeouts(session.get(), 5000, 5000, 8000, 8000);

    UniqueInternet connection(WinHttpConnect(session.get(), host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!connection) return std::nullopt;

    UniqueInternet request(WinHttpOpenRequest(connection.get(), L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) return std::nullopt;

    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        return std::nullopt;
    if (!WinHttpReceiveResponse(request.get(), nullptr)) return std::nullopt;

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX))
        return std::nullopt;
    if (status != 200) return std::nullopt;

    std::string body;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) return std::nullopt;
        if (available == 0) break;
        if (body.size() + available > maxBytes) return std::nullopt;
        const size_t old = body.size();
        body.resize(old + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), body.data() + old, available, &read)) return std::nullopt;
        body.resize(old + read);
    }
    if (body.empty()) return std::nullopt;
    return body;
}

}  // namespace li
