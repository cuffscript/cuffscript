// DLC:network against a server in the test: what a request looks like on the wire, what a script sees of the answer, and
// what is left out when a redirect leads to another server.
#include "engine/CuffEngine.h"
#include "engine/net/HttpClient.h"
#include <atomic>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using cuff::Engine;

namespace
{
    int passed = 0, failures = 0;

    void check(bool cond, const std::string &msg)
    {
        if (cond)
            ++passed;
        else
        {
            ++failures;
            std::cout << "FAIL: " << msg << "\n";
        }
    }

    // Answers one connection after another with the replies it was given, and keeps the requests. With `keepOpen` it waits
    // for the client to close, as a server that ignores `Connection: close` does.
    class Server
    {
    public:
        std::vector<std::string> requests;
        int port = 0;

        explicit Server(bool keepOpen = false) : keepOpen_(keepOpen)
        {
            cuff::net::detail::ensureInit();
            listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            socklen_t len = sizeof addr;
            if (listener_ != kCuffInvalidSocket && ::bind(listener_, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0 &&
                ::listen(listener_, 8) == 0 && ::getsockname(listener_, reinterpret_cast<sockaddr *>(&addr), &len) == 0)
                port = ntohs(addr.sin_port);
        }
        ~Server() { stop(); }

        std::string url(const std::string &path = "/") const { return "http://127.0.0.1:" + std::to_string(port) + path; }

        void answer(std::vector<std::string> replies)
        {
            thread_ = std::thread([this, replies = std::move(replies)]()
                                  {
                                      for (const std::string &reply : replies)
                                          one(reply);
                                  });
        }

        enum class Then
        {
            ReadOn, // the rest of the request, and send `rest`
            Close,
            Hold // the connection open, reading nothing more
        };

        // Answers one request when it has read the first 1024 bytes of it.
        void answerEarly(std::string early, Then then, std::string rest = "")
        {
            thread_ = std::thread([this, early = std::move(early), then, rest = std::move(rest)]()
                                  {
                                      const cuff_socket_t c = accept();
                                      if (c == kCuffInvalidSocket)
                                          return;
                                      std::string request;
                                      read(c, request, 1024);
                                      cuff::net::detail::sendAll(c, early.data(), early.size());
                                      if (then == Then::ReadOn)
                                      {
                                          read(c, request, std::string::npos);
                                          cuff::net::detail::sendAll(c, rest.data(), rest.size());
                                      }
                                      while (then == Then::Hold && !stopped_)
                                          std::this_thread::sleep_for(std::chrono::milliseconds(5));
                                      requests.push_back(std::move(request));
                                      cuff::net::detail::closeSocket(c);
                                  });
        }

        void stop()
        {
            stopped_ = true;
            if (thread_.joinable())
                thread_.join();
            if (listener_ != kCuffInvalidSocket)
                cuff::net::detail::closeSocket(listener_);
            listener_ = kCuffInvalidSocket;
        }

    private:
        cuff_socket_t listener_ = kCuffInvalidSocket;
        bool keepOpen_;
        std::atomic<bool> stopped_{false};
        std::thread thread_;

        cuff_socket_t accept()
        {
            // A request that never comes must fail the test, not hang it.
            cuff::SocketWait wait{static_cast<long long>(listener_), false, false};
            cuff::net::detail::pollSockets(&wait, 1, 5000);
            const cuff_socket_t c = wait.ready ? ::accept(listener_, nullptr, nullptr) : kCuffInvalidSocket;
            if (c != kCuffInvalidSocket)
                cuff::net::detail::prepareSocket(c); // on macOS a write to a client that has gone would end the test
            return c;
        }

        // Reads on until `request` is whole, or holds `limit` bytes.
        static void read(cuff_socket_t c, std::string &request, size_t limit)
        {
            char buf[4096];
            while (request.size() < limit)
            {
                const size_t end = request.find("\r\n\r\n");
                if (end != std::string::npos)
                {
                    const size_t at = request.find("Content-Length: ");
                    const size_t body = at < end ? std::stoul(request.substr(at + 16, 20)) : 0;
                    if (request.size() >= end + 4 + body)
                        break;
                }
                const int n = cuff::net::detail::recvNow(c, buf, sizeof buf);
                if (n <= 0)
                    break;
                request.append(buf, static_cast<size_t>(n));
            }
        }

        void one(const std::string &reply)
        {
            const cuff_socket_t c = accept();
            if (c == kCuffInvalidSocket)
                return;
            std::string request;
            read(c, request, std::string::npos);
            requests.push_back(request);
            cuff::net::detail::sendAll(c, reply.data(), reply.size());
            char buf[4096];
            if (keepOpen_)
                while (cuff::net::detail::recvNow(c, buf, sizeof buf) > 0)
                {
                }
            cuff::net::detail::closeSocket(c);
        }
    };

