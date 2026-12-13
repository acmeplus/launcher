// api.h - the built-in control API: a minimal HTTP server so scripts, test
// harnesses and later extensions can drive everything the launcher's UI
// exposes - state, navigation, input, launching, sound, screenshots.
//
// Design constraints (why it looks like this):
//   - The launcher is a single-threaded SDL app and every piece of state (the
//     menu, the views, the audio, the status widgets) lives on the main loop's
//     thread. So this server does not spawn a thread: it owns non-blocking
//     sockets and is served with one poll() pass per frame from the main loop.
//     Complete requests are routed inline, on the main thread, with direct
//     access to the app state - no queue, no locks, no SDL calls from a
//     foreign thread. A request therefore costs at most one frame of latency.
//   - No dependencies beyond POSIX sockets, so it builds everywhere the
//     launcher builds (Linux, macOS, the buildroot cross targets).
//   - It binds to the loopback by default. The API can do everything a person
//     at the device can do (volume, Bluetooth, launching games, quit), so
//     exposing it beyond the device itself is a deliberate choice (--api-bind)
//     and there is no authentication.
//
// Wire format: HTTP/1.1, one request per connection (Connection: close), JSON
// bodies and JSON responses. This file handles sockets, HTTP parsing and
// response framing only; the endpoints themselves live in main.cpp's router.
//
// Usage:
//   api::Server server;
//   if (server.start(cfg.apiBind, cfg.apiPort)) { ... }
//   while (running) { ...; server.poll(handler); ... }
// The handler runs on the calling (main) thread and returns the response.

#pragma once

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace api {

// A request bigger than this is rejected: the API's bodies are tiny JSON
// objects, and the buffer also caps what a misbehaving client can make us
// hold.
constexpr size_t kMaxRequest = 256u * 1024u;
// Idle connections are reaped after this long (ms).
constexpr int64_t kIdleTimeoutMs = 30000;

// ------------------------------------------------------------------ request

// One parsed HTTP request. The JSON helpers cover the flat objects
// ({"key": value}) the control API uses - string, number or boolean values -
// not a general parser; nested bodies are not something any endpoint takes.
struct Request {
    std::string method;
    std::string path;    // request target without the query string
    std::string query;   // raw query string (after '?', may be empty)
    std::string body;    // raw request body (may be empty)

    // Query parameter by name, %-decoded ('+' counts as a space); def when
    // absent.
    std::string qp(const std::string& name, const std::string& def = "") const;

    // Flat JSON body accessors. jsonFind reports whether the key is present
    // and fills raw with the value: for a JSON string the decoded contents,
    // for anything else the literal token (12, true, null, ...).
    bool jsonFind(const std::string& key, std::string& raw) const;
    bool has(const std::string& key) const;
    std::string jsonStr(const std::string& key, const std::string& def) const;
    int jsonInt(const std::string& key, int def) const;
    bool jsonBool(const std::string& key, bool def) const;
};

// ----------------------------------------------------------------- response

struct Response {
    int status = 200;
    std::string contentType = "application/json";
    std::string body;
};

// ------------------------------------------------------------------- server

class Server {
public:
    using Handler = std::function<Response(const Request&)>;

    // Bind and listen. Returns false when the address cannot be used (bad
    // address, port taken, no permission); the caller decides what that means
    // - the launcher keeps running without an API in that case. port 0 asks
    // the OS for a free port; port() then reports the one actually bound.
    // IPv4 only.
    bool start(const std::string& bind, int port);
    void stop();

    // One non-blocking pass: accept pending connections, read what has
    // arrived, route complete requests through handler, flush responses.
    // Call it once per frame from the main loop; it never blocks.
    void poll(const Handler& handler);

    int port() const { return port_; }
    const std::string& bind() const { return bind_; }
    bool running() const { return listenFd_ >= 0; }

    static constexpr int kMaxConns = 8;

private:
    struct Conn {
        int fd = -1;
        std::string buf;       // bytes read but not yet consumed
        Request req;
        size_t wantBody = 0;   // Content-Length of this request
        bool headersDone = false;
        bool routed = false;   // request complete, resp holds the reply
        bool dead = false;     // close and forget
        std::string resp;      // framed response bytes waiting to go out
        size_t respOff = 0;
        int64_t deadline = 0;  // monotonic ms; idle connections are reaped
    };

    static bool parseHead(const std::string& head, Conn& c);
    static void routeIfComplete(Conn& c, const Handler& handler);
    void feed(size_t i, const Handler& handler);  // readable: recv + parse + route
    void flush(size_t i);                         // writable: send queued response
    void reap();                                  // drop dead/idle connections

    int listenFd_ = -1;
    int port_ = 0;
    std::string bind_ = "127.0.0.1";
    std::vector<Conn> conns_;
};

// ============================================================ implementation

inline int64_t monoMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

inline bool setNonBlock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    return fl >= 0 && fcntl(fd, F_SETFL, fl | O_NONBLOCK) == 0;
}

