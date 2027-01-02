// What the libraries must not do: reach a file outside what the host allows, an address that is not public, or a request
// that the script did not ask for; and what a hostile answer or a busy system must not do to them.
#include "engine/CuffEngine.h"
#include "temp_folder.h"
#include "engine/net/HttpClient.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

using cuff::Engine;
namespace fs = std::filesystem;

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

#if !defined(_WIN32)
    // A request made while the process has more than FD_SETSIZE (1024) descriptors open: the socket's number is then
    // above 1024, which select() cannot watch and poll() can. A server on a thread answers once.
    void requestWithManyFilesOpen()
    {
        struct rlimit lim;
        if (getrlimit(RLIMIT_NOFILE, &lim) != 0)
            return;
        if (lim.rlim_cur < 1200)
        {
            struct rlimit raised = lim;
            raised.rlim_cur = lim.rlim_max == RLIM_INFINITY || lim.rlim_max >= 1200 ? 1200 : lim.rlim_max;
            setrlimit(RLIMIT_NOFILE, &raised);
        }
        std::vector<int> held;
        for (int i = 0; i < 1100; ++i)
        {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0)
                break;
            held.push_back(fd);
        }
        if (held.empty() || held.back() < 1100)
        {
            std::cout << "SKIP: could not open more than 1100 files, so the request above FD_SETSIZE was not made\n";
            for (int fd : held)
                close(fd);
            return;
        }
        const int listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof addr;
        if (listener < 0 || bind(listener, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0 || listen(listener, 1) != 0 ||
            getsockname(listener, reinterpret_cast<sockaddr *>(&addr), &len) != 0)
        {
            std::cout << "SKIP: could not listen on the loopback address\n";
            for (int fd : held)
                close(fd);
            return;
        }
        std::thread server([listener]()
                           {
                               const int c = accept(listener, nullptr, nullptr);
                               if (c < 0)
                                   return;
                               std::string request;
                               char buf[1024];
                               while (request.find("\r\n\r\n") == std::string::npos)
                               {
                                   const ssize_t n = recv(c, buf, sizeof buf, 0);
                                   if (n <= 0)
                                       break;
                                   request.append(buf, static_cast<size_t>(n));
                               }
                               const char reply[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
                               send(c, reply, sizeof reply - 1, 0);
                               close(c);
                           });
        Engine::Options options;
        options.allowPrivateNetworkTargets = true;
        const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port)) + "/";
        auto r = Engine::execute("use DLC:network\nprint(network_get(\"" + url + "\")[\"body\"])\n", ".", options);
        server.join();
        close(listener);
        for (int fd : held)
            close(fd);
        check(r.success, "a request works with more than 1024 files open: " + r.error.substr(0, 160));
    }
#endif

    bool blockedV4(uint32_t hostOrderIp)
    {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(hostOrderIp);
        return cuff::net::detail::isPrivateOrLoopback(reinterpret_cast<const sockaddr *>(&a));
    }

    bool blockedV6(const unsigned char (&bytes)[16])
    {
        sockaddr_in6 a{};
        a.sin6_family = AF_INET6;
        std::memcpy(&a.sin6_addr, bytes, 16);
        return cuff::net::detail::isPrivateOrLoopback(reinterpret_cast<const sockaddr *>(&a));
    }
}