    struct Ran
    {
        bool success;
        std::string out, error;
    };

    Ran run(const std::string &body)
    {
        Engine::Options options;
        options.allowPrivateNetworkTargets = true;
        std::ostringstream captured;
        std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
        const auto r = Engine::execute("use DLC:network\n" + body, ".", options);
        std::cout.rdbuf(old);
        return {r.success, captured.str(), r.error};
    }

    bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

    const std::string ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";

    void whatIsSent()
    {
        Server s;
        if (s.port == 0)
        {
            std::cout << "SKIP: could not listen on the loopback address\n";
            return;
        }
        s.answer(std::vector<std::string>(8, ok));
        const std::string u = "\"" + s.url("/items/7") + "\"";
        const Ran r = run("network_request(\"PUT\", " + u + ", {\"Authorization\": \"Bearer t\", \"content-type\": \"application/json\"}, \"{}\")\n"
                          "network_request(\"DELETE\", " + u + ")\n"
                          "network_request(\"PATCH\", " + u + ", {\"User-Agent\": \"mine\", \"accept\": \"text/csv\"}, \"a=1\")\n"
                          "network_request(\"PUT\", " + u + ")\n"
                          "network_get(" + u + ")\n"
                          "network_post(" + u + ", \"hi\")\n"
                          "network_post(" + u + ", \"{}\", \"application/json\")\n"
                          "async func later() do:\n    return network_request(\"OPTIONS\", " + u + ", {\"X-A\": \"\"})[\"status\"]\nend\n"
                          "print(await later())\n");
        s.stop();
        check(r.success && r.out == "200\n", "every kind of request is made: " + r.out + r.error);
        if (s.requests.size() != 8)
        {
            check(false, "the server saw 8 requests, not " + std::to_string(s.requests.size()));
            return;
        }
        const std::string host = "Host: 127.0.0.1:" + std::to_string(s.port) + "\r\n";
        const std::string agent = "User-Agent: CuffScript (+DLC:network)\r\n", accept = "Accept: */*\r\n", close = "Connection: close\r\n";
        check(s.requests[0] == "PUT /items/7 HTTP/1.1\r\n" + host + agent + accept + close +
                                   "Authorization: Bearer t\r\ncontent-type: application/json\r\nContent-Length: 2\r\n\r\n{}",
              "PUT sends the headers and the body: " + s.requests[0]);
        check(s.requests[1] == "DELETE /items/7 HTTP/1.1\r\n" + host + agent + accept + close + "\r\n", "DELETE without a body: " + s.requests[1]);
        check(s.requests[2] == "PATCH /items/7 HTTP/1.1\r\n" + host + close +
                                   "User-Agent: mine\r\naccept: text/csv\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: 3\r\n\r\na=1",
              "a given User-Agent and Accept replace the library's: " + s.requests[2]);
        check(has(s.requests[3], "\r\nContent-Length: 0\r\n"), "PUT with no body says that it is empty");
        check(s.requests[4] == "GET /items/7 HTTP/1.1\r\n" + host + agent + accept + close + "\r\n", "GET: " + s.requests[4]);
        check(s.requests[5] == "POST /items/7 HTTP/1.1\r\n" + host + agent + accept + close +
                                   "Content-Type: text/plain; charset=utf-8\r\nContent-Length: 2\r\n\r\nhi",
              "POST: " + s.requests[5]);
        check(has(s.requests[6], "\r\nContent-Type: application/json\r\n") && !has(s.requests[6], "text/plain"), "POST with a content type");
        check(has(s.requests[7], "\r\nX-A: \r\n"), "a header may be empty");
    }

