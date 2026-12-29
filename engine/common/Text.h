#pragma once

// What the engine does with text below the level of the language: ASCII letter tests and case (`ascii`), UTF-8
// (`utf8`), the shared storage of a string value (`StrData`), reading and writing a number (`numtext`), the case of
// letters beyond ASCII (`letters`), and the width of a character on a terminal (`width`).

#include "Attributes.h"
#include "Ref.h"
#include <algorithm>
#include <chrono>
#include <random>
#include <new>
#include <string>
#include <string_view>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

namespace cuff::ascii
{

    // The C library's toupper, tolower and isalnum follow the locale of the process, which a program that hosts the
    // engine may have set: in a Turkish locale toupper('i') is not 'I', and in a Latin-1 locale isalnum() is true for
    // bytes that are part of a UTF-8 character. What the engine means by these is ASCII, in every locale.

    inline bool isDigit(unsigned char c)
    {
        return c >= '0' && c <= '9';
    }

    inline bool isLetter(unsigned char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    inline bool isLetterOrDigit(unsigned char c)
    {
        return isLetter(c) || isDigit(c);
    }

    inline char upper(char c)
    {
        return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    }

    inline char lower(char c)
    {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

}

namespace cuff::utf8
{

    // A stray continuation or invalid lead byte counts as one character, so scanning always advances.
    inline size_t seqLen(unsigned char c)
    {
        if ((c & 0x80) == 0x00) return 1;
        if ((c & 0xE0) == 0xC0) return 2;
        if ((c & 0xF0) == 0xE0) return 3;
        if ((c & 0xF8) == 0xF0) return 4;
        return 1;
    }

    // The first byte of a character beyond ASCII.
    inline unsigned char leadByte(char32_t c)
    {
        return static_cast<unsigned char>(c < 0x800 ? 0xC0 | (c >> 6) : c < 0x10000 ? 0xE0 | (c >> 12) : 0xF0 | (c >> 18));
    }

    inline size_t length(const char *s, size_t n)
    {
        size_t count = 0;
        size_t i = 0;
        while (i < n)
        {
            i += seqLen(static_cast<unsigned char>(s[i]));
            ++count;
        }
        return count;
    }

    inline size_t length(const std::string &s) { return length(s.data(), s.size()); }

    // `s` when it has at most `max` characters (max > 3), otherwise its first max - 3 and "...". Only the part kept is
    // read, so quoting a value in a message costs the same however long the value is.
    CUFF_COLD inline std::string clip(const std::string &s, size_t max)
    {
        size_t keep = 0;
        size_t off = 0;
        for (size_t n = 0; n < max; ++n)
        {
            if (off >= s.size())
                return s;
            if (n == max - 3)
                keep = off;
            off += seqLen(static_cast<unsigned char>(s[off]));
        }
        if (off >= s.size())
            return s;
        return s.substr(0, keep) + "...";
    }

    // The whole character that begins at s[i], for a message that names it.
    CUFF_COLD inline std::string charAt(const std::string &s, size_t i) { return s.substr(i, seqLen(static_cast<unsigned char>(s[i]))); }

    // How many characters of a value a message quotes.
    constexpr size_t kQuotedChars = 100;
    CUFF_COLD inline std::string quoted(const std::string &s) { return '"' + clip(s, kQuotedChars) + '"'; }

    // Decodes the code point starting at s[i] and advances i past it (always by at least one byte, so a
    // scan over damaged text still ends). A malformed sequence yields U+FFFD for its first byte.
    inline char32_t decode(const std::string &s, size_t &i)
    {
        const unsigned char lead = static_cast<unsigned char>(s[i]);
        const size_t len = seqLen(lead);
        if (len == 1 || i + len > s.size())
        {
            ++i;
            return lead < 0x80 ? static_cast<char32_t>(lead) : U'\uFFFD';
        }
        char32_t cp = lead & (0xFFu >> (len + 1));
        for (size_t k = 1; k < len; ++k)
        {
            const unsigned char b = static_cast<unsigned char>(s[i + k]);
            if ((b & 0xC0) != 0x80)
            {
                ++i;
                return U'\uFFFD';
            }
            cp = (cp << 6) | (b & 0x3F);
        }
        i += len;
        return cp;
    }

}

namespace cuff::texthash
{

    // The hash of a text that a map or a set keeps as a key. std::hash is the same function in every process (MurmurHash
    // in libstdc++, FNV-1a in Microsoft's library), so a program that reads keys from outside, through from_json or
    // csv_parse_records, could be handed thousands of keys that all land in one place of the table and make each
    // insertion search them all. This is SipHash-1-3, keyed once per process with random bits: what a key's place will
    // be cannot be worked out beforehand. It is used only for places in tables; no order a program sees depends on it.
    struct Key
    {
        uint64_t k0, k1;
    };

    inline uint64_t mix64(uint64_t x)
    {
        x ^= x >> 30;
        x *= 0xBF58476D1CE4E5B9ULL;
        x ^= x >> 27;
        x *= 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    // From the system's source of random bits, with the clock and an address (which moves from run to run where
    // addresses are randomized) mixed in, so that a platform whose random_device is weak or fails still differs.
    inline Key makeKey()
    {
        uint64_t a = 0, b = 0;
        try
        {
            std::random_device rd;
            a = (static_cast<uint64_t>(rd()) << 32) ^ rd();
            b = (static_cast<uint64_t>(rd()) << 32) ^ rd();
        }
        catch (...)
        {
        }
        static const char anchor = 0;
        const uint64_t t = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
        const uint64_t where = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&anchor));
        return {mix64(a ^ t), mix64(b ^ where ^ mix64(t))};
    }

    inline const Key &key()
    {
        static const Key k = makeKey();
        return k;
    }

    inline uint64_t rotl(uint64_t x, int b) { return (x << b) | (x >> (64 - b)); }

    inline uint64_t sip13(const char *p, size_t n)
    {
        const Key &k = key();
        uint64_t v0 = k.k0 ^ 0x736F6D6570736575ULL, v1 = k.k1 ^ 0x646F72616E646F6DULL;
        uint64_t v2 = k.k0 ^ 0x6C7967656E657261ULL, v3 = k.k1 ^ 0x7465646279746573ULL;
        auto round = [&]
        {
            v0 += v1, v1 = rotl(v1, 13), v1 ^= v0, v0 = rotl(v0, 32);
            v2 += v3, v3 = rotl(v3, 16), v3 ^= v2;
            v0 += v3, v3 = rotl(v3, 21), v3 ^= v0;
            v2 += v1, v1 = rotl(v1, 17), v1 ^= v2, v2 = rotl(v2, 32);
        };
        const auto *s = reinterpret_cast<const unsigned char *>(p);
        const size_t whole = n & ~static_cast<size_t>(7);
        for (size_t i = 0; i < whole; i += 8)
        {
            uint64_t m = 0;
            for (int b = 7; b >= 0; --b)
                m = (m << 8) | s[i + static_cast<size_t>(b)]; // little-endian on every machine
            v3 ^= m;
            round();
            v0 ^= m;
        }
        uint64_t last = static_cast<uint64_t>(n) << 56;
        for (size_t i = whole; i < n; ++i)
            last |= static_cast<uint64_t>(s[i]) << (8 * (i - whole));
        v3 ^= last;
        round();
        v0 ^= last;
        v2 ^= 0xFF;
        round();
        round();
        round();
        return v0 ^ v1 ^ v2 ^ v3;
    }

    inline uint32_t of(const char *p, size_t n) { return static_cast<uint32_t>(sip13(p, n)); }
    inline uint32_t of(const std::string &s) { return of(s.data(), s.size()); }

    // For a standard unordered container whose keys come from a program.
    struct Hasher
    {
        size_t operator()(const std::string &s) const { return static_cast<size_t>(sip13(s.data(), s.size())); }
        size_t operator()(std::string_view s) const { return static_cast<size_t>(sip13(s.data(), s.size())); }
    };

}

namespace cuff
{

