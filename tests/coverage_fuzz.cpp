// Changes texts at random and keeps the changes that make the code under test do something it has not done before, so that
// it gets to places that programs made from rules do not reach. What is wanted of each text is what holds for every text.
// The compiler tells which code runs (GCC's -fsanitize-coverage=trace-pc); nothing else is needed.
//
//   g++ -std=c++17 -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -fsanitize-coverage=trace-pc
//       -DCUFF_VM_CHECK -I. tests/coverage_fuzz.cpp -o coverage_fuzz
//   ./coverage_fuzz TARGET [seconds [seed]]     from the root of the repository; TARGET is one of those in main()
//   ./coverage_fuzz TARGET --file TEXT          tries one text
//
// A text that fails is written to coverage-fuzz-failures/, and the run ends with a status other than 0.

#include "engine/CuffEngine.h"
#include "engine/debug/BytecodePrinter.h"
#include "formatter/Verify.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <sanitizer/common_interface_defs.h>
#include <sanitizer/lsan_interface.h>
#include <string>
#include <vector>

#define QUIET __attribute__((no_sanitize_coverage)) // this file's own code does not count

using cuff::Engine;
using cuff::Value;
using Texts = std::vector<std::string>;
using Clock = std::chrono::steady_clock;

namespace
{
    // ---- which code ran ----------------------------------------------------------------------------------------------

    constexpr size_t kPlaces = 1u << 18;
    uint8_t ran[kPlaces];   // how often, in the run that goes on
    uint8_t known[kPlaces]; // in all runs, as a set of powers of two
    uintptr_t last = 0;
    bool looking = false;

    std::string current;
    const char *const kFailures = "coverage-fuzz-failures";

    QUIET void keep(const char *why)
    {
        std::filesystem::create_directories(kFailures);
        const std::string name = std::string(kFailures) + "/" + why + "-" + std::to_string(std::hash<std::string>()(current) % 1000000);
        std::ofstream(name, std::ios::binary) << current;
        std::fprintf(stderr, "written to %s\n", name.c_str());
    }

    QUIET void died()
    {
        looking = false;
        keep("crash");
    }

    [[noreturn]] QUIET void wrong(const std::string &what)
    {
        looking = false;
        std::fprintf(stderr, "WRONG: %s\n", what.c_str());
        keep("wrong");
        std::fflush(stderr);
        std::_Exit(1);
    }

    QUIET void want(bool holds, const std::string &what)
    {
        if (!holds)
            wrong(what);
    }

    // Whether the run did something new.
    QUIET bool somethingNew()
    {
        bool fresh = false;
        for (size_t at = 0; at < kPlaces; at += 8)
        {
            uint64_t eight;
            std::memcpy(&eight, ran + at, sizeof eight);
            for (size_t k = at; eight != 0 && k < at + 8; ++k)
                if (const unsigned n = ran[k])
                {
                    const uint8_t often = static_cast<uint8_t>(n < 4 ? 1u << (n - 1) : n < 8 ? 8 : n < 16 ? 16 : n < 32 ? 32 : n < 128 ? 64 : 128);
                    fresh = fresh || (often & ~known[k]);
                    known[k] = static_cast<uint8_t>(known[k] | often);
                }
        }
        return fresh;
    }

    // ---- texts -------------------------------------------------------------------------------------------------------

    QUIET std::string read(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    }

