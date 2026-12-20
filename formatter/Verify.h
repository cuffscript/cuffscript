#pragma once

#include "../engine/parser/Parser.h"
#include "../engine/debug/ASTPrinter.h"
#include "Layout.h"
#include <stdexcept>
#include <string>
#include <vector>

namespace cuff::fmt
{

    // The formatted text failed one of the checks: it is never written.
    class Unsafe : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    struct Parsed
    {
        std::vector<cuff::Token> tokens;
        std::string tree; // the syntax tree, without positions
    };

    // Throws cuff::CuffError when the text is not a program.
    inline Parsed parse(const std::string &text)
    {
        Parsed out;
        const auto program = cuff::parseProgram(cuff::makeSourceRef(text), nullptr, &out.tokens);
        out.tree = cuff::ASTPrinter::print(*program);
        return out;
    }

    // The same tokens in the same order, line ends included; only the changes of indentation may differ.
    inline bool sameTokens(const std::vector<cuff::Token> &a, const std::vector<cuff::Token> &b)
    {
        auto layout = [](const cuff::Token &t) { return t.is(TokenType::INDENT) || t.is(TokenType::DEDENT); };
        size_t i = 0, j = 0;
        for (;;)
        {
            while (i < a.size() && layout(a[i]))
                ++i;
            while (j < b.size() && layout(b[j]))
                ++j;
            if (i == a.size() || j == b.size())
                return i == a.size() && j == b.size();
            if (a[i].type != b[j].type || a[i].value != b[j].value || a[i].patternFlags != b[j].patternFlags)
                return false;
            ++i;
            ++j;
        }
    }

    inline std::string withoutSpace(const std::string &s)
    {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
                out += c;
        return out;
    }

    // Formats a program and proves the result means the same: it parses, it has the same tokens and the same syntax
    // tree, nothing but whitespace changed (comments included), and formatting it again changes nothing.
    inline std::string formatChecked(const std::string &text)
    {
        const Parsed before = parse(text);
        const std::string out = format(text);
        Parsed after;
        try
        {
            after = parse(out);
        }
        catch (const cuff::CuffError &e)
        {
            throw Unsafe(std::string("the result would not parse (") + e.what() + ")");
        }
        if (!sameTokens(before.tokens, after.tokens))
            throw Unsafe("the result would have different tokens");
        if (before.tree != after.tree)
            throw Unsafe("the result would have a different syntax tree");
        if (withoutSpace(text) != withoutSpace(out))
            throw Unsafe("the result would differ in more than whitespace");
        if (format(out) != out)
            throw Unsafe("formatting the result again would change it");
        return out;
    }

}
