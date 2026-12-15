#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;
int checks = 0;

void check(bool ok, const char* label, int line) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "FAIL (line " << line << "): " << label << '\n';
    }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

constexpr int kPort = 18081;

int connect_server() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kPort);
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

// Reads one full HTTP response (head + Content-Length body).
std::string read_response(int fd) {
    std::string data;
    char buf[4096];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        data.append(buf, static_cast<std::size_t>(n));
        const auto head_end = data.find("\r\n\r\n");
        if (head_end == std::string::npos) continue;
        const auto cl = data.find("Content-Length: ");
        if (cl == std::string::npos || cl > head_end) return data;
        const auto length = std::strtoull(data.c_str() + cl + 16, nullptr, 10);
        if (data.size() >= head_end + 4 + length) return data;
    }
    return data;
}

std::string read_all(int fd) {
    std::string data;
    char buf[4096];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        data.append(buf, static_cast<std::size_t>(n));
    }
    return data;
}

std::string request(std::string_view raw) {
    const int fd = connect_server();
    if (fd < 0) return {};
    const ssize_t ignored = ::write(fd, raw.data(), raw.size());
    (void)ignored;
    std::string res = read_response(fd);
    ::close(fd);
    return res;
}

}  // namespace

int main() {
    pid_t pid = ::fork();
    if (pid == 0) {
        setenv("PORT", std::to_string(kPort).c_str(), 1);
        setenv("THREADS", "4", 1);
        setenv("STATIC_DIR", "public", 1);
        ::execl("./http_server", "./http_server", static_cast<char*>(nullptr));
        _exit(127);
    }

    bool ready = false;
    for (int i = 0; i < 60; ++i) {
        const int fd = connect_server();
        if (fd >= 0) {
            ::close(fd);
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!ready) {
        std::cerr << "server failed to start\n";
        ::kill(pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
        return 1;
    }

    // Basic GET
    std::string res = request("GET /json HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(res.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(res.find("\"message\"") != std::string::npos);
    CHECK(res.find("Connection: keep-alive\r\n") != std::string::npos);

    // Keep-alive: multiple sequential requests on one connection
    {
        const int fd = connect_server();
        for (int i = 0; i < 3; ++i) {
            const std::string raw = "GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n";
            CHECK(::write(fd, raw.data(), raw.size()) == static_cast<ssize_t>(raw.size()));
            const std::string r = read_response(fd);
            CHECK(r.starts_with("HTTP/1.1 200 OK\r\n"));
        }
        ::close(fd);
    }

    // Pipelining: three requests in a single write
    {
        const int fd = connect_server();
        const std::string pipelined =
            "GET /health HTTP/1.1\r\nHost: a\r\n\r\n"
            "GET /json HTTP/1.1\r\nHost: a\r\n\r\n"
            "GET / HTTP/1.1\r\nHost: a\r\nConnection: close\r\n\r\n";
        CHECK(::write(fd, pipelined.data(), pipelined.size()) ==
              static_cast<ssize_t>(pipelined.size()));
        const std::string r = read_all(fd);
        const auto count = [](std::string_view s, std::string_view needle) {
            std::size_t n = 0, pos = 0;
            while ((pos = s.find(needle, pos)) != std::string_view::npos) {
                ++n;
                pos += needle.size();
            }
            return n;
        };
        CHECK(count(r, "HTTP/1.1 200 OK") == 3);
        CHECK(r.find("Connection: close\r\n") != std::string::npos);
        ::close(fd);
    }

    // Partial reads (simulated fragmented TCP)
    {
        const int fd = connect_server();
        const std::string raw = "GET /echo?k=v HTTP/1.1\r\nHost: localhost\r\n\r\n";
        for (std::size_t i = 0; i < raw.size(); i += 5) {
            const std::size_t len = std::min<std::size_t>(5, raw.size() - i);
            CHECK(::write(fd, raw.data() + i, len) == static_cast<ssize_t>(len));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const std::string r = read_response(fd);
        CHECK(r.starts_with("HTTP/1.1 200 OK\r\n"));
        CHECK(r.find("\"query\":\"k=v\"") != std::string::npos);
        ::close(fd);
    }

    // HEAD keeps Content-Length but suppresses the body
    res = request("HEAD / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(res.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(res.find("Content-Length: ") != std::string::npos);
    CHECK(res.ends_with("\r\n\r\n"));

    // POST /echo with body
    res = request("POST /echo HTTP/1.1\r\nHost: localhost\r\nContent-Length: 11\r\n\r\nhello world");
    CHECK(res.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(res.find("\"body\":\"hello world\"") != std::string::npos);

    // Static file and path traversal guard
    res = request("GET /static/index.html HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(res.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(res.find("text/html; charset=utf-8") != std::string::npos);
    CHECK(res.find("Served from disk") != std::string::npos);

    res = request("GET /static/%2e%2e/config.hpp HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(res.find("403 Forbidden") != std::string::npos);

    // Error responses
    res = request("get / HTTP/1.1\r\n\r\n");
    CHECK(res.find("400 Bad Request") != std::string::npos);
    res = request("GET /missing HTTP/1.1\r\n\r\n");
    CHECK(res.find("404 Not Found") != std::string::npos);
    res = request("POST /json HTTP/1.1\r\n\r\n");
    CHECK(res.find("405 Method Not Allowed") != std::string::npos);

    // Concurrent connections
    std::atomic<int> ok{0};
    std::vector<std::thread> clients;
    for (int i = 0; i < 40; ++i) {
        clients.emplace_back([&ok] {
            for (int j = 0; j < 5; ++j) {
                const std::string r = request("GET /health HTTP/1.1\r\nHost: c\r\n\r\n");
                if (r.starts_with("HTTP/1.1 200 OK\r\n")) ok.fetch_add(1);
            }
        });
    }
    for (auto& t : clients) t.join();
    CHECK(ok.load() == 200);

    // Graceful shutdown on SIGTERM
    ::kill(pid, SIGTERM);
    int status = 0;
    ::waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);

    std::cout << "integration checks: " << checks << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
