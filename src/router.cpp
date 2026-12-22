#include "router.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <unistd.h>

namespace http {
namespace fs = std::filesystem;

namespace {

constexpr std::string_view kJsonHeaders = "application/json; charset=utf-8";
constexpr std::string_view kHtmlHeaders = "text/html; charset=utf-8";

constexpr std::string_view kHtmlPage = R"html(<!doctype html>
<html lang="en">
<head><meta charset="utf-8"><title>Raw HTTP Server (C++)</title>
<style>body{font:16px system-ui,sans-serif;max-width:46rem;margin:4rem auto;padding:0 1rem;color:#222}
code{background:#eee;padding:.1rem .3rem;border-radius:3px}a{color:#06c}</style></head>
<body>
<h1>Raw HTTP Server (C++20)</h1>
<p>Running on POSIX TCP sockets with <code>epoll</code> &mdash; no framework, no <code>node:http</code> on the data plane.</p>
<ul>
  <li><a href="/json">/json</a> &mdash; JSON response</li>
  <li><a href="/health">/health</a> &mdash; health check</li>
  <li><a href="/echo">/echo</a> &mdash; echo request metadata</li>
  <li><a href="/metrics">/metrics</a> &mdash; server counters</li>
  <li><a href="/static/index.html">/static/index.html</a> &mdash; static file</li>
</ul>
</body></html>)html";

std::string iso_timestamp() {
    struct ClockCache {
        std::time_t last = 0;
        std::string value;
    };
    thread_local ClockCache cache;
    const std::time_t now = std::time(nullptr);
    if (now != cache.last) {
        cache.last = now;
        std::tm tm{};
        gmtime_r(&now, &tm);
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        cache.value.assign(buf);
    }
    return cache.value;
}

Response make_json(std::string body) {
    Response res;
    res.headers.emplace_back("Content-Type", std::string(kJsonHeaders));
    res.body = std::move(body);
    return res;
}

Response method_not_allowed(std::string_view allow) {
    Response res = error_response(405, "Method Not Allowed");
    res.keep_alive = true;
    res.headers.emplace_back("Allow", std::string(allow));
    return res;
}

bool path_is_within(const fs::path& root, const fs::path& target) {
    const auto rel = target.lexically_relative(root);
    return !rel.empty() && !rel.is_absolute() && (*rel.begin()).string() != "..";
}

}  // namespace

namespace {
constexpr std::size_t kMaxCounters = 64;
std::array<std::atomic<std::uint64_t>, kMaxCounters>& reactor_counters() {
    static std::array<std::atomic<std::uint64_t>, kMaxCounters> counters{};
    return counters;
}
}  // namespace

std::uint64_t Router::total_requests() {
    std::uint64_t sum = 0;
    for (const auto& counter : reactor_counters()) {
        sum += counter.load(std::memory_order_relaxed);
    }
    return sum;
}

Router::Router(const Config& cfg, int reactor_index)
    : cfg_(cfg), reactor_index_(reactor_index),
      static_root_([&] {
          std::error_code ec;
          return fs::weakly_canonical(fs::path(cfg.static_dir), ec).string();
      }()),
      start_(std::chrono::steady_clock::now()) {}


Response Router::route(const Request& req) {
    reactor_counters()[static_cast<std::size_t>(reactor_index_) % kMaxCounters]
        .fetch_add(1, std::memory_order_relaxed);
    const std::string_view path = req.path;
    const std::string_view method = req.method;
    const bool is_get_or_head = (method == "GET" || method == "HEAD");

    if (path == "/static" || path.starts_with("/static/")) {
        if (!is_get_or_head) return method_not_allowed("GET, HEAD");
        return serve_static(req);
    }

    if (path == "/") {
        if (!is_get_or_head) return method_not_allowed("GET, HEAD");
        Response res;
        res.headers.emplace_back("Content-Type", std::string(kHtmlHeaders));
        res.body = std::string(kHtmlPage);
        return res;
    }

    if (path == "/json") {
        if (!is_get_or_head) return method_not_allowed("GET, HEAD");
        return make_json("{\"message\":\"Hello from a hand-written HTTP parser\",\"timestamp\":\"" +
                         iso_timestamp() + "\",\"pid\":" + std::to_string(getpid()) + "}");
    }

    if (path == "/health") {
        if (!is_get_or_head) return method_not_allowed("GET, HEAD");
        const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - start_).count();
        return make_json("{\"status\":\"ok\",\"uptimeSeconds\":" + std::to_string(uptime) +
                         ",\"pid\":" + std::to_string(getpid()) +
                         ",\"threads\":" + std::to_string(cfg_.threads) + "}");
    }

