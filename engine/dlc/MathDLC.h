#pragma once

#include "DLCCommon.h"
#include "../common/Arithmetic.h"

#include <cmath>
#include <cstdint>

namespace cuff
{

    // Bit operations work on the whole numbers a double holds exactly: 0 to 2^53 - 1. A negative number has no
    // width to take a complement in, so there are none; math_bit_not is told the width instead.
    namespace bits
    {
        constexpr uint64_t kMax = (uint64_t(1) << 53) - 1;

        CUFF_NOINLINE inline uint64_t value(const char *fn, Arguments &args, size_t i, const SourceLocation &loc)
        {
            const double d = expectNumber(fn, args, i, loc);
            if (!(d >= 0 && d <= static_cast<double>(kMax) && d == std::floor(d)))
                throw ValueError(std::string(fn) + "() expects argument " + std::to_string(i + 1) +
                                     " to be a whole number from 0 to 9007199254740991, got " + formatCuffNumber(d), loc, i + 1);
            return static_cast<uint64_t>(d);
        }

        // A count (a shift, a width, a position, a base) from `lo` to `hi`.
        CUFF_NOINLINE inline unsigned count(const char *fn, Arguments &args, size_t i, const char *what,
                                            long long lo, long long hi, const SourceLocation &loc)
        {
            const long long n = expectWhole(fn, args, i, loc);
            if (n < lo || n > hi)
                throw ValueError(std::string(fn) + "()'s " + what + " must be a whole number from " + std::to_string(lo) +
                                     " to " + std::to_string(hi) + ", got " + std::to_string(n),
                                 loc);
            return static_cast<unsigned>(n);
        }

        inline Value number(uint64_t v) { return Value::makeNumber(static_cast<double>(v)); }

        // and, or, xor: two or more numbers.
        inline Value fold(const char *fn, int op, Arguments &args, const SourceLocation &loc)
        {
            if (args.size() < 2)
                throw ArgumentError(std::string(fn) + "() expects at least 2 arguments, got " + std::to_string(args.size()), loc);
            uint64_t r = value(fn, args, 0, loc);
            for (size_t i = 1; i < args.size(); ++i)
            {
                const uint64_t v = value(fn, args, i, loc);
                r = op == 0 ? (r & v) : op == 1 ? (r | v) : (r ^ v);
            }
            return number(r);
        }

        inline Value bit_and(Arguments &args, const SourceLocation &loc) { return fold("math_bit_and", 0, args, loc); }
        inline Value bit_or(Arguments &args, const SourceLocation &loc) { return fold("math_bit_or", 1, args, loc); }
        inline Value bit_xor(Arguments &args, const SourceLocation &loc) { return fold("math_bit_xor", 2, args, loc); }

        inline Value bit_not(Arguments &args, const SourceLocation &loc)
        {
            expectArgCount("math_bit_not", args, 2, loc);
            const uint64_t x = value("math_bit_not", args, 0, loc);
            const unsigned width = count("math_bit_not", args, 1, "width", 1, 53, loc);
            const uint64_t mask = (uint64_t(1) << width) - 1;
            if (x > mask)
                throw ValueError("math_bit_not()'s number " + formatCuffNumber(static_cast<double>(x)) + " does not fit in " +
                                     std::to_string(width) + " bits",
                                 loc);
            return number(~x & mask);
        }

        inline Value bit_shl(Arguments &args, const SourceLocation &loc)
        {
            expectArgCount("math_bit_shl", args, 2, loc);
            const uint64_t x = value("math_bit_shl", args, 0, loc);
            const unsigned n = count("math_bit_shl", args, 1, "shift", 0, 53, loc);
            if (x > (kMax >> n))
                throw ValueError("math_bit_shl() result is too large to represent (more than 53 bits)", loc,
                                 "keep the bits that fit first, with math_bit_and");
            return number(x << n);
        }

