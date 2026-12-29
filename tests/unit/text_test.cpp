// Text and lists where the engine keeps more than the plain value: the places of characters in a str that is not ASCII, the
// count that is carried on when text is added, and the hashes of list_unique. Each answer is compared with the plain way
// of working it out, on random values, damaged UTF-8 among them; and work that grows with the square of the size fails.
// Numbers with more digits than a double can tell apart are read here too, at the places halfway between two doubles.
#include "engine/CuffEngine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <tuple>
#include <vector>

using namespace cuff;

namespace
{
    int pass = 0, fail = 0;

    void check(bool cond, const std::string &msg)
    {
        if (cond)
            ++pass;
        else
        {
            ++fail;
            std::cout << "FAIL: " << msg << "\n";
        }
    }

    std::mt19937 rng(20261215);
    size_t below(size_t n) { return rng() % n; }

    void placesOfCharacters()
    {
        // The last pieces are halves of characters: what follows one may complete it, or not.
        const std::vector<std::string> pieces = {"a", "bcd", "\xC3\xA9", "\xED\x95\x9C", "\xF0\x9F\x98\x80", "\xE4", "\xF0\x9F", "\x80", "\xBF", "\xC3", "\xF0"};
        size_t wrongPlace = 0, wrongCount = 0;
        for (int round = 0; round < 1500; ++round)
        {
            StrData s(below(3) ? "" : "abc");
            for (size_t appends = below(12); appends > 0; --appends)
            {
                std::string more;
                const bool plain = below(4) == 0;
                for (size_t k = below(below(4) ? 6 : 400); k > 0; --k)
                    more += plain ? "x" : pieces[below(pieces.size())];
                s.append(more);
                std::vector<size_t> starts;
                for (size_t at = 0; at < s.text().size(); at += utf8::seqLen(static_cast<unsigned char>(s.text()[at])))
                    starts.push_back(at);
                starts.push_back(s.text().size());
                for (size_t k = below(30); k > 0; --k)
                {
                    if (below(5) == 0 && s.codepoints() != starts.size() - 1)
                        ++wrongCount;
                    const size_t cp = below(starts.size() + 3);
                    if (s.offsetOf(cp) != starts[std::min(cp, starts.size() - 1)])
                        ++wrongPlace;
                }
            }
        }
        check(wrongPlace == 0, "a character is found where a walk from the start finds it: " + std::to_string(wrongPlace) + " wrong");
        check(wrongCount == 0, "the count of characters is right after text is added: " + std::to_string(wrongCount) + " wrong");
    }

    Value randomValue(int depth)
    {
        switch (below(depth > 3 ? 4 : 7))
        {
        case 0:
            return Value::makeNumber(below(2) ? 0.0 : -0.0);
        case 1:
            return Value::makeNumber(static_cast<double>(below(3)));
        case 2:
            return Value::makeStr(below(2) ? "a" : "b");
        case 3:
            return below(2) ? Value() : Value::makeBool(below(2) == 0);
        case 4:
        case 5:
        {
            auto list = std::make_shared<ValueList>();
            for (size_t k = below(3); k > 0; --k)
                list->items.push_back(randomValue(depth + 1));
            return Value::makeList(std::move(list));
        }
        default:
        {
            auto map = std::make_shared<ValueMap>();
            const char *const names[] = {"x", "y", "z"};
            const size_t first = below(3);
            for (size_t k = 0, n = below(4); k < n; ++k)
                map->set(names[(first + k) % 3], randomValue(depth + 1)); // the same keys in other orders
            return Value::makeMap(std::move(map));
        }
        }
    }

