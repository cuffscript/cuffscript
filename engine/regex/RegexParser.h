#pragma once

#include "../common/Text.h"
#include "../common/CuffError.h"
#include "../common/Limits.h"
#include "../common/SourceText.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <functional>

namespace cuff::regex
{

    // ---- the pattern tree -----------------------------------------------------------------------------------------

    inline unsigned char toggleAsciiCase(unsigned char c)
    {
        if (c >= 'a' && c <= 'z')
            return static_cast<unsigned char>(c - 'a' + 'A');
        if (c >= 'A' && c <= 'Z')
            return static_cast<unsigned char>(c - 'A' + 'a');
        return c;
    }

    inline bool isWordChar(unsigned char c)
    {
        return ascii::isLetterOrDigit(c) || c == '_';
    }

    enum class RNodeKind
    {
        CharTest,
        Preset,
        WordBoundary,
        StartAnchor,
        EndAnchor,
        Group,
        NamedGroup,
        OneOf,
        Sequence,
        Quantified,
    };

    enum class PresetKind
    {
        Int,
        Float,
        Email,
        Phone,
        Url
    };

    struct RNode;
    using RNodePtr = std::shared_ptr<RNode>;

    struct RNode
    {
        RNodeKind kind;

        std::function<bool(unsigned char)> charTest;
        // charTest for every byte, worked out once when the pattern is compiled (prepareForMatching): bit b of
        // bytes[0] is charTest(b), and of bytes[1] the same with case ignored. Matching reads these instead of
        // calling charTest. For a letter beyond ASCII, bytes[1] has the bytes that its cases begin with.
        struct ByteSet
        {
            uint64_t words[4] = {0, 0, 0, 0};
            bool has(unsigned char c) const { return (words[c >> 6] >> (c & 63)) & 1; }
            void add(unsigned char c) { words[c >> 6] |= uint64_t(1) << (c & 63); }
            void addAll(const ByteSet &o)
            {
                for (int w = 0; w < 4; ++w)
                    words[w] |= o.words[w];
            }
            // The byte that the set consists of, or -1 when it has none or more than one.
            int only() const
            {
                int found = -1;
                for (int c = 0; c < 256; ++c)
                    if (has(static_cast<unsigned char>(c)))
                    {
                        if (found >= 0)
                            return -1;
                        found = c;
                    }
                return found;
            }
        };
        ByteSet bytes[2];
        bool hasBytes = false;
        bool negated = false;
        // The characters beyond ASCII that a set names, as ranges of code points; charTest has its ASCII ones. The second
        // list has besides them the folded form (letters::Fold) of each: with case ignored, that of the text is looked up.
        std::vector<std::pair<char32_t, char32_t>> wide[2];
        bool isAnyCodepoint = false;
        std::string multiByteLiteral;
        char32_t folded = 0; // the folded form of multiByteLiteral when it is a letter with another case
        bool isLiteral = false;  // a plain or escaped character: a digit run after it is text, not a repeat count

        PresetKind presetKind = PresetKind::Int;

        // A Group's number, from 1. A NamedGroup's slot among the names, from 0: one slot for each name, so that a name
        // given twice is one capture, as it is in the match result.
        int groupIndex = -1;
        std::string groupName;  // only for NamedGroup
        // For a Quantified node over one character test: the bytes that what follows it must begin with (exactly, and
        // with case ignored), when what follows must take at least one byte. A run is not ended where the next
        // byte is not among them, since the rest of the match would fail there at once.
        ByteSet follow[2];
        int onlyFollow[2] = {-1, -1}; // that byte, when there is but one
        bool hasFollow = false;
        // For a Sequence that the rest of the match always follows in the same way (it is inside no repeat): the first
        // of its slots in the matcher's record of failures, one slot for each child. -1 when it is inside a repeat.
        int memoBase = -1;
        RNodePtr child;

        std::vector<std::string> alternatives;

        std::vector<RNodePtr> children;

        int minCount = 1;
        int maxCount = 1;
        bool lazy = false;

        explicit RNode(RNodeKind k) : kind(k) {}
    };

    inline RNodePtr makeNode(RNodeKind k)
    {
        return std::make_shared<RNode>(k);
    }