        inline Value bit_shr(Arguments &args, const SourceLocation &loc)
        {
            expectArgCount("math_bit_shr", args, 2, loc);
            const uint64_t x = value("math_bit_shr", args, 0, loc);
            return number(x >> count("math_bit_shr", args, 1, "shift", 0, 53, loc));
        }

        inline Value bit_test(Arguments &args, const SourceLocation &loc)
        {
            expectArgCount("math_bit_test", args, 2, loc);
            const uint64_t x = value("math_bit_test", args, 0, loc);
            return Value::makeBool(((x >> count("math_bit_test", args, 1, "position", 0, 52, loc)) & 1) != 0);
        }

        inline Value to_base(Arguments &args, const SourceLocation &loc)
        {
            expectArgRange("math_to_base", args, 2, 3, loc);
            uint64_t x = value("math_to_base", args, 0, loc);
            const unsigned base = count("math_to_base", args, 1, "base", 2, 36, loc);
            const unsigned width = args.size() == 3 ? count("math_to_base", args, 2, "width", 1, 64, loc) : 1;
            std::string out;
            do
            {
                out.push_back("0123456789abcdefghijklmnopqrstuvwxyz"[x % base]);
                x /= base;
            } while (x != 0);
            if (out.size() < width)
                out.append(width - out.size(), '0');
            return Value::makeStr(std::string(out.rbegin(), out.rend()));
        }

        inline Value from_base(Arguments &args, const SourceLocation &loc)
        {
            expectArgCount("math_from_base", args, 2, loc);
            const std::string &text = expectStr("math_from_base", args, 0, loc);
            const unsigned base = count("math_from_base", args, 1, "base", 2, 36, loc);
            if (text.empty())
                throw ValueError("math_from_base() cannot read an empty string", loc);
            uint64_t r = 0;
            for (const char c : text)
            {
                const unsigned d = c >= '0' && c <= '9' ? unsigned(c - '0')
                                   : c >= 'a' && c <= 'z' ? unsigned(c - 'a' + 10)
                                   : c >= 'A' && c <= 'Z' ? unsigned(c - 'A' + 10)
                                                          : 99u;
                if (d >= base)
                    throw ValueError("math_from_base() found a character that is not a base-" + std::to_string(base) + " digit in " +
                                         utf8::quoted(text),
                                     loc, "write only the digits: no sign, prefix such as 0x, or spaces");
                r = r * base + d;
                if (r > kMax)
                    throw ValueError("math_from_base() result is larger than 9007199254740991", loc);
            }
            return number(r);
        }
    }

    // Rounding to a number of decimal places, for math_round and math_to_fixed: the number as it is stored, exactly, and
    // halves away from zero.
    namespace decimals
    {
        constexpr double kPowers[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};

        inline int count(const char *fn, Arguments &args, const SourceLocation &loc)
        {
            const long long digits = expectWhole(fn, args, 1, loc);
            if (digits < 0 || digits > 15)
                throw ValueError(std::string(fn) + "()'s digits must be a whole number from 0 to 15", loc);
            return static_cast<int>(digits);
        }

        // x times 10^digits, rounded to a whole number; false when that is 2^53 or more, where not every one is a double.
        CUFF_NOINLINE inline bool scaleAndRound(double x, int digits, double &rounded)
        {
            const double scale = kPowers[digits];
            // x times 10^digits is rounded to a double, so it can sit on the other side of a half from the exact product
            // (391759.450851423 times 10^10 is ...230.5 as a double, and exactly a little less). fma gives the exact
            // product's distance from the rounded one, which is all that is needed: the rounded product can be on the
            // wrong side only by landing on the half itself, or, from 2^52 on, where it has no fraction left, by half.
            const double scaled = x * scale;
            const double size = std::fabs(scaled);
            if (!(size < 9007199254740992.0))
                return false;
            const double error = std::fma(x, scale, -scaled);
            if (size < 4503599627370496.0)
            {
                rounded = std::round(scaled);
                if (size - std::floor(size) == 0.5 && error != 0 && (error < 0) == (scaled > 0))
                    rounded = std::trunc(scaled);
            }
            else
                rounded = std::fabs(error) == 0.5 && (error > 0) == (scaled > 0) ? scaled + (scaled > 0 ? 1 : -1) : scaled;
            return true;
        }