    void uniqueValues()
    {
        std::unordered_map<std::string, NativeFn> functions;
        registerListDLC(functions);
        const SourceLocation loc;
        size_t wrong = 0;
        for (int round = 0; round < 1500; ++round)
        {
            auto list = std::make_shared<ValueList>();
            for (size_t k = below(60); k > 0; --k)
            {
                const bool again = below(6) == 0 && !list->items.empty();
                Value v = again ? list->items[below(list->items.size())] : randomValue(0);
                list->items.push_back(std::move(v));
            }
            std::vector<Value> want;
            for (const Value &v : list->items)
                if (std::none_of(want.begin(), want.end(), [&](const Value &known) { return known.strictEquals(v); }))
                    want.push_back(v);
            std::vector<Value> args{Value::makeList(list)};
            const Value got = functions["list_unique"](args, loc);
            const auto &items = got.asList()->items;
            if (!std::equal(items.begin(), items.end(), want.begin(), want.end(), [](const Value &a, const Value &b) { return a.strictEquals(b); }))
                ++wrong;
        }
        check(wrong == 0, "list_unique keeps what comparing every pair keeps: " + std::to_string(wrong) + " of 1500 lists wrong");
    }

    // Each of these took from twenty seconds to minutes while it went over everything before it at each step, and takes a
    // fraction of a second when it goes on from there; the limit is wide enough for a slow machine and a sanitizer. Two
    // builds for the tests do more work on purpose, at each name or at each step: there the programs are shorter, and only
    // what they work out is checked.
    void timeGrowsWithSize()
    {
#if defined(CUFF_DYNAMIC_NAMES) || defined(CUFF_CYCLE_STRESS)
        constexpr int part = 100;
#else
        constexpr int part = 1;
#endif
        const auto size = [](int n) { return std::to_string(n / part); };
        const auto quick = [](const char *what, const std::string &program)
        {
            const auto start = std::chrono::steady_clock::now();
            const auto r = Engine::execute("use DLC:string, DLC:list\n" + program);
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            check(r.success, std::string(what) + ": " + r.error);
            if (part == 1)
                check(took < 15, std::string(what) + " took " + std::to_string(took) + " s");
        };
        const std::string text = "number size = " + size(60000) + "\nstr s = str_repeat(\"ab \xED\x95\x9C,\", size)\n";
        quick("each character", text + "number n = 0\nloop each str c in s do:\n    n = n + 1\nend\nassert(n is size * 5)\n");
        quick("overlapping slices", text + "number n = 0\nloop repeat number i = 1 ~ size * 5 - 2 do:\n    n = n + length(s[i~i+2])\nend\nassert(n is (size * 5 - 2) * 3)\n");
        quick("from the end", text + "number n = 0\nloop repeat number i = 1 ~ size * 5 do:\n    if s[size * 5 + 1 - i] is \"\xED\x95\x9C\" do: n = n + 1 end\nend\nassert(n is size)\n");
        quick("length while adding", "str s = \"\"\nloop repeat number i = 1 ~ " + size(200000) + " do:\n    s = s + \"\xED\x95\x9C\"\n    assert(length(s) is i)\nend\n");
        quick("adding to a list in a map", "map m = {\"in\": {\"xs\": []}, \"xs\": []}\nfunc fill() do:\n    global m\n    loop repeat number i = 1 ~ " + size(200000) + " do:\n"
                                           "        m[\"xs\"] = m[\"xs\"] + [i]\n        m[\"in\"][\"xs\"] = m[\"in\"][\"xs\"] + [i]\n    end\nend\nfill()\n"
                                           "assert(length(m[\"xs\"]) + length(m[\"in\"][\"xs\"]) is " + size(400000) + ")\n");
        quick("adding several texts", "map m = {\"t\": \"\"}\nstr s = \"\"\nstr f = \"\"\nloop repeat number i = 1 ~ " + size(200000) + " do:\n    s = s + \"a\" + to_str(i % 10) + \",\"\n"
                                      "    m[\"t\"] = m[\"t\"] + \"a\" + to_str(i % 10)\n    f = f\"{f}{i % 10}a\"\nend\nassert(length(s) + length(m[\"t\"]) + length(f) is " + size(200000) + " * 7)\n");
        quick("adding several lists", "list l = []\nloop repeat number i = 1 ~ " + size(200000) + " do:\n    l = l + [i] + [i]\nend\nassert(length(l) is " + size(400000) + ")\n");
        quick("a list as a queue", "list l = list_range(1, " + size(200000) + ")\nnumber n = 0\nloop while length(l) > 1 do:\n    n = n + l[1]\n    remove at 1 from l\n"
                                   "    if n % 3 is 0 do: add 1 to l end\nend\nassert(length(l) is 1)\n");
        quick("the first key of a map", "map m = {}\nloop repeat number i = 1 ~ " + size(60000) + " do:\n    m[to_str(i)] = i\nend\nnumber n = 0\n"
                                        "loop repeat number i = 1 ~ " + size(60000) + " do:\n    loop each str k in m do:\n        n = n + m[k]\n        stop\n    end\nend\nassert(n is " + size(60000) + ")\n");
        quick("unique lists and maps", "list l = []\nloop repeat number i = 1 ~ " + size(60000) + " do:\n    add [i, \"a\"] to l\n    add {\"id\": i} to l\n    add [i, \"a\"] to l\nend\n"
                                       "assert(length(list_unique(l)) is " + size(120000) + ")\n");
        quick("one list many times", "list big = list_range(1, " + size(100000) + ")\nlist l = []\nloop repeat number i = 1 ~ " + size(100000) + " do:\n    add big to l\nend\nassert(length(list_unique(l)) is 1)\n");
    }