    inline bool classNum(unsigned char c) { return c >= '0' && c <= '9'; }
    inline bool classLow(unsigned char c) { return c >= 'a' && c <= 'z'; }
    inline bool classUp(unsigned char c) { return c >= 'A' && c <= 'Z'; }
    inline bool classLet(unsigned char c) { return classLow(c) || classUp(c); }
    inline bool classStr(unsigned char c) { return classLet(c) || classNum(c); }
    inline bool classWord(unsigned char c) { return classStr(c) || c == '_'; }
    inline bool classSp(unsigned char c) { return c == ' ' || c == '\t'; }
    inline bool classNl(unsigned char c) { return c == '\n' || c == '\r'; }
    inline bool classHex(unsigned char c) { return classNum(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

    // ---- the parser -----------------------------------------------------------------------------------------------

    class RegexParser
    {
    public:
        RegexParser(const std::string &pattern, cuff::SourceLocation loc)
            : text_(pattern), loc_(loc), pos_(0), nextGroupIndex_(1) {}

        RNodePtr parse(int &outGroupCount)
        {
            RNodePtr root = parseSequence("");
            if (pos_ != text_.size())
            {
                fail(cuff::ErrorCode::RegexUnexpectedCharacter,
                     std::string("pattern has an unexpected trailing character '") + text_[pos_] + "'");
            }
            outGroupCount = nextGroupIndex_ - 1;
            return root;
        }

    private:
        const std::string &text_;
        cuff::SourceLocation loc_;
        size_t pos_;
        int nextGroupIndex_;
        int nesting_ = 0;

        struct NestingScope
        {
            RegexParser &p;
            NestingScope(RegexParser &parser, size_t open) : p(parser)
            {
                if (++p.nesting_ > limits::kMaxRegexNesting)
                    p.fail(cuff::ErrorCode::RegexPatternTooComplex,
                           "groups are nested too deeply (maximum is " + std::to_string(limits::kMaxRegexNesting) + ")", "", open);
            }
            ~NestingScope() { --p.nesting_; }
        };

        // `at` is where in the pattern the problem is; by default, where the parser has got to.
        [[noreturn]] void fail(cuff::ErrorCode code, const std::string &msg, const std::string &hint = "",
                               size_t at = std::string::npos)
        {
            const std::string shown = cuff::utf8::clip(text_, 120);
            cuff::RegexSyntaxError e(code, "in pattern \"" + shown + "\": " + msg, loc_, hint);
            e.patternAt = std::min(at == std::string::npos ? pos_ : at, text_.size());
            throw e;
        }

        bool atEnd() const { return pos_ >= text_.size(); }
        char peek(int ahead = 0) const
        {
            size_t i = pos_ + static_cast<size_t>(ahead);
            return i < text_.size() ? text_[i] : '\0';
        }
        char advance() { return text_[pos_++]; }

        static bool isDigitChar(char c) { return c >= '0' && c <= '9'; }

        int parseNumber()
        {
            const size_t start = pos_;
            long long value = 0;
            while (!atEnd() && isDigitChar(peek()))
            {
                value = value * 10 + (advance() - '0');
                if (value > limits::kMaxRegexQuantifier)
                    fail(cuff::ErrorCode::RegexInvalidQuantifierRange,
                         "quantifier count is too large (maximum is " + std::to_string(limits::kMaxRegexQuantifier) + ")", "",
                         start);
            }
            return static_cast<int>(value);
        }

        RNodePtr parseSequence(const std::string &stopChars)
        {
            RNodePtr seq = makeNode(RNodeKind::Sequence);
            while (!atEnd() && stopChars.find(peek()) == std::string::npos)
            {
                seq->children.push_back(parseAtom());
            }
            return seq;
        }

        RNodePtr parseAtom()
        {
            RNodePtr primary = parsePrimaryAtom();
            return applyQuantifier(primary);
        }

        RNodePtr parsePrimaryAtom()
        {
            char c = peek();

            const size_t open = pos_;
            if (c == '(')
            {
                advance();
                NestingScope nest(*this, open);
                int idx = nextGroupIndex_++;
                RNodePtr inner = parseSequence(")");
                if (atEnd())
                    fail(cuff::ErrorCode::RegexUnclosedGroup, "unclosed '(' — missing ')'", "", open);
                advance();
                RNodePtr g = makeNode(RNodeKind::Group);
                g->groupIndex = idx;
                g->child = inner;
                return g;
            }

            if (c == '<')
            {
                advance();
                std::string name;
                while (!atEnd() && peek() != ':' && peek() != '>')
                    name += advance();
                if (name.empty())
                    fail(cuff::ErrorCode::RegexEmptyToken, "named capture is missing a name, e.g. <name:...>", "", open);
                if (atEnd() || peek() != ':')
                    fail(cuff::ErrorCode::RegexUnclosedGroup, "named capture <" + name + "...> is missing ':'", "", open);
                if (!name.empty() && (name.back() == ' ' || name.back() == '\t'))
                    fail(cuff::ErrorCode::RegexInvalidColonSpacing,
                         "no space is allowed before ':' in a named capture",
                         "write <" + trimTrailingSpace(name) + ":...> instead", pos_ - 1);
                advance();
                NestingScope nest(*this, open);
                RNodePtr inner = parseSequence(">");
                if (atEnd())
                    fail(cuff::ErrorCode::RegexUnclosedGroup, "unclosed named capture '<" + name + ":...>' — missing '>'", "", open);
                advance();
                RNodePtr g = makeNode(RNodeKind::NamedGroup);
                g->groupName = name;
                g->child = inner;
                return g;
            }

            if (c == '[')
            {
                return parseBracket();
            }

            if (c == '\\')
            {
                advance();
                if (atEnd())
                    fail(cuff::ErrorCode::RegexInvalidEscape, "dangling '\\' at end of pattern", "", open);
                const size_t escAt = pos_;
                char esc = advance();
                static const std::string escapable = "[](){}<>+*?~|.\\:!";
                if (escapable.find(esc) == std::string::npos)
                    fail(cuff::ErrorCode::RegexInvalidEscape,
                         "'\\" + cuff::utf8::charAt(text_, escAt) + "' is not a recognized escape sequence",
                         "CuffScript patterns only support escaping literal symbols such as \\. \\+ \\( \\[ — there is no \\d/\\w/\\s style escape",
                         open);
                return literalNode(static_cast<unsigned char>(esc));
            }

            if (c == ')' || c == '>' || c == ']')
            {
                fail(cuff::ErrorCode::RegexUnexpectedCharacter,
                     std::string("unexpected '") + c + "' with no matching opener");
            }

            {
                unsigned char uc = static_cast<unsigned char>(c);
                size_t seqLen = cuff::utf8::seqLen(uc);
                if (seqLen == 1)
                {
                    advance();
                    return literalNode(uc);
                }
                std::string seq;
                for (size_t i = 0; i < seqLen && !atEnd(); ++i)
                    seq += advance();
                return literalCodepointNode(seq);
            }
        }

        static std::string trimTrailingSpace(std::string s)
        {
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
                s.pop_back();
            return s;
        }

        RNodePtr literalNode(unsigned char c)
        {
            RNodePtr n = makeNode(RNodeKind::CharTest);
            n->charTest = [c](unsigned char x)
            { return x == c; };
            n->isLiteral = true;
            return n;
        }

        RNodePtr literalCodepointNode(const std::string &seq)
        {
            RNodePtr n = makeNode(RNodeKind::CharTest);
            n->multiByteLiteral = seq;
            n->isLiteral = true;
            return n;
        }

        RNodePtr parseBracket()
        {
            const size_t open = pos_;
            advance();
            size_t bodyStart = pos_;

            size_t closeAt = text_.find(']', pos_);
            if (closeAt == std::string::npos)
                fail(cuff::ErrorCode::RegexUnclosedBracket, "unclosed '[' — missing ']'", "", open);

            std::string body = text_.substr(bodyStart, closeAt - bodyStart);
            pos_ = closeAt + 1;

            if (body.empty())
                fail(cuff::ErrorCode::RegexEmptyToken, "empty '[]' token", "", open);

            if (body == "num")
                return classNode(classNum);
            if (body == "let")
                return classNode(classLet);
            if (body == "low")
                return classNode(classLow);
            if (body == "up")
                return classNode(classUp);
            if (body == "str")
                return classNode(classStr);
            if (body == "word")
                return classNode(classWord);
            if (body == "sp")
                return classNode(classSp);
            if (body == "nl")
                return classNode(classNl);
            if (body == "any")
                return anyCodepointNode();
            if (body == "hex")
                return classNode(classHex);
            if (body == "edge")
                return makeNode(RNodeKind::WordBoundary);
            if (body == "start")
                return makeNode(RNodeKind::StartAnchor);
            if (body == "end")
                return makeNode(RNodeKind::EndAnchor);
            if (body == "int")
                return presetNode(PresetKind::Int);
            if (body == "float")
                return presetNode(PresetKind::Float);
            if (body == "email")
                return presetNode(PresetKind::Email);
            if (body == "phone")
                return presetNode(PresetKind::Phone);
            if (body == "url")
                return presetNode(PresetKind::Url);

            size_t colonProbe = body.find(':');
            if (colonProbe != std::string::npos && trimTrailingSpace(body.substr(0, colonProbe)) == "one")
            {
                return parseOneOf(body, open);
            }

            bool negate = false;
            std::string setBody = body;
            if (!setBody.empty() && setBody[0] == '!')
            {
                negate = true;
                setBody = setBody.substr(1);
            }

            if (setBody.empty())
                fail(cuff::ErrorCode::RegexEmptyToken, "empty character set '[" + body + "]'", "", open);

            std::function<bool(unsigned char)> base;
            RNodePtr n = makeNode(RNodeKind::CharTest);
            if (setBody == "num")
                base = classNum;
            else if (setBody == "let")
                base = classLet;
            else if (setBody == "low")
                base = classLow;
            else if (setBody == "up")
                base = classUp;
            else if (setBody == "str")
                base = classStr;
            else if (setBody == "word")
                base = classWord;
            else if (setBody == "sp")
                base = classSp;
            else if (setBody == "nl")
                base = classNl;
            else if (setBody == "hex")
                base = classHex;
            else
                base = buildLiteralSetPredicate(setBody, bodyStart + (negate ? 1 : 0), n->wide[0]);

            if (negate)
            {
                n->negated = true;
                n->charTest = [base](unsigned char c)
                { return !base(c); };
                return n;
            }
            n->charTest = base;
            return n;
        }

        // `at` is where `body` starts in the pattern. The predicate has the ASCII characters of the set, and `wide` gets
        // the others.
        std::function<bool(unsigned char)> buildLiteralSetPredicate(const std::string &body, size_t at,
                                                                    std::vector<std::pair<char32_t, char32_t>> &wide)
        {
            std::vector<std::pair<unsigned char, unsigned char>> ranges;
            size_t i = 0;
            while (i < body.size())
            {
                const size_t from = i;
                const char32_t lo = cuff::utf8::decode(body, i);
                char32_t hi = lo;
                if (i + 1 < body.size() && body[i] == '-')
                {
                    ++i;
                    hi = cuff::utf8::decode(body, i);
                    if (lo > hi)
                        fail(cuff::ErrorCode::RegexInvalidQuantifierRange,
                             "invalid character range '" + body.substr(from, i - from) + "' (start after end)", "", at + from);
                }
                if (lo < 0x80)
                    ranges.emplace_back(static_cast<unsigned char>(lo), static_cast<unsigned char>(std::min<char32_t>(hi, 0x7F)));
                if (hi >= 0x80)
                    wide.emplace_back(std::max<char32_t>(lo, 0x80), hi);
            }
            return [ranges](unsigned char c)
            {
                for (auto &r : ranges)
                    if (c >= r.first && c <= r.second)
                        return true;
                return false;
            };
        }

        RNodePtr classNode(bool (*pred)(unsigned char))
        {
            RNodePtr n = makeNode(RNodeKind::CharTest);
            n->charTest = pred;
            return n;
        }

        RNodePtr anyCodepointNode()
        {
            RNodePtr n = makeNode(RNodeKind::CharTest);
            n->isAnyCodepoint = true;
            return n;
        }

        RNodePtr presetNode(PresetKind k)
        {
            RNodePtr n = makeNode(RNodeKind::Preset);
            n->presetKind = k;
            return n;
        }

        // `open` is where the '[' is in the pattern.
        RNodePtr parseOneOf(const std::string &body, size_t open)
        {
            size_t colonPos = body.find(':');
            if (colonPos == std::string::npos)
                fail(cuff::ErrorCode::RegexUnclosedGroup, "'[one...]' is missing ':' — expected '[one:a|b|c]'", "", open);
            if (colonPos > 0 && (body[colonPos - 1] == ' ' || body[colonPos - 1] == '\t'))
                fail(cuff::ErrorCode::RegexInvalidColonSpacing,
                     "no space is allowed before ':' in '[one:...]'",
                     "write [one:...] instead of [one :...]", open + colonPos);
            if (body.compare(0, colonPos, "one") != 0)
                fail(cuff::ErrorCode::RegexUnknownToken, "unknown bracket token '[" + body + "]'", "", open);

            std::string rest = body.substr(colonPos + 1);
            if (rest.empty())
                fail(cuff::ErrorCode::RegexEmptyToken, "'[one:...]' has no alternatives", "", open);

            RNodePtr n = makeNode(RNodeKind::OneOf);
            std::string current;
            for (size_t i = 0; i <= rest.size(); ++i)
            {
                if (i == rest.size() || rest[i] == '|')
                {
                    if (current.empty())
                        fail(cuff::ErrorCode::RegexEmptyToken, "'[one:...]' contains an empty alternative", "", open);
                    n->alternatives.push_back(current);
                    current.clear();
                }
                else
                {
                    current += rest[i];
                }
            }
            return n;
        }

        // A bare number is a repeat count only after an atom that consumes characters; after a literal or a
        // zero-width anchor it is ordinary text, so "010-[num]4" and "[start]2026" read as written.
        static bool takesRepeatCount(const RNodePtr &atom)
        {
            if (atom->kind == RNodeKind::WordBoundary || atom->kind == RNodeKind::StartAnchor ||
                atom->kind == RNodeKind::EndAnchor)
                return false;
            return !atom->isLiteral;
        }

        RNodePtr applyQuantifier(RNodePtr atom)
        {
            int minC = 1, maxC = 1;
            bool sawQuantifier = false;

            if (!atEnd())
            {
                char c = peek();
                if (c == '+')
                {
                    advance();
                    minC = 1;
                    maxC = -1;
                    sawQuantifier = true;
                }
                else if (c == '*')
                {
                    advance();
                    minC = 0;
                    maxC = -1;
                    sawQuantifier = true;
                }
                else if (c == '?')
                {
                    advance();
                    minC = 0;
                    maxC = 1;
                    sawQuantifier = true;
                }
                else if (c == '~')
                {
                    const size_t tilde = pos_;
                    advance();
                    if (!atEnd() && isDigitChar(peek()))
                    {
                        minC = 0;
                        maxC = parseNumber();
                    }
                    else
                    {
                        fail(cuff::ErrorCode::RegexDanglingQuantifier,
                             "'~' must be followed by a number (as in '~5') or preceded by one (as in '3~5', '3~')",
                             "use \\~ to match a literal '~'", tilde);
                    }
                    sawQuantifier = true;
                }
                else if (isDigitChar(c) && takesRepeatCount(atom))
                {
                    const size_t countAt = pos_;
                    int n1 = parseNumber();
                    if (!atEnd() && peek() == '~')
                    {
                        advance();
                        if (!atEnd() && isDigitChar(peek()))
                        {
                            int n2 = parseNumber();
                            if (n1 > n2)
                                fail(cuff::ErrorCode::RegexInvalidQuantifierRange,
                                     "quantifier range " + std::to_string(n1) + "~" + std::to_string(n2) +
                                         " has a start greater than its end", "", countAt);
                            minC = n1;
                            maxC = n2;
                        }
                        else
                        {
                            minC = n1;
                            maxC = -1;
                        }
                    }
                    else
                    {
                        minC = maxC = n1;
                    }
                    sawQuantifier = true;
                }
            }

            bool lazy = false;
            if (sawQuantifier && !atEnd() && peek() == '?')
            {
                advance();
                lazy = true;
            }

            if (sawQuantifier && !atEnd())
            {
                char after = peek();
                if (after == '+' || after == '*' || after == '~' || (after == '?' && lazy))
                {
                    fail(cuff::ErrorCode::RegexStackedQuantifier,
                         "quantifiers cannot be stacked directly on top of each other",
                         "combine into a single quantifier, e.g. use '+' or a 'N~M' range, not both");
                }
            }

            if (!sawQuantifier)
                return wrapQuantified(atom, 1, 1, false);
            return wrapQuantified(atom, minC, maxC, lazy);
        }

        RNodePtr wrapQuantified(RNodePtr atom, int minC, int maxC, bool lazy)
        {
            RNodePtr q = makeNode(RNodeKind::Quantified);
            q->child = atom;
            q->minCount = minC;
            q->maxCount = maxC;
            q->lazy = lazy;
            return q;
        }
    };

}