    class StrData : public Counted
    {
    public:
        explicit StrData(std::string s) : text_(std::move(s)) {}
        StrData(const StrData &) = delete;
        StrData &operator=(const StrData &) = delete;
        ~StrData()
        {
            if (indexed_)
                delete[] index_;
        }

        const std::string &text() const { return text_; }

        // Adds `more` at the end. Only for a text that one value alone holds, which nothing else can have seen: the
        // engine checks that before it calls this (Interpreter::binarySlow). The number of characters is carried on, so
        // a loop that adds to a text and asks for its length does not count it all again each time. Only when the text
        // ends in the middle of a character, whose missing bytes may come now, is what was remembered forgotten.
        void append(const std::string &more)
        {
            const size_t before = text_.size();
            const bool stillAscii = asciiState_ == 1 && isAscii(more.data(), more.size());
            const bool whole = asciiState_ == 1 || endsWhole();
            const size_t known = asciiState_ == 1 ? before : cpCount_;
            const size_t count = whole && !stillAscii && known < kUnknown ? known + utf8::length(more) : kUnknown;
            text_ += more;
            hashKnown_ = false;
            if (stillAscii)
                return;
            if (asciiState_ == 1)
                asciiState_ = 0;
            cpCount_ = count < kUnknown ? static_cast<uint32_t>(count) : kUnknown;
            if (indexed_)
            {
                uint32_t *const old = index_;
                const uint32_t cp = old[0], byte = old[1];
                delete[] old;
                indexed_ = false;
                cursor_[0] = cp;
                cursor_[1] = byte;
            }
            if (!whole)
                cursor_[0] = cursor_[1] = 0;
        }

        bool ascii() const
        {
            if (asciiState_ < 0)
                asciiState_ = scanAscii() ? 1 : 0;
            return asciiState_ == 1;
        }

        size_t codepoints() const
        {
            if (ascii())
                return text_.size();
            if (cpCount_ != kUnknown)
                return cpCount_;
            const size_t n = utf8::length(text_);
            if (n < kUnknown)
                cpCount_ = static_cast<uint32_t>(n);
            return n;
        }

        size_t offsetOf(size_t cp) const
        {
            if (ascii())
                return cp < text_.size() ? cp : text_.size();
            // From the place found last, or from the start. Going back in a long text (overlapping slices, a loop from the
            // end) would count from its start every time, so the first such step makes an index of every kStep-th
            // character, and no place is then more than kStep steps away.
            if (!indexed_ && cp < cursor_[0] && cp > kStep)
                makeIndex();
            uint32_t *const last = indexed_ ? index_ : cursor_;
            size_t idx = 0, off = 0;
            if (last[0] <= cp)
            {
                idx = last[0];
                off = last[1];
            }
            if (indexed_)
            {
                const size_t mark = (cp < cpCount_ ? cp : cpCount_) / kStep;
                if (mark * kStep > idx)
                {
                    idx = mark * kStep;
                    off = index_[1 + mark];
                }
            }
            const size_t n = text_.size();
            while (idx < cp && off < n)
            {
                off += utf8::seqLen(static_cast<unsigned char>(text_[off]));
                if (off > n)
                    off = n;
                ++idx;
            }
            // What is remembered is 32 bits wide, which every string the language can make fits (limits::
            // kMaxStringBytes); a longer one, from a host, is counted again from its start each time.
            if (off < kUnknown)
            {
                last[0] = static_cast<uint32_t>(idx);
                last[1] = static_cast<uint32_t>(off);
            }
            return off;
        }

        // The hash a map uses for this text as a key, worked out once: a key that is looked up again and again, such as
        // a literal, is hashed the first time only.
        uint32_t hash() const
        {
            if (!hashKnown_)
            {
                hash_ = texthash::of(text_);
                hashKnown_ = true;
            }
            return hash_;
        }

    private:
        static constexpr uint32_t kUnknown = static_cast<uint32_t>(-1);

        static constexpr size_t kStep = 64;

        std::string text_;
        // The place offsetOf() found last, as a character and its byte; or, for a text that has an index (`indexed_`),
        // an array that starts with those two and goes on with the byte of character 64, 128, 192 and so on.
        union
        {
            mutable uint32_t cursor_[2] = {0, 0};
            mutable uint32_t *index_;
        };
        mutable uint32_t hash_ = 0;
        mutable uint32_t cpCount_ = kUnknown;
        mutable bool hashKnown_ = false;
        mutable bool indexed_ = false;
        mutable int8_t asciiState_ = -1;

        // Without memory for an index, or for a text too long for 32 bits, the text is counted through instead.
        void makeIndex() const
        {
            const size_t count = codepoints();
            if (text_.size() >= kUnknown)
                return;
            uint32_t *const made = new (std::nothrow) uint32_t[2 + count / kStep];
            if (!made)
                return;
            made[0] = cursor_[0];
            made[1] = cursor_[1];
            size_t off = 0;
            for (size_t cp = 0; cp < count; ++cp)
            {
                if (cp != 0 && cp % kStep == 0)
                    made[1 + cp / kStep] = static_cast<uint32_t>(off);
                off += utf8::seqLen(static_cast<unsigned char>(text_[off]));
            }
            if (count != 0 && count % kStep == 0)
                made[1 + count / kStep] = static_cast<uint32_t>(text_.size());
            index_ = made;
            indexed_ = true;
        }

        // False when one of the last bytes starts a character that the text ends inside of.
        bool endsWhole() const
        {
            const size_t n = text_.size();
            for (size_t back = 1; back <= 3 && back <= n; ++back)
                if (utf8::seqLen(static_cast<unsigned char>(text_[n - back])) > back)
                    return false;
            return true;
        }

        bool scanAscii() const { return isAscii(text_.data(), text_.size()); }

        static bool isAscii(const char *p, size_t n)
        {
            size_t i = 0;
            for (; i + 8 <= n; i += 8)
            {
                uint64_t w;
                std::memcpy(&w, p + i, 8);
                if (w & 0x8080808080808080ULL)
                    return false;
            }
            for (; i < n; ++i)
                if (static_cast<unsigned char>(p[i]) & 0x80)
                    return false;
            return true;
        }
    };

}

namespace cuff::numtext
{

    // strtod and printf read and write the decimal point of the C library's current locale, and a program that hosts
    // the engine may have chosen one that writes it as ',' (setlocale(LC_ALL, "") does, on a machine set to German).
    // A number in CuffScript is written with '.' in every place: source, to_number, JSON and output. These two read and
    // write it so, whatever the locale is, and cost nothing extra where the locale already uses '.'.

    inline bool isNumberChar(char c)
    {
        return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == 'e' || c == 'E' || c == '.';
    }

    // The most significant digits that a number halfway between two doubles has.
    constexpr size_t kDecidingDigits = 768;

