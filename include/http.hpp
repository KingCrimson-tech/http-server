#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace http {

struct Request {
    std::string method;
    std::string path;    // percent-encoded path without query
    std::string query;
    std::string http_version;
    std::map<std::string, std::string, std::less<>> headers;  // lowercase names
    std::string body;
    bool keep_alive = true;
};

struct Response {
    int status = 200;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    // When false, the connection must be closed after this response.
    bool keep_alive = true;
};

std::string_view status_message(int status);

// Lowercase header name helper.
std::string to_lower(std::string_view input);

// Percent-decode a URL path component. Returns false on malformed escapes or NUL.
bool percent_decode(std::string_view input, std::string& out);

// Serialize an HTTP/1.1 response head. HEAD/204/304 body suppression is handled
// by the caller (it needs Content-Length from the equivalent GET).
std::string build_head(const Response& response, std::string_view date,
                       std::size_t content_length);

// RFC 1123 date string, cached for one second to avoid per-request syscalls.
std::string_view cached_date();

std::string mime_type(std::string_view filename);

std::string json_escape(std::string_view input);

Response error_response(int status, std::string_view message);

}  // namespace http
