#pragma once

#include "RegexParser.h"
#include "RegexMatcher.h"
#include "../common/CuffError.h"
#include "../common/Limits.h"
#include "../common/Ref.h"
#include "../common/SourceText.h"
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

namespace cuff::regex
{

    using CodeRanges = std::vector<std::pair<char32_t, char32_t>>;

    // Adds the folded form of every letter in `ranges`, unless the same range has it already. The letters come from the
    // case tables, a run at a time, so that a range costs the same however many characters it spans.
    CUFF_NOINLINE inline CodeRanges foldedRanges(const CodeRanges &ranges)
    {
        CodeRanges out = ranges;
        letters::Fold fold;
        for (const auto &range : ranges)
        {
            const auto add = [&](const letters::CaseRun *run)
            {
                for (; run->lo <= range.second; ++run)
                {
                    const char32_t last = run->lo + run->span;
                    if (last < range.first)
                        continue;
                    const char32_t skipped = range.first > run->lo ? (range.first - run->lo + run->step - 1) / run->step : 0;
                    const char32_t from = run->lo + skipped * run->step;
                    const char32_t to = std::min(last, range.second);
                    if (from > to || (from + run->delta >= range.first && to + run->delta <= range.second))
                        continue;
                    for (char32_t c = from; c <= to; c += run->step)
                    {
                        const char32_t f = fold(c);
                        if (f == c)
                            continue;
                        if (out.back().second + 1 == f && out.size() > ranges.size())
                            out.back().second = f;
                        else
                            out.emplace_back(f, f);
                    }
                }
            };
            add(letters::kLower);
            add(letters::kSameSmall);
        }
        return out;
    }

    // Works out, once, what matching then only looks up: each character test as a table of the bytes it accepts, and the
    // folded forms of what it names beyond ASCII.
    CUFF_NOINLINE inline void prepareForMatching(RNode &node)
    {
        if (!node.wide[0].empty())
            node.wide[1] = foldedRanges(node.wide[0]);
        if (!node.multiByteLiteral.empty())
        {
            size_t at = 0;
            const char32_t c = cuff::utf8::decode(node.multiByteLiteral, at);
            const char32_t folded = letters::Fold()(c);
            const auto canBegin = [&node](char32_t letter) { node.bytes[1].add(cuff::utf8::leadByte(letter)); };
            letters::eachOtherCase(folded, [&](char32_t other)
                                   {
                node.folded = folded;
                canBegin(other); });
            if (node.folded)
                canBegin(folded);
        }
        if (node.kind == RNodeKind::CharTest && node.charTest && !node.isAnyCodepoint && node.multiByteLiteral.empty())
        {
            for (int b = 0; b < 256; ++b)
            {
                const auto c = static_cast<unsigned char>(b);
                const bool exact = node.charTest(c);
                const bool other = node.charTest(toggleAsciiCase(c));
                if (exact)
                    node.bytes[0].add(c);
                // With case ignored a letter is in a set when either of its cases is, and so it is out of a negated
                // set when either of its cases is: [!a] takes neither a nor A.
                if (node.negated ? exact && other : exact || other)
                    node.bytes[1].add(c);
            }
            node.hasBytes = true;
        }
        if (node.child)
            prepareForMatching(*node.child);
        for (const RNodePtr &c : node.children)
            prepareForMatching(*c);
    }

