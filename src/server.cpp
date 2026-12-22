#include "server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>

namespace http {
namespace {

int set_epoll(int epfd, int op, int fd, std::uint32_t events) {
    epoll_event ev{};
    ev.events = events;
    ev.data.fd = fd;
    while (::epoll_ctl(epfd, op, fd, &ev) < 0) {
        if (errno == EINTR) continue;
        return -1;
    }
    return 0;
}

int create_listener(const Config& cfg) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        std::perror("[server] socket");
        return -1;
    }

    int yes = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(cfg.port);
    if (::inet_pton(AF_INET, cfg.host.c_str(), &addr.sin_addr) != 1) {
        std::cerr << "[server] invalid IPv4 address: " << cfg.host << '\n';
        ::close(fd);
        return -1;
    }

    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::perror("[server] bind");
        ::close(fd);
        return -1;
    }
    if (::listen(fd, SOMAXCONN) < 0) {
        std::perror("[server] listen");
        ::close(fd);
        return -1;
    }
    return fd;
}

bool set_tcp_nodelay(int fd) {
    int yes = 1;
    return ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes)) == 0;
}

std::chrono::milliseconds elapsed_ms(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - since);
}

}  // namespace

Server::Server(Config cfg) : cfg_(std::move(cfg)) {}

Server::~Server() {
    if (shutdown_fd_ >= 0) ::close(shutdown_fd_);
}

int Server::run() {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    ::pthread_sigmask(SIG_BLOCK, &signals, nullptr);

    shutdown_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (shutdown_fd_ < 0) {
        std::perror("[server] eventfd");
        return 1;
    }

    std::cout << "[server] listening on " << cfg_.host << ':' << cfg_.port
              << " with " << cfg_.threads << " epoll reactor threads (pid "
              << ::getpid() << ")\n" << std::flush;

    reactors_.reserve(static_cast<std::size_t>(cfg_.threads));
    for (int i = 0; i < cfg_.threads; ++i) {
        reactors_.emplace_back(&Server::reactor_loop, this, i);
    }

    int sig = 0;
    ::sigwait(&signals, &sig);
    std::cout << "\n[server] " << (sig == SIGINT ? "SIGINT" : "SIGTERM")
              << " received; draining connections\n" << std::flush;

    stopping_.store(true, std::memory_order_release);
    const std::uint64_t one = 1;
    const ssize_t ignored = ::write(shutdown_fd_, &one, sizeof(one));
    (void)ignored;

    for (auto& thread : reactors_) {
        thread.join();
    }
    std::cout << "[server] shutdown complete\n" << std::flush;
    return 0;
}

void Server::reactor_loop(int index) {
    Router router(cfg_, index);
    const int listen_fd = create_listener(cfg_);
    if (listen_fd < 0) {
        stopping_.store(true, std::memory_order_release);
        return;
    }
    const int epfd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epfd < 0) {
        std::perror("[server] epoll_create1");
        ::close(listen_fd);
        stopping_.store(true, std::memory_order_release);
        return;
    }
    if (set_epoll(epfd, EPOLL_CTL_ADD, listen_fd, EPOLLIN) < 0 ||
        set_epoll(epfd, EPOLL_CTL_ADD, shutdown_fd_, EPOLLIN) < 0) {
        std::perror("[server] epoll_ctl");
        ::close(epfd);
        ::close(listen_fd);
        stopping_.store(true, std::memory_order_release);
        return;
    }

    std::unordered_map<int, Connection> connections;
    std::vector<epoll_event> events(1024);
    auto last_housekeeping = std::chrono::steady_clock::now();
    auto shutdown_deadline = std::chrono::steady_clock::time_point::max();

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (stopping_.load(std::memory_order_acquire) &&
            shutdown_deadline == std::chrono::steady_clock::time_point::max()) {
            shutdown_deadline = now + std::chrono::milliseconds(cfg_.shutdown_timeout_ms);
        }
        if (now >= shutdown_deadline) break;
        if (stopping_.load(std::memory_order_acquire) && connections.empty()) break;

        const int timeout_ms = stopping_.load(std::memory_order_acquire) ? 100 : 500;
        const int n = ::epoll_wait(epfd, events.data(), static_cast<int>(events.size()), timeout_ms);
        if (n < 0) {
            if (errno == EINTR) continue;
            std::perror("[server] epoll_wait");
            break;
        }

        for (int i = 0; i < n; ++i) {
            const int fd = events[i].data.fd;
            const std::uint32_t ev = events[i].events;
            if (fd == shutdown_fd_) {
                std::uint64_t wakeup = 0;
                const ssize_t ignored = ::read(shutdown_fd_, &wakeup, sizeof(wakeup));
                (void)ignored;
                continue;
            }
            if (fd == listen_fd) {
                if (stopping_.load(std::memory_order_acquire)) continue;
                while (true) {
                    const int cfd = ::accept4(listen_fd, nullptr, nullptr,
                                              SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (cfd < 0) {
                        if (errno == EINTR) continue;
                        break;  // EAGAIN / EWOULDBLOCK or transient error
                    }
                    set_tcp_nodelay(cfd);
                    connections.try_emplace(cfd, cfd, cfg_);
                    if (set_epoll(epfd, EPOLL_CTL_ADD, cfd, EPOLLIN | EPOLLRDHUP) < 0) {
                        close_connection(cfd, connections, epfd);
                    }
                }
                continue;
            }

            auto it = connections.find(fd);
            if (it == connections.end()) continue;
            handle_client(it->second, ev, router, connections, epfd);
        }

        const auto current = std::chrono::steady_clock::now();
        const bool stopping = stopping_.load(std::memory_order_acquire);
        if (stopping || current - last_housekeeping >= std::chrono::milliseconds(500)) {
            last_housekeeping = current;
            for (auto it = connections.begin(); it != connections.end(); ) {
                Connection& conn = it->second;
                const int fd = it->first;
                ++it;

                const bool draining = conn.close_after || conn.out_pos < conn.out.size();
                const bool partial_request = conn.parser.buffered() > 0;
                const int idle_limit = stopping ? 0
                    : (partial_request ? cfg_.header_timeout_ms : cfg_.keep_alive_timeout_ms);
                const auto age = elapsed_ms(conn.last_activity).count();
                if (age >= idle_limit && !draining) {
                    close_connection(fd, connections, epfd);
                } else if (age >= 2 * cfg_.shutdown_timeout_ms) {
                    close_connection(fd, connections, epfd);
                }
            }
        }
    }

    for (auto it = connections.begin(); it != connections.end(); ) {
        const int fd = it->first;
        ++it;
        close_connection(fd, connections, epfd);
    }
    ::close(epfd);
    ::close(listen_fd);
    (void)index;
}

