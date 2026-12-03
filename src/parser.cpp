#include "parser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace http {
namespace {

constexpr std::string_view kCrlf = "\r\n";

http::FeedResult need_more() {
    return http::FeedResult{http::FeedResultKind::NeedMore, {}, 0, {}};
}

bool is_token_char(char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) return true;
    switch (c) {
        case '!': case '#': case '$': case '%': case '&': case '\'':
        case '*': case '+': case '-': case '.': case '^': case '_':
        case '`': case '|': case '~':
            return true;
        default:
            return false;
    }
}

bool is_control(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u <= 0x1f || u == 0x7f;
}

bool is_method(std::string_view s) {
    if (s.empty()) return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return c >= 'A' && c <= 'Z';
    });
}

bool is_ascii_digits(std::string_view s) {
    if (s.empty()) return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return c >= '0' && c <= '9';
    });
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

bool contains_word_case_insensitive(std::string_view haystack, std::string_view word) {
    for (std::size_t i = 0; i + word.size() <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < word.size(); ++j) {
            const auto a = static_cast<unsigned char>(haystack[i + j]);
            const auto b = static_cast<unsigned char>(word[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match &&
            (i == 0 || haystack[i - 1] == ' ' || haystack[i - 1] == '\t' ||
             haystack[i - 1] == ',') &&
            (i + word.size() == haystack.size() ||
             haystack[i + word.size()] == ' ' || haystack[i + word.size()] == '\t' ||
             haystack[i + word.size()] == ',')) {
            return true;
        }
    }
    return false;
}

}  // namespace

Parser::Parser(const Config& cfg)
    : limits_{cfg.max_buffer_size, cfg.max_header_size, cfg.max_header_count,
              cfg.max_body_size, cfg.max_request_line_size} {}

void Parser::compact() {
    if (offset_ == buf_.size()) {
        buf_.clear();
        offset_ = 0;
        start_ = 0;
    } else if (offset_ >= buf_.size() / 2 && offset_ > 4096) {
        buf_.erase(0, offset_);
        start_ = (start_ >= offset_) ? start_ - offset_ : 0;
        offset_ = 0;
    }
}

void Parser::reset_request() {
    method_.clear();
    path_.clear();
    query_.clear();
    version_.clear();
    headers_.clear();
    header_count_ = 0;
    content_length_ = 0;
    chunked_ = false;
    keep_alive_ = true;
    start_ = offset_;
}

FeedResult Parser::fail(int status, std::string_view message) {
    errored_ = true;
    return FeedResult{FeedResultKind::Error, {}, status, std::string(message)};
}

std::vector<FeedResult> Parser::feed(std::string_view chunk) {
    std::vector<FeedResult> out;
    if (errored_) return out;

    buf_.append(chunk);
    compact();

    if (buf_.size() - start_ > limits_.max_buffer_size) {
        out.push_back(fail(413, "Buffered request data exceeds limit"));
        return out;
    }

    while (!errored_) {
        FeedResult result = parse_one();
        if (result.kind == FeedResultKind::NeedMore) break;
        out.push_back(std::move(result));
        if (errored_) break;
        compact();
    }
    return out;
}

FeedResult Parser::parse_one() {
    switch (state_) {
        case State::RequestLine: return parse_request_line();
        case State::Headers: return parse_headers();
        case State::Body: return parse_body();
    }
    return fail(500, "Invalid parser state");
}