namespace
{
    // What lies outside the script's folder: the folders and files the host allows besides it, and the links that lead
    // out. The same on every system, with the two kinds of link that Windows has.
    void allowedPaths()
    {
        std::error_code ec;
        const fs::path base = tempFolder("cuff_allowed_test");
        const auto clear = [&]
        {
#if defined(_WIN32)
            // GCC's remove_all takes a junction for a folder, and stops at one that leads nowhere.
            if (fs::exists(base, ec) && std::system(("cmd /c rmdir /s /q \"" + base.string() + "\" >nul 2>nul").c_str()) != 0)
                std::cout << "could not clear " << base.string() << "\n";
#else
            fs::remove_all(base, ec);
#endif
        };
        clear();
        fs::create_directories(base / "script" / "sub");
        fs::create_directories(base / "logs" / "old");
        fs::create_directories(base / "logs2");
        fs::create_directories(base / "reports");
        std::ofstream(base / "logs" / "a.log") << "one";
        std::ofstream(base / "logs" / "module.cuff") << "print(\"loaded\")\n";
        std::ofstream(base / "logs2" / "b.log") << "two";
        std::ofstream(base / "script" / "own.txt") << "own";
        std::ofstream(base / "single.txt") << "single";
        const auto at = [&](const fs::path &p) { return cuff::utf8OfPath(p.is_absolute() ? p : base / p); };
        const auto in = [&](const std::string &name) // as a script writes it, with / on every system
        {
            std::string s = at(base / name);
            for (char &c : s)
                if (c == '\\')
                    c = '/';
            return "\"" + s + "\"";
        };
        Engine::Options options;
        options.allowRead = {at("logs"), at("single.txt")};
        options.allowWrite = {at("reports"), at("not_yet")};
        const std::string script = at("script");
        const auto yes = [&](const std::string &condition, const Engine::Options &o)
        {
            const auto r = Engine::execute("use DLC:filesystem\nassert(" + condition + ")\n", script, o);
            check(r.success, condition + ": " + r.error.substr(0, 400));
        };
        const auto refused = [&](const std::string &call, const Engine::Options &o, const std::string &saying = "reaches outside")
        {
            const auto r = Engine::execute("use DLC:filesystem\n" + call + "\n", script, o);
            check(!r.success && r.error.find("E5-008") != std::string::npos && r.error.find(saying) != std::string::npos,
                  call + " is refused: " + (r.success ? std::string("it ran") : r.error.substr(0, 400)));
        };

        yes("file_read(" + in("logs/a.log") + ") is \"one\"", options);
        yes("file_list(" + in("logs") + ") is [\"a.log\", \"module.cuff\", \"old\"]", options);
        yes("file_readlines(" + in("logs/old/../a.log") + ") is [\"one\"]", options);
        yes("file_exist(" + in("logs/none.log") + ") is false", options);
        yes("file_size(" + in("single.txt") + ") is 6", options);
        yes("file_isdir(" + in("logs/old") + ")", options);
        yes("file_copy(" + in("logs/a.log") + ", \"copied.txt\") and file_remove(\"copied.txt\")", options);
        yes("file_read(\"own.txt\") is \"own\"", options);
        for (const char *call : {"file_write(@, \"x\")", "file_add(@, \"x\")", "file_remove(@)", "file_makedir(@)", "file_removedir(@)", "file_move(@, \"own2.txt\")",
                                 "file_copy(\"own.txt\", @)", "file_move(\"own.txt\", @)"})
        {
            std::string s = call;
            s.replace(s.find('@'), 1, in("logs/a.log"));
            refused(s, options, "only read");
        }
        check(fs::exists(base / "logs" / "a.log") && fs::exists(base / "script" / "own.txt"), "what may only be read is unchanged");
        yes("file_write(" + in("reports/r.txt") + ", \"r\") and file_read(" + in("reports/r.txt") + ") is \"r\"", options);
        yes("file_move(" + in("reports/r.txt") + ", " + in("reports/s.txt") + ") and file_remove(" + in("reports/s.txt") + ")", options);
        yes("file_makedir(" + in("not_yet/deep") + ") and file_removedir(" + in("not_yet/deep") + ")", options);
        yes("!file_removedir(" + in("reports") + ") and !file_removedir(" + in("not_yet") + ") and !file_move(" + in("reports") + ", \"mine\")", options);
        check(fs::is_directory(base / "reports") && fs::is_directory(base / "not_yet"), "an allowed folder itself is neither removed nor moved");

        refused("file_read(" + in("logs2/b.log") + ")", options); // a name that starts with an allowed one
        refused("file_read(" + in("logs/../logs2/b.log") + ")", options);
        refused("file_read(" + in("script/own.txt") + ")", options); // its own folder is reached by relative paths
        refused("file_read(" + in("single.txt/../logs2/b.log") + ")", options);
        refused("file_read(\"../logs/a.log\")", options); // and what is allowed, by absolute ones
        refused("file_list(" + in("") + ")", options);
        refused("file_read(" + in("logs/a.log") + ")", Engine::Options());
        refused("use DLC:hash\nfile_write(\"own.txt\" + hash_from_bytes([0]) + \"x\", \"y\")", options);
        {
            Engine::Options off = options;
            off.filesystemEnabled = false;
            const auto r = Engine::execute("use DLC:filesystem\nfile_read(" + in("logs/a.log") + ")\n", script, off);
            check(!r.success && r.error.find("E5-005") != std::string::npos, "an allowed path does not switch the library on");
        }
        check(Engine::execute("use module from ../logs\n", script, options).error.find("E5-006") != std::string::npos, "modules are not loaded from an allowed folder");
        {
            Engine::Options nothing;
            nothing.allowRead = {""};
            nothing.allowWrite = {""};
            refused("file_read(" + in("script/own.txt") + ")", nothing);
        }

        // ---- links ----
        bool linked = false;
#if defined(_WIN32)
        const auto junction = [](const fs::path &link, const fs::path &target)
        { return std::system(("cmd /c mklink /J \"" + link.string() + "\" \"" + target.string() + "\" >nul 2>nul").c_str()) == 0; };
        linked = junction(base / "script" / "out", base / "logs2") && junction(base / "script" / "in", base / "script" / "sub") &&
                 junction(base / "script" / "dead", base / "nowhere") && junction(base / "logs" / "out", base / "logs2") && junction(base / "alias", base / "logs");
        check(linked, "Windows makes a junction for anyone");
#else
        fs::create_directory_symlink(base / "logs2", base / "script" / "out", ec);
        linked = !ec;
        fs::create_directory_symlink(base / "script" / "sub", base / "script" / "in", ec);
        fs::create_directory_symlink(base / "nowhere", base / "script" / "dead", ec);
        fs::create_directory_symlink(base / "logs2", base / "logs" / "out", ec);
        fs::create_directory_symlink(base / "logs", base / "alias", ec);
#endif
        if (!linked)
            std::cout << "SKIP: this system makes no links to folders\n";
        else
        {
            std::ofstream(base / "logs2" / "evil.cuff") << "print(\"loaded\")\n";
            for (const char *call : {"file_read(\"out/b.log\")", "file_write(\"out/new.txt\", \"x\")", "file_list(\"out\")", "file_remove(\"out/b.log\")", "file_makedir(\"out/new\")",
                                     "file_copy(\"own.txt\", \"out/new.txt\")", "file_move(\"own.txt\", \"out/new.txt\")", "file_write(\"dead\", \"x\")", "file_makedir(\"dead\")", "file_exist(\"dead/x/y\")",
                                     "file_read(\"none/../out/b.log\")", "file_write(\"none/../out/new.txt\", \"x\")", "file_remove(\"none/x/../../out/b.log\")",
                                     "file_write(\"sub/../out/new.txt\", \"x\")"})
                refused(call, options);
            refused("file_read(" + in("logs/out/b.log") + ")", options);
            check(Engine::execute("use evil from out\n", script, options).error.find("E5-006") != std::string::npos, "no module is loaded through a link that leads out");
            check(Engine::execute("use evil from none/../out\n", script, options).error.find("E5-006") != std::string::npos, "nor past a folder that is not there");
            refused("file_read(" + in("logs/none/../out/b.log") + ")", options);
            check(fs::exists(base / "logs2" / "b.log") && !fs::exists(base / "logs2" / "new.txt") && !fs::exists(base / "logs2" / "new") && !fs::exists(base / "nowhere"),
                  "nothing was made, changed or removed behind the links");
            yes("file_write(\"in/x.txt\", \"x\") and file_read(\"sub/x.txt\") is \"x\" and file_remove(\"in/x.txt\")", options);
            Engine::Options through;
            through.allowRead = {at("alias")}; // the link and what it leads to are one folder
            yes("file_read(" + in("alias/a.log") + ") is \"one\" and file_read(" + in("logs/a.log") + ") is \"one\"", through);
#if !defined(_WIN32)
            // A folder that may not be looked into, then "..", then a link: worked out as text, the path would stay inside.
            fs::create_directory(base / "script" / "closed", ec);
            fs::permissions(base / "script" / "closed", fs::perms::none, ec);
            const auto r = Engine::execute("use DLC:filesystem\nprint(file_read(\"closed/../out/b.log\"))\n", script, options);
            check(!r.success, "a link after a closed folder and .. is followed too");
            fs::permissions(base / "script" / "closed", fs::perms::owner_all, ec);
#endif
        }

#if defined(_WIN32)
        {
            std::string upper = at("logs"), verbatim = "\\\\?\\" + at("logs");
            for (char &c : upper)
                c = cuff::ascii::upper(c);
            Engine::Options other;
            other.allowRead = {upper};
            yes("file_read(" + in("logs/A.LOG") + ") is \"one\"", other);
            other.allowRead = {verbatim};
            yes("file_read(" + in("logs/a.log") + ") is \"one\"", other);
            refused("file_read(\"//?/\" + " + in("logs/a.log") + ")", other);
            refused("file_read(\"//localhost/c$/Windows/win.ini\")", other);
            refused("file_read(\"C:own.txt\")", other);
            refused("file_read(\"/Windows/win.ini\")", other);
            refused("file_write(\"NUL\", \"x\")", other);
        }
#endif
        // A name that is not UTF-8 is a name like any other on some systems and none on others; it is never a fault of the engine.
        const auto odd = Engine::execute("use DLC:filesystem, DLC:hash\nstr name = hash_from_bytes([255, 97])\nfile_write(name, \"x\")\nfile_exist(name)\nfile_list(\".\")\nfile_remove(name)\n",
                                         script, options);
        check(odd.success, "a file name that is not UTF-8: " + odd.error.substr(0, 200));
        clear();
    }
}

