#pragma once

#include "../interpreter/Value.h"
#include "../common/Limits.h"
#include "../common/Text.h"
#include "../common/CuffError.h"
#include "../common/SourceText.h"
#include <functional>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <string_view>
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstring>

namespace cuff
{

    // A function that a program calls by name. Nearly all of them are plain functions (lambdas that capture nothing),
    // and those are kept as a pointer: a std::function made from each would bring code of its own for each of them (a
    // manager and an invoker), and a call through it would go through that. One that keeps state (the interpreter,
    // a host's function) is kept in a std::function.
    class NativeFn
    {
    public:
        using Plain = Value (*)(std::vector<Value> &, const SourceLocation &);

        NativeFn() = default;
        template <typename F, std::enable_if_t<std::is_convertible_v<F, Plain>, int> = 0>
        NativeFn(F &&f) : plain_(static_cast<Plain>(f)) {}
        template <typename F, std::enable_if_t<!std::is_convertible_v<F, Plain> && !std::is_same_v<std::decay_t<F>, NativeFn>, int> = 0>
        NativeFn(F &&f) : general_(std::forward<F>(f)) {}

        Value operator()(std::vector<Value> &args, const SourceLocation &loc) const
        {
            return plain_ ? plain_(args, loc) : general_(args, loc);
        }
        explicit operator bool() const { return plain_ != nullptr || static_cast<bool>(general_); }

    private:
        Plain plain_ = nullptr;
        std::function<Value(std::vector<Value> &, const SourceLocation &)> general_;
    };

    // The failures of the checks below, kept out of line: the checks themselves are then a compare and a branch
    // that every library function inlines, while the text of the message is built only when it is needed.
    [[noreturn]] CUFF_COLD inline void throwArgCount(const char *fn, size_t got, size_t lo, size_t hi, const SourceLocation &loc)
    {
        const std::string want = lo == hi ? std::to_string(lo) : std::to_string(lo) + "-" + std::to_string(hi);
        throw ArgumentError(std::string(fn) + "() expects " + want + " argument(s), got " + std::to_string(got), loc);
    }