        // The digits of the whole number m * 2^shift.
        inline std::string wholeText(uint64_t m, int shift)
        {
            std::vector<uint32_t> parts; // of nine digits, the lowest first
            for (; m; m /= 1000000000)
                parts.push_back(static_cast<uint32_t>(m % 1000000000));
            while (shift > 0)
            {
                const int step = std::min(shift, 32);
                uint64_t carry = 0;
                for (uint32_t &part : parts)
                {
                    carry += static_cast<uint64_t>(part) << step;
                    part = static_cast<uint32_t>(carry % 1000000000);
                    carry /= 1000000000;
                }
                for (; carry; carry /= 1000000000)
                    parts.push_back(static_cast<uint32_t>(carry % 1000000000));
                shift -= step;
            }
            std::string text = parts.empty() ? "0" : std::to_string(parts.back());
            for (size_t k = parts.size(); k-- > 1;)
            {
                const std::string next = std::to_string(parts[k - 1]);
                text.append(9 - next.size(), '0').append(next);
            }
            return text;
        }

        // The text of x with `digits` decimal places. It is put together from whole numbers: printf writes the decimal
        // point of the machine's language, and not every C library rounds the exact value.
        CUFF_NOINLINE inline std::string fixedText(double x, int digits)
        {
            std::string text;
            double rounded;
            if (scaleAndRound(x, digits, rounded))
            {
                text = wholeText(static_cast<uint64_t>(std::fabs(rounded)), 0);
                if (text.size() <= static_cast<size_t>(digits))
                    text.insert(0, static_cast<size_t>(digits) + 1 - text.size(), '0');
            }
            else
            {
                int exponent;
                uint64_t m = static_cast<uint64_t>(std::ldexp(std::frexp(std::fabs(x), &exponent), 53));
                exponent -= 53;
                if (exponent >= 0)
                    text = wholeText(m, exponent) + std::string(static_cast<size_t>(digits), '0');
                else
                {
                    // x is at least 2^53 / 10^15, so fewer than 50 bits are behind the point, and ten times them fits.
                    const int behind = -exponent;
                    const uint64_t one = uint64_t{1} << behind;
                    text = wholeText(m >> behind, 0);
                    uint64_t rest = m & (one - 1);
                    for (int k = 0; k < digits; ++k)
                    {
                        rest *= 10;
                        text += static_cast<char>('0' + (rest >> behind));
                        rest &= one - 1;
                    }
                    if (rest * 2 >= one)
                    {
                        size_t at = text.size();
                        while (at > 0 && text[at - 1] == '9')
                            text[--at] = '0';
                        if (at > 0)
                            ++text[at - 1];
                        else
                            text.insert(text.begin(), '1');
                    }
                }
            }
            if (digits > 0)
                text.insert(text.size() - static_cast<size_t>(digits), 1, '.');
            // -0.001 to two places is 0.00, as -0 is shown as 0.
            if (x < 0 && text.find_first_not_of("0.") != std::string::npos)
                text.insert(text.begin(), '-');
            return text;
        }
    }

