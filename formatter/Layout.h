#pragma once

#include "../engine/lexer/Lexer.h"
#include "../engine/lexer/Tokenizer.h"
#include "../engine/common/Text.h"
#include <algorithm>
#include <string>
#include <vector>

namespace cuff::fmt
{
    using cuff::TokenType;

    constexpr int kIndent = 4;
    constexpr size_t kCommentGap = 2;

    // A token or a comment, as a byte range of the source text.
    struct Piece
    {
        bool comment = false;
        bool block = false; // a `note:` ... `endnote` comment
        size_t begin = 0;
        size_t end = 0;
        TokenType type = TokenType::EOF_TOKEN;
    };

    // What the tokenizer reads as one line: the pieces that start on it. A literal or a block comment that spans lines
    // belongs to the row it starts on.
    struct Row
    {
        std::vector<Piece> pieces;
        std::string lead; // the indentation as written
    };

    struct Scan
    {
        bool bom = false;
        std::string eol = "\n";
        std::vector<Row> rows;
    };

    inline bool commentAhead(const cuff::ScanState &s)
    {
        return s.peek(0) == 'n' && s.peek(1) == 'o' && s.peek(2) == 't' && s.peek(3) == 'e' && !cuff::isAlphaNum(s.peek(4));
    }

    // The engine's rule: `note:` followed by nothing but spaces on its line opens a block that runs to `endnote`.
    inline bool opensBlock(const std::string &text, size_t at)
    {
        size_t i = at + 5;
        while (i < text.size() && cuff::isSpace(static_cast<unsigned char>(text[i])))
            ++i;
        return i >= text.size() || text[i] == '\n';
    }

    // Splits the text into rows the way cuff::Tokenizer reads it, keeping the comments it skips. The tokens come from
    // the engine's own scanning functions, so where each one ends is the engine's decision.
    inline Scan scan(const std::string &text)
    {
        Scan out;
        cuff::ScanState s(text);
        out.bom = s.offset == 3;
        out.rows.emplace_back();
        bool atLineStart = true;
        bool eolKnown = false;

        auto breakRow = [&]()
        {
            const size_t at = static_cast<size_t>(s.offset);
            if (!eolKnown)
            {
                out.eol = at > 0 && text[at - 1] == '\r' ? "\r\n" : "\n";
                eolKnown = true;
            }
            s.advance();
            out.rows.emplace_back();
        };
        auto comment = [&]()
        {
            Piece p;
            p.comment = true;
            p.begin = static_cast<size_t>(s.offset);
            p.block = opensBlock(text, p.begin);
            cuff::scanComment(s);
            return p;
        };

        while (!s.atEnd())
        {
            if (atLineStart)
            {
                const size_t leadAt = static_cast<size_t>(s.offset);
                while (!s.atEnd() && (s.peek() == ' ' || s.peek() == '\t'))
                    s.advance();
                out.rows.back().lead.assign(text, leadAt, static_cast<size_t>(s.offset) - leadAt);
                if (s.peek() == '\r' && (s.peek(1) == '\n' || s.peek(1) == -1))
                    s.advance();
                if (s.atEnd())
                    break;
                if (s.peek() == '\n')
                {
                    breakRow();
                    continue;
                }
                if (commentAhead(s))
                {
                    // The engine ignores whatever follows a comment that starts a line, to the end of that line.
                    Piece p = comment();
                    while (!s.atEnd() && s.peek() != '\n')
                        s.advance();
                    p.end = static_cast<size_t>(s.offset);
                    out.rows.back().pieces.push_back(p);
                    if (!s.atEnd())
                        breakRow();
                    continue;
                }
                atLineStart = false;
                s.pendingSpaceBefore = false;
                continue;
            }

            s.skipInlineWhitespace();
            if (s.atEnd())
                break;
            const int c = s.peek();
            if (c == '\n')
            {
                breakRow();
                atLineStart = true;
                continue;
            }
            if (c == 'n' && commentAhead(s))
            {
                Piece p = comment();
                p.end = static_cast<size_t>(s.offset);
                out.rows.back().pieces.push_back(p);
                continue;
            }

            Piece p;
            p.begin = static_cast<size_t>(s.offset);
            cuff::Token tok;
            if (c == '"' || c == '\'' || (c == 'f' && s.peek(1) == '"'))
                tok = cuff::scanString(s);
            else if (c == 'p' && s.peek(1) == '"')
                tok = cuff::scanPattern(s);
            else if (cuff::isDigit(c))
                tok = cuff::scanNumber(s);
            else if (cuff::isAlpha(c))
                tok = cuff::scanIdentifier(s);
            else
                tok = cuff::scanOperator(s);
            s.pendingSpaceBefore = false;
            p.end = static_cast<size_t>(s.offset);
            p.type = tok.type == TokenType::WORD ? cuff::KeywordClassifier::classify(tok.value) : tok.type;
            out.rows.back().pieces.push_back(p);
        }
        return out;
    }

