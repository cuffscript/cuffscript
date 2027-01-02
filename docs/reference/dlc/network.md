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
| `network_request(method, url [, headers [, body]])` | Makes a request with any of the methods `GET`, `HEAD`, `POST`, `PUT`, `PATCH`, `DELETE` and `OPTIONS`, with headers of the script's own and, if one is given, a body. |

The URL, the body and the content type must be strings, and the headers a map (`E4-005` otherwise). The three functions return
the same map:

| Key | Value |
| :--- | :--- |
| `"status"` | The status of the response, a number such as 200 or 404. |
| `"ok"` | Whether the status is from 200 to 299. |
| `"body"` | The body of the response, a `str`; empty when there is none. |
| `"headers"` | The [headers of the response](#response-headers), a map from a name in lowercase to a `str`. |

A response that is an HTTP error, such as `404`, is **not** an error in CuffScript: you get `ok` as `false` and the body the
server sent. Only a request that could not be completed is an error.

```cuff
use DLC:network
map res = network_get("http://example.com/")
if res["ok"] do:
    print(res["status"])
end
```

## Other methods and headers

`network_request` is the general form. The method is written in capitals, and the headers are a map from a name to a `str`; give
an empty map, `{}`, to send a body without any.

```cuff
use DLC:network
use DLC:json
str url = "http://example.com/items/7"
map headers = {"Authorization": "Bearer my-token", "Content-Type": "application/json"}
map saved = network_request("PUT", url, headers, to_json({"name": "bolt", "count": 12}))
print(saved["status"])
map gone = network_request("DELETE", url, headers)
if gone["status"] is 404 do:
    print("it was not there")
end
```

- A header replaces the one the library would write: `User-Agent`, `Accept` and `Content-Type`. The case of a name does not
  matter, so a map that names one header twice (`"Accept"` and `"accept"`) is `E4-025`.
- `Host`, `Connection`, `Content-Length`, `Transfer-Encoding` and the others that say how the message is carried (`TE`, `Trailer`,
  `Upgrade`, `Expect`, `Keep-Alive`, `Proxy-Connection`) are the library's to write, and giving one is `E4-025`.
- A name is made of letters, digits and the signs ``!#$%&'*+-.^_`|~``, and a value may not contain a line break or another control
  character (a tab aside), which would add headers, or a request, of its own: either is `E4-025`, as it is for the content
  type of `network_post`. The message names the header but does not show its value.
- **There is no encryption.** A token or a password in a header can be read by anyone on the way to the server, so send one only
  over a network you trust, such as to a server on the same machine.

A value put into a URL is written with [`hash_url_encode`](hash.md#percent-encoding), so that a `&`, a space or a letter that is not
ASCII in it is not taken for a part of the address:

```cuff
use DLC:hash
use DLC:network
str name = "nuts & bolts"
map found = network_get("http://example.com/search?name=" + hash_url_encode(name) + "&page=2")
```

## What is sent

The address is `http://host[:port][/path][?query]`. The host may be an IPv6 address in brackets (`http://[2001:db8::1]/`),
and a `#fragment` at the end is not sent, as a browser does not send it. The URL is sent as it is written, so it may not
contain a space, a line break or another control character: those must be percent-encoded (`%20`, `%0A`), and a URL
that has one is `E4-028`. The request is HTTP/1.1 with `Host`, `Accept: */*`,
a `User-Agent` that names CuffScript, and `Connection: close`, then the script's own headers. A request that has a body, and every
`POST`, `PUT` and `PATCH`, also has `Content-Type` and `Content-Length`. The library keeps nothing from one request to the next: a
cookie the server sets is sent back only by a script that puts it in a `Cookie` header.

## What comes back

The body of the response is returned as the bytes the server sent, in a `str`. A response sent in chunks
(`Transfer-Encoding: chunked`) is reassembled; one in any other transfer coding is refused. A body that stops before the length
the server announced is an error too, never a shorter `str`, and so are two lengths that differ and a chunk longer than its size. The answer to
a `HEAD` and a `204` or `304` have no body, which gives an empty string. A body that the server compressed is not unpacked; the
library does not ask for one, so leave `Accept-Encoding` out. An interim response (`100 Continue`, `103 Early Hints`) is
passed over for the one that follows it.

A server may answer before it has read the whole request, to refuse a body that is too large (`413`) for instance. That answer
is returned like any other, and what was not yet sent is left out. A server that closes the connection right after such an answer,
without reading what was already on its way, resets it. The answer is then read if it can be; on Windows the system often
discards it with the connection, and the request is `E4-028`.

### Response headers

`"headers"` holds the headers in the order they arrived, with their names in lowercase whatever the server wrote, so that
`res["headers"]["content-type"]` finds `Content-Type` too. Reading one the server did not send is an error, as for any
map; [`map_has_key`](map.md) asks first.

```cuff
use DLC:map
use DLC:network
map res = network_request("HEAD", "http://example.com/")
if map_has_key(res["headers"], "content-length") do:
    print("the page is", res["headers"]["content-length"], "bytes long")
end
```

A header that came more than once is one entry, its values joined with `, `, which HTTP defines to mean the same. `set-cookie` is the
exception, because a cookie may hold a comma: its values are one to a line, and [`split`](../builtins.md) with `pattern("\n")` takes them apart. The headers are
those of the response that is returned, not of the redirects before it, and the trailers after a chunked body are not among them.

## While a request waits

Other [tasks](../language.md#65-asynchronous-functions-and-tasks) run while the library connects and waits for the answer. Looking up the host
name is the exception: it holds the whole program up until the system answers.

## Redirects

`301`, `302`, `303`, `307` and `308` responses that carry a `Location` header are followed, up to the redirect limit in [limits](../limits.md).

- A `Location` is sent on as the server wrote it, except that a space or a control character in it is percent-encoded,
  as a browser does.
- A relative `Location` is resolved against the address that was requested, as a browser resolves a link (RFC 3986): from `http://host/a/b`, `c` is `http://host/a/c`, `../c` is `http://host/c`, `/c` is `http://host/c` and `?page=2` is `http://host/a/b?page=2`.
- `303`, and `301` or `302` after a `POST`, turn the next request into a `GET` and drop the body and the headers that describe it (`Content-...`); a `HEAD` stays a `HEAD`. In every other case the request is repeated with the same method and body.
- **The script's headers stay with the server they were written for.** When a redirect leads to another host or port, only those that describe the request go along (`Accept...`, `Content-...` and `User-Agent`); `Authorization`, `Cookie` and every other one, such as an `X-Api-Key`, is left out for the rest of the chain.
- A redirect to an `https://` address, or to an address the library blocks, is an error like any request to one.
- When the answer after the last allowed redirect is still a redirect, that response is returned as it is, with its `3xx` status and `ok` set to `false`; it is not an error.

## Errors

- `url` must start with `http://`. Any other scheme is `E4-028`, and `https://` gets a message that says so.
- A connection failure, a timeout, a response over the size limit (its body, or its status line, headers and trailers together), a
  response that is malformed or cut short, or a blocked address is `E4-028`,
  which `or_else` can catch. The time and size limits are in [limits](../limits.md).
- By default the client cannot reach an address that is not on the public internet, which protects a host from
  server-side request forgery. `--allow-private-network` lifts that, which is what lets a script talk to a server on the same machine.
  The check is made on every address the host name resolves to, at each redirect, and covers:
  - IPv4: `0.0.0.0/8`, loopback `127.0.0.0/8`, private `10.0.0.0/8`, `172.16.0.0/12` and `192.168.0.0/16`, link-local
    `169.254.0.0/16` (where cloud servers answer metadata requests), shared `100.64.0.0/10`, `192.0.0.0/24`, benchmarking
    `198.18.0.0/15`, and multicast, reserved and broadcast addresses from `224.0.0.0` up.
  - IPv6: `::` and `::1`, unique-local `fc00::/7`, link-local and site-local `fe80::/9`, multicast `ff00::/8`, and
    a site's own NAT64 prefix `64:ff9b:1::/48`; and an
    IPv6 address that carries an IPv4 address (`::ffff:a.b.c.d`, `::ffff:0:a.b.c.d`, `::a.b.c.d`, the NAT64 prefix `64:ff9b::/96` and 6to4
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
and `--timeout` as well; [Running untrusted scripts](../../guide/untrusted-scripts.md#network) explains the whole picture.
