#pragma once

#include "DLCCommon.h"

// Building with -DCUFF_DISABLE_NETWORK leaves out the socket client (and its platform headers) for targets
// without sockets; `use DLC:network` still loads, and its functions fail with the same "unavailable" error.
// -DCUFF_EXCLUDE_DLC_NETWORK leaves the library out altogether (interpreter/NativeFunctions.h), and the client with it.
#if defined(CUFF_EXCLUDE_DLC_NETWORK) && !defined(CUFF_DISABLE_NETWORK)
#define CUFF_DISABLE_NETWORK
#endif
#ifndef CUFF_DISABLE_NETWORK
#include "../net/HttpClient.h"
#endif

namespace cuff
{

    // A real (plain-HTTP-only) client, backed by engine/net/HttpClient.h — see
    // that file for the socket-level implementation and the SSRF guard.
    struct NetworkDLCOptions
    {
        bool enabled = true;
        bool allowPrivateTargets = false;
    };

#ifndef CUFF_DISABLE_NETWORK
    // A header that came more than once is one entry, its values joined with ", ", which means the same (RFC 9110,
    // section 5.3). Set-Cookie is the exception, since a cookie may hold a comma: one to a line.
    CUFF_COLD inline Value makeHeaderMap(net::HttpHeaders headers, const SourceLocation &loc)
    {
        auto m = std::make_shared<ValueMap>(); // holds where each name is in `headers` until the values are whole
        for (size_t k = 0; k < headers.size(); ++k)
        {
            if (const Value *first = m->get(headers[k].first))
                headers[static_cast<size_t>(first->asNumber())].second +=
                    (headers[k].first == "set-cookie" ? "\n" : ", ") + headers[k].second;
            else
                m->set(headers[k].first, Value::makeNumber(static_cast<double>(k)));
        }
        ensureItemCount(m->size(), loc);
        for (const std::string &name : m->keys())
            m->set(name, Value::makeStr(std::move(headers[static_cast<size_t>(m->get(name)->asNumber())].second)));
        return Value::makeMap(std::move(m));
    }

    CUFF_COLD inline Value makeHttpResultMap(net::HttpResponse &resp, const SourceLocation &loc)
    {
        auto m = std::make_shared<ValueMap>();
        m->set("status", Value::makeNumber(resp.status));
        m->set("ok", Value::makeBool(resp.status >= 200 && resp.status < 300));
        m->set("body", Value::makeStr(std::move(resp.body)));
        m->set("headers", makeHeaderMap(std::move(resp.headers), loc));
        return Value::makeMap(std::move(m));
    }
#endif

    [[noreturn]] inline void throwNetworkDisabled(const char *fn, const SourceLocation &loc)
    {
        throw ModuleError(ErrorCode::DLCFeatureUnavailable,
                          std::string("DLC:network's ") + fn + "() is disabled for this run (network access was turned off by the host)",
                          loc, "the host embedding this engine controls this — see Engine::Options::networkEnabled");
    }

    [[noreturn]] inline void throwNetworkFailed(const char *fn, const std::string &detail, const SourceLocation &loc)
    {
        throw CuffRuntimeError(ErrorCode::NetworkRequestFailed,
                               std::string(fn) + "() failed: " + detail, loc);
    }

#ifdef CUFF_DISABLE_NETWORK
    inline void registerNetworkDLC(std::unordered_map<std::string, NativeFn> &reg, NetworkDLCOptions)
    {
        for (const char *name : {"network_get", "network_post", "network_request"})
            reg[name] = [name](std::vector<Value> &, const SourceLocation &loc) -> Value
            {
                throw ModuleError(ErrorCode::DLCFeatureUnavailable,
                                  std::string("DLC:network's ") + name + "() is not available in this build (compiled with CUFF_DISABLE_NETWORK)",
                                  loc, "rebuild without CUFF_DISABLE_NETWORK to use network access");
            };
    }
#else
    // A request that is under way: the task that made it is set aside, and the other tasks run, until the answer
    // is complete.
    struct RequestWait final : Wait
    {
        const char *function;
        net::Request request;

        RequestWait(const char *fn, net::HttpRequest ask, const net::HttpOptions &opts)
            : function(fn), request(std::move(ask), opts)
        {
        }

        bool advance() override { return request.advance(); }
        Value finish(const SourceLocation &loc) override
        {
            if (!request.result.ok)
                throwNetworkFailed(function, request.result.errorMessage, loc);
            return makeHttpResultMap(request.result, loc);
        }
        Clock::time_point wakeAt() const override { return request.wakeAt(); }
        bool usesSocket() const override { return true; }
        long long socket() const override
        {
            return request.socket() == kCuffInvalidSocket ? -1 : static_cast<long long>(request.socket());
        }
        bool wantsWrite() const override { return request.wantsWrite(); }
        SocketPoller poller() const override { return &net::detail::pollSockets; }
    };

    // Makes the request: through the machine that is running, so that other tasks run while it is under way, or
    // right here when the function is called from outside a run.
    CUFF_COLD inline Value httpRequest(const char *function, net::HttpRequest ask, const NetworkDLCOptions &opts, const SourceLocation &loc)
    {
        net::HttpOptions httpOpts;
        httpOpts.allowPrivateTargets = opts.allowPrivateTargets;
        if (WaitHook *machine = activeWaitHook())
        {
            machine->waitFor(std::make_unique<RequestWait>(function, std::move(ask), httpOpts));
            return Value();
        }
        net::HttpResponse resp = net::performRequest(std::move(ask), httpOpts);
        if (!resp.ok)
            throwNetworkFailed(function, resp.errorMessage, loc);
        return makeHttpResultMap(resp, loc);
    }