    // ---- the layout of the tokens -----------------------------------------------------------------------------------

    struct Tok
    {
        TokenType type = TokenType::EOF_TOKEN;
        bool first = false;  // the first token of its row
        bool member = false; // a word after '.', whatever it is elsewhere
        bool unary = false;  // a '-' that is a sign
        bool path = false;   // part of the path of `use NAME from path`
        bool tight = false;  // a ':' or '~' written without spaces around it
        bool place = false;  // before the '=' of an assignment
    };

    inline bool isOpen(TokenType t) { return t == TokenType::LPAREN || t == TokenType::LBRACKET || t == TokenType::LBRACE; }
    inline bool isClose(TokenType t) { return t == TokenType::RPAREN || t == TokenType::RBRACKET || t == TokenType::RBRACE; }
    inline bool isWord(TokenType t) { return t >= TokenType::CONSTANT && t <= TokenType::IDENTIFIER; }

    inline bool endsOperand(const Tok &t)
    {
        if (t.member)
            return true;
        switch (t.type)
        {
        case TokenType::IDENTIFIER:
        case TokenType::NUMBER:
        case TokenType::STRING:
        case TokenType::FSTRING:
        case TokenType::PATTERN:
        case TokenType::KW_TRUE:
        case TokenType::KW_FALSE:
        case TokenType::EMPTY:
        case TokenType::SELF:
        case TokenType::SUPER:
        case TokenType::RPAREN:
        case TokenType::RBRACKET:
        case TokenType::RBRACE:
            return true;
        default:
            return false;
        }
    }

    // A keyword that ends a statement wherever it stands (a member name is not one).
    inline bool is(const Tok &t, TokenType type) { return t.type == type && !t.member; }

    // Classifies every token: what a word after a dot is, which minus is a sign, where a `use` path runs, and which
    // brackets, colons and tildes are written tight.
    inline std::vector<Tok> classify(const Scan &sc)
    {
        std::vector<Tok> toks;
        for (size_t r = 0; r < sc.rows.size(); ++r)
        {
            bool first = true;
            for (const Piece &p : sc.rows[r].pieces)
            {
                if (p.comment)
                    continue;
                Tok t;
                t.type = p.type;
                t.first = first;
                first = false;
                toks.push_back(t);
            }
        }

        std::vector<size_t> match(toks.size(), 0);
        std::vector<size_t> open;
        bool inUse = false;
        bool inPath = false;
        for (size_t i = 0; i < toks.size(); ++i)
        {
            Tok &t = toks[i];
            const Tok *prev = i > 0 && !t.first ? &toks[i - 1] : nullptr;
            if (t.first)
                inUse = inPath = false;
            if (prev && prev->type == TokenType::DOT && !prev->path && isWord(t.type))
                t.member = true;
            if (inPath && is(t, TokenType::END))
                inUse = inPath = false;
            t.path = inPath;
            if (is(t, TokenType::USE))
                inUse = true;
            else if (inUse && is(t, TokenType::FROM))
                inPath = true;
            if (t.type == TokenType::MINUS)
                t.unary = !prev || !endsOperand(*prev);
            if (t.type == TokenType::COLON && inUse && prev && prev->type == TokenType::IDENTIFIER)
                t.tight = true;
            if (isOpen(t.type))
                open.push_back(i);
            else if (isClose(t.type) && !open.empty())
            {
                match[open.back()] = i;
                open.pop_back();
            }
        }

        // A slice `x[a~b]` is written tight when both ends are a single value.
        auto single = [&](size_t from, size_t to)
        {
            if (from < to && toks[from].type == TokenType::MINUS)
                ++from;
            return to == from + 1 && !isOpen(toks[from].type) && !isClose(toks[from].type);
        };
        open.clear();
        for (size_t i = 0; i < toks.size(); ++i)
        {
            if (isOpen(toks[i].type))
                open.push_back(i);
            else if (isClose(toks[i].type) && !open.empty())
                open.pop_back();
            else if (toks[i].type == TokenType::TILDE && !open.empty() && toks[open.back()].type == TokenType::LBRACKET)
            {
                const size_t lb = open.back();
                const bool index = !toks[lb].first && lb > 0 && endsOperand(toks[lb - 1]);
                const size_t rb = match[lb];
                if (index && rb > i)
                    toks[i].tight = single(lb + 1, i) && single(i + 1, rb);
            }
        }

        // The engine decides that a statement is an assignment by looking for '=' outside brackets; a change of
        // indentation inside the brackets before it ends that search. Mark the tokens of each assignment's target.
        int depth = 0;
        for (size_t i = 0; i < toks.size(); ++i)
        {
            const Tok &t = toks[i];
            const bool start = (t.first && depth == 0) ||
                               (i >= 2 && toks[i - 1].type == TokenType::COLON && is(toks[i - 2], TokenType::DO) && !t.first);
            if (start && (t.type == TokenType::IDENTIFIER || t.type == TokenType::SELF || t.type == TokenType::DOT) &&
                !(t.type == TokenType::IDENTIFIER && i + 2 < toks.size() && toks[i + 1].type == TokenType::IDENTIFIER &&
                  toks[i + 2].type == TokenType::ASSIGN))
            {
                int d = 0;
                for (size_t k = i; k < toks.size(); ++k)
                {
                    const Tok &u = toks[k];
                    if (k > i && u.first && d == 0)
                        break;
                    if (is(u, TokenType::END) || is(u, TokenType::ELSE) || is(u, TokenType::OR_ELSE))
                        break;
                    if (isOpen(u.type))
                        ++d;
                    else if (isClose(u.type))
                        --d;
                    else if (u.type == TokenType::ASSIGN && d == 0)
                    {
                        for (size_t m = i; m < k; ++m)
                            toks[m].place = true;
                        break;
                    }
                }
            }
            if (isOpen(t.type))
                ++depth;
            else if (isClose(t.type) && depth > 0)
                --depth;
        }
        return toks;
    }