    if (path == "/metrics") {
        if (!is_get_or_head) return method_not_allowed("GET, HEAD");
        const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - start_).count();
        return make_json("{\"requests\":" + std::to_string(total_requests()) +
                         ",\"uptimeSeconds\":" + std::to_string(uptime) +
                         ",\"threads\":" + std::to_string(cfg_.threads) + "}");
    }

    if (path == "/echo") {
        if (method != "GET" && method != "HEAD" && method != "POST" &&
            method != "PUT" && method != "PATCH" && method != "DELETE" &&
            method != "OPTIONS") {
            return method_not_allowed("GET, HEAD, POST, PUT, PATCH, DELETE, OPTIONS");
        }
        std::string body = "{\"method\":\"" + json_escape(method) +
                           "\",\"path\":\"" + json_escape(path) +
                           "\",\"query\":\"" + json_escape(req.query) +
                           "\",\"headers\":{";
        bool first = true;
        for (const auto& [name, value] : req.headers) {
            if (!first) body.push_back(',');
            first = false;
            body.push_back('"');
            body.append(json_escape(name));
            body.append("\":\"");
            body.append(json_escape(value));
            body.push_back('"');
        }
        body.append("},\"body\":\"");
        body.append(json_escape(req.body));
        body.append("\"}");
        return make_json(std::move(body));
    }

    return error_response(404, "No route for " + std::string(path));
}

const std::string* Router::load_file(const std::string& path, std::size_t& size_out) {
    std::error_code ec;
    const auto last = fs::last_write_time(path, ec);
    if (ec) return nullptr;
    const auto file_size = fs::file_size(path, ec);
    if (ec || file_size > cfg_.max_static_file_size) return nullptr;

    const auto mtime_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        last.time_since_epoch()).count();
    auto it = file_cache_.find(path);
    if (it != file_cache_.end() && it->second.mtime_ns == mtime_ns &&
        it->second.size == file_size) {
        size_out = it->second.content.size();
        return &it->second.content;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) return nullptr;
    std::string content;
    content.resize(static_cast<std::size_t>(file_size));
    if (!file.read(content.data(), static_cast<std::streamsize>(content.size()))) {
        return nullptr;
    }

    auto [cached, inserted] = file_cache_.try_emplace(path);
    cached->second.mtime_ns = mtime_ns;
    cached->second.size = file_size;
    cached->second.content = std::move(content);
    size_out = cached->second.content.size();
    return &cached->second.content;
}

Response Router::serve_static(const Request& req) {
    std::string rel = (req.path == "/static")
        ? std::string{}
        : std::string(req.path).substr(std::string("/static/").size());
    if (rel.empty() || rel.ends_with('/')) rel.append("index.html");

    std::string decoded;
    if (!percent_decode(rel, decoded)) {
        return error_response(400, "Invalid URL encoding");
    }
    if (decoded.find('\0') != std::string::npos) {
        return error_response(400, "Invalid path");
    }

    std::error_code ec;
    const fs::path root(static_root_);

    fs::path target = (root / decoded).lexically_normal();
    if (!path_is_within(root, target)) {
        return error_response(403, "Forbidden");
    }

    auto st = fs::status(target, ec);
    if (!ec && fs::is_directory(st)) {
        target = (target / "index.html").lexically_normal();
        if (!path_is_within(root, target)) {
            return error_response(403, "Forbidden");
        }
        st = fs::status(target, ec);
    }
    if (ec || !fs::is_regular_file(st)) {
        return error_response(404, "File not found");
    }

    std::size_t size = 0;
    const std::string* content = load_file(target.string(), size);
    if (content == nullptr) {
        return error_response(404, "File not found");
    }

    Response res;
    res.status = 200;
    res.headers.emplace_back("Content-Type", mime_type(target.filename().string()));
    res.headers.emplace_back("Cache-Control", "public, max-age=60");
    res.body = *content;
    return res;
}

}  // namespace http
