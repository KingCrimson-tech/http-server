#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "config.hpp"
#include "http.hpp"

namespace http {

enum class FeedResultKind { NeedMore, Request, Error };

struct FeedResult {
    FeedResultKind kind = FeedResultKind::NeedMore;
    Request request;
    int status = 0;
    std::string message;
};

/**
 * Incremental HTTP/1.1 request parser (state machine).
 *
 * Consumes arbitrary TCP chunks and emits complete requests, including
 * pipelined ones. A cursor walks a single buffer so parsing stays linear,
 * with periodic compaction to bound memory over long-lived connections.
 *
 * States: RequestLine -> Headers -> Body -> RequestLine ...
 */
class Parser {
public:
    explicit Parser(const Config& cfg);

    // Appends a chunk and returns all results that became available.
    // At most one Error is emitted; afterwards errored() is true.
    std::vector<FeedResult> feed(std::string_view chunk);

    bool errored() const noexcept { return errored_; }
    std::size_t buffered() const noexcept { return buf_.size() - offset_; }

private:
    enum class State { RequestLine, Headers, Body };

    struct Limits {
        std::size_t max_buffer_size;
        std::size_t max_header_size;
        std::size_t max_header_count;
        std::size_t max_body_size;
        std::size_t max_request_line_size;
    } limits_;

    std::string buf_;
    std::size_t offset_ = 0;
    std::size_t start_ = 0;  // byte offset where the current request began
    State state_ = State::RequestLine;
    bool errored_ = false;

    // Per-request state
    std::string method_;
    std::string path_;
    std::string query_;
    std::string version_;
    std::map<std::string, std::string, std::less<>> headers_;
    std::size_t header_count_ = 0;
    std::size_t content_length_ = 0;
    bool chunked_ = false;
    bool keep_alive_ = true;

    void compact();
    void reset_request();
    FeedResult parse_one();
    FeedResult parse_request_line();
    FeedResult parse_headers();
    FeedResult parse_body();
    FeedResult fail(int status, std::string_view message);
};

}  // namespace http