    // The same number in as many digits as decide which double it is. strtod compares every digit it is given, at a cost
    // that grows with the square of their number (or leaves out those after the 768th, in the C library of Visual C++), and
    // takes an exponent of five digits for an infinite one, whatever the digits before it make up for.
    CUFF_NOINLINE inline std::string shortened(const std::string &text)
    {
        std::string out;
        size_t i = 0, kept = 0;
        if (text[0] == '-' || text[0] == '+')
            out += text[i++];
        long long exponent = 0;
        bool fraction = false, more = false;
        for (; i < text.size() && text[i] != 'e' && text[i] != 'E'; ++i)
        {
            const char c = text[i];
            if (c == '.')
            {
                fraction = true;
                continue;
            }
            const bool keep = kept < kDecidingDigits;
            if (keep && (kept || c != '0'))
            {
                out += c;
                ++kept;
            }
            more = more || (!keep && c != '0');
            exponent += keep ? (fraction ? -1 : 0) : (fraction ? 0 : 1);
        }
        if (kept == 0)
            out += '0';
        else if (more && (out.back() == '0' || out.back() == '5'))
            ++out.back(); // the last digit of a number halfway is one of these two: what follows makes this one larger
        if (i < text.size())
        {
            const bool negative = text[++i] == '-';
            if (negative || text[i] == '+')
                ++i;
            long long written = 0;
            for (; i < text.size(); ++i)
                written = std::min(written * 10 + (text[i] - '0'), 1000000000000LL);
            exponent += negative ? -written : written;
        }
        return out + 'e' + std::to_string(std::clamp(exponent, -9999LL, 9999LL));
    }

    // The powers of ten that are doubles exactly. A whole number below 2^53 divided by one is rounded once, so the quotient
    // is the double nearest to the decimal number: the one that reading it gives.
    inline constexpr double kTens[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                       1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

    // parse() for a number of at most 15 digits without an exponent, which is what nearly all are. False for any other.
    inline bool parseShort(const std::string &text, double &out)
    {
        size_t i = !text.empty() && (text[0] == '-' || text[0] == '+') ? 1 : 0;
        if (text.size() - i > 16)
            return false;
        long long digits = 0;
        size_t count = 0, decimals = 0;
        bool fraction = false;
        for (; i < text.size(); ++i)
        {
            const char c = text[i];
            if (c >= '0' && c <= '9')
            {
                digits = digits * 10 + (c - '0');
                ++count;
                decimals += fraction ? 1 : 0;
            }
            else if (c == '.' && !fraction)
                fraction = true;
            else
                return false;
        }
        if (count == 0 || count > 15)
            return false;
        const double d = static_cast<double>(digits) / kTens[decimals];
        out = text[0] == '-' ? -d : d;
        return true;
    }

    // A whole number in digits alone: false when there are none, for a sign, a space or anything else, and past `most`.
    inline bool readCount(std::string_view text, uint64_t most, uint64_t &out)
    {
        uint64_t n = 0;
        for (const char c : text)
        {
            const uint64_t digit = static_cast<uint64_t>(c - '0');
            if (!ascii::isDigit(static_cast<unsigned char>(c)) || digit > most || n > (most - digit) / 10)
                return false;
            n = n * 10 + digit;
        }
        if (!text.empty())
            out = n;
        return !text.empty();
    }

    // The value of `written`, which the caller has already checked to be [sign] digits [. [digits]] [e [sign] digits].
    // errno is what strtod left in it, so a caller can tell a value too large for a double (ERANGE).
    inline double parse(const std::string &written)
    {
        if (double d = 0; parseShort(written, d))
        {
            errno = 0;
            return d;
        }
        std::string brief;
        if (written.size() > kDecidingDigits)
            brief = shortened(written);
        const std::string &text = brief.empty() ? written : brief;
        errno = 0;
        char *end = nullptr;
        const double d = std::strtod(text.c_str(), &end);
        if (end == text.c_str() + text.size())
            return d;
        // strtod stopped at the '.', so the locale writes the point some other way. printf says which way.
        char probe[16];
        const int n = std::snprintf(probe, sizeof probe, "%.1f", 0.5);
        if (n < 3 || static_cast<size_t>(n) >= sizeof probe)
            return d;
        const std::string point(probe + 1, static_cast<size_t>(n - 2));
        std::string local = text;
        const size_t dot = local.find('.');
        if (dot == std::string::npos)
            return d;
        local.replace(dot, 1, point);
        errno = 0;
        return std::strtod(local.c_str(), nullptr);
    }

    // printf's "%.<precision>g" of a finite `d` with '.' as the decimal point, into `buf` (40 bytes is always enough).
    // Returns the length of the text. (std::to_chars writes the same text faster, but it brings libstdc++'s tables for
    // it into a static build: a quarter of a megabyte on Windows.)
    inline size_t formatG(char *buf, size_t size, double d, int precision)
    {
        int n = std::snprintf(buf, size, "%.*g", precision, d);
        if (n <= 0 || static_cast<size_t>(n) >= size)
            return 0;
        size_t len = static_cast<size_t>(n);
        for (size_t i = 0; i < len; ++i)
        {
            if (isNumberChar(buf[i]))
                continue;
            // The locale's decimal point, which may take more than one byte: it becomes '.'.
            size_t j = i + 1;
            while (j < len && !isNumberChar(buf[j]))
                ++j;
            buf[i] = '.';
            std::memmove(buf + i + 1, buf + j, len - j);
            len -= j - i - 1;
            buf[len] = '\0';
            break;
        }
        return len;
    }

    // The text of `d` in "%.<precision>g" for a precision of 15 to 17, worked out with whole numbers, which is many times
    // faster than printf. 0 for a number that it leaves to printf: one that is written with an exponent, and one that is
    // exactly halfway between two texts, where C libraries differ.
    inline size_t formatPlain(char *buf, double d, int precision)
    {
        static constexpr uint64_t kWholeTens[] = {1ull,
                                                  10ull,
                                                  100ull,
                                                  1000ull,
                                                  10000ull,
                                                  100000ull,
                                                  1000000ull,
                                                  10000000ull,
                                                  100000000ull,
                                                  1000000000ull,
                                                  10000000000ull,
                                                  100000000000ull,
                                                  1000000000000ull,
                                                  10000000000000ull,
                                                  100000000000000ull,
                                                  1000000000000000ull,
                                                  10000000000000000ull,
                                                  100000000000000000ull,
                                                  1000000000000000000ull,
                                                  10000000000000000000ull};
        const double size = d < 0 ? -d : d;
        if (!(size >= 1e-4 && size < 1e14))
            return 0;
        // The digits before the point; 0, -1 and so on for a number below 1, which begins with zeros. It has to be right
        // at once: worked out with a digit too few, the number would be rounded twice.
        int before = 1;
        if (size >= 1)
            while (size >= kTens[before])
                ++before;
        else
            before = size >= 1e-1 ? 0 : size >= 1e-2 ? -1 : size >= 1e-3 ? -2 : -3;
        // size = whole * 2^-shift, exactly, with whole < 2^53.
        uint64_t whole;
        std::memcpy(&whole, &size, sizeof whole);
        const int shift = 1075 - static_cast<int>(whole >> 52);
        whole = (whole & ((uint64_t(1) << 52) - 1)) | (uint64_t(1) << 52);
        for (;;)
        {
            const int decimals = precision - before;
            if (decimals < 0 || decimals > 19 || shift <= 0 || shift > 117)
                return 0;
            // whole * 10^decimals, in two halves of 64 bits; its last `shift` bits are what is left over.
            const uint64_t ten = kWholeTens[decimals];
            const uint64_t low = (whole & 0xFFFFFFFFu) * (ten & 0xFFFFFFFFu);
            const uint64_t mid = (whole >> 32) * (ten & 0xFFFFFFFFu) + (low >> 32);
            const uint64_t mid2 = (whole & 0xFFFFFFFFu) * (ten >> 32) + (mid & 0xFFFFFFFFu);
            const uint64_t high = (whole >> 32) * (ten >> 32) + (mid >> 32) + (mid2 >> 32);
            const uint64_t bottom = (mid2 << 32) | (low & 0xFFFFFFFFu);
            uint64_t digits, rest, half;
            bool more = false; // something is left over below what `rest` holds
            if (shift < 64)
            {
                if ((high >> shift) != 0)
                    return 0;
                digits = (high << (64 - shift)) | (bottom >> shift);
                rest = bottom & ((uint64_t(1) << shift) - 1);
                half = uint64_t(1) << (shift - 1);
            }
            else if (shift == 64)
            {
                digits = high;
                rest = bottom;
                half = uint64_t(1) << 63;
            }
            else
            {
                digits = high >> (shift - 64);
                rest = high & ((uint64_t(1) << (shift - 64)) - 1);
                half = uint64_t(1) << (shift - 65);
                more = bottom != 0;
            }
            if (rest == half && !more)
                return 0;
            if (rest >= half)
                ++digits;
            if (digits >= kWholeTens[precision])
            {
                ++before; // rounded up to the next power of ten
                continue;
            }
            int left = precision;
            while (digits % 10 == 0)
            {
                digits /= 10;
                --left;
            }
            size_t len = 0;
            if (d < 0)
                buf[len++] = '-';
            if (before <= 0)
            {
                buf[len++] = '0';
                buf[len++] = '.';
                for (int zero = before; zero < 0; ++zero)
                    buf[len++] = '0';
            }
            // The digits from the last one back, with the point among them where it belongs.
            const bool point = before > 0 && left > before;
            for (int zero = left; zero < before; ++zero)
                buf[len + static_cast<size_t>(zero)] = '0';
            size_t at = len + static_cast<size_t>(left) + (point ? 1 : 0);
            len += static_cast<size_t>(std::max(left, before)) + (point ? 1 : 0);
            for (int k = left; k > 0; --k)
            {
                buf[--at] = static_cast<char>('0' + digits % 10);
                digits /= 10;
                if (point && k - 1 == before)
                    buf[--at] = '.';
            }
            return len;
        }
    }

    inline size_t format15g(char *buf, size_t size, double d)
    {
        const size_t n = formatPlain(buf, d, 15);
        return n ? n : formatG(buf, size, d, 15);
    }

    // The fewest significant digits, up to the 17 that always suffice, that read back as the same double: what JSON is
    // written with, so that a number survives being written and read again.
    inline size_t formatExact(char *buf, size_t size, double d)
    {
        for (int precision = 15; precision <= 16; ++precision)
        {
            size_t len = formatPlain(buf, d, precision);
            if (len == 0)
                len = formatG(buf, size, d, precision);
            if (len == 0)
                return 0;
            if (double back = 0; precision == 15 && parseShort(std::string(buf, len), back))
            {
                if (back == d)
                    return len;
                continue;
            }
            buf[len] = '\0';
            // Read where it is written; only a locale that writes the point otherwise needs parse()'s copy.
            char *end = nullptr;
            const double back = std::strtod(buf, &end);
            if (end == buf + len ? back == d : parse(std::string(buf, len)) == d)
                return len;
        }
        const size_t len = formatPlain(buf, d, 17);
        return len ? len : formatG(buf, size, d, 17);
    }

}

// The case of letters beyond ASCII, one character to one character: the simple case mappings of Unicode 17. The tables
// were generated from the data of ICU 78.
namespace cuff::letters
{
    // The letters lo, lo + step, ... lo + span, whose other case is `delta` further on. A step is 1 or 2.
    struct CaseRun
    {
        char32_t lo;
        uint16_t span, step;
        int32_t delta;
    };