FeedResult Parser::parse_request_line() {
    const auto idx = buf_.find(kCrlf, offset_);
    if (idx == std::string::npos) {
        if (buf_.size() - start_ > limits_.max_request_line_size) {
            return fail(414, "Request line too long");
        }
        return need_more();
    }
    if (idx - start_ > limits_.max_request_line_size) {
        return fail(414, "Request line too long");
    }

    const std::string_view line(buf_.data() + offset_, idx - offset_);
    offset_ = idx + kCrlf.size();

    const auto sp1 = line.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) {
        return fail(400, "Malformed request line");
    }
    const auto sp2 = line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos || sp2 <= sp1 + 1 || sp2 == line.size() - 1) {
        return fail(400, "Malformed request line");
    }

    const auto method = line.substr(0, sp1);
    const auto target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    const auto version = line.substr(sp2 + 1);

    if (!is_method(method)) return fail(400, "Invalid method token");
    if (std::any_of(target.begin(), target.end(), is_control)) {
        return fail(400, "Invalid request target");
    }
    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        return fail(505, "Unsupported HTTP version");
    }

    const auto q = target.find('?');
    method_.assign(method);
    path_ = (q == std::string_view::npos) ? std::string(target)
                                          : std::string(target.substr(0, q));
    query_ = (q == std::string_view::npos) ? std::string()
                                           : std::string(target.substr(q + 1));
    version_.assign(version);
    keep_alive_ = (version == "HTTP/1.1");  // HTTP/1.0 defaults to close
    state_ = State::Headers;
    return parse_headers();
}

FeedResult Parser::parse_headers() {
    while (true) {
        if (offset_ - start_ > limits_.max_header_size) {
            return fail(431, "Request headers too large");
        }

        const auto idx = buf_.find(kCrlf, offset_);
        if (idx == std::string::npos) return need_more();

        if (idx == offset_) {  // Empty line ends the header section.
            offset_ += kCrlf.size();
            const auto conn_it = headers_.find("connection");
            if (conn_it != headers_.end()) {
                if (contains_word_case_insensitive(conn_it->second, "close")) {
                    keep_alive_ = false;
                } else if (contains_word_case_insensitive(conn_it->second, "keep-alive")) {
                    keep_alive_ = true;
                }
            }
            if (chunked_) {
                return fail(501, "Chunked request bodies are not supported");
            }
            state_ = State::Body;
            return parse_body();
        }

        const std::string_view line(buf_.data() + offset_, idx - offset_);
        offset_ = idx + kCrlf.size();

        const auto colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) {
            return fail(400, "Malformed header line");
        }

        const auto name = to_lower(trim(line.substr(0, colon)));
        const auto value = trim(line.substr(colon + 1));
        if (!std::all_of(name.begin(), name.end(), is_token_char)) {
            return fail(400, "Invalid header name");
        }
        if (std::any_of(value.begin(), value.end(), is_control)) {
            return fail(400, "Invalid header value");
        }

        if (++header_count_ > limits_.max_header_count) {
            return fail(431, "Too many headers");
        }

        if (name == "content-length") {
            if (headers_.contains("content-length")) {
                return fail(400, "Duplicate Content-Length");
            }
            if (!is_ascii_digits(value)) {
                return fail(400, "Invalid Content-Length");
            }
            std::size_t length = 0;
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), length);
            if (ec != std::errc{} || ptr != value.data() + value.size() ||
                length > limits_.max_body_size) {
                return fail(413, "Request body too large");
            }
            content_length_ = length;
            headers_.emplace("content-length", std::string(value));
        } else if (name == "transfer-encoding") {
            if (contains_word_case_insensitive(value, "chunked")) chunked_ = true;
            auto& existing = headers_[name];
            if (!existing.empty()) existing.append(", ");
            existing.append(value);
        } else {
            auto& existing = headers_[name];
            if (!existing.empty()) existing.append(", ");
            existing.append(value);
        }
    }
}

FeedResult Parser::parse_body() {
    if (buf_.size() - offset_ < content_length_) {
        return need_more();
    }

    Request req;
    req.method = std::move(method_);
    req.path = std::move(path_);
    req.query = std::move(query_);
    req.http_version = std::move(version_);
    req.headers = std::move(headers_);
    req.body.assign(buf_.data() + offset_, content_length_);
    req.keep_alive = keep_alive_;
    offset_ += content_length_;

    state_ = State::RequestLine;
    reset_request();
    return FeedResult{FeedResultKind::Request, std::move(req), 0, {}};
}

}  // namespace http
