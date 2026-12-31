#pragma once

#include "../interpreter/Value.h"
#include "../common/Limits.h"
#include "../common/Text.h"
#include "../common/CuffError.h"
#include "../common/SourceText.h"
#include <functional>
#include <iterator>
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
        using Plain = Value (*)(Arguments &, const SourceLocation &);

        // What the function does with `count` arguments that are all numbers. NaN says that it has no value for them, and the
        // function itself is called to say why. A call that goes this way takes a fraction of the time.
        struct OfNumbers
        {
            static constexpr uint32_t kMost = 3;
            double (*fn)(const double *) = nullptr;
            uint32_t count = 0;
        };

        NativeFn() = default;
        template <typename F, std::enable_if_t<std::is_convertible_v<F, Plain>, int> = 0>
        NativeFn(F &&f) : plain_(static_cast<Plain>(f)) {}
        template <typename F, std::enable_if_t<!std::is_convertible_v<F, Plain> && std::is_invocable_v<F &, Arguments &, const SourceLocation &>, int> = 0>
        NativeFn(F &&f) : general_(std::forward<F>(f)) {}
        // A function written for a list of its own to take its arguments from.
        template <typename F, std::enable_if_t<!std::is_invocable_v<F &, Arguments &, const SourceLocation &> &&
                                                   std::is_invocable_v<F &, std::vector<Value> &, const SourceLocation &>, int> = 0>
        NativeFn(F &&f)
            : general_([function = std::decay_t<F>(std::forward<F>(f))](Arguments &args, const SourceLocation &loc) mutable -> Value
                       {
                           std::vector<Value> values(std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
                           return function(values, loc);
                       })
        {
        }

        // What registering a plain function comes to, once and not in the code of each of them.
        template <typename F, std::enable_if_t<std::is_convertible_v<F, Plain>, int> = 0>
        NativeFn &operator=(F &&f)
        {
            become(static_cast<Plain>(f));
            return *this;
        }

        Value operator()(Arguments &args, const SourceLocation &loc) const
        {
            return plain_ ? plain_(args, loc) : general_(args, loc);
        }
        Value operator()(std::vector<Value> &args, const SourceLocation &loc) const
        {
            Arguments arguments(args.data(), args.size());
            return (*this)(arguments, loc);
        }
        explicit operator bool() const { return plain_ != nullptr || static_cast<bool>(general_); }

        OfNumbers ofNumbers;

    private:
        CUFF_NOINLINE void become(Plain f)
        {
            plain_ = f;
            general_ = nullptr;
            ofNumbers = OfNumbers();
        }

        Plain plain_ = nullptr;
        std::function<Value(Arguments &, const SourceLocation &)> general_;
    };

    // The library functions by their names.
    class NativeTable : public std::unordered_map<std::string, NativeFn>
    {
    public:
        CUFF_NOINLINE NativeFn &operator[](const char *name) { return entry(name); }
        NativeFn &operator[](const std::string &name) { return entry(name); }

    private:
        NativeFn &entry(const std::string &name) { return unordered_map::operator[](name); }
    };

    // The failures of the checks below, kept out of line: the checks themselves are then a compare and a branch
    // that every library function inlines, while the text of the message is built only when it is needed.
    [[noreturn]] CUFF_COLD inline void throwArgCount(const char *fn, size_t got, size_t lo, size_t hi, const SourceLocation &loc)
    {
        const std::string want = lo == hi ? std::to_string(lo) : std::to_string(lo) + "-" + std::to_string(hi);
        throw ArgumentError(std::string(fn) + "() expects " + want + " argument(s), got " + std::to_string(got), loc);
    }

    [[noreturn]] CUFF_COLD inline void throwArgType(const char *fn, const Arguments &args, size_t i, const char *want,
                                                   const SourceLocation &loc)
    {
        throw TypeError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be " + want + ", got " +
                            typeNameOf(args[i]), loc, i + 1);
    }

    CUFF_NOINLINE inline void expectArgCount(const char *fn, Arguments &args, size_t n, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(args.size() != n))
            throwArgCount(fn, args.size(), n, n, loc);
    }

    CUFF_NOINLINE inline void expectArgRange(const char *fn, Arguments &args, size_t lo, size_t hi, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(args.size() < lo || args.size() > hi))
            throwArgCount(fn, args.size(), lo, hi, loc);
    }

    // A program has no number that is not finite, but a list or a map that its host made can hold one. No library function
    // works with it: the two readers below are where that is said, for a number that is an argument and for one in a list.
    CUFF_NOINLINE inline double expectNumber(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isNumber()))
            throwArgType(fn, args, i, "a number", loc);
        const double d = args[i].asNumber();
        if (CUFF_UNLIKELY(!std::isfinite(d)))
            throw ValueError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be a finite number, got " + formatCuffNumber(d), loc, i + 1);
        return d;
    }

    CUFF_NOINLINE inline double expectNumberItem(const char *fn, const Value &item, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!item.isNumber()))
            throw TypeError(std::string(fn) + "() expects a list of numbers, found " + withArticle(item), loc);
        if (CUFF_UNLIKELY(!std::isfinite(item.asNumber())))
            throw ValueError(std::string(fn) + "() expects a list of finite numbers, found " + formatCuffNumber(item.asNumber()), loc);
        return item.asNumber();
    }

    CUFF_NOINLINE inline const std::string &expectStr(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isStr()))
            throwArgType(fn, args, i, "a str", loc);
        return args[i].asStr();
    }

    CUFF_NOINLINE inline const ValueList &expectList(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isList()))
            throwArgType(fn, args, i, "a list", loc);
        return *args[i].asList();
    }

    CUFF_NOINLINE inline const ValueMap &expectMap(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
    {
        if (CUFF_UNLIKELY(!args[i].isMap()))
            throwArgType(fn, args, i, "a map", loc);
        return *args[i].asMap();
    }

    // Whole numbers only, and only where a double is still exact (|n| <= 2^53).
    inline long long expectWhole(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
    {
        double d = expectNumber(fn, args, i, loc);
        if (d != std::floor(d))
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

    inline size_t appendByteItems(const ItemVector<Value> &items, std::string &out) { return appendByteItems(items.data(), items.size(), out); }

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
        BytesArg(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
        {
            const Value &v = args[i];
            if (v.isStr())
            {
                text_ = &v.asStr();
                return;
            }
            if (!v.isList())
                throw TypeError(std::string(fn) + "() expects argument " + std::to_string(i + 1) + " to be a str or a list of bytes, got " +
                                    typeNameOf(v), loc, i + 1);
            const auto &items = v.asList()->items;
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

    inline BytesArg bytesArg(const char *fn, Arguments &args, size_t i, const SourceLocation &loc) { return {fn, args, i, loc}; }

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
            letters::CaseTable other = upper ? letters::CaseTable(letters::kUpper) : letters::CaseTable(letters::kLower);
            std::string out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size();)
            {
                if (static_cast<unsigned char>(s[i]) < 0x80)
                {
                    out += upper ? ascii::upper(s[i]) : ascii::lower(s[i]);
                    ++i;
                    continue;
                }
                unsigned int cp = 0;
                size_t len;
                const bool whole = decodeAt(s, i, cp, len);
                const char32_t mapped = whole ? other(cp) : cp;
                if (whole && mapped != cp)
                    appendUtf8(mapped, out);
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

    inline Value nativeLength(Arguments &args, const SourceLocation &loc)
    {
        expectArgCount("length", args, 1, loc);
        if (args[0].isStr())
            return Value::makeNumber(static_cast<double>(args[0].asStrData().codepoints()));
        if (args[0].isList())
            return Value::makeNumber(static_cast<double>(args[0].asList()->items.size()));
        if (args[0].isMap())
            return Value::makeNumber(static_cast<double>(args[0].asMap()->size()));
        throw TypeError("length() expects a str, list, or map, got " + typeNameOf(args[0]), loc);
    }

    inline Value nativeContains(Arguments &args, const SourceLocation &loc)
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
                throw TypeError("contains() on a map expects a str key, got " + typeNameOf(args[1]), loc);
            return Value::makeBool(args[0].asMap()->has(args[1].asStrData()));
        }
        const std::string &hay = expectStr("contains", args, 0, loc);
        const std::string &needle = expectStr("contains", args, 1, loc);
        return Value::makeBool(hay.find(needle) != std::string::npos);
    }

    // 1-based position of the first match, or `empty` when there is none.
    inline Value nativeIndexOf(Arguments &args, const SourceLocation &loc)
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