// send() on a socket the peer has closed raises SIGPIPE, which would kill the
// launcher over a dropped test connection. MSG_NOSIGNAL suppresses it on
// Linux; macOS has no such flag and uses the socket option instead.
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

// ------------------------------------------------------------------ Request

inline std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size() &&
                   std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
            out += (char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

inline std::string Request::qp(const std::string& name, const std::string& def) const {
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        std::string part = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        size_t eq = part.find('=');
        if (eq != std::string::npos && urlDecode(part.substr(0, eq)) == name)
            return urlDecode(part.substr(eq + 1));
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return def;
}

inline bool Request::jsonFind(const std::string& key, std::string& raw) const {
    const std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < body.size() && std::isspace((unsigned char)body[pos])) ++pos;
    if (pos >= body.size() || body[pos] != ':') return false;
    ++pos;
    while (pos < body.size() && std::isspace((unsigned char)body[pos])) ++pos;
    if (pos >= body.size()) return false;
    if (body[pos] == '"') {
        ++pos;
        std::string out;
        while (pos < body.size() && body[pos] != '"') {
            if (body[pos] == '\\' && pos + 1 < body.size()) {
                char esc = body[++pos];
                if (esc == 'n') out += '\n';
                else if (esc == 't') out += '\t';
                else if (esc == 'r') out += '\r';
                else out += esc;   // covers \" \\ \/ and anything else literal
            } else {
                out += body[pos];
            }
            ++pos;
        }
        raw = out;
        return true;
    }
    size_t start = pos;
    while (pos < body.size() && body[pos] != ',' && body[pos] != '}' &&
           !std::isspace((unsigned char)body[pos])) {
        ++pos;
    }
    raw = body.substr(start, pos - start);
    return true;
}

inline bool Request::has(const std::string& key) const {
    std::string raw;
    return jsonFind(key, raw);
}

inline std::string Request::jsonStr(const std::string& key, const std::string& def) const {
    std::string raw;
    return jsonFind(key, raw) ? raw : def;
}

inline int Request::jsonInt(const std::string& key, int def) const {
    std::string raw;
    if (!jsonFind(key, raw) || raw.empty()) return def;
    return (int)std::strtol(raw.c_str(), nullptr, 10);
}

inline bool Request::jsonBool(const std::string& key, bool def) const {
    std::string raw;
    if (!jsonFind(key, raw)) return def;
    if (raw == "true" || raw == "1" || raw == "yes" || raw == "on") return true;
    if (raw == "false" || raw == "0" || raw == "no" || raw == "off") return false;
    return def;
}

// ------------------------------------------------------------------ Server

inline bool Server::start(const std::string& bind, int port) {
    if (listenFd_ >= 0) return true;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    std::string ip = bind.empty() ? std::string("127.0.0.1") : bind;
    if (ip == "localhost") ip = "127.0.0.1";
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        close(fd);
        return false;
    }
    if (::bind(fd, (const sockaddr*)&addr, sizeof(addr)) != 0) {
        close(fd);
        return false;
    }
    if (listen(fd, kMaxConns) != 0) {
        close(fd);
        return false;
    }
    if (!setNonBlock(fd)) {
        close(fd);
        return false;
    }
    // Report the port actually bound (port 0 = the OS picks one).
    sockaddr_in bound;
    socklen_t bl = sizeof(bound);
    port_ = port;
    if (getsockname(fd, (sockaddr*)&bound, &bl) == 0) port_ = ntohs(bound.sin_port);
    listenFd_ = fd;
    bind_ = ip;
    return true;
}