void Server::handle_client(Connection& conn, std::uint32_t events, Router& router,
                           std::unordered_map<int, Connection>& connections, int epfd) {
    if (events & (EPOLLERR | EPOLLHUP)) {
        close_connection(conn.fd, connections, epfd);
        return;
    }
    if (events & EPOLLRDHUP) conn.read_eof = true;

    if (events & EPOLLIN) {
        char buf[65536];
        while (true) {
            const ssize_t n = ::read(conn.fd, buf, sizeof(buf));
            if (n > 0) {
                auto results = conn.parser.feed(std::string_view(buf, static_cast<std::size_t>(n)));
                for (auto& result : results) {
                    if (result.kind == FeedResultKind::Error) {
                        Response err = error_response(result.status, result.message);
                        queue_response(conn, err, false);
                        conn.close_after = true;
                        break;
                    }
                    if (result.kind == FeedResultKind::Request) {
                        const bool is_head = (result.request.method == "HEAD");
                        const bool req_keep_alive = result.request.keep_alive;
                        Response res = router.route(std::move(result.request));
                        res.keep_alive = res.keep_alive && req_keep_alive;
                        const bool keep_alive = res.keep_alive &&
                            ++conn.requests_served < cfg_.max_requests_per_connection;
                        if (!keep_alive) conn.close_after = true;
                        queue_response(conn, res, is_head);
                    }
                }
                conn.last_activity = std::chrono::steady_clock::now();
                if (conn.parser.errored() || conn.close_after || conn.read_eof) break;
            } else if (n == 0) {
                conn.read_eof = true;
                break;
            } else if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            } else {
                conn.read_eof = true;
                conn.close_after = true;
                break;
            }
        }
    }

    if (conn.parser.errored() || conn.read_eof) conn.close_after = true;
    flush_out(conn, epfd, connections);
}

void Server::queue_response(Connection& conn, Response& res, bool is_head) {
    const bool omit_body = is_head || res.status == 204 || res.status == 304;
    const std::size_t length = (res.status == 204 || res.status == 304) ? 0 : res.body.size();
    conn.out.append(build_head(res, cached_date(), length));
    if (!omit_body) conn.out.append(res.body);
}

void Server::flush_out(Connection& conn, int epfd,
                       std::unordered_map<int, Connection>& connections) {
    while (conn.out_pos < conn.out.size()) {
        const ssize_t n = ::write(conn.fd, conn.out.data() + conn.out_pos,
                                  conn.out.size() - conn.out_pos);
        if (n > 0) {
            conn.out_pos += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!conn.epoll_out) {
                set_epoll(epfd, EPOLL_CTL_MOD, conn.fd,
                          EPOLLIN | EPOLLOUT | EPOLLRDHUP);
                conn.epoll_out = true;
            }
            return;
        }
        close_connection(conn.fd, connections, epfd);
        return;
    }

    conn.out.clear();
    conn.out_pos = 0;
    if (conn.epoll_out) {
        set_epoll(epfd, EPOLL_CTL_MOD, conn.fd, EPOLLIN | EPOLLRDHUP);
        conn.epoll_out = false;
    }
    if (conn.close_after) {
        close_connection(conn.fd, connections, epfd);
    }
}

void Server::close_connection(int fd, std::unordered_map<int, Connection>& connections, int epfd) {
    ::epoll_ctl(epfd, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    connections.erase(fd);
}

}  // namespace http