    inline void registerMathDLC(std::unordered_map<std::string, NativeFn> &reg)
    {
        // One std::function type for all of them: a lambda each would add its own copy of the call machinery.
        using Fn = Value (*)(Arguments &, const SourceLocation &);
        static const struct { const char *name; Fn fn; } bitFunctions[] = {
            {"math_bit_and", bits::bit_and},
            {"math_bit_or", bits::bit_or},
            {"math_bit_xor", bits::bit_xor},
            {"math_bit_not", bits::bit_not},
            {"math_bit_shl", bits::bit_shl},
            {"math_bit_shr", bits::bit_shr},
            {"math_bit_test", bits::bit_test},
            {"math_to_base", bits::to_base},
            {"math_from_base", bits::from_base},
        };
        for (const auto &f : bitFunctions)
            reg[f.name] = f.fn;

        auto unary = [&reg](const char *name, double (*fn)(double), const char *problem)
        {
            reg[name] = [name, fn, problem](Arguments &args, const SourceLocation &loc) -> Value
            {
                expectArgCount(name, args, 1, loc);
                double x = expectNumber(name, args, 0, loc);
                return Value::makeNumber(checkedResult(name, fn(x), problem, loc));
            };
        };

        reg["math_sqrt"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_sqrt", args, 1, loc);
            double v = expectNumber("math_sqrt", args, 0, loc);
            if (v < 0)
                throw ValueError("math_sqrt() cannot take the square root of a negative number", loc);
            return Value::makeNumber(std::sqrt(v));
        };
        reg["math_abs"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_abs", args, 1, loc);
            return Value::makeNumber(std::fabs(expectNumber("math_abs", args, 0, loc)));
        };
        reg["math_pow"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_pow", args, 2, loc);
            double base = expectNumber("math_pow", args, 0, loc);
            double exponent = expectNumber("math_pow", args, 1, loc);
            double r = 0.0;
            switch (arith::power(base, exponent, r))
            {
            case arith::PowStatus::ZeroToNegative:
                throw DivisionByZeroError("math_pow() cannot raise 0 to a negative power (division by zero)", loc);
            case arith::PowStatus::NegativeToFraction:
                throw ValueError("math_pow() cannot raise a negative number to a fractional power", loc);
            case arith::PowStatus::TooLarge:
                throw ValueError("math_pow() result is too large to represent", loc);
            case arith::PowStatus::Ok:
                break;
            }
            return Value::makeNumber(r);
        };
        reg["math_round"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgRange("math_round", args, 1, 2, loc);
            double x = expectNumber("math_round", args, 0, loc);
            if (args.size() == 1)
                return Value::makeNumber(std::round(x));
            const int digits = decimals::count("math_round", args, loc);
            double rounded;
            // From 2^53 on, x is nearer the rounded decimal than any other double is.
            return Value::makeNumber(decimals::scaleAndRound(x, digits, rounded) ? rounded / decimals::kPowers[digits] : x);
        };
        reg["math_to_fixed"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_to_fixed", args, 2, loc);
            const double x = expectNumber("math_to_fixed", args, 0, loc);
            return Value::makeStr(decimals::fixedText(x, decimals::count("math_to_fixed", args, loc)));
        };
        reg["math_floor"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_floor", args, 1, loc);
            return Value::makeNumber(std::floor(expectNumber("math_floor", args, 0, loc)));
        };
        reg["math_ceil"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_ceil", args, 1, loc);
            return Value::makeNumber(std::ceil(expectNumber("math_ceil", args, 0, loc)));
        };
        reg["math_trunc"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_trunc", args, 1, loc);
            return Value::makeNumber(std::trunc(expectNumber("math_trunc", args, 0, loc)));
        };
        reg["math_sign"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_sign", args, 1, loc);
            double x = expectNumber("math_sign", args, 0, loc);
            return Value::makeNumber(x > 0 ? 1.0 : (x < 0 ? -1.0 : 0.0));
        };

        auto extremum = [&reg](const char *name, bool wantMax)
        {
            reg[name] = [name, wantMax](Arguments &args, const SourceLocation &loc) -> Value
            {
                if (args.empty())
                    throw ArgumentError(std::string(name) + "() expects at least 1 argument", loc);
                std::vector<double> nums;
                if (args.size() == 1 && args[0].isList())
                {
                    for (const auto &item : args[0].asList()->items)
                    {
                        if (!item.isNumber())
                            throw TypeError(std::string(name) + "() expects a list of numbers, found " + withArticle(item), loc);
                        nums.push_back(item.asNumber());
                    }
                    if (nums.empty())
                        throw ValueError(std::string(name) + "() cannot take an empty list", loc);
                }
                else
                {
                    for (size_t i = 0; i < args.size(); ++i)
                        nums.push_back(expectNumber(name, args, i, loc));
                }
                double best = nums[0];
                for (double n : nums)
                    best = wantMax ? std::max(best, n) : std::min(best, n);
                return Value::makeNumber(best);
            };
        };
        extremum("math_min", false);
        extremum("math_max", true);

        reg["math_clamp"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_clamp", args, 3, loc);
            double x = expectNumber("math_clamp", args, 0, loc);
            double lo = expectNumber("math_clamp", args, 1, loc);
            double hi = expectNumber("math_clamp", args, 2, loc);
            if (lo > hi)
                throw ValueError("math_clamp() expects the lower bound to be <= the upper bound", loc);
            return Value::makeNumber(std::min(std::max(x, lo), hi));
        };

        // Floored modulo: the result takes the sign of the divisor (like Python's %).
        reg["math_mod"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_mod", args, 2, loc);
            double a = expectNumber("math_mod", args, 0, loc);
            double b = expectNumber("math_mod", args, 1, loc);
            if (b == 0.0)
                throw DivisionByZeroError("math_mod() cannot divide by zero", loc);
            return Value::makeNumber(arith::floorMod(a, b));
        };

        reg["math_log"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgRange("math_log", args, 1, 2, loc);
            double x = expectNumber("math_log", args, 0, loc);
            if (!(x > 0))
                throw ValueError("math_log() requires a positive number", loc);
            if (args.size() == 1)
                return Value::makeNumber(std::log(x));
            double base = expectNumber("math_log", args, 1, loc);
            if (!(base > 0) || base == 1.0)
                throw ValueError("math_log()'s base must be positive and not 1", loc);
            // The quotient of two rounded logarithms can miss the whole number that is the answer (3 to the 5th is 243).
            const double quotient = std::log(x) / std::log(base);
            const double whole = std::round(quotient);
            const bool isWhole = std::fabs(quotient - whole) <= std::fabs(whole) * 1e-14 && std::pow(base, whole) == x;
            return Value::makeNumber(isWhole ? whole : quotient);
        };
        reg["math_log10"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_log10", args, 1, loc);
            double x = expectNumber("math_log10", args, 0, loc);
            if (!(x > 0))
                throw ValueError("math_log10() requires a positive number", loc);
            return Value::makeNumber(std::log10(x));
        };
        reg["math_log2"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_log2", args, 1, loc);
            double x = expectNumber("math_log2", args, 0, loc);
            if (!(x > 0))
                throw ValueError("math_log2() requires a positive number", loc);
            return Value::makeNumber(std::log2(x));
        };

        unary("math_exp", [](double x) { return std::exp(x); }, "result is too large to represent");
        unary("math_sin", [](double x) { return std::sin(x); }, "requires a finite number");
        unary("math_cos", [](double x) { return std::cos(x); }, "requires a finite number");
        unary("math_tan", [](double x) { return std::tan(x); }, "requires a finite number");
        unary("math_asin", [](double x) { return std::asin(x); }, "requires a number between -1 and 1");
        unary("math_acos", [](double x) { return std::acos(x); }, "requires a number between -1 and 1");
        unary("math_atan", [](double x) { return std::atan(x); }, "requires a number");

        reg["math_atan2"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_atan2", args, 2, loc);
            double y = expectNumber("math_atan2", args, 0, loc);
            double x = expectNumber("math_atan2", args, 1, loc);
            return Value::makeNumber(checkedResult("math_atan2", std::atan2(y, x), "requires finite numbers", loc));
        };
        reg["math_pi"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_pi", args, 0, loc);
            return Value::makeNumber(3.14159265358979323846);
        };
        reg["math_e"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("math_e", args, 0, loc);
            return Value::makeNumber(2.71828182845904523536);
        };
    }

}
