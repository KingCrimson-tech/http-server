#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "config.hpp"
#include "http.hpp"

namespace http {

/**
 * Request dispatcher. Each reactor thread owns its own Router instance, so
 * the static-file cache needs no locking.
 */
class Router {
public:
    explicit Router(const Config& cfg, int reactor_index = 0);

    Response route(const Request& req);

    // Sum of per-reactor counters for /metrics.
    static std::uint64_t total_requests();

private:
    struct CachedFile {
        std::int64_t mtime_ns = 0;
        std::uintmax_t size = 0;
        std::string content;
    };

    Config cfg_;
    int reactor_index_ = 0;
    std::string static_root_;
    std::chrono::steady_clock::time_point start_;
    std::unordered_map<std::string, CachedFile> file_cache_;

    Response serve_static(const Request& req);
    const std::string* load_file(const std::string& path, std::size_t& size_out);
};

}  // namespace http