    // The digits of odd * 2^-exponent, which is odd * 5^exponent / 10^exponent.
    std::string digitsOf(unsigned long long odd, int exponent)
    {
        std::vector<unsigned> parts; // of nine digits, the lowest first
        for (; odd; odd /= 1000000000)
            parts.push_back(static_cast<unsigned>(odd % 1000000000));
        for (int k = 0; k < exponent; ++k)
        {
            unsigned long long carry = 0;
            for (unsigned &part : parts)
            {
                carry += part * 5ULL;
                part = static_cast<unsigned>(carry % 1000000000);
                carry /= 1000000000;
            }
            if (carry)
                parts.push_back(static_cast<unsigned>(carry));
        }
        std::string text = std::to_string(parts.back());
        for (size_t k = parts.size() - 1; k-- > 0;)
        {
            const std::string part = std::to_string(parts[k]);
            text += std::string(9 - part.size(), '0') + part;
        }
        return text;
    }

    void longNumbers()
    {
        size_t wrong = 0, longest = 0;
        for (int round = 0; round < 400; ++round)
        {
            // Halfway between two neighbours, the even one first: (m + 1/2) * 2^-e. The longest have 768 digits.
            const unsigned long long m = (round ? (1ULL << 52) + (((static_cast<unsigned long long>(rng()) << 32) | rng()) >> 12) : (1ULL << 53) - 2) & ~1ULL;
            const int e = round < 200 ? 1074 : 900 + static_cast<int>(below(174));
            const double lower = std::ldexp(static_cast<double>(m), -e), upper = std::ldexp(static_cast<double>(m + 1), -e);
            const std::string half = digitsOf(2 * m + 1, e + 1);
            const std::string scale = "e-" + std::to_string(e + 1);
            longest = std::max(longest, half.size());
            const std::string zeros(below(3) ? below(900) : 0, '0'), nines(below(3) ? below(900) : 0, '9');
            const std::string below1 = half.substr(0, half.size() - 1) + static_cast<char>(half.back() - 1);
            const std::string sign = round % 2 ? "-" : "";
            const double s = round % 2 ? -1 : 1;
            wrong += numtext::parse(sign + half + scale) != s * lower;
            wrong += numtext::parse(sign + "0000" + half + "." + zeros + "0" + scale) != s * lower;
            wrong += numtext::parse(sign + half + "." + zeros + "1" + scale) != s * upper;
            wrong += numtext::parse(sign + below1 + ".9" + nines + scale) != s * lower;
        }
        check(longest == 768, "the longest number tried has " + std::to_string(longest) + " digits");
        check(wrong == 0, std::to_string(wrong) + " long numbers were read as a neighbour of the nearest double");
    }
}

