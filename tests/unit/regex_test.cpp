// The pattern engine by itself: what each token and quantifier takes, the operations, the flags, text beyond ASCII, the
// budgets, and that the shortcuts of the matcher change no answer.
#include "engine/regex/RegexEngine.h"
#include <iostream>
#include <cassert>
#include <map>

using namespace cuff::regex;
using cuff::SourceLocation;

int passed = 0, failures = 0;
void check(bool cond, const std::string& msg) {
    if (cond) { passed++; }
    else { failures++; std::cout << "FAIL: " << msg << "\n"; }
}

int main() {
    RegexEngine eng;
    SourceLocation loc;

    // full match basics
    {
        auto p = eng.compile("[num]4", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "1234", false, loc, out), "num4 matches 1234");
        check(!eng.fullMatch(p, "123", false, loc, out), "num4 rejects 123");
        check(!eng.fullMatch(p, "12345", false, loc, out), "num4 rejects 12345 (full match)");
    }

    // quantifiers
    {
        auto p = eng.compile("[let]+", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "Hello", false, loc, out), "let+ matches Hello");
        check(!eng.fullMatch(p, "Hello1", false, loc, out), "let+ rejects Hello1");
    }
    {
        auto p = eng.compile("https?", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "http", false, loc, out), "https? matches http");
        check(eng.fullMatch(p, "https", false, loc, out), "https? matches https");
        check(!eng.fullMatch(p, "httpss", false, loc, out), "https? rejects httpss");
    }
    {
        auto p = eng.compile("colou?r", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "color", false, loc, out), "colou?r matches color");
        check(eng.fullMatch(p, "colour", false, loc, out), "colou?r matches colour");
    }
    {
        auto p = eng.compile("(AB)3", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "ABABAB", false, loc, out), "(AB)3 matches ABABAB");
        check(!eng.fullMatch(p, "ABAB", false, loc, out), "(AB)3 rejects ABAB");
    }
    {
        auto p = eng.compile("([num]2-[let]2)+", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "12-ab34-cd", false, loc, out), "([num]2-[let]2)+ matches 12-ab34-cd");
    }

    // ranges
    {
        auto p = eng.compile("[num]2~4", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "12", false, loc, out), "2~4 matches 2 digits");
        check(eng.fullMatch(p, "1234", false, loc, out), "2~4 matches 4 digits");
        check(!eng.fullMatch(p, "1", false, loc, out), "2~4 rejects 1 digit");
        check(!eng.fullMatch(p, "12345", false, loc, out), "2~4 rejects 5 digits");
    }
    {
        auto p = eng.compile("[num]~3", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "", false, loc, out), "~3 matches 0 digits");
        check(eng.fullMatch(p, "123", false, loc, out), "~3 matches 3 digits");
        check(!eng.fullMatch(p, "1234", false, loc, out), "~3 rejects 4 digits");
    }
    {
        auto p = eng.compile("[num]3~", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "12345", false, loc, out), "3~ matches 5 digits");
        check(!eng.fullMatch(p, "12", false, loc, out), "3~ rejects 2 digits");
    }

    // one-of
    {
        auto p = eng.compile("[str]+\\.[one:jpg|png|gif]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "photo.jpg", false, loc, out), "one-of matches photo.jpg");
        check(eng.fullMatch(p, "photo.png", false, loc, out), "one-of matches photo.png");
        check(!eng.fullMatch(p, "photo.bmp", false, loc, out), "one-of rejects photo.bmp");
    }

    // custom sets / negation
    {
        auto p = eng.compile("[a-z]+", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "hello", false, loc, out), "a-z matches hello");
        check(!eng.fullMatch(p, "Hello", false, loc, out), "a-z rejects Hello (case sensitive)");
    }
    {
        auto p = eng.compile("[!num]+", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "abc", false, loc, out), "!num matches abc");
        check(!eng.fullMatch(p, "ab1", false, loc, out), "!num rejects ab1");
    }

    // case-insensitive
    {
        auto p = eng.compile("hello", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "HELLO", true, loc, out), "IS case-insensitive matches HELLO");
        check(!eng.fullMatch(p, "HELLO", false, loc, out), "is case-sensitive rejects HELLO");
    }

    // literal dot (not wildcard)
    {
        auto p = eng.compile("photo.jpg", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "photo.jpg", false, loc, out), "literal dot matches photo.jpg");
        check(!eng.fullMatch(p, "photoXjpg", false, loc, out), "literal dot rejects photoXjpg (dot is NOT wildcard)");
    }

    // groups + named captures via search
    {
        auto p = eng.compile("SN-([num]4)-([num]+)", loc);
        MatchOutcome out;
        bool found = eng.search(p, "Serial: SN-1234-5678 end", 0, Flags{}, loc, out);
        check(found, "group search finds SN pattern");
        if (found) {
            check(out.positional.size() == 2, "2 groups captured");
            check(out.positional[0] == "1234", "group1 = 1234, got " + (out.positional.size()>0?out.positional[0]:"?"));
            check(out.positional[1] == "5678", "group2 = 5678, got " + (out.positional.size()>1?out.positional[1]:"?"));
        }
    }
    {
        auto p = eng.compile("<year:[num]4>-<month:[num]2>-<day:[num]2>", loc);
        MatchOutcome out;
        bool found = eng.search(p, "Date: 2026-03-31 something", 0, Flags{}, loc, out);
        check(found, "named group search finds date");
        if (found) {
            check(out.named["year"] == "2026", "year=2026 got " + out.named["year"]);
            check(out.named["month"] == "03", "month=03 got " + out.named["month"]);
            check(out.named["day"] == "31", "day=31 got " + out.named["day"]);
        }
    }

    // log line example from docs/reference/patterns.md section 36
    {
        auto p = eng.compile("<date:[num]4-[num]2-[num]2> \\[[one:INFO|WARN|ERROR]\\] <ip:[num]1~3\\.[num]1~3\\.[num]1~3\\.[num]1~3> - <msg:[any]+>", loc);
        MatchOutcome out;
        std::string line = "2026-03-31 [ERROR] 192.168.0.1 - DB Connection Lost";
        bool found = eng.search(p, line, 0, Flags{}, loc, out);
        check(found, "log line pattern matches");
        if (found) {
            check(out.named["date"] == "2026-03-31", "date captured: " + out.named["date"]);
            check(out.named["ip"] == "192.168.0.1", "ip captured: " + out.named["ip"]);
            check(out.named["msg"] == "DB Connection Lost", "msg captured: " + out.named["msg"]);
        }
    }

    // find with g flag
    {
        auto p = eng.compile("[num]3", loc);
        auto all = eng.searchAll(p, "T-123 U-456 V-789", Flags::parse("g"), loc);
        check(all.size() == 3, "find g finds 3 matches, got " + std::to_string(all.size()));
    }

    // replace
    {
        auto p = eng.compile("[num]4-[num]4", loc);
        std::string s = eng.replace(p, "phone 010-1234-5678 call", "****-****", Flags{}, loc);
        check(s == "phone 010-****-**** call", "replace works, got: " + s);
    }
    {
        auto p = eng.compile("[num]", loc);
        std::string s = eng.replace(p, "a1b2c3", "X", Flags::parse("g"), loc);
        check(s == "aXbXcX", "replace g works, got: " + s);
    }

    // split
    {
        auto p = eng.compile(",[sp]*", loc);
        auto parts = eng.split(p, "apple, banana,cherry", Flags{}, loc);
        check(parts.size() == 3, "split into 3 parts, got " + std::to_string(parts.size()));
        if (parts.size() == 3) {
            check(parts[0] == "apple", "part0 = apple, got " + parts[0]);
            check(parts[1] == "banana", "part1 = banana, got " + parts[1]);
            check(parts[2] == "cherry", "part2 = cherry, got " + parts[2]);
        }
    }

    // count
    {
        auto p = eng.compile("[num]+", loc);
        size_t c = eng.count(p, "a1 b22 c333", Flags{}, loc);
        check(c == 3, "count = 3, got " + std::to_string(c));
    }

    // email / phone / url presets
    {
        auto p = eng.compile("[str]+@[str]2~10\\.[let]2~5", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "user@example.com", false, loc, out), "custom email-ish pattern matches");
    }
    {
        auto p = eng.compile("[email]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "test.user@example.co.kr", false, loc, out), "[email] preset matches");
        check(!eng.fullMatch(p, "not-an-email", false, loc, out), "[email] preset rejects garbage");
    }
    {
        auto p = eng.compile("[phone]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "010-1234-5678", false, loc, out), "[phone] preset matches mobile");
        check(eng.fullMatch(p, "02-123-4567", false, loc, out), "[phone] preset matches Seoul short");
    }
    {
        // Each preset says which bytes it can begin with, so a search skips the others: it must find what trying every
        // place finds, with characters of several bytes and digits just before.
        const std::string text = "\xC3\xA9 7+1 212-555-0100 \xEA\xB0\x80(02) 123-4567 x-3.5y a.b@c.de HTTP://q -8";
        const std::vector<std::pair<const char *, const char *>> wants = {
            {"[phone]", "+1 212-555-0100"}, {"[int]", "7"}, {"[float]", "-3.5"}, {"[email]", "a.b@c.de"}, {"[url]", "HTTP://q"}};
        for (const auto &want : wants)
        {
            auto p = eng.compile(want.first, loc);
            MatchOutcome out;
            const bool ok = eng.search(p, text, 0, Flags::parse("i"), loc, out);
            check(ok && text.substr(out.start, out.end - out.start) == want.second, std::string(want.first) + " is found by a search");
            check(!p->canBeEmpty, std::string(want.first) + " never matches nothing");
        }
    }
    {
        auto p = eng.compile("[url]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "https://cufflang.dev", false, loc, out), "[url] preset matches https url");
    }
    {
        auto p = eng.compile("[int]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "-42", false, loc, out), "[int] preset matches -42");
        check(eng.fullMatch(p, "42", false, loc, out), "[int] preset matches 42");
        check(!eng.fullMatch(p, "+", false, loc, out), "[int] needs a digit after a bare '+'");
        check(!eng.fullMatch(p, "-", false, loc, out), "[int] needs a digit after a bare '-'");
    }
    {
        auto p = eng.compile("[int][one:5]", loc);
        MatchOutcome out;
        check(!eng.fullMatch(p, "+5", false, loc, out), "[int] cannot give up its digits and match only the sign");
        check(eng.fullMatch(p, "+15", false, loc, out), "[int] followed by a literal still backtracks over digits");
    }
    {
        // A digit run is a repeat count only after a token or group; after a literal or an anchor it is text.
        auto matches = [&](const char *pattern, const char *text)
        {
            auto p = eng.compile(pattern, loc);
            MatchOutcome out;
            return eng.fullMatch(p, text, false, loc, out);
        };
        check(matches("v2", "v2"), "digits after a literal are literal: v2");
        check(!matches("v2", "vv"), "digits after a literal are not a repeat count");
        check(matches("abc123", "abc123"), "a literal with trailing digits matches itself");
        check(matches("2026-12-25", "2026-12-25"), "a literal date matches itself");
        check(matches("010-[num]4-[num]4", "010-1234-5678"), "leading literal digits stay literal");
        check(!matches("010-[num]4-[num]4", "0000000000-1234-5678"), "leading digits are not a count of '0'");
        check(matches("\\.5", ".5"), "digits after an escaped literal are literal");
        check(matches("[start]2026[sp][any]+", "2026 report"), "digits after an anchor are literal");
        check(matches("[num]4", "2026"), "digits after a token still repeat it");
        check(matches("[num]2~3", "202"), "a range after a token still works");
        check(matches("(AB)3", "ABABAB"), "digits after a group still repeat it");
        check(matches("<y:[num]>4", "2026"), "digits after a named group still repeat it");
        check(matches("[one:ab|cd]2", "abcd"), "digits after [one:...] still repeat it");
    }
    {
        auto p = eng.compile("[float]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "3.14", false, loc, out), "[float] preset matches 3.14");
        check(eng.fullMatch(p, "-0.05", false, loc, out), "[float] preset matches -0.05");
        check(!eng.fullMatch(p, "42", false, loc, out), "[float] preset rejects plain int");
    }

    // syntax errors
    {
        bool threw = false;
        try { eng.compile("[num", loc); } catch (cuff::RegexSyntaxError&) { threw = true; }
        check(threw, "unclosed bracket throws RegexSyntaxError");
    }
    {
        bool threw = false;
        try { eng.compile("[num]++", loc); } catch (cuff::RegexSyntaxError&) { threw = true; }
        check(threw, "stacked quantifier throws RegexSyntaxError");
    }
    {
        bool threw = false;
        try { eng.compile("[num]5~2", loc); } catch (cuff::RegexSyntaxError&) { threw = true; }
        check(threw, "reversed range throws RegexSyntaxError");
    }
    {
        bool threw = false;
        try { eng.compile("[one :a|b]", loc); } catch (cuff::RegexSyntaxError&) { threw = true; }
        check(threw, "space before colon throws RegexSyntaxError");
    }

    // ReDoS guard (should throw RegexRuntimeError, not hang)
    {
        bool threw = false;
        try {
            auto p = eng.compile("([any]+)+end", loc);
            MatchOutcome out;
            eng.fullMatch(p, std::string(40, 'a'), false, loc, out);
        } catch (cuff::RegexRuntimeError&) { threw = true; }
        check(threw, "catastrophic backtracking pattern is caught by step/time limit");
    }


    // The two budgets are told apart: the step budget (E3-101) and the time budget (E3-102).
    {
        auto p = eng.compile("([any]+)+end", loc);
        const std::string text(40, 'a');

        cuff::ErrorCode steps = cuff::ErrorCode::InternalError;
        try {
            RegexMatcher m(*p, false, false, loc, RegexLimits());
            MatchOutcome out;
            m.fullMatch(text, out);
        } catch (cuff::RegexRuntimeError &e) { steps = e.code; }
        check(steps == cuff::ErrorCode::RegexStepLimitExceeded, "an exhausted step budget is E3-101");

        cuff::ErrorCode time = cuff::ErrorCode::InternalError;
        try {
            RegexLimits limits;
            limits.stepLimit = static_cast<size_t>(-1);                                   // only the clock may stop it
            limits.operationDeadline = std::chrono::steady_clock::now() - std::chrono::seconds(1); // already past
            RegexMatcher m(*p, false, false, loc, limits);
            MatchOutcome out;
            m.fullMatch(text, out);
        } catch (cuff::RegexRuntimeError &e) { time = e.code; }
        check(time == cuff::ErrorCode::RegexTimeout, "a passed deadline is E3-102");

        RegexLimits none;
        none.stepLimit = static_cast<size_t>(-1);
        auto number = eng.compile("[num]+", loc);
        RegexMatcher again(*number, false, false, loc, none);
        MatchOutcome out;
        check(again.fullMatch("12", out) && again.fullMatch("345", out), "without a step limit a matcher can be used again");
    }

    // ---- Unicode / codepoint-based matching ----
    {
        auto p = eng.compile("[any]5", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "\xEC\x95\x88\xEB\x85\x95\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94", false, loc, out),
              "[any]5 matches 5 Korean codepoints (15 bytes)");
    }
    {
        auto p = eng.compile("[any]15", loc);
        MatchOutcome out;
        check(!eng.fullMatch(p, "\xEC\x95\x88\xEB\x85\x95\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94", false, loc, out),
              "[any]15 rejects 5 Korean codepoints (not byte-based)");
    }
    {
        auto p = eng.compile("\xEC\x95\x88\xEB\x85\x95", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "\xEC\x95\x88\xEB\x85\x95", false, loc, out), "literal multi-byte pattern matches");
        check(!eng.fullMatch(p, "\xEC\x95\x88", false, loc, out), "literal multi-byte pattern rejects prefix");
    }
    {
        auto p = eng.compile("[!num]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "\xEC\x95\x88", false, loc, out), "negated set matches a non-ASCII codepoint");
    }
    {
        auto p = eng.compile("[let]+", loc);
        MatchOutcome out;
        check(!eng.fullMatch(p, "\xEC\x95\x88\xEB\x85\x95", false, loc, out), "[let] stays ASCII-only per spec");
    }
    {
        auto p = eng.compile("[one:\xEC\x82\xAC\xEA\xB3\xBC|\xEB\xB0\xB0]", loc);
        MatchOutcome out;
        check(eng.fullMatch(p, "\xEC\x82\xAC\xEA\xB3\xBC", false, loc, out), "[one:...] multi-byte alternative");
    }
    {
        auto p = eng.compile("[any]", loc);
        auto all = eng.searchAll(p, "\xEA\xB0\x80\xEB\x82\x98\xEB\x8B\xA4", Flags::parse("g"), loc);
        check(all.size() == 3, "searchAll over Korean yields 3 codepoints, got " + std::to_string(all.size()));
    }
    {
        auto p = eng.compile("[edge]\xEC\x95\x88\xEB\x85\x95[edge]", loc);
        MatchOutcome out;
        check(eng.search(p, "\xEC\x95\x88\xEB\x85\x95 \xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94", 0, Flags{}, loc, out),
              "[edge] treats non-ASCII letters as word characters");
    }

    // ---- flags reach every operation, and a negated set ignores case in both directions ----
    {
        auto p = eng.compile("x", loc);
        auto parts = eng.split(p, "aXbxc", Flags::parse("i"), loc);
        check(parts.size() == 3, "split honours the i flag, got " + std::to_string(parts.size()) + " parts");
        auto q = eng.compile("[end]", loc);
        check(eng.count(q, "a\nb", Flags::parse("m"), loc) == 2, "count honours the m flag");
    }
    {
        auto p = eng.compile("[!ab]", loc);
        MatchOutcome out;
        check(!eng.fullMatch(p, "a", true, loc, out), "[!ab] with i refuses a");
        check(!eng.fullMatch(p, "A", true, loc, out), "[!ab] with i refuses A");
        check(eng.fullMatch(p, "C", true, loc, out), "[!ab] with i takes C");
        auto q = eng.compile("[!up]", loc);
        check(!eng.fullMatch(q, "a", true, loc, out), "[!up] with i refuses a, whose other case is upper");
    }

    // ---- with i, every letter is found by each of its cases, as a character, in a set and in a choice ----
    {
        const auto utf8 = [](char32_t c)
        {
            std::string s;
            if (c < 0x800)
                s += static_cast<char>(0xC0 | (c >> 6));
            else if (c < 0x10000)
                (s += static_cast<char>(0xE0 | (c >> 12))) += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            else
                ((s += static_cast<char>(0xF0 | (c >> 18))) += static_cast<char>(0x80 | ((c >> 12) & 0x3F))) +=
                    static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            return s += static_cast<char>(0x80 | (c & 0x3F));
        };
        // The letters that have another case, by the form they share.
        cuff::letters::Fold fold;
        std::map<char32_t, std::vector<char32_t>> cases;
        size_t capitals = 0, smalls = 0;
        uint64_t hash = 0xCBF29CE484222325;
        cuff::letters::CaseTable upper(cuff::letters::kUpper), lower(cuff::letters::kLower);
        for (char32_t c = 0x80; c < 0x110000; ++c)
        {
            smalls += upper(c) != c;
            capitals += lower(c) != c;
            // Every mapping but those that JavaScript, which the hash was made with, gives more than one character.
            if ((upper(c) != c || lower(c) != c) && c != 0x130 && (c < 0x1F80 || c >= 0x2000))
                for (const char32_t v : {c, upper(c), lower(c)})
                    hash = (hash ^ v) * 0x100000001B3;
            bool shared = false;
            cuff::letters::eachOtherCase(c, [&](char32_t) { shared = true; });
            if (upper(c) != c || lower(c) != c || shared)
                cases[fold(c)].push_back(c);
        }
        check(smalls == 1505 - 26 && capitals == 1488 - 26, "the letters of Unicode 17 that have another case");
        check(hash == 0x98E10AC1FA54D9DC, "the mappings are those of Unicode 17");
        check(upper(0x1FB3) == 0x1FBC && lower(0x1FFC) == 0x1FF3 && upper(0xDF) == 0xDF && lower(0x130) == 'i',
              "and so are those left out of the hash");
        size_t wrong = 0, pairs = 0;
        const auto finds = [&](const std::string &pattern, const std::string &text)
        {
            MatchOutcome out;
            return eng.search(eng.compile(pattern, loc), text, 0, Flags::parse("i"), loc, out) && out.start == 1;
        };
        for (const auto &same : cases)
            for (char32_t a : same.second)
                for (char32_t b : same.second)
                {
                    const std::string p = utf8(a), text = "-" + utf8(b);
                    MatchOutcome out;
                    ++pairs;
                    wrong += !finds(p, text) || !finds("[" + p + "]", text) || !finds("[one:zz|" + p + "]", text);
                    wrong += eng.fullMatch(eng.compile("[!" + p + "]", loc), text.substr(1), true, loc, out);
                    wrong += eng.fullMatch(eng.compile(p, loc), text.substr(1), false, loc, out) != (a == b);
                }
        // Each letter finds its own cases and nothing else among all of them and the English letters.
        std::string all;
        for (const auto &same : cases)
            for (char32_t c : same.second)
                all += utf8(c);
        for (char c = 'A'; c <= 'z'; ++c)
            all += c;
        for (const auto &same : cases)
            for (char32_t c : same.second)
                wrong += eng.count(eng.compile(utf8(c), loc), all, Flags::parse("i"), loc) != same.second.size() ||
                         eng.count(eng.compile("[" + utf8(c) + "]", loc), all, Flags::parse("i"), loc) != same.second.size();
        check(fold(0x212A) == 0x212A && fold(0x17F) == 0x17F && fold(0x131) == 0x131 && fold(0x130) == 0x130,
              "letters whose other case is an English one stay apart from it");
        check(wrong == 0 && pairs > 5000, "every case of " + std::to_string(pairs) + " pairs of letters, wrong: " + std::to_string(wrong));
    }

    // ---- a pattern that is not whole UTF-8 never takes half a character ----
    {
        MatchOutcome out;
        check(!eng.search(eng.compile("[one:\xC3|zz]", loc), "\xC3\xA9", 0, Flags{}, loc, out) &&
                  !eng.search(eng.compile("[one:\xC3|zz]", loc), "\xC3\xA9", 0, Flags::parse("i"), loc, out),
              "a choice does not end inside a character");
    }

    // ---- after an empty match the next search begins one character on, never inside a character ----
    {
        const std::string text = "\xEA\xB0\x80\xEB\x82\x98"; // two Hangul syllables of three bytes each
        auto p = eng.compile("[num]*", loc);
        check(eng.count(p, text, Flags{}, loc) == 3, "empty matches over two characters: 3");
        check(eng.replace(p, text, "-", Flags::parse("g"), loc) == "-\xEA\xB0\x80-\xEB\x82\x98-",
              "replacing empty matches keeps each character whole");
        auto q = eng.compile("1*", loc);
        check(eng.replace(q, "\xEA\xB0\x80" "1" "\xEB\x82\x98", "-", Flags::parse("g"), loc) == "-\xEA\xB0\x80--\xEB\x82\x98-",
              "an empty match right after a match is replaced too, as in JavaScript");
    }

    // ---- what follows a repeat, and failures recorded, change no answer and keep many repeats in budget ----
    {
        auto p = eng.compile("[start]<a:[any]+> <b:[any]+> <c:[any]+> <d:[any]+> <e:[any]+> <f:[any]+>X[end]", loc);
        std::string line;
        for (int k = 0; k < 60; ++k)
            line += "word ";
        line += "end";
        MatchOutcome out;
        bool found = true;
        try { found = eng.search(p, line, 0, Flags{}, loc, out); } catch (cuff::RegexRuntimeError &) { found = true; }
        check(!found, "six [any]+ split by spaces on a line that does not fit: no match, within the budget");
        auto q = eng.compile("[start]<a:[any]+> <b:[any]+> <c:[any]+> <d:[any]+> <e:[any]+> <f:[any]+> end[end]", loc);
        check(eng.search(q, line, 0, Flags{}, loc, out) && out.named["f"] == "word" && out.named["a"].size() == 54 * 5 + 4,
              "the same on a line that fits takes the greedy split");
        auto r = eng.compile("<k:[let]+>=<v:[num]+>(;<k:[let]+>=<v:[num]+>)*", loc);
        check(eng.fullMatch(r, "a=1;bb=22;c=3", false, loc, out) && out.named["k"] == "c" && out.named["v"] == "3",
              "a name given twice keeps its last capture");

        // Runs are read, and what follows them is looked for, eight bytes at a time: every length on both sides of that, with
        // something in the run that ends it or that stands twice.
        auto one = eng.compile("<a:[any]*>:<b:[any]*>[end]", loc), two = eng.compile("<a:[any]*>[.:]<b:[!;]*>[end]", loc),
             few = eng.compile("<a:[any]2~9>:<b:[any]*>", loc);
        int wrong = 0;
        for (size_t left = 0; left < 36; ++left)
            for (size_t right = 0; right < 20; ++right)
                for (const std::string middle : {":", ".:", ":\n:", ":\xEA\xB0\x80:", "."})
                {
                    const std::string text = std::string(left, 'a') + middle + std::string(right, 'b'), tail(right, 'b');
                    const auto captured = [&](const auto &pattern, const std::string &a, const std::string &b)
                    { return eng.search(pattern, text, 0, Flags{}, loc, out) && out.named["a"] == a && out.named["b"] == b; };
                    const bool newline = middle == ":\n:", hangul = middle == ":\xEA\xB0\x80:";
                    const std::string before = newline ? "" : std::string(left, 'a') + middle.substr(0, middle.size() - 1);
                    wrong += middle == "." ? eng.search(one, text, 0, Flags{}, loc, out) : !captured(one, before, tail);
                    wrong += newline ? !captured(two, std::string(left, 'a'), "\n:" + tail) : !captured(two, before, tail); // a set takes line ends too
                    const size_t colon = left + (middle == ".:" ? 1 : 0), room = std::min<size_t>(9, colon);
                    if (!newline && !hangul && middle != ".")
                        wrong += colon < 2 ? eng.search(few, text, 0, Flags{}, loc, out) : !captured(few, text.substr(colon - room, room), tail);
                }
        check(eng.search(eng.compile("<a:[any]+><b:[num]3>", loc), std::string(20, 'a') + "123" + std::string(20, 'b'), 0, Flags{}, loc, out) && out.named["b"] == "123",
              "a run that is remembered is that of its own characters");
        check(wrong == 0, "runs of every length are split where they should be, wrong: " + std::to_string(wrong));
    }

    std::cout << "\n" << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