    // Each table is in order and ends with a run that no character is beyond.
    inline constexpr CaseRun kUpper[] = {
        {0xB5,0,1,743}, {0xE0,22,1,-32}, {0xF8,6,1,-32}, {0xFF,0,1,121}, {0x101,46,2,-1}, {0x131,0,1,-232},
        {0x133,4,2,-1}, {0x13A,14,2,-1}, {0x14B,44,2,-1}, {0x17A,4,2,-1}, {0x17F,0,1,-300}, {0x180,0,1,195},
        {0x183,2,2,-1}, {0x188,0,1,-1}, {0x18C,0,1,-1}, {0x192,0,1,-1}, {0x195,0,1,97}, {0x199,0,1,-1},
        {0x19A,0,1,163}, {0x19B,0,1,42561}, {0x19E,0,1,130}, {0x1A1,4,2,-1}, {0x1A8,0,1,-1}, {0x1AD,0,1,-1},
        {0x1B0,0,1,-1}, {0x1B4,2,2,-1}, {0x1B9,0,1,-1}, {0x1BD,0,1,-1}, {0x1BF,0,1,56}, {0x1C5,0,1,-1},
        {0x1C6,0,1,-2}, {0x1C8,0,1,-1}, {0x1C9,0,1,-2}, {0x1CB,0,1,-1}, {0x1CC,0,1,-2}, {0x1CE,14,2,-1},
        {0x1DD,0,1,-79}, {0x1DF,16,2,-1}, {0x1F2,0,1,-1}, {0x1F3,0,1,-2}, {0x1F5,0,1,-1}, {0x1F9,38,2,-1},
        {0x223,16,2,-1}, {0x23C,0,1,-1}, {0x23F,1,1,10815}, {0x242,0,1,-1}, {0x247,8,2,-1}, {0x250,0,1,10783},
        {0x251,0,1,10780}, {0x252,0,1,10782}, {0x253,0,1,-210}, {0x254,0,1,-206}, {0x256,1,1,-205}, {0x259,0,1,-202},
        {0x25B,0,1,-203}, {0x25C,0,1,42319}, {0x260,0,1,-205}, {0x261,0,1,42315}, {0x263,0,1,-207}, {0x264,0,1,42343},
        {0x265,0,1,42280}, {0x266,0,1,42308}, {0x268,0,1,-209}, {0x269,0,1,-211}, {0x26A,0,1,42308},
        {0x26B,0,1,10743}, {0x26C,0,1,42305}, {0x26F,0,1,-211}, {0x271,0,1,10749}, {0x272,0,1,-213}, {0x275,0,1,-214},
        {0x27D,0,1,10727}, {0x280,0,1,-218}, {0x282,0,1,42307}, {0x283,0,1,-218}, {0x287,0,1,42282}, {0x288,0,1,-218},
        {0x289,0,1,-69}, {0x28A,1,1,-217}, {0x28C,0,1,-71}, {0x292,0,1,-219}, {0x29D,0,1,42261}, {0x29E,0,1,42258},
        {0x345,0,1,84}, {0x371,2,2,-1}, {0x377,0,1,-1}, {0x37B,2,1,130}, {0x3AC,0,1,-38}, {0x3AD,2,1,-37},
        {0x3B1,16,1,-32}, {0x3C2,0,1,-31}, {0x3C3,8,1,-32}, {0x3CC,0,1,-64}, {0x3CD,1,1,-63}, {0x3D0,0,1,-62},
        {0x3D1,0,1,-57}, {0x3D5,0,1,-47}, {0x3D6,0,1,-54}, {0x3D7,0,1,-8}, {0x3D9,22,2,-1}, {0x3F0,0,1,-86},
        {0x3F1,0,1,-80}, {0x3F2,0,1,7}, {0x3F3,0,1,-116}, {0x3F5,0,1,-96}, {0x3F8,0,1,-1}, {0x3FB,0,1,-1},
        {0x430,31,1,-32}, {0x450,15,1,-80}, {0x461,32,2,-1}, {0x48B,52,2,-1}, {0x4C2,12,2,-1}, {0x4CF,0,1,-15},
        {0x4D1,94,2,-1}, {0x561,37,1,-48}, {0x10D0,42,1,3008}, {0x10FD,2,1,3008}, {0x13F8,5,1,-8}, {0x1C80,0,1,-6254},
        {0x1C81,0,1,-6253}, {0x1C82,0,1,-6244}, {0x1C83,1,1,-6242}, {0x1C85,0,1,-6243}, {0x1C86,0,1,-6236},
        {0x1C87,0,1,-6181}, {0x1C88,0,1,35266}, {0x1C8A,0,1,-1}, {0x1D79,0,1,35332}, {0x1D7D,0,1,3814},
        {0x1D8E,0,1,35384}, {0x1E01,148,2,-1}, {0x1E9B,0,1,-59}, {0x1EA1,94,2,-1}, {0x1F00,7,1,8}, {0x1F10,5,1,8},
        {0x1F20,7,1,8}, {0x1F30,7,1,8}, {0x1F40,5,1,8}, {0x1F51,6,2,8}, {0x1F60,7,1,8}, {0x1F70,1,1,74},
        {0x1F72,3,1,86}, {0x1F76,1,1,100}, {0x1F78,1,1,128}, {0x1F7A,1,1,112}, {0x1F7C,1,1,126}, {0x1F80,7,1,8},
        {0x1F90,7,1,8}, {0x1FA0,7,1,8}, {0x1FB0,1,1,8}, {0x1FB3,0,1,9}, {0x1FBE,0,1,-7205}, {0x1FC3,0,1,9},
        {0x1FD0,1,1,8}, {0x1FE0,1,1,8}, {0x1FE5,0,1,7}, {0x1FF3,0,1,9}, {0x214E,0,1,-28}, {0x2170,15,1,-16},
        {0x2184,0,1,-1}, {0x24D0,25,1,-26}, {0x2C30,47,1,-48}, {0x2C61,0,1,-1}, {0x2C65,0,1,-10795},
        {0x2C66,0,1,-10792}, {0x2C68,4,2,-1}, {0x2C73,0,1,-1}, {0x2C76,0,1,-1}, {0x2C81,98,2,-1}, {0x2CEC,2,2,-1},
        {0x2CF3,0,1,-1}, {0x2D00,37,1,-7264}, {0x2D27,0,1,-7264}, {0x2D2D,0,1,-7264}, {0xA641,44,2,-1},
        {0xA681,26,2,-1}, {0xA723,12,2,-1}, {0xA733,60,2,-1}, {0xA77A,2,2,-1}, {0xA77F,8,2,-1}, {0xA78C,0,1,-1},
        {0xA791,2,2,-1}, {0xA794,0,1,48}, {0xA797,18,2,-1}, {0xA7B5,14,2,-1}, {0xA7C8,2,2,-1}, {0xA7CD,14,2,-1},
        {0xA7F6,0,1,-1}, {0xAB53,0,1,-928}, {0xAB70,79,1,-38864}, {0xFF41,25,1,-32}, {0x10428,39,1,-40},
        {0x104D8,35,1,-40}, {0x10597,10,1,-39}, {0x105A3,14,1,-39}, {0x105B3,6,1,-39}, {0x105BB,1,1,-39},
        {0x10CC0,50,1,-64}, {0x10D70,21,1,-32}, {0x118C0,31,1,-32}, {0x16E60,31,1,-32}, {0x16EBB,24,1,-27},
        {0x1E922,33,1,-34}, {0xFFFFFFFF,0,1,0},
    };

