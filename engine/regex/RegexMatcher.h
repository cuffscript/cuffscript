#pragma once

#include "RegexParser.h"
#include "../common/Attributes.h"
#include "../common/CuffError.h"
#include "../common/SourceText.h"
#include "../common/Text.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <memory>
#include <type_traits>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <algorithm>

namespace cuff::regex
{

    struct CompiledPattern
    {
        RNodePtr root;
        int groupCount = 0;
        std::string source;
        std::string literal; // the text of a pattern that is nothing but characters, each standing for itself
        // The bytes a match can begin with, exactly and with case ignored; meaningless when `canBeEmpty`.
        RNode::ByteSet first[2];
        bool canBeEmpty = true;
        std::vector<std::string> names; // the named captures, by slot
        int memoSlots = 0;              // the slots of the record of failures, for each position (RNode::memoBase)
    };

    struct MatchOutcome
    {
        bool matched = false;
        size_t start = 0;
        size_t end = 0;
        // 1-based positional captures: positional[0] is group 1, etc.
        std::vector<std::string> positional;
        std::unordered_map<std::string, std::string> named;
    };

    // Limits that stop catastrophic backtracking.
    struct RegexLimits
    {
        size_t stepLimit = 200000;
        // Matching recurses via continuations, so it needs a larger stack margin than the interpreter.
        size_t depthLimit = limits::kRegexMatchDepth;
        std::chrono::milliseconds timeLimit{500};
        // Wall-clock cutoff for a whole operation; the per-attempt limits don't accumulate.
        std::chrono::steady_clock::time_point operationDeadline{};
    };

    class RegexMatcher
    {
    public:
        RegexMatcher(const CompiledPattern &pattern, bool caseInsensitive, bool multiline, cuff::SourceLocation loc,
                     RegexLimits limits = RegexLimits())
            : root_(*pattern.root), groupCount_(pattern.groupCount), names_(pattern.names), memoSlots_(pattern.memoSlots),
              ci_(caseInsensitive), multiline_(multiline), loc_(loc), limits_(limits), floor_(stackFloor())
        {
        }

        bool fullMatch(const std::string &text, MatchOutcome &out)
        {
            return tryMatchAt(text, 0, out, true);
        }

        // `first`, when given, holds every byte a match can begin with (a pattern that can match nothing has none):
        // a position whose byte is not among them cannot begin a match, so no attempt is made there.
        bool search(const std::string &text, size_t fromPos, MatchOutcome &out, const RNode::ByteSet *first = nullptr)
        {
            size_t p = fromPos;
            const size_t n = text.size();
            while (p <= n)
            {
                if (first)
                {
                    // A match needs at least one byte, so none begins at the end.
                    while (p < n && !first->has(static_cast<unsigned char>(text[p])))
                        p += cuff::utf8::seqLen(static_cast<unsigned char>(text[p]));
                    if (p >= n)
                        return false;
                }
                if (tryMatchAt(text, p, out, false))
                    return true;
                if (p == n)
                    break;
                // Advance by codepoint so a match never starts inside a UTF-8 sequence.
                p += cuff::utf8::seqLen(static_cast<unsigned char>(text[p]));
            }
            return false;
        }

    private:
        RNode &root_; // of the pattern, which outlives the search
        int groupCount_;
        const std::vector<std::string> &names_;
        const int memoSlots_;
        bool ci_;
        bool multiline_;
        cuff::SourceLocation loc_;
        RegexLimits limits_;
        const uintptr_t floor_;

        size_t ticks_ = 0;     // backtracking steps in all attempts of this matcher
        size_t tickLimit_ = 0; // what the running attempt may bring them to
        size_t untilClock_ = kStepsPerLook; // of all attempts together, so that many short ones are timed too
        size_t depth_ = 0;
        std::chrono::steady_clock::time_point deadline_;
        std::vector<std::pair<size_t, size_t>> groupSpans_; // 1-based; index 0 unused
        std::vector<std::pair<size_t, size_t>> namedSpans_; // by slot (RNode::groupIndex of a NamedGroup)
        const std::string *text_ = nullptr;
        letters::Fold fold_;