    void whatIsRead()
    {
        Server s;
        if (s.port == 0)
            return;
        s.answer({"HTTP/1.1 201 Created\r\nContent-Type:\t application/json \r\nLocation: /items/8\r\nVary: a\r\nSet-Cookie: a=1; Expires=Wed, 1 Jan\r\n"
                  "vary: b\r\nX-Long: one\r\n  two\r\nSET-COOKIE: b=2\r\nContent-Length: 2\r\n\r\n{}",
                  "HTTP/1.1 100 Continue\r\nX-Early: 1\r\n\r\nHTTP/1.1 103 Early Hints\r\n\r\nHTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\ngone"});
        const Ran r = run("map a = network_request(\"POST\", \"" + s.url() + "\")\n"
                          "map h = a[\"headers\"]\n"
                          "print(a[\"status\"], a[\"ok\"], h[\"content-type\"], h[\"location\"], h[\"vary\"], h[\"x-long\"])\n"
                          "print(h[\"set-cookie\"])\n"
                          "map b = network_get(\"" + s.url() + "\")\n"
                          "print(b[\"status\"], b[\"ok\"], b[\"body\"], b[\"headers\"])\n");
        s.stop();
        check(r.success && r.out == "201 true application/json /items/8 a, b one two\na=1; Expires=Wed, 1 Jan\nb=2\n"
                                    "404 false gone {\"content-length\": \"4\"}\n",
              "the status and the headers of the answer: " + r.out + r.error);
    }

    // These answers have no body, whatever their headers say, and a server that keeps the connection open must not
    // make the client wait for one.
    void answersWithoutABody()
    {
        Server s(true);
        if (s.port == 0)
            return;
        s.answer({"HTTP/1.1 200 OK\r\nContent-Length: 1234\r\n\r\n", "HTTP/1.1 204 No Content\r\n\r\n",
                  "HTTP/1.1 304 Not Modified\r\nETag: \"x\"\r\nContent-Length: 9\r\n\r\n"});
        const auto start = std::chrono::steady_clock::now();
        const Ran r = run("map a = network_request(\"HEAD\", \"" + s.url() + "\")\n"
                          "print(a[\"status\"], a[\"headers\"][\"content-length\"], length(a[\"body\"]))\n"
                          "map b = network_request(\"DELETE\", \"" + s.url() + "\")\n"
                          "print(b[\"status\"], length(b[\"body\"]))\n"
                          "map c = network_request(\"GET\", \"" + s.url() + "\", {\"If-None-Match\": \"\\\"x\\\"\"})\n"
                          "print(c[\"status\"], c[\"headers\"][\"etag\"])\n");
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        s.stop();
        check(r.success && r.out == "200 1234 0\n204 0\n304 \"x\"\n", "HEAD, 204 and 304 have no body: " + r.out + r.error);
        check(took < 5, "and are not waited on: " + std::to_string(took) + " s");
    }