    // The space between two tokens on one row: 0 or 1.
    inline int gap(const Tok &a, const Tok &b)
    {
        if (b.path)
            return !a.path || ((isWord(a.type) || a.type == TokenType::NUMBER) && (isWord(b.type) || b.type == TokenType::NUMBER));
        if (b.type == TokenType::COMMA || b.type == TokenType::COLON)
            return 0;
        if (a.type == TokenType::COMMA)
            return 1;
        if (a.type == TokenType::COLON)
            return a.tight ? 0 : 1;
        if (isOpen(a.type) || isClose(b.type) || a.type == TokenType::DOT || a.type == TokenType::BANG || a.unary)
            return 0;
        if (b.type == TokenType::DOT || b.type == TokenType::LPAREN || b.type == TokenType::LBRACKET)
            return endsOperand(a) ? 0 : 1;
        if (b.type == TokenType::TILDE)
            return b.tight ? 0 : 1;
        if (a.type == TokenType::TILDE)
            return a.tight ? 0 : 1;
        return 1;
    }

    // ---- writing ----------------------------------------------------------------------------------------------------

    inline size_t displayWidth(const std::string &s)
    {
        size_t w = 0;
        for (size_t i = 0; i < s.size();)
            w += static_cast<size_t>(cuff::width::cpWidth(cuff::utf8::decode(s, i)));
        return w;
    }

    inline int columns(const std::string &lead)
    {
        int n = 0;
        for (char c : lead)
            n += c == '\t' ? kIndent : 1;
        return n;
    }

    inline void trimRight(std::string &s)
    {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
            s.pop_back();
    }

    // A comment's text with no spaces at the ends of its lines. The lines after the first of a block that starts a row
    // move by `shift` columns along with it (never removing more than their own indentation).
    inline std::string commentText(const std::string &raw, const std::string &eol, int shift)
    {
        std::string out;
        size_t at = 0;
        bool firstLine = true;
        for (;;)
        {
            const size_t nl = raw.find('\n', at);
            std::string line = raw.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            trimRight(line);
            if (!firstLine)
            {
                out += eol;
                if (!line.empty() && shift > 0)
                    line.insert(0, static_cast<size_t>(shift), ' ');
                else if (shift < 0)
                {
                    size_t cut = 0;
                    int budget = -shift;
                    while (cut < line.size() && budget > 0)
                    {
                        const int w = line[cut] == '\t' ? kIndent : line[cut] == ' ' ? 1 : budget + 1;
                        if (w > budget)
                            break;
                        budget -= w;
                        ++cut;
                    }
                    line.erase(0, cut);
                }
            }
            out += line;
            firstLine = false;
            if (nl == std::string::npos)
                return out;
            at = nl + 1;
        }
    }

    struct Block
    {
        bool multi = false; // its body is on the lines that follow its header
        int header = 0;     // the indentation of the header's line, and of its `end`
        int body = 0;       // the indentation of the lines of its body
    };

