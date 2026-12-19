#pragma once
#include <optional>
#include <string>

namespace li {

// HTTPS GET via WinHTTP. Returns the body only on HTTP 200 and size <= maxBytes.
std::optional<std::string> HttpsGet(const wchar_t* host, const wchar_t* path, size_t maxBytes = 16u * 1024u * 1024u);

}  // namespace li