    // A server may answer before it has read the whole request, one that is too large for it for example.
    void answersBeforeTheRequestIsRead()
    {
        const std::string tooLarge = "HTTP/1.1 413 Content Too Large\r\nContent-Length: 8\r\n\r\ntoo much";
        const std::string body = "str body = \"0123456789abcdef\"\nloop repeat number k = 1 ~ 19 do:\n    body = body + body\nend\n"; // 8 MiB
        const auto post = [&](const Server &s, const std::string &show)
        { return run(body + "map a = network_post(\"" + s.url() + "\", body)\nprint(" + show + ")\n"); };
        {
            Server s;
            if (s.port == 0)
                return;
            s.answerEarly(tooLarge, Server::Then::Hold);
            const auto start = std::chrono::steady_clock::now();
            const Ran r = post(s, "a[\"status\"], a[\"body\"]");
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            s.stop();
            check(r.success && r.out == "413 too much\n", "an answer from a server that reads no more: " + r.out + r.error);
            check(took < 5, "is not waited on: " + std::to_string(took) + " s");
        }
#if !defined(_WIN32) // Windows drops what has arrived when the server resets the connection
        for (int k = 0; k < 10; ++k)
        {
            Server s;
            s.answerEarly(tooLarge, Server::Then::Close);
            const Ran r = post(s, "a[\"status\"], a[\"body\"]");
            s.stop();
            check(r.success && r.out == "413 too much\n", "an answer from a server that closes at once: " + r.out + r.error);
        }
#endif
        {
            Server s;
            s.answerEarly("", Server::Then::Close);
            const Ran r = post(s, "a");
            s.stop();
            check(!r.success && has(r.error, "[E4-028]") && has(r.error, "connection"), "no answer at all is an error: " + r.out + r.error);
        }
        {
            // The answer has begun, and what follows depends on the rest of the request: it is still sent.
            Server s;
            s.answerEarly("HTTP/1.1 200 OK\r\n\r\nread ", Server::Then::ReadOn, "it all");
            const Ran r = post(s, "a[\"status\"], a[\"body\"]");
            s.stop();
            check(r.success && r.out == "200 read it all\n", "an answer that begins early: " + r.out + r.error);
            check(s.requests.size() == 1 && s.requests[0].size() > (8u << 20), "and the request arrives whole");
        }
    }

    std::string redirect(int status, const std::string &to)
    {
        return "HTTP/1.1 " + std::to_string(status) + " Moved\r\nLocation: " + to + "\r\nContent-Length: 0\r\n\r\n";
    }

    void redirects()
    {
        Server first, second;
        if (first.port == 0 || second.port == 0)
            return;
        // The same server, then another one, then back.
        first.answer({redirect(307, "/b"), redirect(307, second.url("/c")), ok, redirect(303, "/e"), ok, redirect(302, "/f"), ok,
                      redirect(303, "/g"), ok});
        second.answer({redirect(307, first.url("/d"))});
        const std::string headers = "{\"Authorization\": \"secret\", \"X-Api-Key\": \"secret\", \"Cookie\": \"secret\", "
                                    "\"Content-Type\": \"a/b\", \"Accept-Language\": \"ko\", \"User-Agent\": \"mine\"}";
        const Ran r = run("network_request(\"PUT\", \"" + first.url("/a") + "\", " + headers + ", \"body\")\n"
                          "network_request(\"DELETE\", \"" + first.url("/a") + "\", " + headers + ", \"body\")\n"
                          "network_request(\"DELETE\", \"" + first.url("/a") + "\")\n"
                          "network_request(\"HEAD\", \"" + first.url("/a") + "\")\n");
        first.stop();
        second.stop();
        check(r.success, "the redirects are followed: " + r.error);
        if (first.requests.size() != 9 || second.requests.size() != 1)
        {
            check(false, "the servers saw 9 and 1 requests, not " + std::to_string(first.requests.size()) + " and " + std::to_string(second.requests.size()));
            return;
        }
        const std::string &same = first.requests[1], &other = second.requests[0], &back = first.requests[2];
        check(has(same, "PUT /b ") && has(same, "Authorization: secret") && has(same, "X-Api-Key: secret") && has(same, "\r\n\r\nbody"),
              "a redirect on the same server keeps the headers: " + same);
        check(has(other, "PUT /c ") && !has(other, "secret") && has(other, "Content-Type: a/b") && has(other, "Accept-Language: ko") &&
                  has(other, "User-Agent: mine") && has(other, "\r\n\r\nbody"),
              "a redirect to another server leaves out all but what describes the request: " + other);
        check(has(back, "PUT /d ") && !has(back, "secret"), "and they do not come back: " + back);
        const std::string &see = first.requests[4];
        check(has(see, "GET /e ") && has(see, "Authorization: secret") && !has(see, "Content-") && !has(see, "body"), "303 makes it a GET without a body: " + see);
        check(has(first.requests[6], "DELETE /f "), "302 keeps a method that is not POST: " + first.requests[6]);
        check(has(first.requests[8], "HEAD /g "), "303 keeps HEAD: " + first.requests[8]);
    }

