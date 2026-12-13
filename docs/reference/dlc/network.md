# `DLC:network`

```cuff
use DLC:network
```

A small client for plain HTTP requests. There is no TLS: an `https://` address is refused with a clear error instead of
being silently downgraded.

## Functions

| Function | Result |
| :--- | :--- |
| `network_get(url)` | Makes a GET request. |
| `network_post(url, body [, content_type])` | Makes a POST request with the given body. The content type defaults to `text/plain; charset=utf-8`. |

The URL, the body and the content type must be strings (`E4-005` otherwise). A content type with a line break or another
control character (a tab aside) would add headers of its own to the request, and is `E4-025`. Both functions return a map
`{"status": number, "ok": boolean, "body": str}`, where `ok` is true for statuses 200 to 299. A response that is an HTTP
error, such as `404`, is **not** an error in CuffScript: you get `ok` as `false` and the body the server sent. Only a request
that could not be completed is an error.

```cuff
use DLC:network
map res = network_get("http://example.com/")
if res["ok"] do:
    print(res["status"])
end
```

## What is sent

The address is `http://host[:port][/path][?query]`. The host may be an IPv6 address in brackets (`http://[2001:db8::1]/`),
and a `#fragment` at the end is not sent, as a browser does not send it. The URL is sent as it is written, so it may not
contain a space, a line break or another control character: those must be percent-encoded (`%20`, `%0A`), and a URL
that has one is `E4-028`. The request is HTTP/1.1 with `Host`, `Accept: */*`,
a `User-Agent` that names CuffScript, and `Connection: close`; `network_post` adds `Content-Type` and `Content-Length`.
There is no way to add headers, cookies or authentication, and no way to read response headers; a script that needs them
has to use another tool.

The body of the response is returned as text. A response sent in chunks is reassembled, and a response with no body
(for example `204`) gives an empty string.

## Redirects

`301`, `302`, `303`, `307` and `308` responses that carry a `Location` header are followed, up to the redirect limit in [limits](../limits.md).

- A `Location` is sent on as the server wrote it, except that a space or a control character in it is percent-encoded,
  as a browser does.
- A relative `Location` is resolved against the address that was requested, as a browser resolves a link (RFC 3986): from `http://host/a/b`, `c` is `http://host/a/c`, `../c` is `http://host/c`, `/c` is `http://host/c` and `?page=2` is `http://host/a/b?page=2`.
- `303`, and `301` or `302` after a `POST`, turn the next request into a `GET` and drop the body; `307` and `308` repeat the request unchanged, with the same method, body and content type.
- A redirect to an `https://` address, or to an address the library blocks, is an error like any request to one.
- When the answer after the last allowed redirect is still a redirect, that response is returned as it is, with its `3xx` status and `ok` set to `false`; it is not an error.

## Errors

- `url` must start with `http://`. Any other scheme is `E4-028`, and `https://` gets a message that says so.
- A connection failure, a timeout, a response over the size limit (its body, or its status line, headers and trailers together), a
  malformed response, or a blocked address is `E4-028`,
  which `or_else` can catch. The time and size limits are in [limits](../limits.md).
- By default the client cannot reach an address that is not on the public internet, which protects a host from
  server-side request forgery. `--allow-private-network` lifts that, which is what lets a script talk to a server on the same machine.
  The check is made on every address the host name resolves to, at each redirect, and covers:
  - IPv4: `0.0.0.0/8`, loopback `127.0.0.0/8`, private `10.0.0.0/8`, `172.16.0.0/12` and `192.168.0.0/16`, link-local
    `169.254.0.0/16` (where cloud servers answer metadata requests), shared `100.64.0.0/10`, `192.0.0.0/24`, benchmarking
    `198.18.0.0/15`, and multicast, reserved and broadcast addresses from `224.0.0.0` up.
  - IPv6: `::` and `::1`, unique-local `fc00::/7`, link-local and site-local `fe80::/9`, and multicast `ff00::/8`; and an
    IPv6 address that carries an IPv4 address (`::ffff:a.b.c.d`, `::a.b.c.d`, the NAT64 prefix `64:ff9b::/96` and 6to4
    `2002::/16`) is judged by that IPv4 address.

```cuff
use DLC:network
map res = network_get("http://example.com/") or_else do:
    print("could not reach the server")
    res = {"status": 0, "ok": false, "body": ""}
end
print(res["ok"])
```

## When the library is switched off

A host can switch the library off with `--no-network`; every call then raises `E5-005`, as described for
[all libraries](README.md#libraries-that-reach-outside-the-program).

A script can still make many requests in a loop. A host that runs untrusted scripts should set `--max-steps`
and `--timeout` as well; the [security policy](../../../SECURITY.md) explains the whole picture.
