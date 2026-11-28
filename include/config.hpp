#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace http {

struct Config {
    std::string host = "0.0.0.0";
    std::uint16_t port = 3000;
    int threads = 0;  // 0 = hardware concurrency

    std::size_t max_buffer_size = 2 * 1024 * 1024;
    std::size_t max_header_size = 16 * 1024;
    std::size_t max_header_count = 100;
    std::size_t max_body_size = 1 * 1024 * 1024;
    std::size_t max_request_line_size = 8 * 1024;
    std::size_t max_requests_per_connection = 1000;
    std::size_t max_static_file_size = 8 * 1024 * 1024;

    int header_timeout_ms = 30'000;
    int keep_alive_timeout_ms = 5'000;
    int shutdown_timeout_ms = 10'000;

    std::string static_dir = "public";

    // Override fields from environment variables; returns a validated config.
    static Config from_env();
};

}  // namespace http