    // A header's value is written into a line of its own: a line break in it would end that line and start a header,
    // or a request, the script was never meant to send.
    CUFF_COLD inline bool fitsHeaderLine(const std::string &value)
    {
        return std::none_of(value.begin(), value.end(), [](unsigned char c) { return (c < 0x20 && c != '\t') || c == 0x7F; });
    }

    // The characters of a header's name (a token: RFC 9110, section 5.6.2).
    CUFF_COLD inline bool isHeaderName(const std::string &name)
    {
        return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c)
                                            { return ascii::isLetterOrDigit(c) || (c != 0 && std::strchr("!#$%&'*+-.^_`|~", c) != nullptr); });
    }

    // The headers a script gives, checked. A message names a header but never shows its value, which may be a secret.
    CUFF_COLD inline net::HttpHeaders headersArg(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        const ValueMap &given = expectMap(fn, args, i, loc);
        const std::vector<std::string> &names = given.keys();
        const std::vector<Value> &values = given.values();
        net::HttpHeaders headers;
        ValueMap seen;
        for (size_t k = 0; k < names.size(); ++k)
        {
            const std::string &name = names[k];
            if (!isHeaderName(name))
                throw ValueError(std::string(fn) + "() cannot send header " + std::to_string(k + 1) +
                                     " of the map: its name is empty or has a character that a header name cannot have",
                                 loc, i + 1);
            if (!values[k].isStr())
                throw TypeError(std::string(fn) + "() expects the header '" + utf8::clip(name, utf8::kQuotedChars) + "' to be a str, got " + valueTypeName(values[k].type()), loc, i + 1);
            if (!fitsHeaderLine(values[k].asStr()))
                throw ValueError(std::string(fn) + "() cannot send the header '" + utf8::clip(name, utf8::kQuotedChars) + "': its value has a line break or a control character", loc, i + 1);
            const std::string plain = net::detail::toLower(name);
            // These say where the request goes and where it ends. One that disagreed with what is sent would let the
            // rest of the request pass for another one.
            for (const char *own : {"host", "connection", "content-length", "transfer-encoding", "te", "trailer", "upgrade", "expect",
                                    "keep-alive", "proxy-connection"})
                if (plain == own)
                    throw ValueError(std::string(fn) + "() does not take the header '" + utf8::clip(name, utf8::kQuotedChars) + "': the library decides it", loc, i + 1);
            if (seen.has(plain))
                throw ValueError(std::string(fn) + "() was given the header '" + utf8::clip(name, utf8::kQuotedChars) + "' twice (the case of a name does not matter)", loc, i + 1);
            seen.set(plain, Value());
            headers.emplace_back(name, values[k].asStr());
        }
        return headers;
    }

    // As FilesystemFn: one kind of callable for the library.
    struct NetworkFn
    {
        Value (*fn)(std::vector<Value> &, const SourceLocation &, const NetworkDLCOptions &);
        NetworkDLCOptions opts;
        Value operator()(std::vector<Value> &args, const SourceLocation &loc) const { return fn(args, loc, opts); }
    };

    inline void registerNetworkDLC(std::unordered_map<std::string, NativeFn> &reg, NetworkDLCOptions options)
    {
        auto add = [&](const char *name, Value (*fn)(std::vector<Value> &, const SourceLocation &, const NetworkDLCOptions &))
        { reg[name] = NetworkFn{fn, options}; };

        add("network_get", [](std::vector<Value> &args, const SourceLocation &loc, const NetworkDLCOptions &opts) -> Value
        {
            expectArgCount("network_get", args, 1, loc);
            if (!opts.enabled)
                throwNetworkDisabled("network_get", loc);
            return httpRequest("network_get", {"GET", expectStr("network_get", args, 0, loc), {}, {}}, opts, loc);
        });

        add("network_post", [](std::vector<Value> &args, const SourceLocation &loc, const NetworkDLCOptions &opts) -> Value
        {
            expectArgRange("network_post", args, 2, 3, loc);
            if (!opts.enabled)
                throwNetworkDisabled("network_post", loc);
            net::HttpRequest ask{"POST", expectStr("network_post", args, 0, loc), {}, expectStr("network_post", args, 1, loc)};
            if (args.size() == 3)
            {
                const std::string &contentType = expectStr("network_post", args, 2, loc);
                if (!fitsHeaderLine(contentType))
                    throw ValueError("network_post() expects a content type without line breaks or control characters", loc, 3);
                if (!contentType.empty())
                    ask.headers.emplace_back("Content-Type", contentType);
            }
            return httpRequest("network_post", std::move(ask), opts, loc);
        });

        add("network_request", [](std::vector<Value> &args, const SourceLocation &loc, const NetworkDLCOptions &opts) -> Value
        {
            expectArgRange("network_request", args, 2, 4, loc);
            if (!opts.enabled)
                throwNetworkDisabled("network_request", loc);
            net::HttpRequest ask{expectStr("network_request", args, 0, loc), expectStr("network_request", args, 1, loc), {}, {}};
            const auto methods = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"};
            if (std::none_of(methods.begin(), methods.end(), [&](const char *known) { return ask.method == known; }))
                throw ValueError("network_request() expects the method to be GET, HEAD, POST, PUT, PATCH, DELETE or OPTIONS, in capitals", loc, 1);
            if (args.size() > 2)
                ask.headers = headersArg("network_request", args, 2, loc);
            if (args.size() > 3)
                ask.body = expectStr("network_request", args, 3, loc);
            return httpRequest("network_request", std::move(ask), opts, loc);
        });
    }
#endif

}