        // The record of failures. There are no back references, so whether the rest of the match succeeds from child
        // `idx` of a Sequence at a position depends on nothing else when the Sequence is inside no repeat: once it has
        // failed there it fails every time, from any start of the match, and is not tried again. That bounds a pattern
        // such as `<a:[any]+> <b:[any]+> <c:[any]+>` to its size times the length of the text, where trying every way
        // to split the text grows with a power of its length. It is made only once matching has backtracked far more than
        // making it costs, so a match that backtracks little, as most of those that find_all makes one after another do,
        // never pays for it; and only for a text short enough that it stays small.
        static constexpr size_t kMemoAfterSteps = 64;
        static constexpr size_t kMemoMaxBits = size_t(1) << 25;
        std::vector<uint64_t> memo_;
        size_t memoStride_ = 0; // 0: there is none yet
        size_t memoAt_ = kMemoAfterSteps; // the steps after which to ask for it

        CUFF_ALWAYS_INLINE bool memoReady() { return memoStride_ != 0 || (ticks_ >= memoAt_ && makeMemo()); }

        CUFF_NOINLINE bool makeMemo()
        {
            const size_t stride = text_->size() + 1;
            if (memoSlots_ == 0 || stride > kMemoMaxBits / static_cast<size_t>(memoSlots_))
            {
                memoAt_ = static_cast<size_t>(-1);
                return false;
            }
            // A step costs as much as making some 2,000 bits. 200,000 of them are an error, so a long text waits no longer
            // than a step for each 1,024 bits.
            const size_t bits = static_cast<size_t>(memoSlots_) * stride;
            memoAt_ = std::max(kMemoAfterSteps, std::min(bits / 256, std::max<size_t>(1024, bits / 1024)));
            if (ticks_ < memoAt_)
                return false;
            memo_.assign((bits + 63) / 64, 0);
            memoStride_ = stride;
            return true;
        }

        // The rest of the match, as a callable. It only ever lives for the length of the call it is passed to, so it
        // refers to the callable instead of owning a copy: a std::function here allocates on every step.
        class Cont
        {
        public:
            template <typename F, typename = std::enable_if_t<!std::is_same_v<std::decay_t<F>, Cont>>>
            CUFF_ALWAYS_INLINE Cont(F &&f) noexcept
                : obj_(const_cast<void *>(static_cast<const void *>(std::addressof(f)))),
                  call_([](void *o, size_t pos) -> bool { return (*static_cast<std::remove_reference_t<F> *>(o))(pos); })
            {
            }
            bool operator()(size_t pos) const { return call_(obj_, pos); }

        private:
            void *obj_;
            bool (*call_)(void *, size_t);
        };

        bool tryMatchAt(const std::string &text, size_t startPos, MatchOutcome &out, bool requireFullConsumption)
        {
            if (text_ != &text)
            {
                memoStride_ = 0;
                memoAt_ = kMemoAfterSteps;
                run_ = secondRun_ = Run();
                plain_ = PlainRun();
                emailFrom_ = std::string::npos;
            }
            text_ = &text;
            tickLimit_ = ticks_ + std::min(limits_.stepLimit, static_cast<size_t>(-1) - ticks_);
            depth_ = 0;
            deadline_ = std::chrono::steady_clock::time_point{}; // started at the first clock check of this attempt
            groupSpans_.assign(static_cast<size_t>(groupCount_) + 1, {std::string::npos, std::string::npos});
            namedSpans_.assign(names_.size(), {std::string::npos, std::string::npos});

            size_t matchedEnd = std::string::npos;
            auto finishFn = [&](size_t pos) -> bool
            {
                if (requireFullConsumption && pos != text.size())
                    return false;
                matchedEnd = pos;
                return true;
            };
            Cont finish(finishFn);

            bool ok = matchSequence(root_, startPos, finish);
            if (!ok)
                return false;

            out.matched = true;
            out.start = startPos;
            out.end = matchedEnd;
            out.positional.assign(static_cast<size_t>(groupCount_), "");
            for (int i = 1; i <= groupCount_; ++i)
            {
                auto span = groupSpans_[static_cast<size_t>(i)];
                if (span.first != std::string::npos)
                    out.positional[static_cast<size_t>(i - 1)] = text.substr(span.first, span.second - span.first);
            }
            out.named.clear();
            for (size_t s = 0; s < names_.size(); ++s)
            {
                const auto span = namedSpans_[s];
                if (span.first != std::string::npos)
                    out.named[names_[s]] = text.substr(span.first, span.second - span.first);
            }
            return true;
        }