int main()
{
    allowedPaths();

    // ---- DLC:network status line: three digits, or the response is refused ----
    {
        const auto status = [](const std::string &reply)
        {
            cuff::net::detail::ResponseReader reader(1 << 20);
            const auto result = reader.feed(reply.data(), reply.size(), true);
            return result == cuff::net::detail::ResponseReader::Result::Complete ? reader.response.status : -1;
        };
        check(status("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok") == 200, "status 200 is read");
        check(status("HTTP/1.0 404\r\n\r\n") == 404, "a status line without a reason phrase is read");
        check(status("HTTP/1.1 abc OK\r\n\r\n") == -1, "a status that is not a number is refused");
        check(status("HTTP/1.1 99999999999999999999 OK\r\n\r\n") == -1, "a status too long to be a number is refused");
        check(status("HTTP/1.1 20 OK\r\n\r\n") == -1, "a status of two digits is refused");
        check(status("HTTP/1.1 2000 OK\r\n\r\n") == -1, "a status of four digits is refused");
    }

    // ---- DLC:network: headers and trailers without end count against the response size ----
    {
        using Reader = cuff::net::detail::ResponseReader;
        // Fed a piece at a time, as a server would send them: the reader must give up, not keep every line.
        const auto endless = [](const std::string &start, const std::string &line, size_t limit)
        {
            Reader reader(limit);
            Reader::Result r = reader.feed(start.data(), start.size(), false);
            for (int k = 0; k < 100000 && r == Reader::Result::More; ++k)
                r = reader.feed(line.data(), line.size(), false);
            return r;
        };
        check(endless("HTTP/1.1 200 OK\r\n", "X-Pad: " + std::string(1000, 'a') + "\r\n", 1 << 20) == Reader::Result::Failed,
              "a response whose headers never end is refused once they pass the response size");
        // After the last chunk the body is whole, and trailers carry nothing the client uses: it stops reading them.
        check(endless("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n", "X-Trailer: " + std::string(1000, 'b') + "\r\n",
                      1 << 20) == Reader::Result::Complete,
              "a chunked response whose trailers never end is taken as it is once they pass the response size");
        Reader small(1 << 20);
        const std::string ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nX-A: 1\r\n\r\nok";
        check(small.feed(ok.data(), ok.size(), true) == Reader::Result::Complete && small.response.body == "ok",
              "an ordinary response is still read whole");
    }

    // ---- DLC:network address policy ----
    check(blockedV4(0x7F000001), "127.0.0.1 is blocked");
    check(blockedV4(0x0A010203), "10.1.2.3 is blocked");
    check(blockedV4(0x00000000), "0.0.0.0 is blocked");
    check(blockedV4(0xAC100001), "172.16.0.1 is blocked");
    check(!blockedV4(0xAC0F0001), "172.15.0.1 is public");
    check(!blockedV4(0x08080808), "8.8.8.8 is public");

    const unsigned char unspecified[16] = {};
    const unsigned char loopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const unsigned char linkLocal[16] = {0xFE, 0x80};
    const unsigned char uniqueLocal[16] = {0xFC, 0x00};
    const unsigned char publicV6[16] = {0x20, 0x01, 0x48, 0x60, 0x48, 0x60, 0, 0, 0, 0, 0, 0, 0, 0, 0x88, 0x88};
    const unsigned char mappedLoopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 127, 0, 0, 1};
    const unsigned char mappedPublic[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 8, 8, 8, 8};
    check(blockedV6(unspecified), "[::] (reaches localhost on Linux) is blocked");
    check(blockedV6(loopback), "[::1] is blocked");
    check(blockedV6(linkLocal), "fe80:: is blocked");
    check(blockedV6(uniqueLocal), "fc00:: is blocked");
    check(blockedV6(mappedLoopback), "::ffff:127.0.0.1 is blocked");
    check(!blockedV6(publicV6), "a public IPv6 address is allowed");
    check(!blockedV6(mappedPublic), "::ffff:8.8.8.8 is allowed");
    check(blockedV4(0xA9FEA9FE), "169.254.169.254 (cloud metadata) is blocked");
    check(blockedV4(0x64400001), "100.64.0.1 (carrier-grade NAT) is blocked");
    check(blockedV4(0xC0000001), "192.0.0.1 is blocked");
    check(blockedV4(0xC6120001), "198.18.0.1 (benchmarking) is blocked");
    check(blockedV4(0xE0000001), "224.0.0.1 (multicast) is blocked");
    check(blockedV4(0xFFFFFFFF), "255.255.255.255 is blocked");
    check(blockedV4(0x647F0001), "100.127.0.1 is blocked");
    check(!blockedV4(0x64800001) && !blockedV4(0xC6140001), "100.128.0.1 and 198.20.0.1, just past those ranges, are public");

    const unsigned char multicast[16] = {0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const unsigned char compatLoopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 127, 0, 0, 1};
    const unsigned char nat64Loopback[16] = {0, 0x64, 0xFF, 0x9B, 0, 0, 0, 0, 0, 0, 0, 0, 127, 0, 0, 1};
    const unsigned char nat64Public[16] = {0, 0x64, 0xFF, 0x9B, 0, 0, 0, 0, 0, 0, 0, 0, 8, 8, 8, 8};
    const unsigned char translatedLoopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 127, 0, 0, 1};
    const unsigned char translatedPublic[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 8, 8, 8, 8};
    const unsigned char sixToFourPrivate[16] = {0x20, 0x02, 10, 0, 0, 1};
    const unsigned char sixToFourPublic[16] = {0x20, 0x02, 8, 8, 8, 8};
    check(blockedV6(multicast), "ff02::1 (multicast) is blocked");
    check(blockedV6(compatLoopback), "::127.0.0.1 is blocked");
    check(blockedV6(nat64Loopback), "64:ff9b::127.0.0.1 is blocked");
    check(!blockedV6(nat64Public), "64:ff9b::8.8.8.8 is allowed");
    check(blockedV6(translatedLoopback), "::ffff:0:127.0.0.1 is blocked");
    check(!blockedV6(translatedPublic), "::ffff:0:8.8.8.8 is allowed");
    check(blockedV6(sixToFourPrivate), "2002:0a00:0001:: (6to4 for 10.0.0.1) is blocked");
    check(!blockedV6(sixToFourPublic), "2002:0808:0808:: is allowed");

    // ---- DLC:network: what a URL asks for, and where a redirect goes ----
    {
        using cuff::net::detail::ParsedUrl;
        auto parsed = [](const std::string &url)
        {
            ParsedUrl u;
            std::string err;
            if (!cuff::net::detail::parseUrl(url, u, err))
                return std::string("error: ") + err;
            return u.host + "|" + std::to_string(u.port) + "|" + u.target + (u.ipv6Literal ? "|v6" : "");
        };
        check(parsed("http://example.com") == "example.com|80|/", "a URL with no path asks for /");
        check(parsed("http://example.com/a/b?x=1") == "example.com|80|/a/b?x=1", "the path and the query are the target");
        check(parsed("http://example.com?x=1") == "example.com|80|/?x=1", "a query right after the host is not part of the host");
        check(parsed("http://example.com:8080?x=1") == "example.com|8080|/?x=1", "a query right after the port is not part of the port");
        check(parsed("http://example.com/p#top") == "example.com|80|/p", "a fragment is not sent");
        check(parsed("http://example.com#top") == "example.com|80|/", "a fragment right after the host is not part of the host");
        check(parsed("http://[::1]:8080/x") == "::1|8080|/x|v6", "an IPv6 address is written in brackets");
        check(parsed("http://[::1]x/").rfind("error: ", 0) == 0, "nothing but a port, path, query or fragment follows ]");
        check(parsed("http://example.com/a b").rfind("error: ", 0) == 0, "a space in the URL is refused");
        check(parsed("http://example.com/\r\nX-Injected: 1").rfind("error: ", 0) == 0, "a line break in the URL is refused");
        check(parsed("http://exa\tmple.com/").rfind("error: ", 0) == 0, "a control character in the host is refused");
        check(parsed("http://example.com/\x7F").rfind("error: ", 0) == 0, "DEL in the URL is refused");
        check(parsed("http://example.com/%0D%0A") == "example.com|80|/%0D%0A", "a percent-encoded line break is sent as it is");

        auto resolve = cuff::net::detail::resolveReference;
        const std::string base = "http://example.com/a/b/c?q=1#f";
        check(resolve(base, "d") == "http://example.com/a/b/d", "a relative path replaces the last segment");
        check(resolve(base, "./d/") == "http://example.com/a/b/d/", "./ is the same folder");
        check(resolve(base, "../d") == "http://example.com/a/d", "../ goes up one folder");
        check(resolve(base, "../../../../d") == "http://example.com/d", "../ stops at the root");
        check(resolve(base, "/d?x=2") == "http://example.com/d?x=2", "an absolute path keeps the host");
        check(resolve(base, "?x=2") == "http://example.com/a/b/c?x=2", "a query alone keeps the path");
        check(resolve(base, "#g") == "http://example.com/a/b/c?q=1", "a fragment alone is the same address");
        check(resolve(base, "//other.org/x") == "http://other.org/x", "a reference that starts with // keeps the scheme");
        check(resolve(base, "http://other.org/x") == "http://other.org/x", "a reference with a scheme stands alone");
        check(resolve(base, "https://other.org/x") == "https://other.org/x", "including https, which the request then refuses");
        check(resolve(base, "/go?to=http://x.org") == "http://example.com/go?to=http://x.org", "a :// in the query does not make it absolute");
        check(resolve("http://example.com", "d") == "http://example.com/d", "a base without a path resolves against /");
        check(resolve("http://[::1]:8080/a/b", "c") == "http://[::1]:8080/a/c", "the host keeps its brackets and port");
    }