    inline constexpr CaseRun kLower[] = {
        {0xC0,22,1,32}, {0xD8,6,1,32}, {0x100,46,2,1}, {0x130,0,1,-199}, {0x132,4,2,1}, {0x139,14,2,1},
        {0x14A,44,2,1}, {0x178,0,1,-121}, {0x179,4,2,1}, {0x181,0,1,210}, {0x182,2,2,1}, {0x186,0,1,206},
        {0x187,0,1,1}, {0x189,1,1,205}, {0x18B,0,1,1}, {0x18E,0,1,79}, {0x18F,0,1,202}, {0x190,0,1,203},
        {0x191,0,1,1}, {0x193,0,1,205}, {0x194,0,1,207}, {0x196,0,1,211}, {0x197,0,1,209}, {0x198,0,1,1},
        {0x19C,0,1,211}, {0x19D,0,1,213}, {0x19F,0,1,214}, {0x1A0,4,2,1}, {0x1A6,0,1,218}, {0x1A7,0,1,1},
        {0x1A9,0,1,218}, {0x1AC,0,1,1}, {0x1AE,0,1,218}, {0x1AF,0,1,1}, {0x1B1,1,1,217}, {0x1B3,2,2,1},
        {0x1B7,0,1,219}, {0x1B8,0,1,1}, {0x1BC,0,1,1}, {0x1C4,0,1,2}, {0x1C5,0,1,1}, {0x1C7,0,1,2}, {0x1C8,0,1,1},
        {0x1CA,0,1,2}, {0x1CB,16,2,1}, {0x1DE,16,2,1}, {0x1F1,0,1,2}, {0x1F2,2,2,1}, {0x1F6,0,1,-97}, {0x1F7,0,1,-56},
        {0x1F8,38,2,1}, {0x220,0,1,-130}, {0x222,16,2,1}, {0x23A,0,1,10795}, {0x23B,0,1,1}, {0x23D,0,1,-163},
        {0x23E,0,1,10792}, {0x241,0,1,1}, {0x243,0,1,-195}, {0x244,0,1,69}, {0x245,0,1,71}, {0x246,8,2,1},
        {0x370,2,2,1}, {0x376,0,1,1}, {0x37F,0,1,116}, {0x386,0,1,38}, {0x388,2,1,37}, {0x38C,0,1,64}, {0x38E,1,1,63},
        {0x391,16,1,32}, {0x3A3,8,1,32}, {0x3CF,0,1,8}, {0x3D8,22,2,1}, {0x3F4,0,1,-60}, {0x3F7,0,1,1},
        {0x3F9,0,1,-7}, {0x3FA,0,1,1}, {0x3FD,2,1,-130}, {0x400,15,1,80}, {0x410,31,1,32}, {0x460,32,2,1},
        {0x48A,52,2,1}, {0x4C0,0,1,15}, {0x4C1,12,2,1}, {0x4D0,94,2,1}, {0x531,37,1,48}, {0x10A0,37,1,7264},
        {0x10C7,0,1,7264}, {0x10CD,0,1,7264}, {0x13A0,79,1,38864}, {0x13F0,5,1,8}, {0x1C89,0,1,1},
        {0x1C90,42,1,-3008}, {0x1CBD,2,1,-3008}, {0x1E00,148,2,1}, {0x1E9E,0,1,-7615}, {0x1EA0,94,2,1},
        {0x1F08,7,1,-8}, {0x1F18,5,1,-8}, {0x1F28,7,1,-8}, {0x1F38,7,1,-8}, {0x1F48,5,1,-8}, {0x1F59,6,2,-8},
        {0x1F68,7,1,-8}, {0x1F88,7,1,-8}, {0x1F98,7,1,-8}, {0x1FA8,7,1,-8}, {0x1FB8,1,1,-8}, {0x1FBA,1,1,-74},
        {0x1FBC,0,1,-9}, {0x1FC8,3,1,-86}, {0x1FCC,0,1,-9}, {0x1FD8,1,1,-8}, {0x1FDA,1,1,-100}, {0x1FE8,1,1,-8},
        {0x1FEA,1,1,-112}, {0x1FEC,0,1,-7}, {0x1FF8,1,1,-128}, {0x1FFA,1,1,-126}, {0x1FFC,0,1,-9}, {0x2126,0,1,-7517},
        {0x212A,0,1,-8383}, {0x212B,0,1,-8262}, {0x2132,0,1,28}, {0x2160,15,1,16}, {0x2183,0,1,1}, {0x24B6,25,1,26},
        {0x2C00,47,1,48}, {0x2C60,0,1,1}, {0x2C62,0,1,-10743}, {0x2C63,0,1,-3814}, {0x2C64,0,1,-10727},
        {0x2C67,4,2,1}, {0x2C6D,0,1,-10780}, {0x2C6E,0,1,-10749}, {0x2C6F,0,1,-10783}, {0x2C70,0,1,-10782},
        {0x2C72,0,1,1}, {0x2C75,0,1,1}, {0x2C7E,1,1,-10815}, {0x2C80,98,2,1}, {0x2CEB,2,2,1}, {0x2CF2,0,1,1},
        {0xA640,44,2,1}, {0xA680,26,2,1}, {0xA722,12,2,1}, {0xA732,60,2,1}, {0xA779,2,2,1}, {0xA77D,0,1,-35332},
        {0xA77E,8,2,1}, {0xA78B,0,1,1}, {0xA78D,0,1,-42280}, {0xA790,2,2,1}, {0xA796,18,2,1}, {0xA7AA,0,1,-42308},
        {0xA7AB,0,1,-42319}, {0xA7AC,0,1,-42315}, {0xA7AD,0,1,-42305}, {0xA7AE,0,1,-42308}, {0xA7B0,0,1,-42258},
        {0xA7B1,0,1,-42282}, {0xA7B2,0,1,-42261}, {0xA7B3,0,1,928}, {0xA7B4,14,2,1}, {0xA7C4,0,1,-48},
        {0xA7C5,0,1,-42307}, {0xA7C6,0,1,-35384}, {0xA7C7,2,2,1}, {0xA7CB,0,1,-42343}, {0xA7CC,14,2,1},
        {0xA7DC,0,1,-42561}, {0xA7F5,0,1,1}, {0xFF21,25,1,32}, {0x10400,39,1,40}, {0x104B0,35,1,40},
        {0x10570,10,1,39}, {0x1057C,14,1,39}, {0x1058C,6,1,39}, {0x10594,1,1,39}, {0x10C80,50,1,64},
        {0x10D50,21,1,32}, {0x118A0,31,1,32}, {0x16E40,31,1,32}, {0x16EA0,24,1,27}, {0x1E900,33,1,34},
        {0xFFFFFFFF,0,1,0},
    };