namespace
{
    // The text of a number, worked out by the engine, is what printf writes; and a short number reads as strtod reads it.
    void wholeNumbers()
    {
        const auto read = [](std::string_view text, uint64_t most)
        {
            uint64_t n = 77;
            return numtext::readCount(text, most, n) ? std::to_string(n) : n == 77 ? "none" : "none, and changed what it was to fill";
        };
        for (const auto &[text, most, want] : std::vector<std::tuple<std::string, uint64_t, std::string>>{
                 {"0", 0, "0"}, {"7", 7, "7"}, {"8", 7, "none"}, {"007", 7, "7"}, {"65535", 65535, "65535"}, {"65536", 65535, "none"}, {"70000", 65535, "none"},
                 {"18446744073709551615", UINT64_MAX, "18446744073709551615"}, {"18446744073709551616", UINT64_MAX, "none"}, {"99999999999999999999999", UINT64_MAX, "none"},
                 {"", 9, "none"}, {"-1", 9, "none"}, {"+1", 9, "none"}, {" 1", 9, "none"}, {"1 ", 9, "none"}, {"1x", 9, "none"}, {"0x1", 9, "none"}, {"\xEF\xBC\x91", 9, "none"}})
            check(read(text, most) == want, "'" + text + "' up to " + std::to_string(most) + " reads as " + read(text, most) + ", not " + want);
    }

    void numberTexts()
    {
        size_t wrong = 0;
        const auto compare = [&](double d)
        {
            char ours[48], theirs[48];
            for (int precision = 15; precision <= 17; ++precision)
            {
                const size_t n = numtext::formatPlain(ours, d, precision);
                if (n != 0) // else it is left to printf
                    wrong += std::string(ours, n) != std::string(theirs, numtext::formatG(theirs, sizeof theirs, d, precision));
            }
            const size_t n = numtext::formatExact(ours, sizeof ours, d);
            wrong += std::strtod(std::string(ours, n).c_str(), nullptr) != d;
        };
        for (const double d : {0.1, 0.2, 0.30000000000000004, 1.0 / 3, 0.0001, 0.00009999999999999999, 0.99999999999999989, 9.9999999999999982, 99999999999999.9, 1e14, 1e15, 5e-324, 1.5, 2.0, 1234.5})
            for (const double sign : {1.0, -1.0})
                compare(sign * d);
        for (int round = 0; round < 20000; ++round)
        {
            const double d = std::ldexp(static_cast<double>((static_cast<unsigned long long>(rng()) << 21) | below(1u << 21)), -static_cast<int>(below(70)));
            compare(d);
            compare(static_cast<double>(below(1000000)) / static_cast<double>(1 + below(1000)));
            const std::string whole = std::to_string(below(1000000)), part = std::to_string(below(100000000));
            for (const std::string &text : std::vector<std::string>{whole, "-" + whole, "-0", whole + "." + part, "-00" + whole + ".0" + part, whole + part + "." + part})
            {
                const double got = numtext::parse(text), want = std::strtod(text.c_str(), nullptr);
                wrong += got != want || std::signbit(got) != std::signbit(want);
            }
        }
        check(wrong == 0, std::to_string(wrong) + " numbers were written or read otherwise than the C library does");
    }
}

int main()
{
    wholeNumbers();
    numberTexts();
    placesOfCharacters();
    uniqueValues();
    longNumbers();
    timeGrowsWithSize();
    std::cout << pass << " passed, " << fail << " failed\n";
    return fail == 0 ? 0 : 1;
}