    // The bytes that a match of `node` can begin with, added to `out` (exactly, and with case ignored); true when it
    // can match without taking a byte, so that what follows it can begin the match too. Anything not known for sure
    // adds every byte.
    CUFF_NOINLINE inline bool firstBytes(const RNode &node, RNode::ByteSet out[2])
    {
        // The two cases of a letter can begin with different bytes.
        auto everyWide = [](RNode::ByteSet &set) { set.words[2] = set.words[3] = ~uint64_t(0); };
        auto every = [&]()
        {
            for (int k = 0; k < 2; ++k)
                for (int w = 0; w < 4; ++w)
                    out[k].words[w] = ~uint64_t(0);
        };
        switch (node.kind)
        {
        case RNodeKind::CharTest:
            if (node.hasBytes)
            {
                out[0].addAll(node.bytes[0]);
                out[1].addAll(node.bytes[1]);
                if (node.negated || !node.wide[0].empty()) // a character of more than one byte may pass
                {
                    everyWide(out[0]);
                    everyWide(out[1]);
                }
            }
            else if (!node.multiByteLiteral.empty())
            {
                const auto lead = static_cast<unsigned char>(node.multiByteLiteral[0]);
                out[0].add(lead);
                out[1].add(lead);
                out[1].addAll(node.bytes[1]);
            }
            else
                every();
            return false;
        case RNodeKind::OneOf:
        {
            bool empty = false;
            for (const std::string &alt : node.alternatives)
            {
                if (alt.empty())
                {
                    empty = true;
                    continue;
                }
                const auto c = static_cast<unsigned char>(alt[0]);
                out[0].add(c);
                out[1].add(c);
                if (c < 0x80)
                    out[1].add(toggleAsciiCase(c));
                else
                    everyWide(out[1]);
            }
            return empty;
        }
        case RNodeKind::WordBoundary:
        case RNodeKind::StartAnchor:
        case RNodeKind::EndAnchor:
            return true;
        case RNodeKind::Group:
        case RNodeKind::NamedGroup:
            return node.child ? firstBytes(*node.child, out) : true;
        case RNodeKind::Sequence:
            for (const RNodePtr &c : node.children)
                if (!firstBytes(*c, out))
                    return false;
            return true;
        case RNodeKind::Quantified:
            return (node.child ? firstBytes(*node.child, out) : true) || node.minCount == 0;
        case RNodeKind::Preset:
            for (int b = 0; b < 0x80; ++b)
                if (RegexMatcher::presetCanBegin(node.presetKind, static_cast<unsigned char>(b)))
                {
                    out[0].add(static_cast<unsigned char>(b));
                    out[1].add(static_cast<unsigned char>(b));
                }
            return false;
        }
        every();
        return true;
    }

    // Sets RNode::follow on each repeat of one character test: `follow` holds the bytes that what comes after `node`
    // begins with, and `open` is true when what comes after can take no byte at all (the end of the pattern, an
    // anchor, something optional), in which case nothing is known.
    CUFF_NOINLINE inline void assignFollow(RNode &node, const RNode::ByteSet follow[2], bool open)
    {
        switch (node.kind)
        {
        case RNodeKind::Sequence:
        {
            RNode::ByteSet after[2] = {follow[0], follow[1]};
            bool afterOpen = open;
            for (size_t k = node.children.size(); k-- > 0;)
            {
                RNode &c = *node.children[k];
                assignFollow(c, after, afterOpen);
                RNode::ByteSet first[2];
                if (firstBytes(c, first))
                {
                    after[0].addAll(first[0]);
                    after[1].addAll(first[1]);
                }
                else
                {
                    after[0] = first[0];
                    after[1] = first[1];
                    afterOpen = false;
                }
            }
            return;
        }
        case RNodeKind::Group:
        case RNodeKind::NamedGroup:
            if (node.child)
                assignFollow(*node.child, follow, open);
            return;
        case RNodeKind::Quantified:
        {
            if (!node.child)
                return;
            if (node.child->kind == RNodeKind::CharTest && !open)
            {
                node.follow[0] = follow[0];
                node.follow[1] = follow[1];
                node.onlyFollow[0] = follow[0].only();
                node.onlyFollow[1] = follow[1].only();
                node.hasFollow = true;
            }
            // Inside, the child is followed by another of itself or by what follows the repeat. The parser wraps every
            // single item in a repeat of exactly one, which is followed by what follows it alone.
            if (node.minCount == 1 && node.maxCount == 1)
            {
                assignFollow(*node.child, follow, open);
                return;
            }
            RNode::ByteSet inner[2] = {follow[0], follow[1]};
            const bool childEmpty = firstBytes(*node.child, inner);
            assignFollow(*node.child, inner, open || childEmpty);
            return;
        }
        default:
            return;
        }
    }