    [[noreturn]] CUFF_COLD inline void throwArgType(const char *fn, const std::vector<Value> &args, size_t i, const char *want,
                                                   const SourceLocation &loc)
    {
        throw TypeError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be " + want + ", got " +
                            valueTypeName(args[i].type()), loc, i + 1);
    }

    CUFF_NOINLINE inline void expectArgCount(const char *fn, std::vector<Value> &args, size_t n, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(args.size() != n))
            throwArgCount(fn, args.size(), n, n, loc);
    }

    CUFF_NOINLINE inline void expectArgRange(const char *fn, std::vector<Value> &args, size_t lo, size_t hi, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(args.size() < lo || args.size() > hi))
            throwArgCount(fn, args.size(), lo, hi, loc);
    }

    CUFF_NOINLINE inline double expectNumber(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isNumber()))
            throwArgType(fn, args, i, "a number", loc);
        return args[i].asNumber();
    }

    CUFF_NOINLINE inline const std::string &expectStr(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isStr()))
            throwArgType(fn, args, i, "a str", loc);
        return args[i].asStr();
    }

    CUFF_NOINLINE inline const ValueList &expectList(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isList()))
            throwArgType(fn, args, i, "a list", loc);
        return *args[i].asList();
    }

    CUFF_NOINLINE inline const ValueMap &expectMap(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isMap()))
            throwArgType(fn, args, i, "a map", loc);
        return *args[i].asMap();
    }

    // Whole numbers only, and only where a double is still exact (|n| <= 2^53).
    inline long long expectWhole(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
    {
        double d = expectNumber(fn, args, i, loc);
        if (!std::isfinite(d) || d != std::floor(d))
            throw ValueError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be a whole number, got " + formatCuffNumber(d), loc, i + 1);
        if (std::fabs(d) > 9007199254740992.0)
            throw ValueError(std::string(fn) + "() argument " + std::to_string(i + 1) + " is outside the supported range, got " + formatCuffNumber(d), loc, i + 1);
        return static_cast<long long>(d);
    }

    // Both take the widest unsigned type, so a size worked out in 64 bits is not cut to a 32-bit size_t (WebAssembly,
    // 32-bit Android) on its way to the check.
    [[noreturn]] CUFF_COLD inline void throwStringTooLarge(const SourceLocation &loc)
    {
        throw CuffRuntimeError(ErrorCode::SizeLimitExceeded, "string exceeds the maximum allowed size", loc);
    }

    inline void ensureStringSize(unsigned long long n, const SourceLocation &loc)
    {
        if (n > limits::kMaxStringBytes)
            throwStringTooLarge(loc);
    }

    [[noreturn]] CUFF_COLD inline void throwTooManyItems(const SourceLocation &loc)
    {
        throw CuffRuntimeError(ErrorCode::SizeLimitExceeded, "collection exceeds the maximum allowed size", loc);
    }

    inline void ensureItemCount(unsigned long long n, const SourceLocation &loc)
    {
        if (n > limits::kMaxCollectionItems)
            throwTooManyItems(loc);
    }

    // Appends the bytes of `n` items that are whole numbers from 0 to 255; gives 0, or the position (from 1) of the first
    // item that is not a byte.
    inline size_t appendByteItems(const Value *items, size_t n, std::string &out)
    {
        out.reserve(out.size() + n);
        for (size_t k = 0; k < n; ++k)
        {
            const Value &item = items[k];
            if (!item.isNumber() || !(item.asNumber() >= 0 && item.asNumber() <= 255) || item.asNumber() != std::floor(item.asNumber()))
                return k + 1;
            out += static_cast<char>(static_cast<unsigned char>(item.asNumber()));
        }
        return 0;
    }

    inline size_t appendByteItems(const std::vector<Value> &items, std::string &out) { return appendByteItems(items.data(), items.size(), out); }

    [[noreturn]] CUFF_COLD inline void throwNotBytes(const char *fn, size_t argument, size_t item, const Value &value, const SourceLocation &loc)
    {
        throw ValueError(std::string(fn) + "() expects argument " + std::to_string(argument) + " to hold bytes, whole numbers from 0 to 255; item " +
                             std::to_string(item) + " is " + messageText(value), loc, argument);
    }

    // An argument that holds bytes (DLC:hash, DLC:pack): a str as its bytes, or a list of whole numbers from 0 to 255. A
    // str is read where it is, not copied.
    class BytesArg
    {
    public:
        BytesArg(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc)
        {
            const Value &v = args[i];
            if (v.isStr())
            {
                text_ = &v.asStr();
                return;
            }
            if (!v.isList())
                throw TypeError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be a str or a list of bytes, got " +
                                    valueTypeName(v.type()), loc, i + 1);
            const std::vector<Value> &items = v.asList()->items;
            if (const size_t bad = appendByteItems(items, own_))
                throwNotBytes(fn, i + 1, bad, items[bad - 1], loc);
        }
        BytesArg(const BytesArg &) = delete;
        BytesArg &operator=(const BytesArg &) = delete;

        const std::string &bytes() const { return text_ ? *text_ : own_; }
        operator const std::string &() const { return bytes(); }
        std::string take()
        {
            if (text_)
                return *text_;
            return std::move(own_);
        }

    private:
        const std::string *text_ = nullptr;
        std::string own_;
    };

    inline BytesArg bytesArg(const char *fn, std::vector<Value> &args, size_t i, const SourceLocation &loc) { return {fn, args, i, loc}; }

    inline bool valuesEqual(const Value &a, const Value &b, const SourceLocation &)
    {
        return a.strictEquals(b);
    }

    inline double checkedResult(const char *fn, double result, const char *problem, const SourceLocation &loc)
    {
        if (!std::isfinite(result))
            throw ValueError(std::string(fn) + "() " + problem, loc);
        return result;
    }

    namespace textutil
    {

        inline bool decodeAt(const std::string &s, size_t pos, unsigned int &cp, size_t &len)
        {
            unsigned char c = static_cast<unsigned char>(s[pos]);
            if (c < 0x80)
            {
                cp = c;
                len = 1;
                return true;
            }
            size_t n = utf8::seqLen(c);
            len = 1;
            if (n < 2 || pos + n > s.size())
                return false;
            unsigned int v = c & (0xFFu >> (n + 1));
            for (size_t i = 1; i < n; ++i)
            {
                unsigned char cc = static_cast<unsigned char>(s[pos + i]);
                if ((cc & 0xC0) != 0x80)
                    return false;
                v = (v << 6) | (cc & 0x3Fu);
            }
            cp = v;
            len = n;
            return true;
        }

        inline void appendUtf8(unsigned int cp, std::string &out)
        {
            if (cp <= 0x7F)
                out += static_cast<char>(cp);
            else if (cp <= 0x7FF)
            {
                out += static_cast<char>(0xC0 | (cp >> 6));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else if (cp <= 0xFFFF)
            {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xF0 | (cp >> 18));
                out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }

        inline unsigned int toUpperCp(unsigned int c)
        {
            if (c < 0x80)
                return (c >= 'a' && c <= 'z') ? c - 32 : c;
            if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
                return c - 32;
            if (c == 0xFF)
                return 0x178;
            if (c >= 0x100 && c <= 0x17F)
            {
                if (c == 0x131 || c == 0x138 || c == 0x149 || c == 0x17F)
                    return c;
                if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177))
                    return (c & 1) ? c - 1 : c;
                if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
                    return (c & 1) ? c : c - 1;
                return c;
            }
            if (c >= 0x3B1 && c <= 0x3C9)
                return c == 0x3C2 ? 0x3A3 : c - 32;
            if (c == 0x3CA || c == 0x3CB)
                return c - 32;
            if (c == 0x3AC)
                return 0x386;
            if (c >= 0x3AD && c <= 0x3AF)
                return c - 37;
            if (c == 0x3CC)
                return 0x38C;
            if (c == 0x3CD || c == 0x3CE)
                return c - 63;
            if (c >= 0x430 && c <= 0x44F)
                return c - 32;
            if (c >= 0x450 && c <= 0x45F)
                return c - 80;
            // The rest of the Greek block (archaic letters, the Coptic pairs, the lunate sigma), leaving out the symbol
            // forms (ϐ, ϑ, ϕ, ...), whose capital does not lower back to them.
            if (c >= 0x370 && c <= 0x3FF)
            {
                if (c == 0x371 || c == 0x373 || c == 0x377 || c == 0x3F8 || c == 0x3FB || (c >= 0x3D9 && c <= 0x3EF && (c & 1)))
                    return c - 1;
                if (c >= 0x37B && c <= 0x37D)
                    return c + 0x82;
                if (c == 0x3F3)
                    return 0x37F;
                if (c == 0x3D7)
                    return 0x3CF;
                if (c == 0x3F2)
                    return 0x3F9;
                return c;
            }
            // Cyrillic beyond Russian (Ukrainian ґ, Kazakh ө and ү, ...) and the Cyrillic Supplement: pairs, the capital
            // first, except Ӂ to ӎ, where the small letter is second of an odd-even pair, and ӏ, whose capital is Ӏ.
            if (c >= 0x460 && c <= 0x52F)
            {
                if (c == 0x4CF)
                    return 0x4C0;
                if (c >= 0x4C1 && c <= 0x4CE)
                    return (c & 1) ? c : c - 1;
                if (c <= 0x481 || c >= 0x48A)
                    return (c & 1) ? c - 1 : c;
            }
            return c;
        }

        inline unsigned int toLowerCp(unsigned int c)
        {
            if (c < 0x80)
                return (c >= 'A' && c <= 'Z') ? c + 32 : c;
            if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
                return c + 32;
            if (c >= 0x100 && c <= 0x17F)
            {
                if (c == 0x130 || c == 0x131 || c == 0x138 || c == 0x149 || c == 0x17F)
                    return c;
                if (c == 0x178)
                    return 0xFF;
                if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177))
                    return (c & 1) ? c : c + 1;
                if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
                    return (c & 1) ? c + 1 : c;
                return c;
            }
            if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2)
                return c + 32;
            if (c == 0x3AA || c == 0x3AB)
                return c + 32;
            if (c == 0x386)
                return 0x3AC;
            if (c >= 0x388 && c <= 0x38A)
                return c + 37;
            if (c == 0x38C)
                return 0x3CC;
            if (c == 0x38E || c == 0x38F)
                return c + 63;
            if (c >= 0x410 && c <= 0x42F)
                return c + 32;
            if (c >= 0x400 && c <= 0x40F)
                return c + 80;
            if (c >= 0x370 && c <= 0x3FF)
            {
                if (c == 0x370 || c == 0x372 || c == 0x376 || c == 0x3F7 || c == 0x3FA || (c >= 0x3D8 && c <= 0x3EE && !(c & 1)))
                    return c + 1;
                if (c >= 0x3FD)
                    return c - 0x82;
                if (c == 0x37F)
                    return 0x3F3;
                if (c == 0x3CF)
                    return 0x3D7;
                if (c == 0x3F9)
                    return 0x3F2;
                return c;
            }
            if (c >= 0x460 && c <= 0x52F)
            {
                if (c == 0x4C0)
                    return 0x4CF;
                if (c >= 0x4C1 && c <= 0x4CE)
                    return (c & 1) ? c + 1 : c;
                if (c <= 0x481 || c >= 0x48A)
                    return (c & 1) ? c : c + 1;
            }
            return c;
        }

        inline Value mapCase(const Value &v, bool upper)
        {
            const StrData &sd = v.asStrData();
            const std::string &s = sd.text();
            if (sd.ascii())
            {
                // Changed in place in a copy: one pass with no check of the length for each character.
                std::string out(s);
                const char from = upper ? 'a' : 'A';
                for (char &ch : out)
                    if (static_cast<unsigned char>(ch - from) < 26)
                        ch = static_cast<char>(ch ^ 0x20);
                return Value::makeStr(std::move(out));
            }
            std::string out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size();)
            {
                unsigned int cp;
                size_t len;
                if (decodeAt(s, i, cp, len))
                    appendUtf8(upper ? toUpperCp(cp) : toLowerCp(cp), out);
                else
                    out.append(s, i, len);
                i += len;
            }
            return Value::makeStr(std::move(out));
        }

        inline bool parseDecimal(const std::string &text, double &out)
        {
            size_t b = 0, e = text.size();
            auto isWs = [](char c)
            { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
            while (b < e && isWs(text[b]))
                ++b;
            while (e > b && isWs(text[e - 1]))
                --e;
            size_t i = b;
            if (i < e && (text[i] == '+' || text[i] == '-'))
                ++i;
            size_t digits = 0;
            while (i < e && ascii::isDigit(static_cast<unsigned char>(text[i])))
                ++i, ++digits;
            if (i < e && text[i] == '.')
            {
                ++i;
                while (i < e && ascii::isDigit(static_cast<unsigned char>(text[i])))
                    ++i, ++digits;
            }
            if (digits == 0)
                return false;
            if (i < e && (text[i] == 'e' || text[i] == 'E'))
            {
                ++i;
                if (i < e && (text[i] == '+' || text[i] == '-'))
                    ++i;
                size_t expDigits = 0;
                while (i < e && ascii::isDigit(static_cast<unsigned char>(text[i])))
                    ++i, ++expDigits;
                if (expDigits == 0)
                    return false;
            }
            if (i != e)
                return false;
            double d = numtext::parse(text.substr(b, e - b));
            if (!std::isfinite(d))
                return false;
            out = d;
            return true;
        }

    }

    inline Value nativeLength(std::vector<Value> &args, const SourceLocation &loc)
    {
        expectArgCount("length", args, 1, loc);
        if (args[0].isStr())
            return Value::makeNumber(static_cast<double>(args[0].asStrData().codepoints()));
        if (args[0].isList())
            return Value::makeNumber(static_cast<double>(args[0].asList()->items.size()));
        if (args[0].isMap())
            return Value::makeNumber(static_cast<double>(args[0].asMap()->size()));
        throw TypeError("length() expects a str, list, or map, got " + valueTypeName(args[0].type()), loc);
    }

    inline Value nativeContains(std::vector<Value> &args, const SourceLocation &loc)
    {
        expectArgCount("contains", args, 2, loc);
        if (args[0].isList())
        {
            for (const auto &item : args[0].asList()->items)
                if (valuesEqual(item, args[1], loc))
                    return Value::makeBool(true);
            return Value::makeBool(false);
        }
        if (args[0].isMap())
        {
            if (!args[1].isStr())
                throw TypeError("contains() on a map expects a str key, got " + valueTypeName(args[1].type()), loc);
            return Value::makeBool(args[0].asMap()->has(args[1].asStrData()));
        }
        const std::string &hay = expectStr("contains", args, 0, loc);
        const std::string &needle = expectStr("contains", args, 1, loc);
        return Value::makeBool(hay.find(needle) != std::string::npos);
    }

    // 1-based position of the first match, or `empty` when there is none.
    inline Value nativeIndexOf(std::vector<Value> &args, const SourceLocation &loc)
    {
        expectArgCount("index_of", args, 2, loc);
        if (args[0].isList())
        {
            const auto &items = args[0].asList()->items;
            for (size_t i = 0; i < items.size(); ++i)
                if (valuesEqual(items[i], args[1], loc))
                    return Value::makeNumber(static_cast<double>(i + 1));
            return Value::makeEmpty();
        }
        const StrData &hay = args[0].isStr() ? args[0].asStrData()
                                             : (expectStr("index_of", args, 0, loc), args[0].asStrData());
        const std::string &needle = expectStr("index_of", args, 1, loc);
        size_t pos = hay.text().find(needle);
        if (pos == std::string::npos)
            return Value::makeEmpty();
        size_t cp = hay.ascii() ? pos : utf8::length(hay.text().data(), pos);
        return Value::makeNumber(static_cast<double>(cp + 1));
    }

}
