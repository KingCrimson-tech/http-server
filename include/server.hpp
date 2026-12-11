#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "config.hpp"
#include "parser.hpp"
#include "router.hpp"

namespace http {

class Server {
public:
    explicit Server(Config cfg);
    ~Server();

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Blocks until SIGINT/SIGTERM or an internal error, then shuts down gracefully.
    int run();

private:
    struct Connection {
        int fd = -1;
        Parser parser;
        std::string out;
        std::size_t out_pos = 0;
        std::chrono::steady_clock::time_point last_activity;
        std::size_t requests_served = 0;
        bool close_after = false;
        bool read_eof = false;
        bool epoll_out = false;

        Connection(int fd_, const Config& cfg)
            : fd(fd_), parser(cfg), last_activity(std::chrono::steady_clock::now()) {}
    };

    Config cfg_;
    int shutdown_fd_ = -1;
    std::atomic<bool> stopping_{false};
    std::vector<std::thread> reactors_;

    void reactor_loop(int index);
    void handle_client(Connection& conn, std::uint32_t events, Router& router,
                       std::unordered_map<int, Connection>& connections, int epfd);
    void flush_out(Connection& conn, int epfd,
                   std::unordered_map<int, Connection>& connections);
    void close_connection(int fd, std::unordered_map<int, Connection>& connections, int epfd);
    void queue_response(Connection& conn, Response& res, bool omit_body);
};

}  // namespace http