    void smallChunks()
    {
        std::string reply = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", want;
        for (int k = 0; k < 200000; ++k)
        {
            const std::string piece(1 + k % 3, static_cast<char>('a' + k % 26));
            reply += std::to_string(piece.size()) + "\r\n" + piece + "\r\n";
            want += piece;
        }
        reply += "0\r\n\r\n";
        for (const size_t step : {size_t{777}, size_t{16384}, reply.size()})
        {
            cuff::net::detail::ResponseReader reader(8 << 20);
            auto r = cuff::net::detail::ResponseReader::Result::More;
            for (size_t at = 0; at < reply.size() && r == cuff::net::detail::ResponseReader::Result::More; at += step)
                r = reader.feed(reply.data() + at, std::min(step, reply.size() - at), false);
            check(r == cuff::net::detail::ResponseReader::Result::Complete && reader.response.body == want,
                  "200,000 small chunks, " + std::to_string(step) + " bytes at a time, make one body");
        }
    }

    void transferEncodingTokens()
    {
        const auto read = [](const std::string &value)
        {
            const std::string reply = "HTTP/1.1 200 OK\r\nTransfer-Encoding: " + value + "\r\n\r\n2\r\nok\r\n0\r\n\r\n";
            cuff::net::detail::ResponseReader reader(1024);
            const auto result = reader.feed(reply.data(), reply.size(), true);
            return std::make_pair(result, reader.response.body);
        };

        const auto valid = read("Chunked");
        check(valid.first == cuff::net::detail::ResponseReader::Result::Complete && valid.second == "ok",
              "a case-insensitive chunked transfer coding is accepted");

        const auto padded = read(" \tchunked \t");
        check(padded.first == cuff::net::detail::ResponseReader::Result::Complete && padded.second == "ok",
              "optional whitespace around chunked is accepted");

        const auto identity = std::string("HTTP/1.1 200 OK\r\nTransfer-Encoding: Identity\r\nContent-Length: 2\r\n\r\nok");
        cuff::net::detail::ResponseReader plain(1024);
        check(plain.feed(identity.data(), identity.size(), false) == cuff::net::detail::ResponseReader::Result::Complete &&
                  plain.response.body == "ok",
              "identity is no transfer coding");

        for (const std::string value : {"notchunked", "chunkedx", "gzip, chunked", "chunked, gzip", "chunked\r\nTransfer-Encoding: gzip",
                                         "chunked\r\nTransfer-Encoding: chunked"})
        {
            const std::string reply = "HTTP/1.1 200 OK\r\nTransfer-Encoding: " + value + "\r\n\r\nHello";
            cuff::net::detail::ResponseReader reader(1024);
            const auto result = reader.feed(reply.data(), reply.size(), true);
            check(result == cuff::net::detail::ResponseReader::Result::Failed,
                  "unsupported transfer coding is rejected: " + value);
        }
    }