    // Gives each named capture its slot (RNode::groupIndex), one for each name, and each Sequence that is inside no
    // repeat its slots in the record of failures (RNode::memoBase). The repeat of exactly one that the parser wraps every
    // single item in is no repeat: what follows its item is what follows it.
    CUFF_NOINLINE inline void numberNodes(RNode &node, bool fixed, CompiledPattern &out)
    {
        if (node.kind == RNodeKind::NamedGroup)
        {
            const auto at = std::find(out.names.begin(), out.names.end(), node.groupName);
            node.groupIndex = static_cast<int>(at - out.names.begin());
            if (at == out.names.end())
                out.names.push_back(node.groupName);
        }
        if (node.kind == RNodeKind::Sequence && fixed)
        {
            node.memoBase = out.memoSlots;
            out.memoSlots += static_cast<int>(node.children.size());
        }
        const bool inside = fixed && (node.kind != RNodeKind::Quantified || (node.minCount == 1 && node.maxCount == 1));
        if (node.child)
            numberNodes(*node.child, inside, out);
        for (const RNodePtr &c : node.children)
            numberNodes(*c, inside, out);
    }

    // The text of a pattern such as `, ` or `\.`: literal characters in a row, each taken once. Empty for any other pattern.
    CUFF_NOINLINE inline std::string literalText(const RNode &root)
    {
        std::string text;
        for (const RNodePtr &child : root.children)
        {
            if (child->kind != RNodeKind::Quantified || child->minCount != 1 || child->maxCount != 1 || !child->child->isLiteral)
                return "";
            const RNode &character = *child->child;
            if (!character.multiByteLiteral.empty())
            {
                text += character.multiByteLiteral;
                continue;
            }
            int c = 0;
            while (c < 128 && !character.bytes[0].has(static_cast<unsigned char>(c)))
                ++c;
            if (c == 128)
                return "";
            text += static_cast<char>(c);
        }
        return text;
    }

    // Parses `pattern` into a CompiledPattern, applying the pattern size limit. Pattern literals are compiled with
    // this when the program is parsed; RegexEngine::compile adds a cache for patterns built at run time.
    inline std::shared_ptr<CompiledPattern> compilePattern(const std::string &pattern, const cuff::SourceLocation &loc)
    {
        if (pattern.size() > limits::kMaxRegexPatternBytes)
            throw cuff::RegexSyntaxError(cuff::ErrorCode::RegexPatternTooComplex,
                                         "pattern is longer than the " + std::to_string(limits::kMaxRegexPatternBytes / 1024) + " KiB limit", loc);

        RegexParser parser(pattern, loc);
        int groupCount = 0;
        RNodePtr root = parser.parse(groupCount);

        auto compiled = std::make_shared<CompiledPattern>();
        prepareForMatching(*root);
        compiled->canBeEmpty = firstBytes(*root, compiled->first);
        const RNode::ByteSet none[2];
        assignFollow(*root, none, true);
        numberNodes(*root, true, *compiled);
        compiled->literal = literalText(*root);
        compiled->root = root;
        compiled->groupCount = groupCount;
        compiled->source = pattern;
        return compiled;
    }

    struct Flags
    {
        bool global = false;
        bool caseInsensitive = false;
        bool multiline = false;

        static Flags parse(const std::string &raw)
        {
            Flags f;
            for (char c : raw)
            {
                if (c == 'g')
                    f.global = true;
                else if (c == 'i')
                    f.caseInsensitive = true;
                else if (c == 'm')
                    f.multiline = true;
            }
            return f;
        }
    };

    class RegexEngine
    {
    public:
        std::shared_ptr<CompiledPattern> compile(const std::string &pattern, const cuff::SourceLocation &loc)
        {
            auto it = cache_.find(pattern);
            if (it != cache_.end())
                return it->second;

            auto compiled = compilePattern(pattern, loc);

            if (cache_.size() >= limits::kMaxRegexCacheEntries)
                cache_.clear();
            cache_[pattern] = compiled;
            return compiled;
        }

        static bool fullMatch(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                              const Flags &flags, const cuff::SourceLocation &loc, MatchOutcome &out)
        {
            RegexMatcher matcher(*pat, flags.caseInsensitive, flags.multiline, loc, limitsUntil(deadlineFor(text)));
            return matcher.fullMatch(text, out);
        }

        static bool fullMatch(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                              bool caseInsensitive, const cuff::SourceLocation &loc, MatchOutcome &out)
        {
            Flags flags;
            flags.caseInsensitive = caseInsensitive;
            return fullMatch(pat, text, flags, loc, out);
        }

        static bool search(const std::shared_ptr<CompiledPattern> &pat, const std::string &text, size_t fromPos,
                    const Flags &flags, const cuff::SourceLocation &loc, MatchOutcome &out)
        {
            return searchUntil(pat, text, fromPos, flags, loc, out, deadlineFor(text));
        }