        CUFF_ALWAYS_INLINE void tick()
        {
            if (CUFF_UNLIKELY(++ticks_ > tickLimit_))
                throwStepLimit();
            countTime();
        }

        [[noreturn]] CUFF_COLD void throwStepLimit() const
        {
            throw cuff::RegexRuntimeError(cuff::ErrorCode::RegexStepLimitExceeded,
                                          "pattern matching exceeded the maximum step limit (possible catastrophic backtracking)",
                                          loc_,
                                          "simplify the pattern — avoid nested unbounded quantifiers like ([any]+)+");
        }

        // The time budget, looked at every 4096 steps of either kind: a backtracking step (tick) or a character
        // scanned in a run (matchCharRun), which is linear in the text and so does not spend the step budget. A run
        // of ASCII counts its characters at once.
        static constexpr size_t kStepsPerLook = 4096;
        CUFF_ALWAYS_INLINE void countTime(size_t n = 1)
        {
            if (CUFF_LIKELY(untilClock_ > n))
                untilClock_ -= n;
            else
                checkClock();
        }

        CUFF_NOINLINE void checkClock()
        {
            untilClock_ = kStepsPerLook;
            const auto now = std::chrono::steady_clock::now();
            if (deadline_ == std::chrono::steady_clock::time_point{})
                deadline_ = now + limits_.timeLimit;
            if (now > deadline_ ||
                (limits_.operationDeadline != std::chrono::steady_clock::time_point{} && now > limits_.operationDeadline))
                throw cuff::RegexRuntimeError(cuff::ErrorCode::RegexTimeout, "pattern matching exceeded its time limit", loc_,
                                              "simplify the pattern or the input — avoid nested unbounded quantifiers");
        }

        struct DepthGuard
        {
            RegexMatcher *m;
            CUFF_ALWAYS_INLINE explicit DepthGuard(RegexMatcher *matcher) : m(matcher)
            {
                if (CUFF_UNLIKELY(++m->depth_ > m->limits_.depthLimit || stackPointer() < m->floor_))
                    m->throwTooDeep();
            }
            CUFF_ALWAYS_INLINE ~DepthGuard() { --m->depth_; }
        };

        [[noreturn]] CUFF_COLD void throwTooDeep() const
        {
            throw cuff::RegexRuntimeError(cuff::ErrorCode::RegexRecursionLimitExceeded,
                                          "pattern matching recursed too deeply for this input", loc_,
                                          "the input or pattern is too large/complex for a single match attempt");
        }

        bool matchSequence(RNode &seq, size_t pos, const Cont &k)
        {
            return matchSeqAt(seq, 0, pos, k);
        }

        // The children from `idx` on, and then `k`. That they failed at a position is recorded, where `k` is the same each
        // time (RNode::memoBase); a success ends the whole match, so there is nothing to record of one.
        bool matchSeqAt(RNode &seq, size_t idx, size_t pos, const Cont &k)
        {
            if (idx == seq.children.size())
                return k(pos);
            size_t bit = std::string::npos;
            if (seq.memoBase >= 0 && memoReady())
            {
                bit = (static_cast<size_t>(seq.memoBase) + idx) * memoStride_ + pos;
                if ((memo_[bit >> 6] >> (bit & 63)) & 1)
                    return false;
            }
            const bool ok = matchNode(*seq.children[idx], pos, [this, &seq, idx, &k](size_t newPos)
                                      { return matchSeqAt(seq, idx + 1, newPos, k); });
            if (!ok && bit != std::string::npos)
                memo_[bit >> 6] |= uint64_t(1) << (bit & 63);
            return ok;
        }

