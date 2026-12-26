#pragma once

#include "Attributes.h"
#include <cmath>
#include <cstdint>

namespace cuff::arith
{

    // a * b, rounded before anything is added to it. On a processor that has the instruction (ARM, x86 with FMA) a compiler
    // may join a product and a sum into one that rounds once, and a program would get other digits there than elsewhere.
    inline double product(double a, double b)
    {
        volatile double p = a * b;
        return p;
    }

    // Infinite or not a number: what is left when such a value is taken from itself is not a number, and otherwise 0.
    inline bool notFinite(double d)
    {
        const double rest = d - d;
        return rest != rest;
    }

    constexpr double kExactWhole = 9007199254740992.0; // 2^53: every whole number below it is a double

    inline bool isExactWhole(double d)
    {
        return std::fabs(d) < kExactWhole && static_cast<double>(static_cast<int64_t>(d)) == d;
    }

    CUFF_NOINLINE inline double floorModOfFractions(double dividend, double divisor)
    {
        double r = std::fmod(dividend, divisor);
        if (r != 0.0 && ((r < 0) != (divisor < 0)))
            r += divisor;
        return r;
    }

    // floorMod for a divisor that isExactWhole and not 0.
    inline double floorModWhole(double dividend, double divisor)
    {
        // Two whole numbers below 2^53, which is what counting loops and `n % 2` tests have, need neither fmod nor a
        // division of 64-bit integers, both many times slower than one of doubles. The rounded quotient is off by less
        // than 2^-53 of itself, so by less than 1 / |divisor|, and a quotient that is not whole is at least that far
        // from the next whole number: cutting its fraction off gives the exact whole quotient. Its product with the
        // divisor is a whole number no larger than the dividend, so that and the difference are exact too.
        if (CUFF_UNLIKELY(!isExactWhole(dividend)))
            return floorModOfFractions(dividend, divisor);
        const double r = dividend - static_cast<double>(static_cast<int64_t>(dividend / divisor)) * divisor;
        if (CUFF_LIKELY(dividend >= 0 && divisor > 0))
            return r;
        if (r == 0)
            return std::copysign(0.0, dividend);
        return (r < 0) != (divisor < 0) ? r + divisor : r;
    }

    // Floored modulo: the result takes the sign of the divisor (like Python's %), and is NaN for a divisor of 0.
    // The `%` operator and math_mod() share it.
    inline double floorMod(double dividend, double divisor)
    {
        if (CUFF_LIKELY(isExactWhole(divisor) && divisor != 0))
            return floorModWhole(dividend, divisor);
        return floorModOfFractions(dividend, divisor);
    }

    enum class PowStatus
    {
        Ok,
        ZeroToNegative,
        NegativeToFraction,
        TooLarge
    };

    // base raised to exponent, refusing what has no finite real value. The `**` operator and math_pow() share it.
    inline PowStatus power(double base, double exponent, double &result)
    {
        if (base == 0.0 && exponent < 0)
            return PowStatus::ZeroToNegative;
        if (base < 0 && exponent != std::floor(exponent))
            return PowStatus::NegativeToFraction;
        result = std::pow(base, exponent);
        if (!std::isfinite(result))
            return PowStatus::TooLarge;
        return PowStatus::Ok;
    }

}