#if !defined(_WIN32)
    requestWithManyFilesOpen();
#endif

    // ---- DLC:filesystem: file_remove deletes files only ----
    fs::path root = tempFolder("cuff_dlc_guards_test");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "emptydir");
    std::ofstream(root / "victim.txt") << "x";

    auto r = Engine::execute("use DLC:filesystem\nfile_remove(\"emptydir\")\nfile_remove(\"victim.txt\")\n", root.string());
    check(r.success, "file_remove script runs: " + r.error.substr(0, 120));
    check(fs::is_directory(root / "emptydir"), "file_remove leaves an empty directory alone");
    check(!fs::exists(root / "victim.txt"), "file_remove still deletes a regular file");

    fs::remove_all(root, ec);

    // ---- DLC:filesystem: the folder functions keep to the sandbox and to what they promise ----
    fs::path outside = tempFolder("cuff_dlc_guards_outside");
    fs::remove_all(root, ec);
    fs::remove_all(outside, ec);
    fs::create_directories(root / "full");
    fs::create_directories(outside);
    std::ofstream(root / "full" / "kept.txt") << "x";
    std::ofstream(outside / "secret.txt") << "s";

    auto run = [&](const std::string &body, bool filesystemOn = true)
    {
        Engine::Options options;
        options.filesystemEnabled = filesystemOn;
        return Engine::execute("use DLC:filesystem\n" + body, root.string(), options);
    };

    auto r2 = run("file_removedir(\"full\")\nfile_removedir(\".\")\nfile_move(\".\", \"moved_root\")\n");
    check(r2.success, "root and non-empty folder script runs: " + r2.error.substr(0, 120));
    check(fs::exists(root / "full" / "kept.txt"), "file_removedir leaves a folder that has something in it");
    check(fs::is_directory(root) && !fs::exists(root.parent_path() / "moved_root"), "the allowed folder is never moved or removed");