    // Formats a text that the engine has parsed. Only spaces, tabs and line breaks between the pieces change: every
    // piece keeps its row, and every token keeps its bytes.
    inline std::string format(const std::string &text)
    {
        const Scan sc = scan(text);
        const std::vector<Tok> toks = classify(sc);

        struct Line
        {
            std::string code;
            std::string note; // a trailing one-line comment
            bool multiLine = false;
            bool blank = true;
        };
        std::vector<Line> lines(sc.rows.size());

        std::vector<Block> blocks;
        std::vector<int> brackets; // for each open bracket, the indentation of the row it was opened on
        bool pendingElse = false;
        int statementIndent = 0;
        int previousIndent = 0;
        size_t ti = 0;

        auto bodyIndent = [&]()
        {
            for (auto it = blocks.rbegin(); it != blocks.rend(); ++it)
                if (it->multi)
                    return it->body;
            return 0;
        };

        for (size_t r = 0; r < sc.rows.size(); ++r)
        {
            const Row &row = sc.rows[r];
            Line &line = lines[r];
            if (row.pieces.empty())
                continue;
            line.blank = false;

            const Piece &head = row.pieces.front();
            int indent;
            if (head.comment)
                indent = brackets.empty() ? bodyIndent() : brackets.back() + kIndent;
            else
            {
                const Tok &t = toks[ti];
                if (!brackets.empty())
                {
                    indent = brackets.back() + (isClose(t.type) ? 0 : kIndent);
                    if (t.place)
                        indent = std::max(indent, previousIndent);
                }
                else
                {
                    const bool closes = (is(t, TokenType::END) || is(t, TokenType::ELSE)) && !blocks.empty() && blocks.back().multi;
                    indent = closes ? blocks.back().header : bodyIndent();
                    statementIndent = indent;
                }
                previousIndent = indent;
            }

            std::string &out = line.code;
            out.assign(static_cast<size_t>(indent), ' ');
            const Tok *prev = nullptr;
            bool afterComment = false;
            for (size_t k = 0; k < row.pieces.size(); ++k)
            {
                const Piece &p = row.pieces[k];
                const std::string raw = text.substr(p.begin, p.end - p.begin);
                if (p.comment)
                {
                    const int shift = k == 0 && p.block ? indent - columns(row.lead) : 0;
                    std::string note = commentText(raw, sc.eol, shift);
                    if (note.find('\n') != std::string::npos)
                        line.multiLine = true;
                    if (k > 0 && k + 1 == row.pieces.size() && !p.block)
                        line.note = note;
                    else
                        out += (k > 0 ? std::string(kCommentGap, ' ') : std::string()) + note;
                    afterComment = true;
                    continue;
                }

                const Tok &t = toks[ti];
                if (k > 0)
                    out += afterComment || !prev ? " " : gap(*prev, t) ? " " : "";
                out += raw;
                if (raw.find('\n') != std::string::npos)
                    line.multiLine = true;
                afterComment = false;
                prev = &t;

                if (isOpen(t.type))
                    brackets.push_back(indent);
                else if (isClose(t.type) && !brackets.empty())
                    brackets.pop_back();
                else if (is(t, TokenType::DO))
                {
                    const bool multi = !(ti + 2 < toks.size() && !toks[ti + 2].first);
                    const int body = std::max(statementIndent, indent) + kIndent;
                    if (pendingElse && !blocks.empty())
                    {
                        blocks.back().multi = multi;
                        blocks.back().body = std::max(blocks.back().header, indent) + kIndent;
                        pendingElse = false;
                    }
                    else
                        blocks.push_back({multi, statementIndent, body});
                }
                else if (is(t, TokenType::ELSE))
                    pendingElse = true;
                else if (is(t, TokenType::END) && !blocks.empty())
                    blocks.pop_back();
                ++ti;
            }
        }

        // Trailing comments on consecutive rows line up, two spaces after the longest code among them.
        for (size_t r = 0; r < lines.size();)
        {
            if (lines[r].note.empty() || lines[r].multiLine)
            {
                ++r;
                continue;
            }
            size_t end = r;
            size_t widest = 0;
            while (end < lines.size() && !lines[end].note.empty() && !lines[end].multiLine)
                widest = std::max(widest, displayWidth(lines[end++].code));
            for (; r < end; ++r)
            {
                Line &l = lines[r];
                l.code.append(widest - displayWidth(l.code) + kCommentGap, ' ');
                l.code += l.note;
            }
        }
        for (Line &l : lines)
            if (!l.note.empty() && l.multiLine)
                l.code += std::string(kCommentGap, ' ') + l.note;

        size_t last = lines.size();
        while (last > 0 && lines[last - 1].blank)
            --last;
        std::string result = sc.bom ? "\xEF\xBB\xBF" : "";
        for (size_t r = 0; r < last; ++r)
        {
            result += lines[r].code;
            result += sc.eol;
        }
        return result;
    }

}