    void cutShort()
    {
        const auto read = [](const std::string &reply)
        {
            cuff::net::detail::ResponseReader reader(1024);
            return reader.feed(reply.data(), reply.size(), true);
        };
        using Result = cuff::net::detail::ResponseReader::Result;
        check(read("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel") == Result::Failed, "a body shorter than its Content-Length is an error");
        check(read("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") == Result::Complete, "an empty body is whole");
        check(read("HTTP/1.1 200 OK\r\n\r\nhel") == Result::Complete, "a body without a length ends with the connection");
        for (const size_t spare : {0, 1})
        {
            const std::string longest = "HTTP/1.1 200 " + std::string(8192 - 13 + spare, 'K') + "\r\nContent-Length: 0\r\n\r\n";
            cuff::net::detail::ResponseReader reader(65536), slow(65536);
            Result piecewise = Result::More;
            for (size_t k = 0; k < longest.size() && piecewise == Result::More; ++k)
                piecewise = slow.feed(&longest[k], 1, false);
            check(reader.feed(longest.data(), longest.size(), false) == piecewise && (piecewise == Result::Complete) == (spare == 0),
                  "the longest line there can be is read however it arrives, and a longer one is not");
        }
        const std::string chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok";
        check(read(chunked + "\r\n0\r\n\r\n") == Result::Complete, "a chunk ends with its line");
        check(read(chunked + "ok\r\n0\r\n\r\n") == Result::Failed, "a chunk longer than its size is an error");
        const std::string length = "Content-Length: 2\r\n";
        check(read("HTTP/1.1 200 OK\r\n" + length + length + "\r\nok") == Result::Complete, "a length may be given twice");
        check(read("HTTP/1.1 200 OK\r\n" + length + "Content-Length: 3\r\n\r\nok.") == Result::Failed, "two different lengths are an error");
    }

    // An address that never answers, with a longer time for one connection than for the whole request.
    void connectingIsBounded()
    {
        cuff::net::HttpOptions options;
        options.connectTimeoutMs = 60000;
        options.totalTimeoutMs = 300;
        cuff::net::HttpRequest ask;
        ask.method = "GET";
        ask.url = "http://192.0.2.1/"; // reserved for documentation: no host answers there
        const auto start = std::chrono::steady_clock::now();
        cuff::net::Request request(ask, options);
        while (!request.advance() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        check(!request.result.ok && took < 3, "connecting ends with the time of the whole request: " + std::to_string(took) + " s");
    }

    void privateAddresses()
    {
        const auto refused = [](const char *text)
        {
            sockaddr_in6 a{};
            a.sin6_family = AF_INET6;
            return inet_pton(AF_INET6, text, &a.sin6_addr) == 1 && cuff::net::detail::isPrivateOrLoopback(reinterpret_cast<const sockaddr *>(&a));
        };
        check(refused("::1") && refused("fd00::1") && refused("::ffff:10.0.0.1") && refused("64:ff9b::a9fe:a9fe") && refused("64:ff9b:1::808:808"),
              "addresses that lead inside a network are private");
        check(!refused("2606:4700::1111") && !refused("64:ff9b::808:808"), "and public ones are not");
    }

    void manyHeaders()
    {
        // The values of one name are joined in place: copying the whole text for each would take minutes.
        std::string reply = "HTTP/1.1 200 OK\r\n";
        for (int k = 0; k < 300000; ++k)
            reply += "a: bcdefgh\r\n";
        cuff::net::detail::ResponseReader reader(8 << 20);
        reply += "\r\n";
        check(reader.feed(reply.data(), reply.size(), true) == cuff::net::detail::ResponseReader::Result::Complete, "300,000 headers are read");
        const auto start = std::chrono::steady_clock::now();
        const cuff::Value map = cuff::makeHeaderMap(std::move(reader.response.headers), cuff::SourceLocation{});
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        check(map.asMap()->size() == 1 && map.asMap()->get("a")->asStr().size() == 300000 * 7 + 299999 * 2, "and joined under one name");
        check(took < 5, "in a time that grows with their number: " + std::to_string(took) + " s");
    }
}

int main()
{
    whatIsSent();
    whatIsRead();
    answersWithoutABody();
    answersBeforeTheRequestIsRead();
    redirects();
    smallChunks();
    transferEncodingTokens();
    cutShort();
    connectingIsBounded();
    privateAddresses();
    manyHeaders();
    std::cout << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
