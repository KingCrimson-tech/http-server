#include "config.hpp"
#include "http.hpp"
#include "parser.hpp"
#include "router.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

namespace {

int failures = 0;
int checks = 0;

void check(bool condition, std::string_view label, int line) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "FAIL (line " << line << "): " << label << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

http::Config small_config() {
    http::Config cfg;
    cfg.max_header_count = 3;
    cfg.max_header_size = 128;
    cfg.max_body_size = 64;
    cfg.max_request_line_size = 64;
    cfg.max_buffer_size = 256;
    cfg.static_dir = "public";
    return cfg;
}

http::FeedResult feed_all(http::Parser& parser, std::string_view data) {
    auto results = parser.feed(data);
    if (results.empty()) {
        return http::FeedResult{http::FeedResultKind::NeedMore, {}, 0, {}};
    }
    return std::move(results.front());
}

void test_parser_basic() {
    http::Parser p(http::Config{});
    auto r = feed_all(p, "GET /json?a=1 HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(r.request.method == "GET");
    CHECK(r.request.path == "/json");
    CHECK(r.request.query == "a=1");
    CHECK(r.request.http_version == "HTTP/1.1");
    CHECK(r.request.keep_alive);
    CHECK(r.request.headers.at("host") == "localhost");
    CHECK(!p.errored());
}

void test_parser_partial_reads() {
    http::Parser p(http::Config{});
    CHECK(feed_all(p, "GET /ec").kind == http::FeedResultKind::NeedMore);
    CHECK(feed_all(p, "ho HTTP/1.1\r\nHos").kind == http::FeedResultKind::NeedMore);
    CHECK(feed_all(p, "t: a\r\nX-A: b\r\n").kind == http::FeedResultKind::NeedMore);
    auto r = feed_all(p, "\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(r.request.path == "/echo");
    CHECK(r.request.headers.size() == 2);
}

void test_parser_body_and_pipelining() {
    http::Parser p(http::Config{});
    std::string stream =
        "POST /echo HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello"
        "GET /health HTTP/1.1\r\nConnection: close\r\n\r\n"
        "GET /ignored HTTP/1.1\r\n\r\n";
    auto results = p.feed(stream);
    CHECK(results.size() == 3);
    CHECK(results[0].kind == http::FeedResultKind::Request);
    CHECK(results[0].request.method == "POST");
    CHECK(results[0].request.body == "hello");
    CHECK(results[1].kind == http::FeedResultKind::Request);
    CHECK(results[1].request.path == "/health");
    CHECK(!results[1].request.keep_alive);
    CHECK(results[2].kind == http::FeedResultKind::Request);
    CHECK(results[2].request.path == "/ignored");
    CHECK(!p.errored());

    // Body split across two reads.
    http::Parser q(http::Config{});
    CHECK(feed_all(q, "POST /echo HTTP/1.1\r\nContent-Length: 7\r\n\r\nhel").kind ==
          http::FeedResultKind::NeedMore);
    auto done = feed_all(q, "lo!!");
    CHECK(done.kind == http::FeedResultKind::Request);
    CHECK(done.request.body == "hello!!");
}

void test_parser_versions_and_connection() {
    http::Parser p(http::Config{});
    auto r = feed_all(p, "GET / HTTP/1.0\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(!r.request.keep_alive);

    http::Parser q(http::Config{});
    r = feed_all(q, "GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(r.request.keep_alive);

    http::Parser s(http::Config{});
    r = feed_all(s, "GET / HTTP/1.1\r\nConnection: close\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(!r.request.keep_alive);

    http::Parser d(http::Config{});
    r = feed_all(d, "GET / HTTP/2.0\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Error);
    CHECK(r.status == 505);
}

void test_parser_errors() {
    struct Case { std::string input; int status; };
    const Case cases[] = {
        {"get / HTTP/1.1\r\n\r\n", 400},
        {"GET /\x01 HTTP/1.1\r\n\r\n", 400},
        {"GET / HTTP/1.1\r\nBad Header: x\r\n\r\n", 400},
        {"GET / HTTP/1.1\r\nBad Value: \x01\r\n\r\n", 400},
        {"GET / HTTP/1.1\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\n", 400},
        {"GET / HTTP/1.1\r\nContent-Length: abc\r\n\r\n", 400},
        {"GET / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", 501},
    };
    for (const auto& c : cases) {
        http::Parser p(http::Config{});
        auto r = feed_all(p, c.input);
        check(r.kind == http::FeedResultKind::Error && r.status == c.status && p.errored(),
              "case: " + c.input, __LINE__);
    }

    http::Parser limited(small_config());
    CHECK(feed_all(limited, "POST /echo HTTP/1.1\r\nContent-Length: 100\r\n\r\n").status == 413);

    http::Parser long_line(small_config());
    CHECK(feed_all(long_line, "GET /" + std::string(80, 'x') + " HTTP/1.1\r\n\r\n").status == 414);

    http::Parser many_headers(small_config());
    std::string big = "GET / HTTP/1.1\r\n";
    for (int i = 0; i < 5; ++i) big += "X-H: v\r\n";
    big += "\r\n";
    CHECK(feed_all(many_headers, big).status == 431);

    http::Parser oversized_headers(small_config());
    CHECK(feed_all(oversized_headers,
                   "GET / HTTP/1.1\r\nX-Big: " + std::string(200, 'a') + "\r\n\r\n").status == 431);
}

void test_parser_header_folding() {
    http::Parser p(http::Config{});
    auto r = feed_all(p, "GET / HTTP/1.1\r\nX-Test: a\r\nX-Test: b\r\n\r\n");
    CHECK(r.kind == http::FeedResultKind::Request);
    CHECK(r.request.headers.at("x-test") == "a, b");
}

void test_http_helpers() {
    std::string decoded;
    CHECK(http::percent_decode("index.html", decoded) && decoded == "index.html");
    CHECK(http::percent_decode("hello%20world%2Ftest", decoded) && decoded == "hello world/test");
    CHECK(!http::percent_decode("bad%2", decoded));
    CHECK(!http::percent_decode("bad%ZZ", decoded));
    CHECK(!http::percent_decode("nul%00byte", decoded));
    CHECK(http::json_escape("a\"b\\c\n") == "a\\\"b\\\\c\\n");
    CHECK(http::mime_type("/path/to/style.css") == "text/css; charset=utf-8");
    CHECK(http::mime_type("/path/to/unknown.bin") == "application/octet-stream");

    http::Response res;
    res.status = 200;
    const std::string head = http::build_head(res, "Wed, 23 Dec 2026 00:00:00 GMT", 42);
    CHECK(head.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(head.find("Content-Length: 42\r\n") != std::string::npos);
    CHECK(head.find("Connection: keep-alive\r\n") != std::string::npos);
    CHECK(head.find("Date: Wed, 23 Dec 2026 00:00:00 GMT\r\n") != std::string::npos);
    CHECK(head.ends_with("\r\n\r\n"));
}

void test_router() {
    http::Config cfg = small_config();
    cfg.static_dir = "public";
    http::Router router(cfg);

    http::Request req;
    req.method = "GET";
    req.path = "/";
    auto res = router.route(req);
    CHECK(res.status == 200);
    CHECK(res.body.find("Raw HTTP Server") != std::string::npos);

    req.path = "/json";
    res = router.route(req);
    CHECK(res.status == 200);
    CHECK(res.body.find("\"message\"") != std::string::npos);

    req.method = "POST";
    res = router.route(req);
    CHECK(res.status == 405);
    CHECK(res.headers.back().first == "Allow");

    req.method = "POST";
    req.path = "/echo";
    req.body = "hello \"world\"";
    res = router.route(req);
    CHECK(res.status == 200);
    CHECK(res.body.find("\\\"world\\\"") != std::string::npos);

    req.method = "GET";
    req.path = "/nope";
    res = router.route(req);
    CHECK(res.status == 404);

    req.path = "/static/index.html";
    res = router.route(req);
    CHECK(res.status == 200);
    CHECK(res.body.find("Served from disk") != std::string::npos);
    CHECK(res.headers[0].second == "text/html; charset=utf-8");

    req.path = "/static/style.css";
    res = router.route(req);
    CHECK(res.status == 200);
    CHECK(res.headers[0].second == "text/css; charset=utf-8");

    req.path = "/static";
    res = router.route(req);
    CHECK(res.status == 200);

    req.path = "/static/../config.hpp";
    res = router.route(req);
    CHECK(res.status == 403);

    req.path = "/static/%2e%2e/config.hpp";
    res = router.route(req);
    CHECK(res.status == 403);

    req.path = "/static/%2fetc%2fpasswd";
    res = router.route(req);
    CHECK(res.status == 403);

    req.path = "/static/%ZZ";
    res = router.route(req);
    CHECK(res.status == 400);

    req.path = "/static/missing.txt";
    res = router.route(req);
    CHECK(res.status == 404);

    req.method = "POST";
    req.path = "/static/index.html";
    res = router.route(req);
    CHECK(res.status == 405);
}

}  // namespace

int main() {
    test_parser_basic();
    test_parser_partial_reads();
    test_parser_body_and_pipelining();
    test_parser_versions_and_connection();
    test_parser_errors();
    test_parser_header_folding();
    test_http_helpers();
    test_router();

    std::cout << "checks: " << checks << ", failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