    QUIET Texts split(const std::string &text, bool lines)
    {
        Texts out;
        for (size_t from = 0, to; from < text.size(); from = to)
        {
            to = from + 1;
            const auto word = [&](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
            if (lines)
                to = std::min(text.find('\n', from), text.size() - 1) + 1;
            else if (word(text[from]))
                while (to < text.size() && word(text[to]))
                    ++to;
            out.push_back(text.substr(from, to - from));
        }
        return out;
    }

    QUIET std::string joined(const Texts &parts)
    {
        std::string out;
        for (const std::string &p : parts)
            out += p;
        return out;
    }

    // The programs of the repository that are short enough.
    QUIET Texts programs()
    {
        Texts out;
        for (const char *folder : {"tests/cases", "tests/errors", "examples"})
            for (const auto &entry : std::filesystem::recursive_directory_iterator(folder))
                if (entry.path().extension() == ".cuff" && entry.file_size() < 6000)
                    out.push_back(read(entry.path()));
        return out;
    }

    // The patterns in them, each with a text from the same program: a line with the pattern, and the text.
    QUIET Texts patterns()
    {
        Texts out;
        for (const std::string &program : programs())
        {
            Texts found, texts{"abc 123"};
            for (size_t from = program.find('"'), to; from != std::string::npos; from = program.find('"', to + 1))
            {
                to = program.find_first_of("\"\n", from + 1);
                if (to == std::string::npos)
                    break;
                (from > 0 && program[from - 1] == 'p' ? found : texts).push_back(program.substr(from + 1, to - from - 1));
            }
            for (const std::string &pattern : found)
                out.push_back(pattern + "\n" + texts[out.size() % texts.size()]);
        }
        return out;
    }

    // ---- what is tried -------------------------------------------------------------------------------------------------

    Engine::Options bounded()
    {
        Engine::Options options;
        options.maxSteps = 3000;
        options.timeoutMs = 400;
        options.networkEnabled = options.filesystemEnabled = false;
        return options;
    }

    // A checking build reports its own mistakes as internal errors, those of the check before the run among them.
    QUIET void look(const Engine::Outcome &outcome)
    {
        want(outcome.error.find("[E9-") == std::string::npos, outcome.error);
    }

    // A program as a whole, or cut at its empty lines and given to one engine in pieces, with what a host does in between.
    void program(const std::string &text)
    {
        static unsigned turn = 0;
        ++turn;
        Engine::Options options = bounded();
        options.check = turn % 3 != 0;
        options.scriptFile = turn % 5 == 0 ? "tests/cases/modules/fixtures/helpers.cuff" : "";
        size_t shown = 0;
        if (turn % 7 == 0)
            options.onCompiled = [&](const cuff::bc::Proto &proto) { shown += cuff::BytecodePrinter::print(proto).size(); };
        const std::string folder = turn % 2 ? "tests/cases/modules" : "tests/cases/modules/fixtures";
        std::cin.clear();
        Engine engine(options);
        if (turn % 4 != 0)
        {
            look(engine.run(text, folder));
            look(engine.call("f"));
            return;
        }
        std::vector<Value> held;
        for (size_t from = 0, piece = 0; from < text.size() && piece < 12; ++piece)
        {
            const size_t cut = std::min(text.find("\n\n", from), text.size() - 1) + 1;
            look(engine.run(text.substr(from, cut - from), folder));
            from = cut;
            for (const char *name : {"n", "s", "xs", "m", "count", "MAX"})
                if (const auto value = engine.get(name))
                {
                    held.push_back(*value);
                    if (piece % 3 == 0)
                        look(engine.set(name, held[turn % held.size()]));
                }
            look(engine.call(piece % 2 ? "f" : "next", held.empty() ? std::vector<Value>{} : std::vector<Value>{held.back()}));
            if (piece == 5)
                engine.reset();
            engine.collectCycles();
        }
    }

    // A formatted text stays as it is, no text that parses is refused, and line ends say nothing.
    void source(const std::string &text)
    {
        std::string unix, windows;
        for (const char c : text)
            if (c != '\r')
            {
                unix += c;
                windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
            }
        const Engine::Parsed a = Engine::parse(unix), b = Engine::parse(windows);
        want(a.success == b.success, "line ends decide whether it parses: " + a.error + b.error);
        if (!a.success)
            return;
        want(cuff::ASTPrinter::print(*a.ast) == cuff::ASTPrinter::print(*b.ast), "line ends change the syntax tree");
        try
        {
            const std::string formatted = cuff::fmt::formatChecked(unix);
            want(cuff::fmt::formatChecked(formatted) == formatted, "the formatted text is formatted once more");
        }
        catch (const std::exception &e)
        {
            wrong(std::string("not formatted: ") + e.what());
        }
    }

    // An engine with a function `f`, used for many texts.
    Engine &engineWith(const char *function)
    {
        static std::unique_ptr<Engine> engine;
        static int uses = 0;
        if (!engine || ++uses % 500 == 0)
        {
            engine = std::make_unique<Engine>(bounded());
            const Engine::Outcome ready = engine->run(function);
            want(ready.success, ready.error);
        }
        return *engine;
    }

    // What the text functions say of a pattern and a text has to agree.
    void matching(const std::string &both)
    {
        const size_t line = both.find('\n');
        if (line == std::string::npos)
            return;
        Engine &engine = engineWith("func f(str p, str t) do:\n    pattern x = pattern(p)\n    str without = replace_all(t, x, \"\")\n    str together = \"\"\n"
                                    "    list parts = split(t, x)\n    loop each str s in parts do: together += s end\n"
                                    "    return [find(t, x) is empty, match(t, x) is empty, count(t, x), length(find_all(t, x)), length(parts), together is without, without, "
                                    "replace_all(t, x, \"#\"), t matches x]\nend\n");
        const Engine::Outcome outcome = engine.call("f", {Value::makeStr(both.substr(0, line)), Value::makeStr(both.substr(line + 1))});
        look(outcome);
        if (!outcome.success)
            return;
        const auto &v = outcome.value.asList()->items;
        const double count = v[2].asNumber();
        const bool none = v[0].asBool();
        want(none == (count == 0) && none == v[1].asBool() && v[3].asNumber() == count && v[4].asNumber() <= count + 1 && v[5].asBool() &&
                 v[7].asStr().size() - v[6].asStr().size() == count && !(none && v[8].asBool()),
             "the functions disagree: " + outcome.value.toDisplayString());
    }

    // What a library has read, it writes and reads again as the same.
    void data(const std::string &text)
    {
        Engine &engine = engineWith("use DLC:json, DLC:csv, DLC:datetime, DLC:pack, DLC:path, DLC:string\nfunc f(str t) do:\n"
                                    "    any v = from_json(t) or_else do: v = t end\n    assert(from_json(to_json(v)) is v, \"json\")\n"
                                    "    list rows = csv_parse(t) or_else do: rows = [] end\n    if length(rows) > 0 do: assert(csv_parse(csv_write(rows)) is rows, \"csv\") end\n"
                                    "    any d = datetime_parse(t, \"YYYY-MM-DD HH:mm:ss\")\n    if d is not empty do: assert(datetime_format(d, \"YYYY-MM-DD HH:mm:ss\") is t, \"time\") end\n"
                                    "    print(datetime_format(0, t), pack_decode(t, t)) or_else do: end\n    str p = path_normalize(t) or_else do: p = \".\" end\n"
                                    "    assert(path_normalize(p) is p, \"path\")\n    assert(str_lower(str_lower(t)) is str_lower(t), \"case\")\nend\n");
        const Engine::Outcome outcome = engine.call("f", {Value::makeStr(text)});
        want(outcome.success, outcome.error);
    }

    // A response is the same however it arrives, and no address leaves the request line.
    void response(const std::string &text)
    {
        using namespace cuff::net::detail;
        const auto read = [&](size_t step)
        {
            ResponseReader reader(4000);
            auto result = ResponseReader::Result::More;
            for (size_t k = 0; k < text.size() && result == ResponseReader::Result::More; k += step)
                result = reader.feed(text.data() + k, std::min(step, text.size() - k), k + step >= text.size());
            std::string out = std::to_string(static_cast<int>(result)) + reader.error;
            if (result == ResponseReader::Result::Complete)
                out += std::to_string(reader.response.status) + reader.response.body + std::to_string(reader.response.headers.size());
            return out;
        };
        const std::string whole = read(text.size() + 1);
        for (const size_t step : {1, 3, 17})
            want(read(step) == whole, "in pieces of " + std::to_string(step) + ": " + read(step) + "\nas a whole: " + whole);
        const std::string line = text.substr(0, text.find('\n'));
        ParsedUrl url;
        std::string error;
        if (parseUrl("http://" + line, url, error))
            want(!url.host.empty() && url.target[0] == '/' && url.port > 0 && url.port < 65536 &&
                     std::none_of(url.target.begin(), url.target.end(), [](char c) { return unsafeInRequest(static_cast<unsigned char>(c)); }),
                 "an address that is not fit to send");
        if (line.size() > 1 && line[0] == '/' && line[1] != '/')
            want(resolveReference("http://h.example:81/a/b?q#f", line).compare(0, 19, "http://h.example:81") == 0, "a path leads to another host");
    }

    struct Target
    {
        void (*run)(const std::string &);
        Texts seeds;
        size_t longest;
    };

    // ---- the search ----------------------------------------------------------------------------------------------------

    class Search
    {
    public:
        QUIET Search(Target target, unsigned seed) : target_(std::move(target)), random_(seed), texts_(target_.seeds)
        {
            for (const std::string &text : texts_)
            {
                for (std::string &word : split(text, false))
                    words_.push_back(std::move(word));
                for (std::string &line : split(text, true))
                    lines_.push_back(std::move(line));
            }
            for (Texts *all : {&words_, &lines_})
            {
                std::sort(all->begin(), all->end());
                all->erase(std::unique(all->begin(), all->end()), all->end());
            }
        }

        QUIET void run(double seconds)
        {
            const auto end = Clock::now() + std::chrono::duration<double>(seconds);
            for (const std::string &text : target_.seeds)
                attempt(text);
            const size_t first = texts_.size();
            while (Clock::now() < end)
            {
                // What did something new is taken more often.
                std::string text = texts_[below(3) == 0 && texts_.size() > first ? first + below(texts_.size() - first) : below(texts_.size())];
                for (size_t changes = 1 + below(4); changes > 0; --changes)
                    change(text);
                text.resize(std::min(text.size(), target_.longest));
                if (attempt(text))
                    texts_.push_back(text);
                if (tries_ % 4096 == 0 && __lsan_do_recoverable_leak_check())
                    wrong("memory is left behind by one of the last 4096 texts");
            }
            std::fprintf(stderr, "%zu texts tried, %zu kept, %zu places in the code\n", tries_, texts_.size() - target_.seeds.size(),
                         static_cast<size_t>(std::count_if(known, known + kPlaces, [](uint8_t n) { return n != 0; })));
        }

    private:
        Target target_;
        std::mt19937_64 random_;
        Texts texts_, words_, lines_;
        size_t tries_ = 0;

        QUIET size_t below(size_t n) { return n ? static_cast<size_t>(random_() % n) : 0; }

        QUIET bool attempt(const std::string &text)
        {
            current = text;
            std::memset(ran, 0, sizeof ran);
            last = 0;
            ++tries_;
            const auto start = Clock::now();
            looking = true;
            target_.run(current);
            looking = false;
            // A text may take long: a call with a pattern has five seconds, and a program can ask for a hundred million characters.
            // It is not kept then, or the next ones would be made from it and take longer and longer.
            const auto took = Clock::now() - start;
            want(took < std::chrono::minutes(1), "it takes more than a minute");
            return somethingNew() && took < std::chrono::seconds(1);
        }

        QUIET void change(std::string &text)
        {
            const size_t how = below(12);
            if (how < 7) // a word or a line goes, comes in, or takes the place of another
            {
                const bool lines = how >= 4;
                Texts parts = split(text, lines);
                const Texts &all = lines ? lines_ : words_;
                const size_t at = below(parts.size() + 1);
                const size_t what = below(4);
                if (what == 0 || at == parts.size())
                    parts.insert(parts.begin() + static_cast<std::ptrdiff_t>(at), all[below(all.size())]);
                else if (what == 1)
                    parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(at));
                else if (what == 2)
                    parts[at] = all[below(all.size())];
                else
                    std::swap(parts[at], parts[below(parts.size())]);
                text = joined(parts);
            }
            else if (how < 9) // the beginning of one text and the end of another
            {
                const Texts head = split(text, true), tail = split(texts_[below(texts_.size())], true);
                text = joined(Texts(head.begin(), head.begin() + static_cast<std::ptrdiff_t>(below(head.size() + 1)))) +
                       joined(Texts(tail.begin() + static_cast<std::ptrdiff_t>(below(tail.size() + 1)), tail.end()));
            }
            else if (how == 9)
                text.insert(below(text.size() + 1), 1, static_cast<char>(below(256)));
            else if (how == 10)
                text.insert(below(text.size() + 1), 1, "\n\t \"'{}[]():.,~*-+/\\<>"[below(23)]);
            else
                text.erase(below(text.size()), 1 + below(6));
        }
    };
}