        bool matchNode(RNode &node, size_t pos, const Cont &k)
        {
            tick();
            DepthGuard guard(this);

            switch (node.kind)
            {
            case RNodeKind::CharTest:
                return matchCharTest(node, pos, k);
            case RNodeKind::Preset:
                return matchPreset(node, pos, k);
            case RNodeKind::WordBoundary:
                return matchWordBoundary(pos) && k(pos);
            case RNodeKind::StartAnchor:
                return matchStartAnchor(pos) && k(pos);
            case RNodeKind::EndAnchor:
                return matchEndAnchor(pos) && k(pos);
            case RNodeKind::Group:
                return matchCapture(groupSpans_, node, pos, k);
            case RNodeKind::NamedGroup:
                return matchCapture(namedSpans_, node, pos, k);
            case RNodeKind::OneOf:
                return matchOneOf(node, pos, k);
            case RNodeKind::Sequence:
                return matchSequence(node, pos, k);
            case RNodeKind::Quantified:
                return matchQuantified(node, pos, 0, k);
            }
            return false;
        }

        // The test without its table (prepareForMatching makes one for every test it can), by the rule the table has.
        bool passes(const RNode &node, unsigned char c) const
        {
            const bool exact = node.charTest(c);
            if (!ci_)
                return exact;
            const bool other = node.charTest(toggleAsciiCase(c));
            return node.negated ? exact && other : exact || other;
        }

        // Where one character that passes the test ends, or npos when the character at `pos` does not pass.
        size_t charTestEnd(const RNode &node, size_t pos)
        {
            if (pos >= text_->size())
                return std::string::npos;

            unsigned char lead = static_cast<unsigned char>((*text_)[pos]);
            size_t len = cuff::utf8::seqLen(lead);
            if (pos + len > text_->size())
                len = 1;

            if (node.isAnyCodepoint)
            {
                if (len == 1 && lead == '\n')
                    return std::string::npos;
                return pos + len;
            }

            if (!node.multiByteLiteral.empty())
            {
                const std::string &lit = node.multiByteLiteral;
                if (text_->compare(pos, lit.size(), lit) == 0)
                    return pos + lit.size();
                if (!ci_ || node.folded == 0 || lead < 0x80)
                    return std::string::npos;
                size_t at = pos;
                return fold_(cuff::utf8::decode(*text_, at)) == node.folded ? at : std::string::npos;
            }

            if (lead >= 0x80)
            {
                bool named = false;
                if (!node.wide[0].empty())
                {
                    size_t at = pos;
                    char32_t c = cuff::utf8::decode(*text_, at);
                    if (ci_)
                        c = fold_(c);
                    for (const auto &range : node.wide[ci_ ? 1 : 0])
                        named = named || (c >= range.first && c <= range.second);
                }
                return named != node.negated ? pos + len : std::string::npos;
            }

            if (node.hasBytes ? !node.bytes[ci_ ? 1 : 0].has(lead) : !passes(node, lead))
                return std::string::npos;
            return pos + 1;
        }

        bool matchCharTest(RNode &node, size_t pos, const Cont &k)
        {
            const size_t end = charTestEnd(node, pos);
            return end != std::string::npos && k(end);
        }

        bool isWordCharAt(size_t pos) const
        {
            if (pos >= text_->size())
                return false;
            unsigned char c = static_cast<unsigned char>((*text_)[pos]);
            if (c >= 0x80)
                return true;
            return isWordChar(c);
        }

        size_t prevCodepointStart(size_t pos) const
        {
            if (pos == 0)
                return 0;
            size_t i = pos - 1;
            while (i > 0 && (static_cast<unsigned char>((*text_)[i]) & 0xC0) == 0x80)
                --i;
            return i;
        }

        bool matchWordBoundary(size_t pos)
        {
            bool before = pos > 0 && isWordCharAt(prevCodepointStart(pos));
            bool after = isWordCharAt(pos);
            return before != after;
        }

        bool matchStartAnchor(size_t pos)
        {
            if (pos == 0)
                return true;
            return multiline_ && pos > 0 && (*text_)[pos - 1] == '\n';
        }

        bool matchEndAnchor(size_t pos)
        {
            if (pos == text_->size())
                return true;
            return multiline_ && (*text_)[pos] == '\n';
        }

        // A capture, numbered or named: its span is set before the rest of the match is tried from its end, and put
        // back when no way through it matches.
        bool matchCapture(std::vector<std::pair<size_t, size_t>> &spans, RNode &node, size_t pos, const Cont &k)
        {
            const size_t idx = static_cast<size_t>(node.groupIndex);
            const auto saved = spans[idx];
            const bool ok = matchNode(*node.child, pos, [&](size_t endPos)
                                      {
                spans[idx] = {pos, endPos};
                return k(endPos); });
            if (!ok)
                spans[idx] = saved;
            return ok;
        }

