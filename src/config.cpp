#include "config.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <thread>

namespace http {
namespace {

std::size_t env_size(const char* name, std::size_t fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') return fallback;
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 10);
    if (end == value || *end != '\0' || parsed == 0 ||
        parsed > std::numeric_limits<std::size_t>::max()) {
        return fallback;
    }
    return static_cast<std::size_t>(parsed);
}

}  // namespace

Config Config::from_env() {
    Config cfg;

    if (const char* host = std::getenv("HOST")) {
        if (*host != '\0') cfg.host = host;
    }
    cfg.port = static_cast<std::uint16_t>(
        std::min<std::size_t>(env_size("PORT", 3000), 65535));
    if (cfg.port == 0) cfg.port = 3000;

    const std::size_t hw = std::max(1u, std::thread::hardware_concurrency());
    cfg.threads = static_cast<int>(std::min<std::size_t>(env_size("THREADS", hw), 256));

    cfg.max_buffer_size = env_size("MAX_BUFFER_SIZE", cfg.max_buffer_size);
    cfg.max_header_size = env_size("MAX_HEADER_SIZE", cfg.max_header_size);
    cfg.max_header_count = env_size("MAX_HEADER_COUNT", cfg.max_header_count);
    cfg.max_body_size = env_size("MAX_BODY_SIZE", cfg.max_body_size);
    cfg.max_request_line_size = env_size("MAX_REQUEST_LINE", cfg.max_request_line_size);
    cfg.max_requests_per_connection =
        env_size("MAX_REQUESTS_PER_CONNECTION", cfg.max_requests_per_connection);
    cfg.max_static_file_size = env_size("MAX_STATIC_FILE_SIZE", cfg.max_static_file_size);

    cfg.header_timeout_ms = static_cast<int>(
        std::min<std::size_t>(env_size("HEADER_TIMEOUT_MS", 30'000), 3'600'000));
    cfg.keep_alive_timeout_ms = static_cast<int>(
        std::min<std::size_t>(env_size("KEEP_ALIVE_TIMEOUT_MS", 5'000), 3'600'000));
    cfg.shutdown_timeout_ms = static_cast<int>(
        std::min<std::size_t>(env_size("SHUTDOWN_TIMEOUT_MS", 10'000), 3'600'000));

    if (const char* dir = std::getenv("STATIC_DIR")) {
        if (*dir != '\0') cfg.static_dir = dir;
    }

    return cfg;
}

}  // namespace http