extern "C" QUIET __attribute__((no_sanitize_address, no_sanitize_undefined)) void __sanitizer_cov_trace_pc()
{
    if (!looking)
        return;
    const uintptr_t here = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    uint8_t &count = ran[((here ^ (last << 1)) * 0x9E3779B97F4A7C15u) >> 46];
    count = static_cast<uint8_t>(count + (count != 255));
    last = here;
}

QUIET int main(int argc, char **argv)
{
    const std::string response200 = "HTTP/1.1 200 OK\r\n";
    std::map<std::string, Target> targets;
    targets["program"] = {program, programs(), 6000};
    targets["source"] = {source, programs(), 6000};
    targets["matching"] = {matching, patterns(), 400};
    targets["data"] = {data, {"{\"a\":[1,-2.5e3,true,null,\"\\u00e9\\n\"],\"b\":{\"c\":-0}}", "\"\\ud83d\\ude00\"", "a,b\n\"c \"\"q\"\"\",d\n", "x;y\r\nz;\"\r\n\"\r\n",
                              "2024-02-29 23:59:59", "YYYY-MM-DD HH:mm:ss", "u8 u16le pad3 f64be bytes4", "a/../b/./c//d", "../..//x", "1e308"}, 2000};
    targets["response"] = {response, {response200 + "Content-Length: 5\r\n\r\nhello", response200 + "Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\na;x=1\r\n0123456789\r\n0\r\nX: y\r\n\r\n",
                                      "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 204 No Content\r\nA: b\r\n folded\r\n\r\n", "HTTP/1.0 404 Not Found\r\n\r\nto the end",
                                      "[::1]:80/a/../b?c#d\n", "user.example:8080/x%20y?a=b", "/../../a/./b/..", "//other/y", "mailto:a@b"}, 1500};
    const auto found = argc > 1 ? targets.find(argv[1]) : targets.end();
    if (found == targets.end())
    {
        std::fprintf(stderr, "usage: %s program|source|matching|data|response [seconds [seed] | --file TEXT]\n", argv[0]);
        return 2;
    }
    std::cout.setstate(std::ios::failbit); // what the programs print
    std::cerr.setstate(std::ios::failbit);
    std::cin.setstate(std::ios::eofbit);
    __sanitizer_set_death_callback(died);
    if (argc > 3 && std::string(argv[2]) == "--file")
    {
        current = read(argv[3]);
        found->second.run(current);
        return 0;
    }
    Search(found->second, argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1).run(argc > 2 ? std::atof(argv[2]) : 60);
    return 0;
}