        bool matchOneOf(RNode &node, size_t pos, const Cont &k)
        {
            for (const std::string &alt : node.alternatives)
            {
                tick();
                size_t end = std::string::npos;
                if (ci_)
                    end = anyCaseEnd(alt, pos);
                else if (text_->compare(pos, alt.size(), alt) == 0)
                    end = pos + alt.size();
                // An alternative must end on a codepoint boundary, or it could match a prefix of another character.
                if (end != std::string::npos && endsOnCodepointBoundary(end) && k(end))
                    return true;
            }
            return false;
        }

        // Where `alt`, in any case, ends in the text when it begins at `pos`, or npos. The two may differ in length.
        size_t anyCaseEnd(const std::string &alt, size_t pos)
        {
            for (size_t i = 0; i < alt.size();)
            {
                if (pos >= text_->size())
                    return std::string::npos;
                const auto tc = static_cast<unsigned char>((*text_)[pos]);
                const auto pc = static_cast<unsigned char>(alt[i]);
                if (tc < 0x80 || pc < 0x80)
                {
                    if (tc != pc && (pc >= 0x80 || toggleAsciiCase(tc) != pc))
                        return std::string::npos;
                    ++pos;
                    ++i;
                    continue;
                }
                const size_t from = pos, altFrom = i;
                const char32_t t = cuff::utf8::decode(*text_, pos), p = cuff::utf8::decode(alt, i);
                if (t == U'\uFFFD' || p == U'\uFFFD' ? text_->compare(from, pos - from, alt, altFrom, i - altFrom) != 0
                                                     : t != p && fold_(t) != fold_(p))
                    return std::string::npos;
            }
            return pos;
        }

        bool endsOnCodepointBoundary(size_t pos) const
        {
            if (pos >= text_->size())
                return true;
            return (static_cast<unsigned char>((*text_)[pos]) & 0xC0) != 0x80;
        }

        // The run of characters a preset scanned last. From every place inside it the run ends at the same place, so a
        // search that tries a preset from each of them scans the text once. What is scanned counts against the time.
        struct Run
        {
            bool (*accepts)(unsigned char) = nullptr;
            size_t from = 0, to = 0;
        };
        Run run_, secondRun_;
        size_t emailFrom_ = std::string::npos; // the domain that emailEnds_ is for
        std::vector<size_t> emailEnds_;        // where an address with that domain can end, the furthest first

        template <bool (*Accepts)(unsigned char)>
        size_t runEnd(Run &run, size_t pos)
        {
            if (run.accepts == Accepts && pos >= run.from && pos < run.to)
                return run.to;
            size_t i = pos;
            while (i < text_->size() && Accepts(static_cast<unsigned char>((*text_)[i])))
                ++i;
            if (i - pos > 16) // a shorter one costs less to scan again than to remember
            {
                countTime(i - pos);
                run = Run{Accepts, pos, i};
            }
            return i;
        }

