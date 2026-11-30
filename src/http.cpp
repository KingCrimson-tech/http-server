#include "http.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace http {
namespace {

constexpr std::string_view kServer = "raw-http-cpp";

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

struct CachedDate {
    std::chrono::steady_clock::time_point updated{};
    std::string value;
};

CachedDate& date_cache() {
    thread_local CachedDate cache;
    return cache;
}

}  // namespace

std::string_view status_message(int status) {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 413: return "Payload Too Large";
        case 414: return "URI Too Long";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 505: return "HTTP Version Not Supported";
        case 503: return "Service Unavailable";
        default: return "Unknown";
    }
}

std::string to_lower(std::string_view input) {
    std::string out(input);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool percent_decode(std::string_view input, std::string& out) {
    out.clear();
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] != '%') {
            out.push_back(input[i]);
            continue;
        }
        if (i + 2 >= input.size()) return false;
        const int hi = hex_value(input[i + 1]);
        const int lo = hex_value(input[i + 2]);
        if (hi < 0 || lo < 0) return false;
        const char c = static_cast<char>((hi << 4) | lo);
        if (c == '\0') return false;
        out.push_back(c);
        i += 2;
    }
    return true;
}

std::string build_head(const Response& response, std::string_view date,
                       std::size_t content_length) {
    std::string head;
    head.reserve(256);
    head.append("HTTP/1.1 ");
    head.append(std::to_string(response.status));
    head.push_back(' ');
    head.append(status_message(response.status));
    head.append("\r\n");

    bool has_content_type = false;
    bool has_connection = false;
    for (const auto& [name, value] : response.headers) {
        const auto lower = to_lower(name);
        if (lower == "content-type") has_content_type = true;
        if (lower == "connection") has_connection = true;
        head.append(name);
        head.append(": ");
        head.append(value);
        head.append("\r\n");
    }
    if (!has_content_type) {
        head.append("Content-Type: text/plain; charset=utf-8\r\n");
    }
    head.append("Content-Length: ");
    head.append(std::to_string(content_length));
    head.append("\r\n");
    if (!has_connection) {
        head.append("Connection: ");
        head.append(response.keep_alive ? "keep-alive" : "close");
        head.append("\r\n");
    }
    head.append("Date: ");
    head.append(date);
    head.append("\r\nServer: ");
    head.append(kServer);
    head.append("\r\n\r\n");
    return head;
}

std::string_view cached_date() {
    auto& cache = date_cache();
    const auto now = std::chrono::steady_clock::now();
    if (cache.updated.time_since_epoch().count() == 0 ||
        now - cache.updated >= std::chrono::seconds(1)) {
        cache.updated = now;
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
        gmtime_r(&t, &tm);
        char buf[64];
        std::strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S GMT", &tm);
        cache.value.assign(buf);
    }
    return cache.value;
}

std::string mime_type(std::string_view filename) {
    const auto dot = filename.rfind('.');
    if (dot == std::string_view::npos) return "application/octet-stream";
    const auto ext = to_lower(filename.substr(dot));
    if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js" || ext == ".mjs") return "text/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".txt") return "text/plain; charset=utf-8";
    if (ext == ".md") return "text/markdown; charset=utf-8";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".webp") return "image/webp";
    if (ext == ".woff") return "font/woff";
    if (ext == ".woff2") return "font/woff2";
    if (ext == ".pdf") return "application/pdf";
    return "application/octet-stream";
}

std::string json_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 2);
    for (unsigned char c : input) {
        switch (c) {
            case '"': out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

Response error_response(int status, std::string_view message) {
    Response res;
    res.status = status;
    res.keep_alive = false;
    res.headers.emplace_back("Content-Type", "application/json; charset=utf-8");
    res.body = "{\"error\":" + std::to_string(status) + ",\"message\":\"" +
               json_escape(message) + "\"}";
    return res;
}

}  // namespace http