#if defined(_WIN32)
    // Another program looks into a new file for a moment, as a virus scanner does: the folder cannot be renamed until then.
    const HANDLE heldFile = CreateFileW((root / "full" / "kept.txt").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
    std::thread scanner([&]
                        {
                            Sleep(60);
                            CloseHandle(heldFile);
                        });
    auto r3 = run("assert(file_move(\"full\", \"held\"))\nassert(file_move(\"held\", \"full\"))\n");
    scanner.join();
    check(heldFile != INVALID_HANDLE_VALUE && r3.success, "file_move waits for a file that is held for a moment: " + r3.error.substr(0, 120));
#endif

    for (const char *call : {"file_isdir", "file_list", "file_makedir", "file_removedir"})
    {
        auto off = run(std::string(call) + "(\"full\")\n", false);
        check(!off.success && off.error.find("E5-005") != std::string::npos, std::string(call) + " is refused when the filesystem is off");
    }
    for (const char *call : {"file_copy", "file_move"})
    {
        auto off = run(std::string(call) + "(\"full/kept.txt\", \"full/other.txt\")\n", false);
        check(!off.success && off.error.find("E5-005") != std::string::npos, std::string(call) + " is refused when the filesystem is off");
    }
    for (const char *call : {"file_isdir(\"../x\")", "file_list(\"../x\")", "file_makedir(\"../x\")", "file_removedir(\"../x\")",
                             "file_copy(\"../x\", \"y\")", "file_copy(\"full/kept.txt\", \"../y\")", "file_move(\"../x\", \"y\")",
                             "file_move(\"full/kept.txt\", \"../y\")"})
    {
        auto esc = run(std::string(call) + "\n");
        check(!esc.success && esc.error.find("E5-008") != std::string::npos, std::string(call) + " cannot leave the allowed folder");
    }

    // A link inside the folder that points outside is as far out as a path with "../".
    std::error_code linkError;
    fs::create_directory_symlink(outside, root / "link", linkError);
    if (!linkError)
    {
        for (const char *call : {"file_list(\"link\")", "file_makedir(\"link/new\")", "file_copy(\"link/secret.txt\", \"stolen.txt\")",
                                 "file_move(\"link/secret.txt\", \"stolen.txt\")", "file_removedir(\"link\")"})
        {
            auto esc = run(std::string(call) + "\n");
            check(!esc.success && esc.error.find("E5-008") != std::string::npos, std::string(call) + " is refused through a link that leaves the folder");
        }
        check(fs::exists(outside / "secret.txt") && !fs::exists(root / "stolen.txt") && !fs::exists(outside / "new"),
              "nothing was read from, moved out of or made in the folder behind the link");

        // A link to something that does not exist yet would be followed by a write, which creates its target.
        std::error_code danglingError;
        fs::create_symlink(outside / "planted.txt", root / "dangling", danglingError);
        if (!danglingError)
        {
            for (const char *call : {"file_write(\"dangling\", \"x\")", "file_add(\"dangling\", \"x\")", "file_makedir(\"dangling\")",
                                     "file_copy(\"full/kept.txt\", \"dangling\")"})
            {
                auto esc = run(std::string(call) + "\n");
                check(!esc.success && esc.error.find("E5-008") != std::string::npos, std::string(call) + " is refused through a link to nothing");
            }
            check(!fs::exists(outside / "planted.txt"), "nothing was made behind a link to nothing");
        }
    }
    else
        std::cout << "SKIP: this system does not allow the test to make a symbolic link\n";

    fs::remove_all(root, ec);
    fs::remove_all(outside, ec);

    std::cout << "\n" << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