    // Small letters that are the same letter as another small one, by way of a capital they share, such as the final sigma.
    inline constexpr CaseRun kSameSmall[] = {
        {0xB5,0,1,775}, {0x345,0,1,116}, {0x3C2,0,1,1}, {0x3D0,0,1,-30}, {0x3D1,0,1,-25}, {0x3D5,0,1,-15},
        {0x3D6,0,1,-22}, {0x3F0,0,1,-54}, {0x3F1,0,1,-48}, {0x3F5,0,1,-64}, {0x1C80,0,1,-6222}, {0x1C81,0,1,-6221},
        {0x1C82,0,1,-6212}, {0x1C83,1,1,-6210}, {0x1C85,0,1,-6211}, {0x1C86,0,1,-6204}, {0x1C87,0,1,-6180},
        {0x1C88,0,1,35267}, {0x1E9B,0,1,-58}, {0x1FBE,0,1,-7173}, {0xFFFFFFFF,0,1,0},
    };

    // Reads one of the tables. It keeps the place it found last, which with the gap before it answers for most of a text
    // in one script.
    class CaseTable
    {
    public:
        template <size_t N>
        explicit CaseTable(const CaseRun (&runs)[N]) : runs_(runs), size_(N) {}

        char32_t operator()(char32_t c)
        {
            if (c > last(at_) || (at_ != 0 && c <= last(at_ - 1)))
                find(c);
            const CaseRun &r = runs_[at_];
            return c >= r.lo && ((c - r.lo) & (r.step - 1u)) == 0 ? c + static_cast<char32_t>(r.delta) : c;
        }

    private:
        const CaseRun *runs_;
        size_t size_;
        size_t at_ = 0; // the first run that does not end before the character

        char32_t last(size_t i) const { return runs_[i].lo + runs_[i].span; }

        void find(char32_t c)
        {
            size_t lo = 0, hi = size_ - 1;
            while (lo < hi)
            {
                const size_t mid = (lo + hi) / 2;
                if (last(mid) < c)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            at_ = lo;
        }
    };

    // The form that every case of a letter beyond ASCII shares. A letter whose other case is an English one (the Kelvin
    // sign, the long s, the Turkish dotless i) is its own: a set such as [a-z] with case ignored stays English.
    class Fold
    {
    public:
        char32_t operator()(char32_t c)
        {
            const char32_t small = lower_(c);
            if (small != c)
                return small < 0x80 ? c : small;
            return same_(c);
        }

    private:
        CaseTable lower_{kLower}, same_{kSameSmall};
    };

    // Calls `f` with every letter whose folded form is `c`, other than `c`.
    template <typename F>
    CUFF_NOINLINE void eachOtherCase(char32_t c, F f)
    {
        const auto look = [&](const CaseRun *run)
        {
            for (; run->delta != 0; ++run)
            {
                const char32_t first = run->lo + static_cast<char32_t>(run->delta);
                if (c >= first && c - first <= run->span && ((c - first) & (run->step - 1u)) == 0)
                    f(c - static_cast<char32_t>(run->delta));
            }
        };
        look(kLower);
        look(kSameSmall);
    }

}

// Terminal column width of a Unicode code point: 0 (combining / zero-width),
// 1, or 2 (East Asian wide, most emoji). The tables below were generated from
// the Python `wcwidth` package's data (Unicode 0.9.1) so the line editor's idea of
// where text lands on screen matches what terminals actually draw. The line editor needs it to redraw
// correctly when a line wraps or holds Korean/CJK, and the error reporter needs it to put a caret under
// the right character of a source line.
namespace cuff::width
{
    struct CpRange
    {
        char32_t lo, hi;
    };