        static bool isLocalChar(unsigned char c)
        {
            return classStr(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-';
        }
        static bool isDomainChar(unsigned char c) { return classStr(c) || c == '.' || c == '-'; }
        static bool isUrlChar(unsigned char c)
        {
            return classStr(c) || (c != 0 && std::strchr(".-_/?=&%#~:+", c) != nullptr);
        }

    public:
        // Whether a match of the preset can begin with `c`; none is empty.
        static bool presetCanBegin(PresetKind kind, unsigned char c)
        {
            switch (kind)
            {
            case PresetKind::Int:
            case PresetKind::Float:
                return classNum(c) || c == '+' || c == '-';
            case PresetKind::Email:
                return isLocalChar(c);
            case PresetKind::Phone:
                return classNum(c) || c == '+' || c == '(';
            case PresetKind::Url:
                return c == 'h' || c == 'H';
            }
            return true;
        }

    private:
        // The ways telephone numbers are written, by shape alone: groups of digits with one space, hyphen or dot between
        // them, where after a hyphen or a dot only the same follows. A number is one with a country code after '+', one
        // with an area code in parentheses, one that begins with 0, or one whose groups have the lengths listed below. It
        // neither begins nor ends inside a longer run of digits, which keeps it out of card and order numbers.
        void findPhoneEnds(size_t pos, std::vector<size_t> &lengths) const
        {
            const std::string &text = *text_;
            const auto at = [&](size_t i) { return i < text.size() ? text[i] : '\0'; };
            const auto digitAt = [&](size_t i) { return classNum(static_cast<unsigned char>(at(i))); };
            if (pos > 0 && digitAt(pos - 1) && digitAt(pos))
                return;
            constexpr size_t kMostDigits = 15; // of E.164, the country code included
            const bool international = at(pos) == '+';
            size_t i = pos + (international ? 1 : 0);
            const bool zero = at(i) == '0';
            if (international && zero)
                return;
            std::string sizes; // the length of each group, as a digit
            size_t digits = 0;
            bool area = false;       // an area code in parentheses has been read
            bool shortGroup = false; // a group of one digit after the first
            char separator = ' ';
            while (true)
            {
                const bool parenthesis = at(i) == '(';
                // Before the area code stands the country code or, without one, at most a single digit.
                if (parenthesis && (international ? sizes.size() != 1 : !sizes.empty() && sizes != "1"))
                    return;
                const size_t from = i + (parenthesis ? 1 : 0);
                i = from;
                while (digitAt(i) && i - from <= kMostDigits)
                    ++i;
                const size_t size = i - from;
                digits += size;
                if (size == 0 || digits > kMostDigits)
                    return;
                if (parenthesis)
                {
                    if (size > 5 || (size < 2 && !international) || at(i) != ')')
                        return;
                    ++i;
                    area = true;
                }
                else
                    shortGroup = shortGroup || (size == 1 && !sizes.empty());
                sizes += size < 10 ? static_cast<char>('0' + size) : '9';
                if (!parenthesis && phoneShape(sizes, digits, international, area, zero, shortGroup))
                    lengths.push_back(i - pos);
                const char next = at(i);
                if ((next == ' ' || next == '-' || next == '.') && (separator == ' ' || next == separator) &&
                    (digitAt(i + 1) || at(i + 1) == '('))
                {
                    separator = next;
                    ++i;
                }
                else if (next != '(' && !(parenthesis && digitAt(i)))
                    return;
            }
        }

        static bool phoneShape(const std::string &sizes, size_t digits, bool international, bool area, bool zero, bool shortGroup)
        {
            if (international)
                return digits >= 7;
            if (area)
                return !shortGroup && digits >= 9 && digits <= 12;
            if (zero && sizes.size() > 1 && sizes[0] != '1' && !shortGroup && digits >= 9 &&
                (digits <= 11 || sizes == "48" || sizes == "444"))
                return true;
            for (const char *shape : {"344", "234", "244", "334", "1334", "13322", "55", "254"})
                if (sizes == shape)
                    return true;
            return false;
        }

        // Every end of the domain at [from, to) at which its last label is two or more letters.
        void findEmailEnds(size_t from, size_t to)
        {
            emailFrom_ = from;
            emailEnds_.clear();
            size_t letters = 0; // since the last dot, while nothing but letters followed it
            bool label = false;
            for (size_t i = from; i < to; ++i)
            {
                const auto c = static_cast<unsigned char>((*text_)[i]);
                if (c == '.')
                {
                    label = true;
                    letters = 0;
                }
                else if (!classLet(c))
                    label = false;
                else if (label && ++letters >= 2)
                    emailEnds_.push_back(i + 1);
            }
            std::reverse(emailEnds_.begin(), emailEnds_.end());
        }

        std::vector<size_t> presetLengths(RNode &node, size_t pos)
        {
            const std::string &text = *text_;
            size_t n = text.size();
            std::vector<size_t> results;

            switch (node.presetKind)
            {
            case PresetKind::Int:
            {
                size_t i = pos;
                if (i < n && (text[i] == '+' || text[i] == '-'))
                    ++i;
                size_t digitsStart = i;
                i = runEnd<classNum>(run_, i);
                if (i == digitsStart)
                    return results;
                // Backtrack over the digits only; a bare sign is not an integer.
                for (size_t len = i - pos; len > digitsStart - pos; --len)
                    results.push_back(len);
                break;
            }
            case PresetKind::Float:
            {
                size_t i = pos;
                if (i < n && (text[i] == '+' || text[i] == '-'))
                    ++i;
                size_t intStart = i;
                i = runEnd<classNum>(run_, i);
                if (i == intStart)
                    break;
                if (i >= n || text[i] != '.')
                    break;
                size_t fracStart = ++i;
                i = runEnd<classNum>(secondRun_, i);
                if (i == fracStart)
                    break;
                results.push_back(i - pos);
                break;
            }
            case PresetKind::Email:
            {
                const size_t at = runEnd<isLocalChar>(run_, pos);
                if (at == pos || at >= n || text[at] != '@')
                    break;
                const size_t domain = at + 1;
                if (emailFrom_ != domain)
                    findEmailEnds(domain, runEnd<isDomainChar>(secondRun_, domain));
                for (size_t end : emailEnds_)
                    results.push_back(end - pos);
                break;
            }
            case PresetKind::Phone:
                findPhoneEnds(pos, results);
                break;
            case PresetKind::Url:
            {
                const auto begins = [&](size_t from, const char *word)
                {
                    for (; *word; ++word, ++from)
                        if (from >= n || (ci_ ? ascii::lower(text[from]) : text[from]) != *word)
                            return false;
                    return true;
                };
                if (!begins(pos, "http"))
                    break;
                const size_t colon = pos + (begins(pos + 4, "s") ? 5 : 4);
                if (!begins(colon, "://"))
                    break;
                const size_t end = runEnd<isUrlChar>(run_, colon + 3);
                if (end > colon + 3)
                    results.push_back(end - pos);
                break;
            }
            }

            if (results.size() > 1)
            {
                std::sort(results.begin(), results.end(), std::greater<size_t>());
                results.erase(std::unique(results.begin(), results.end()), results.end());
            }
            return results;
        }

        bool matchPreset(RNode &node, size_t pos, const Cont &k)
        {
            for (size_t len : presetLengths(node, pos))
            {
                tick();
                if (k(pos + len))
                    return true;
            }
            return false;
        }

        // Whether one of eight bytes is `b`.
        static bool anyIs(uint64_t eight, unsigned char b)
        {
            constexpr uint64_t kOnes = 0x0101010101010101u, kHigh = 0x8080808080808080u;
            const uint64_t v = eight ^ (kOnes * b);
            return ((v - kOnes) & ~v & kHigh) != 0;
        }
        uint64_t eightAt(size_t at) const
        {
            uint64_t eight;
            std::memcpy(&eight, text_->data() + at, sizeof eight);
            return eight;
        }

        // The ASCII characters of a run that was scanned last, by what accepts them (`table`, or null for `[any]`). From every
        // place in it the run goes on to the same place, so matching that begins a repeat at each of them reads the text once.
        struct PlainRun
        {
            const RNode::ByteSet *table = nullptr;
            size_t from = 0, to = 0;
        };
        PlainRun plain_;

        // Where the ASCII characters that pass end, at `stop` at the latest.
        size_t plainRunEnd(const RNode::ByteSet *table, size_t pos, size_t stop)
        {
            if (plain_.table == table && pos >= plain_.from && pos < plain_.to)
                return std::min(plain_.to, stop);
            const std::string &text = *text_;
            size_t at = pos;
            if (!table)
                while (stop - at >= 8 && (eightAt(at) & 0x8080808080808080u) == 0 && !anyIs(eightAt(at), '\n'))
                    at += 8;
            while (at < stop)
            {
                const auto b = static_cast<unsigned char>(text[at]);
                if (b >= 0x80 || (table ? !table->has(b) : b == '\n'))
                    break;
                ++at;
            }
            if (at - pos > 16 && (at < stop || stop == text.size()))
                plain_ = PlainRun{table, pos, at};
            return at;
        }

        // The last place from `from` down to `to` where the next byte is one of `follow`, or npos.
        size_t lastFollowed(const RNode &node, size_t from, size_t to) const
        {
            const std::string &text = *text_;
            const RNode::ByteSet &follow = node.follow[ci_ ? 1 : 0];
            if (from == text.size() && from-- == to)
                return std::string::npos;
            if (const int only = node.onlyFollow[ci_ ? 1 : 0]; only >= 0)
                while (from - to >= 8 && !anyIs(eightAt(from - 7), static_cast<unsigned char>(only)))
                    from -= 8;
            for (;; --from)
            {
                if (follow.has(static_cast<unsigned char>(text[from])))
                    return from;
                if (from == to)
                    return std::string::npos;
            }
        }

        // A repeat of a single character test, such as [any]*, [num]+ or x2~5: the ends of 1, 2, 3, ... characters are
        // found by a scan, and the rest of the match is tried from them, the most first for a greedy repeat and the
        // fewest first for a lazy one. That is the order the general path below takes, without recursing once for each
        // character, so a run can be as long as the text instead of as long as the recursion budget.
        bool matchCharRun(RNode &node, size_t pos, const Cont &k)
        {
            const RNode &test = *node.child;
            const size_t least = static_cast<size_t>(node.minCount);
            const size_t most = node.maxCount < 0 ? std::string::npos : static_cast<size_t>(node.maxCount);
            // Where what follows must begin with a byte that is not the next one, the rest is not tried.
            const RNode::ByteSet *follow = node.hasFollow ? &node.follow[ci_ ? 1 : 0] : nullptr;
            const std::string &text = *text_;
            const auto mayFollow = [&](size_t at)
            { return !follow || (at < text.size() && follow->has(static_cast<unsigned char>(text[at]))); };
            // A single character, which the parser makes a repeat of exactly one.
            if (most == 1 && least == 1)
            {
                const size_t end = charTestEnd(test, pos);
                if (end == std::string::npos)
                    return false;
                countTime();
                return mayFollow(end) && k(end);
            }
            if (node.lazy)
            {
                size_t count = 0, at = pos;
                while (true)
                {
                    if (count >= least && mayFollow(at) && k(at))
                        return true;
                    if (count == most)
                        return false;
                    const size_t next = charTestEnd(test, at);
                    if (next == std::string::npos)
                        return false;
                    at = next;
                    ++count;
                    countTime();
                }
            }
            // The first `single` characters took one byte each, so the end of the c-th of them is pos + c; where
            // each character after those ends is kept.
            size_t count = 0, at = pos, single = 0;
            // ASCII is read here a byte at a time from the test's table; the first byte that is not ASCII, or that the
            // test refuses, is left to the general loop below.
            const RNode::ByteSet *table = test.hasBytes ? &test.bytes[ci_ ? 1 : 0] : nullptr;
            if (table || test.isAnyCodepoint)
            {
                at = plainRunEnd(table, pos, text.size() - pos > most ? pos + most : text.size());
                count = single = at - pos;
                countTime(count);
            }
            std::vector<size_t> ends;
            while (count != most)
            {
                const size_t next = charTestEnd(test, at);
                if (next == std::string::npos)
                    break;
                if (single == count && next == at + 1)
                    ++single;
                else
                    ends.push_back(next);
                at = next;
                ++count;
                countTime();
            }
            for (size_t c = count; c > single && c >= least; --c)
                if (mayFollow(ends[c - single - 1]) && k(ends[c - single - 1]))
                    return true;
            const size_t shortest = pos + least;
            for (size_t end = pos + std::min(count, single); end >= shortest; --end)
            {
                if (follow && (end = lastFollowed(node, end, shortest)) == std::string::npos)
                    return false;
                if (k(end))
                    return true;
                if (end == shortest)
                    break;
            }
            return false;
        }

        bool matchQuantified(RNode &node, size_t pos, int count, const Cont &k)
        {
            if (count == 0 && node.child->kind == RNodeKind::CharTest)
                return matchCharRun(node, pos, k);
            tick();
            bool canStop = count >= node.minCount;
            bool canContinue = (node.maxCount < 0) || (count < node.maxCount);

            auto tryStop = [&]() -> bool
            { return canStop && k(pos); };

            auto tryContinue = [&]() -> bool
            {
                if (!canContinue)
                    return false;
                return matchNode(*node.child, pos, [this, &node, pos, count, &k](size_t newPos)
                                 {
                    // Zero-width guard: a child that consumed nothing must not recurse forever.
                    if (newPos == pos && count >= node.minCount)
                        return false;
                    return matchQuantified(node, newPos, count + 1, k); });
            };

            if (node.lazy)
            {
                if (tryStop())
                    return true;
                return tryContinue();
            }
            else
            {
                if (tryContinue())
                    return true;
                return tryStop();
            }
        }
    };

}