        static std::vector<std::pair<size_t, size_t>> searchAllSpans(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                                                              const Flags &flags, const cuff::SourceLocation &loc)
        {
            std::vector<std::pair<size_t, size_t>> spans;
            const auto deadline = deadlineFor(text);
            size_t pos = 0;
            while (pos <= text.size())
            {
                MatchOutcome out;
                if (!searchUntil(pat, text, pos, flags, loc, out, deadline))
                    break;
                if (spans.size() >= limits::kMaxCollectionItems)
                    throwTooManyMatches(loc);
                spans.emplace_back(out.start, out.end);
                pos = nextFrom(text, out);
            }
            return spans;
        }

        static std::vector<MatchOutcome> searchAll(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                                             const Flags &flags, const cuff::SourceLocation &loc)
        {
            std::vector<MatchOutcome> results;
            const auto deadline = deadlineFor(text);
            size_t pos = 0;
            while (pos <= text.size())
            {
                MatchOutcome out;
                if (!searchUntil(pat, text, pos, flags, loc, out, deadline))
                    break;
                if (results.size() >= limits::kMaxCollectionItems)
                    throwTooManyMatches(loc);
                results.push_back(out);
                pos = nextFrom(text, out);
            }
            return results;
        }

        static std::string replace(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                             const std::string &replacement, const Flags &flags, const cuff::SourceLocation &loc)
        {
            std::string result;
            const auto deadline = deadlineFor(text);
            size_t pos = 0;
            bool replacedOnce = false;
            while (pos <= text.size())
            {
                if (!flags.global && replacedOnce)
                    break;
                MatchOutcome out;
                if (!searchUntil(pat, text, pos, flags, loc, out, deadline))
                    break;
                // The text before the match and the replacement, and after an empty match the character it stands before.
                const size_t next = nextFrom(text, out);
                const size_t after = out.end == out.start ? std::min(next, text.size()) - out.end : 0;
                if (result.size() + (out.start - pos) + replacement.size() + after > limits::kMaxStringBytes)
                    throwResultTooLarge(loc);
                result.append(text, pos, out.start - pos);
                result.append(replacement);
                result.append(text, out.end, after);
                replacedOnce = true;
                pos = next;
            }
            if (pos < text.size())
            {
                if (result.size() + (text.size() - pos) > limits::kMaxStringBytes)
                    throwResultTooLarge(loc);
                result.append(text, pos, text.size() - pos);
            }
            return result;
        }

        static std::vector<std::string> split(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                                        Flags flags, const cuff::SourceLocation &loc)
        {
            flags.global = true;
            std::vector<std::string> pieces;
            const auto deadline = deadlineFor(text);
            size_t pos = 0;
            size_t segmentStart = 0;
            while (pos <= text.size())
            {
                MatchOutcome out;
                if (!searchUntil(pat, text, pos, flags, loc, out, deadline))
                    break;
                if (out.end == out.start)
                {
                    pos = nextFrom(text, out);
                    continue;
                }
                if (pieces.size() >= limits::kMaxCollectionItems)
                    throwTooManyMatches(loc);
                pieces.push_back(text.substr(segmentStart, out.start - segmentStart));
                segmentStart = out.end;
                pos = out.end;
            }
            if (pieces.size() >= limits::kMaxCollectionItems)
                throwTooManyMatches(loc);
            pieces.push_back(text.substr(segmentStart));
            return pieces;
        }

        static size_t count(const std::shared_ptr<CompiledPattern> &pat, const std::string &text,
                     const Flags &flags, const cuff::SourceLocation &loc)
        {
            Flags f = flags;
            f.global = true;
            const auto deadline = deadlineFor(text);
            size_t n = 0;
            size_t pos = 0;
            while (pos <= text.size())
            {
                MatchOutcome out;
                if (!searchUntil(pat, text, pos, f, loc, out, deadline))
                    break;
                ++n;
                pos = nextFrom(text, out);
            }
            return n;
        }

    private:
        // Where the search for the next match begins: at the end of this one, or after an empty match one character
        // further, so that no match, and no replacement, falls inside a character of several bytes.
        static size_t nextFrom(const std::string &text, const MatchOutcome &out)
        {
            if (out.end > out.start)
                return out.end;
            if (out.end >= text.size())
                return out.end + 1;
            return out.end + std::min(cuff::utf8::seqLen(static_cast<unsigned char>(text[out.end])), text.size() - out.end);
        }