    inline constexpr CpRange kZeroWidth[] = {
        {0x300,0x36F}, {0x483,0x489}, {0x591,0x5BD}, {0x5BF,0x5BF}, {0x5C1,0x5C2}, {0x5C4,0x5C5},
        {0x5C7,0x5C9}, {0x610,0x61A}, {0x61C,0x61C}, {0x64B,0x65F}, {0x670,0x670}, {0x6D6,0x6DC},
        {0x6DF,0x6E4}, {0x6E7,0x6E8}, {0x6EA,0x6ED}, {0x711,0x711}, {0x730,0x74A}, {0x7A6,0x7B0},
        {0x7EB,0x7F3}, {0x7FD,0x7FD}, {0x816,0x819}, {0x81B,0x823}, {0x825,0x827}, {0x829,0x82D},
        {0x859,0x85B}, {0x897,0x89F}, {0x8CA,0x8E1}, {0x8E3,0x903}, {0x93A,0x93C}, {0x93E,0x94F},
        {0x951,0x957}, {0x962,0x963}, {0x981,0x983}, {0x9BC,0x9BC}, {0x9BE,0x9C4}, {0x9C7,0x9C8},
        {0x9CB,0x9CD}, {0x9D7,0x9D7}, {0x9E2,0x9E3}, {0x9FE,0x9FE}, {0xA01,0xA03}, {0xA3C,0xA3C},
        {0xA3E,0xA42}, {0xA47,0xA48}, {0xA4B,0xA4D}, {0xA51,0xA51}, {0xA70,0xA71}, {0xA75,0xA75},
        {0xA81,0xA83}, {0xABC,0xABC}, {0xABE,0xAC5}, {0xAC7,0xAC9}, {0xACB,0xACD}, {0xAE2,0xAE3},
        {0xAFA,0xAFF}, {0xB01,0xB03}, {0xB3C,0xB3C}, {0xB3E,0xB44}, {0xB47,0xB48}, {0xB4B,0xB4D},
        {0xB53,0xB57}, {0xB62,0xB63}, {0xB82,0xB82}, {0xBBE,0xBC2}, {0xBC6,0xBC8}, {0xBCA,0xBCD},
        {0xBD7,0xBD7}, {0xC00,0xC04}, {0xC3C,0xC3C}, {0xC3E,0xC44}, {0xC46,0xC48}, {0xC4A,0xC4D},
        {0xC55,0xC56}, {0xC62,0xC63}, {0xC81,0xC83}, {0xCBC,0xCBC}, {0xCBE,0xCC4}, {0xCC6,0xCC8},
        {0xCCA,0xCCD}, {0xCD5,0xCD6}, {0xCE2,0xCE3}, {0xCF3,0xCF3}, {0xD00,0xD03}, {0xD3B,0xD3C},
        {0xD3E,0xD44}, {0xD46,0xD48}, {0xD4A,0xD4D}, {0xD57,0xD57}, {0xD62,0xD63}, {0xD81,0xD83},
        {0xDCA,0xDCA}, {0xDCF,0xDD4}, {0xDD6,0xDD6}, {0xDD8,0xDDF}, {0xDF2,0xDF3}, {0xE31,0xE31},
        {0xE34,0xE3A}, {0xE47,0xE4E}, {0xEB1,0xEB1}, {0xEB4,0xEBC}, {0xEC8,0xECE}, {0xF18,0xF19},
        {0xF35,0xF35}, {0xF37,0xF37}, {0xF39,0xF39}, {0xF3E,0xF3F}, {0xF71,0xF84}, {0xF86,0xF87},
        {0xF8D,0xF97}, {0xF99,0xFBC}, {0xFC6,0xFC6}, {0x102B,0x103E}, {0x1056,0x1059}, {0x105E,0x1060},
        {0x1062,0x1064}, {0x1067,0x106D}, {0x1071,0x1074}, {0x1082,0x108D}, {0x108F,0x108F}, {0x109A,0x109D},
        {0x1160,0x11FF}, {0x135D,0x135F}, {0x1712,0x1715}, {0x1732,0x1734}, {0x1752,0x1753}, {0x1772,0x1773},
        {0x17B4,0x17D3}, {0x17DD,0x17DD}, {0x180B,0x180F}, {0x1885,0x1886}, {0x18A9,0x18A9}, {0x1920,0x192B},
        {0x1930,0x193B}, {0x1A17,0x1A1B}, {0x1A55,0x1A5E}, {0x1A60,0x1A7C}, {0x1A7F,0x1A7F}, {0x1AB0,0x1AF0},
        {0x1B00,0x1B04}, {0x1B34,0x1B44}, {0x1B6B,0x1B73}, {0x1B80,0x1B82}, {0x1BA1,0x1BAD}, {0x1BE6,0x1BF3},
        {0x1C24,0x1C37}, {0x1CD0,0x1CD2}, {0x1CD4,0x1CE8}, {0x1CED,0x1CED}, {0x1CF4,0x1CF4}, {0x1CF7,0x1CF9},
        {0x1DC0,0x1DFF}, {0x200B,0x200F}, {0x2028,0x202E}, {0x2060,0x206F}, {0x20D0,0x20F0}, {0x2CEF,0x2CF1},
        {0x2D7F,0x2D7F}, {0x2DE0,0x2DFF}, {0x302A,0x302F}, {0x3099,0x309A}, {0x3164,0x3164}, {0xA66F,0xA672},
        {0xA674,0xA67D}, {0xA69E,0xA69F}, {0xA6F0,0xA6F1}, {0xA802,0xA802}, {0xA806,0xA806}, {0xA80B,0xA80B},
        {0xA823,0xA827}, {0xA82C,0xA82C}, {0xA880,0xA881}, {0xA8B4,0xA8C5}, {0xA8E0,0xA8F1}, {0xA8FF,0xA8FF},
        {0xA926,0xA92D}, {0xA947,0xA953}, {0xA980,0xA983}, {0xA9B3,0xA9C0}, {0xA9E5,0xA9E5}, {0xAA29,0xAA36},
        {0xAA43,0xAA43}, {0xAA4C,0xAA4D}, {0xAA7B,0xAA7D}, {0xAAB0,0xAAB0}, {0xAAB2,0xAAB4}, {0xAAB7,0xAAB8},
        {0xAABE,0xAABF}, {0xAAC1,0xAAC1}, {0xAAEB,0xAAEF}, {0xAAF5,0xAAF6}, {0xABE3,0xABEA}, {0xABEC,0xABED},
        {0xD7B0,0xD7FF}, {0xFB1E,0xFB1E}, {0xFE00,0xFE0F}, {0xFE20,0xFE2F}, {0xFEFF,0xFEFF}, {0xFFA0,0xFFA0},
        {0xFFF0,0xFFFB}, {0x101FD,0x101FD}, {0x102E0,0x102E0}, {0x10376,0x1037A}, {0x10A01,0x10A03}, {0x10A05,0x10A06},
        {0x10A0C,0x10A0F}, {0x10A38,0x10A3A}, {0x10A3F,0x10A3F}, {0x10AE5,0x10AE6}, {0x10D24,0x10D27}, {0x10D69,0x10D6D},
        {0x10EAB,0x10EAC}, {0x10ECB,0x10ECF}, {0x10EF0,0x10EFF}, {0x10F46,0x10F50}, {0x10F82,0x10F85}, {0x11000,0x11002},
        {0x11038,0x11046}, {0x11070,0x11070}, {0x11073,0x11074}, {0x1107F,0x11082}, {0x110B0,0x110BA}, {0x110C2,0x110C2},
        {0x11100,0x11102}, {0x11127,0x11134}, {0x11145,0x11146}, {0x11173,0x11173}, {0x11180,0x11182}, {0x111B3,0x111C0},
        {0x111C9,0x111CC}, {0x111CE,0x111CF}, {0x1122C,0x11237}, {0x1123E,0x1123E}, {0x11241,0x11241}, {0x112DF,0x112EA},
        {0x11300,0x11303}, {0x1133B,0x1133C}, {0x1133E,0x11344}, {0x11347,0x11348}, {0x1134B,0x1134D}, {0x11357,0x11357},
        {0x11362,0x11363}, {0x11366,0x1136C}, {0x11370,0x11374}, {0x113B8,0x113C0}, {0x113C2,0x113C2}, {0x113C5,0x113C5},
        {0x113C7,0x113CA}, {0x113CC,0x113D0}, {0x113D2,0x113D2}, {0x113E1,0x113E2}, {0x11435,0x11446}, {0x1145E,0x1145E},
        {0x114B0,0x114C3}, {0x115AF,0x115B5}, {0x115B8,0x115C0}, {0x115DC,0x115DD}, {0x11630,0x11640}, {0x116AB,0x116B7},
        {0x1171D,0x1172B}, {0x1182C,0x1183A}, {0x11930,0x11935}, {0x11937,0x11938}, {0x1193B,0x1193E}, {0x11940,0x11940},
        {0x11942,0x11943}, {0x119D1,0x119D7}, {0x119DA,0x119E0}, {0x119E4,0x119E4}, {0x11A01,0x11A0A}, {0x11A33,0x11A39},
        {0x11A3B,0x11A3E}, {0x11A47,0x11A47}, {0x11A51,0x11A5B}, {0x11A8A,0x11A99}, {0x11B60,0x11B67}, {0x11C2F,0x11C36},
        {0x11C38,0x11C3F}, {0x11C92,0x11CA7}, {0x11CA9,0x11CB6}, {0x11D31,0x11D36}, {0x11D3A,0x11D3A}, {0x11D3C,0x11D3D},
        {0x11D3F,0x11D45}, {0x11D47,0x11D47}, {0x11D8A,0x11D8E}, {0x11D90,0x11D91}, {0x11D93,0x11D97}, {0x11DF0,0x11DF0},
        {0x11EF3,0x11EF6}, {0x11F00,0x11F01}, {0x11F03,0x11F03}, {0x11F34,0x11F3A}, {0x11F3E,0x11F42}, {0x11F5A,0x11F5A},
        {0x13430,0x13440}, {0x13447,0x13455}, {0x1611E,0x1612F}, {0x16AF0,0x16AF4}, {0x16B30,0x16B36}, {0x16F4F,0x16F4F},
        {0x16F51,0x16F87}, {0x16F8F,0x16F92}, {0x16FE4,0x16FE4}, {0x16FF0,0x16FF1}, {0x1BC9D,0x1BC9E}, {0x1BCA0,0x1BCA3},
        {0x1CF00,0x1CF2D}, {0x1CF30,0x1CF46}, {0x1D127,0x1D128}, {0x1D165,0x1D169}, {0x1D16D,0x1D182}, {0x1D185,0x1D18B},
        {0x1D1AA,0x1D1AD}, {0x1D242,0x1D244}, {0x1D250,0x1D252}, {0x1D25B,0x1D25C}, {0x1D25F,0x1D25F}, {0x1D280,0x1D281},
        {0x1DA00,0x1DA36}, {0x1DA3B,0x1DA6C}, {0x1DA75,0x1DA75}, {0x1DA84,0x1DA84}, {0x1DA9B,0x1DA9F}, {0x1DAA1,0x1DAAF},
        {0x1E000,0x1E006}, {0x1E008,0x1E018}, {0x1E01B,0x1E021}, {0x1E023,0x1E024}, {0x1E026,0x1E02A}, {0x1E08F,0x1E08F},
        {0x1E130,0x1E136}, {0x1E2AE,0x1E2AE}, {0x1E2EC,0x1E2EF}, {0x1E4EC,0x1E4EF}, {0x1E5EE,0x1E5EF}, {0x1E6E3,0x1E6E3},
        {0x1E6E6,0x1E6E6}, {0x1E6EE,0x1E6EF}, {0x1E6F5,0x1E6F5}, {0x1E8D0,0x1E8D6}, {0x1E944,0x1E94A}, {0xE0000,0xE0FFF},
    };