inline void Server::stop() {
    for (auto& c : conns_)
        if (c.fd >= 0) close(c.fd);
    conns_.clear();
    if (listenFd_ >= 0) {
        close(listenFd_);
        listenFd_ = -1;
    }
}

inline const char* statusText(int code) {
    switch (code) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        default: return "OK";
    }
}

inline std::string frameResponse(const Response& r, bool headOnly = false) {
    std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + statusText(r.status) + "\r\n";
    out += "Content-Type: " + r.contentType + "\r\n";
    out += "Content-Length: " + std::to_string(r.body.size()) + "\r\n";
    // Harmless on loopback and keeps a future web UI from needing a proxy.
    out += "Access-Control-Allow-Origin: *\r\n";
    out += "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
    out += "Access-Control-Allow-Headers: Content-Type\r\n";
    out += "Cache-Control: no-store\r\n";
    out += "Connection: close\r\n\r\n";
    if (!headOnly) out += r.body;
    return out;
}

// Parse "METHOD target HTTP/x.y" plus the header block. Only Content-Length
// matters to us; everything else is ignored on purpose.
inline bool Server::parseHead(const std::string& head, Conn& c) {
    size_t sp1 = head.find(' ');
    if (sp1 == std::string::npos) return false;
    size_t sp2 = head.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return false;
    c.req.method = head.substr(0, sp1);
    std::string target = head.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t q = target.find('?');
    if (q == std::string::npos) {
        c.req.path = target;
    } else {
        c.req.path = target.substr(0, q);
        c.req.query = target.substr(q + 1);
    }
    if (c.req.method.empty() || c.req.path.empty()) return false;
    // Uppercase the method so "get" and "GET" behave the same.
    for (char& ch : c.req.method) ch = (char)std::toupper((unsigned char)ch);

    size_t pos = 0;
    while (pos < head.size()) {
        size_t eol = head.find('\n', pos);
        std::string line = head.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = line.substr(0, colon);
            std::string val = line.substr(colon + 1);
            for (auto& ch : name) ch = (char)std::tolower((unsigned char)ch);
            size_t v0 = val.find_first_not_of(" \t");
            size_t v1 = val.find_last_not_of(" \t");
            if (v0 != std::string::npos) val = val.substr(v0, v1 - v0 + 1);
            if (name == "content-length") {
                if (val.empty()) return false;
                c.wantBody = (size_t)std::strtoull(val.c_str(), nullptr, 10);
                if (c.wantBody > kMaxRequest) return false;
            }
        }
        if (eol == std::string::npos) break;
        pos = eol + 1;
    }
    return true;
}

// Read whatever has arrived and route the request as soon as it is complete.
// Never blocks; the connection stays open (unrouted) until the next pass.
inline void Server::routeIfComplete(Conn& c, const Handler& handler) {
    if (c.routed) return;
    if (!c.headersDone) {
        size_t e = c.buf.find("\r\n\r\n");
        size_t el = 4;
        if (e == std::string::npos) {
            e = c.buf.find("\n\n");   // be liberal about bare-LF clients
            el = 2;
        }
        if (e == std::string::npos) return;   // headers incomplete yet
        std::string head = c.buf.substr(0, e);
        c.buf.erase(0, e + el);
        c.headersDone = true;
        if (!parseHead(head, c)) {
            Response r;
            r.status = 400;
            r.body = "{\"error\":\"bad request\"}";
            c.resp = frameResponse(r);
            c.routed = true;
            return;
        }
        if (c.req.method == "OPTIONS") {
            // CORS preflight for a future web UI; no body, no routing.
            c.resp = frameResponse(Response{204, "text/plain", ""});
            c.routed = true;
            return;
        }
    }
    if (c.buf.size() < c.wantBody) return;   // body still arriving
    c.req.body = c.buf.substr(0, c.wantBody);
    c.buf.erase(0, c.wantBody);

    Response r;
    try {
        r = handler(c.req);
    } catch (...) {
        // The router must not throw; if one ever does, answer 500 instead of
        // taking the whole frame loop down with it.
        r.status = 500;
        r.body = "{\"error\":\"internal error\"}";
    }
    c.resp = frameResponse(r, c.req.method == "HEAD");
    c.routed = true;
}