        using Clock = std::chrono::steady_clock;
        static constexpr int kBaseTimeMs = 5000;
        static constexpr int kTimeMsPerMiB = 2000;
        static constexpr long long kMaxTimeMs = 10LL * 60 * 1000;

        std::unordered_map<std::string, std::shared_ptr<CompiledPattern>> cache_;

        static Clock::time_point deadlineFor(const std::string &text)
        {
            long long ms = kBaseTimeMs + static_cast<long long>(text.size() >> 20) * kTimeMsPerMiB;
            return Clock::now() + std::chrono::milliseconds(std::min(ms, kMaxTimeMs));
        }

        static RegexLimits limitsUntil(Clock::time_point deadline)
        {
            RegexLimits l;
            l.operationDeadline = deadline;
            return l;
        }

        static bool searchUntil(const std::shared_ptr<CompiledPattern> &pat, const std::string &text, size_t fromPos,
                         const Flags &flags, const cuff::SourceLocation &loc, MatchOutcome &out, Clock::time_point deadline)
        {
            if (!pat->literal.empty() && !flags.caseInsensitive)
                return searchLiteral(pat->literal, text, fromPos, out);
            RegexMatcher matcher(*pat, flags.caseInsensitive, flags.multiline, loc, limitsUntil(deadline));
            return matcher.search(text, fromPos, out, pat->canBeEmpty ? nullptr : &pat->first[flags.caseInsensitive ? 1 : 0]);
        }

        // Goes from character to character as RegexMatcher::search does, so that a match never begins inside one.
        static bool searchLiteral(const std::string &literal, const std::string &text, size_t p, MatchOutcome &out)
        {
            for (const size_t n = text.size(); p < n; p += cuff::utf8::seqLen(static_cast<unsigned char>(text[p])))
                if (text[p] == literal[0] && text.compare(p, literal.size(), literal) == 0)
                {
                    out.matched = true;
                    out.start = p;
                    out.end = p + literal.size();
                    return true;
                }
            return false;
        }

        [[noreturn]] static void throwTooManyMatches(const cuff::SourceLocation &loc)
        {
            throw cuff::CuffRuntimeError(cuff::ErrorCode::SizeLimitExceeded,
                                         "pattern produced too many matches", loc);
        }

        [[noreturn]] static void throwResultTooLarge(const cuff::SourceLocation &loc)
        {
            throw cuff::CuffRuntimeError(cuff::ErrorCode::SizeLimitExceeded,
                                         "string exceeds the maximum allowed size", loc);
        }
    };

}

namespace cuff
{

    // The value behind a `pattern`: the compiled form plus the source text and flags it was written with. A
    // pattern is immutable and shared, so copying a pattern value copies a pointer.
    struct PatternData : Counted
    {
        std::shared_ptr<regex::CompiledPattern> compiled;
        std::string source;
        bool caseInsensitive = false;
        bool multiline = false;

        regex::Flags flags() const
        {
            regex::Flags f;
            f.caseInsensitive = caseInsensitive;
            f.multiline = multiline;
            return f;
        }

        // The pattern as it is written in a program: p"..."i
        std::string display() const
        {
            std::string out = "p\"";
            for (size_t i = 0; i < source.size(); ++i)
            {
                const char c = source[i];
                if (c == '\\' && i + 1 < source.size())
                {
                    out += c;
                    out += source[++i];
                }
                else if (c == '"')
                {
                    out += "\\\"";
                }
                else
                {
                    out += c;
                }
            }
            out += '"';
            if (caseInsensitive)
                out += 'i';
            if (multiline)
                out += 'm';
            return out;
        }

        bool sameAs(const PatternData &other) const
        {
            return source == other.source && caseInsensitive == other.caseInsensitive && multiline == other.multiline;
        }
    };

    inline Ref<const PatternData> makePatternData(const std::string &source, bool caseInsensitive,
                                                              bool multiline, const SourceLocation &loc)
    {
        auto data = makeRef<PatternData>();
        data->compiled = regex::compilePattern(source, loc);
        data->source = source;
        data->caseInsensitive = caseInsensitive;
        data->multiline = multiline;
        return data;
    }

}