    inline constexpr CpRange kWide[] = {
        {0x1100,0x115F}, {0x231A,0x231B}, {0x2329,0x232A}, {0x23E9,0x23EC}, {0x23F0,0x23F0}, {0x23F3,0x23F3},
        {0x25FD,0x25FE}, {0x2614,0x2615}, {0x2630,0x2637}, {0x2648,0x2653}, {0x267F,0x267F}, {0x268A,0x268F},
        {0x2693,0x2693}, {0x26A1,0x26A1}, {0x26AA,0x26AB}, {0x26BD,0x26BE}, {0x26C4,0x26C5}, {0x26CE,0x26CE},
        {0x26D4,0x26D4}, {0x26EA,0x26EA}, {0x26F2,0x26F3}, {0x26F5,0x26F5}, {0x26FA,0x26FA}, {0x26FD,0x26FD},
        {0x2705,0x2705}, {0x270A,0x270B}, {0x2728,0x2728}, {0x274C,0x274C}, {0x274E,0x274E}, {0x2753,0x2755},
        {0x2757,0x2757}, {0x2795,0x2797}, {0x27B0,0x27B0}, {0x27BF,0x27BF}, {0x2B1B,0x2B1C}, {0x2B50,0x2B50},
        {0x2B55,0x2B55}, {0x2E80,0x2E99}, {0x2E9B,0x2EF3}, {0x2F00,0x2FD5}, {0x2FF0,0x3029}, {0x3030,0x303E},
        {0x3041,0x3096}, {0x309B,0x30FF}, {0x3105,0x312F}, {0x3131,0x3163}, {0x3165,0x318E}, {0x3190,0x31E5},
        {0x31EF,0x321E}, {0x3220,0x3247}, {0x3250,0xA48C}, {0xA490,0xA4C6}, {0xA960,0xA97C}, {0xAC00,0xD7A3},
        {0xF900,0xFAFF}, {0xFE10,0xFE19}, {0xFE30,0xFE52}, {0xFE54,0xFE66}, {0xFE68,0xFE6B}, {0xFF01,0xFF60},
        {0xFFE0,0xFFE6}, {0x16FE0,0x16FE3}, {0x16FF2,0x16FF6}, {0x17000,0x18CDA}, {0x18CFF,0x18D20}, {0x18D80,0x18DF2},
        {0x18E00,0x19191}, {0x191A0,0x191D2}, {0x1AFF0,0x1AFF3}, {0x1AFF5,0x1AFFB}, {0x1AFFD,0x1AFFE}, {0x1B000,0x1B128},
        {0x1B132,0x1B132}, {0x1B150,0x1B152}, {0x1B155,0x1B155}, {0x1B164,0x1B168}, {0x1B170,0x1B2FB}, {0x1D300,0x1D356},
        {0x1D360,0x1D376}, {0x1F004,0x1F004}, {0x1F0CF,0x1F0CF}, {0x1F18E,0x1F18E}, {0x1F191,0x1F19A}, {0x1F1AE,0x1F1AE},
        {0x1F1E6,0x1F202}, {0x1F210,0x1F23B}, {0x1F240,0x1F248}, {0x1F250,0x1F251}, {0x1F260,0x1F265}, {0x1F300,0x1F320},
        {0x1F32D,0x1F335}, {0x1F337,0x1F37C}, {0x1F37E,0x1F393}, {0x1F3A0,0x1F3CA}, {0x1F3CF,0x1F3D3}, {0x1F3E0,0x1F3F0},
        {0x1F3F4,0x1F3F4}, {0x1F3F8,0x1F43E}, {0x1F440,0x1F440}, {0x1F442,0x1F4FC}, {0x1F4FF,0x1F53D}, {0x1F54B,0x1F54E},
        {0x1F550,0x1F567}, {0x1F57A,0x1F57A}, {0x1F595,0x1F596}, {0x1F5A4,0x1F5A4}, {0x1F5FB,0x1F64F}, {0x1F680,0x1F6C5},
        {0x1F6CC,0x1F6CC}, {0x1F6D0,0x1F6D2}, {0x1F6D5,0x1F6D9}, {0x1F6DC,0x1F6DF}, {0x1F6EB,0x1F6EC}, {0x1F6F4,0x1F6FC},
        {0x1F7DA,0x1F7DA}, {0x1F7E0,0x1F7EB}, {0x1F7F0,0x1F7F0}, {0x1F90C,0x1F93A}, {0x1F93C,0x1F945}, {0x1F947,0x1F9FF},
        {0x1FA70,0x1FA7C}, {0x1FA80,0x1FAC6}, {0x1FAC8,0x1FAC8}, {0x1FACC,0x1FADD}, {0x1FADF,0x1FAEB}, {0x1FAEF,0x1FAFA},
        {0x20000,0x2FFFD}, {0x30000,0x3FFFD},
    };

    namespace detail
    {
        template <size_t N>
        inline bool inRanges(const CpRange (&table)[N], char32_t cp)
        {
            size_t lo = 0, hi = N;
            while (lo < hi)
            {
                const size_t mid = (lo + hi) / 2;
                if (cp < table[mid].lo)
                    hi = mid;
                else if (cp > table[mid].hi)
                    lo = mid + 1;
                else
                    return true;
            }
            return false;
        }
    } // namespace detail

    // Control characters count as 0 columns (the editor never stores them).
    inline int cpWidth(char32_t cp)
    {
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0))
            return 0;
        if (cp < 0x300)
            return 1;
        if (detail::inRanges(kZeroWidth, cp))
            return 0;
        if (detail::inRanges(kWide, cp))
            return 2;
        return 1;
    }

} // namespace cuff::width