inline void Server::feed(size_t i, const Handler& handler) {
    Conn& c = conns_[i];
    c.deadline = monoMs() + kIdleTimeoutMs;
    while (!c.routed && !c.dead) {
        char tmp[4096];
        ssize_t n = recv(c.fd, tmp, sizeof(tmp), 0);
        if (n > 0) {
            c.buf.append(tmp, (size_t)n);
            if (c.buf.size() > kMaxRequest) {
                Response r;
                r.status = 413;
                r.body = "{\"error\":\"request too large\"}";
                c.resp = frameResponse(r);
                c.routed = true;
                break;
            }
            routeIfComplete(c, handler);
            continue;
        }
        if (n == 0) {
            // Peer hung up: nothing to route if the request was incomplete,
            // but a routed reply still gets its flush below.
            if (!c.routed) c.dead = true;
            break;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        c.dead = true;
        break;
    }
    if (c.routed && !c.dead) flush(i);
}

inline void Server::flush(size_t i) {
    Conn& c = conns_[i];
    while (c.respOff < c.resp.size()) {
        ssize_t n = send(c.fd, c.resp.data() + c.respOff, c.resp.size() - c.respOff, kSendFlags);
        if (n > 0) {
            c.respOff += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;  // retry next frame
        c.dead = true;   // error, or the peer is gone
        return;
    }
    c.dead = true;   // reply complete; Connection: close
}

inline void Server::reap() {
    const int64_t now = monoMs();
    for (size_t i = conns_.size(); i-- > 0;) {
        if (conns_[i].dead || (conns_[i].deadline > 0 && now > conns_[i].deadline)) {
            if (conns_[i].fd >= 0) close(conns_[i].fd);
            conns_.erase(conns_.begin() + i);
        }
    }
}

inline void Server::poll(const Handler& handler) {
    if (listenFd_ < 0) return;
    // Accept everything pending, up to the cap; the backlog holds the rest.
    while ((int)conns_.size() < kMaxConns) {
        int fd = accept(listenFd_, nullptr, nullptr);
        if (fd < 0) break;   // EAGAIN (or an fd problem): done for this frame
        int one = 1;
#if defined(SO_NOSIGPIPE)
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));   // macOS
#endif
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        setNonBlock(fd);
        Conn c;
        c.fd = fd;
        c.deadline = monoMs() + kIdleTimeoutMs;
        conns_.push_back(std::move(c));
    }
    if (conns_.empty()) return;

    std::vector<pollfd> pfds(conns_.size());
    for (size_t i = 0; i < conns_.size(); ++i) {
        pfds[i].fd = conns_[i].fd;
        pfds[i].events = 0;
        pfds[i].revents = 0;
        if (!conns_[i].routed) pfds[i].events |= POLLIN;
        if (conns_[i].respOff < conns_[i].resp.size()) pfds[i].events |= POLLOUT;
    }
    const int n = ::poll(pfds.data(), (nfds_t)pfds.size(), 0);
    if (n > 0) {
        int left = n;
        for (size_t i = 0; i < conns_.size() && left > 0; ++i) {
            if (conns_[i].dead) continue;
            const short rev = pfds[i].revents;
            if (rev == 0) continue;
            --left;
            if (rev & POLLIN) feed(i, handler);
            if (!conns_[i].dead && (rev & POLLOUT)) flush(i);
            if (rev & (POLLERR | POLLNVAL)) conns_[i].dead = true;
        }
    }
    reap();
}

}  // namespace api