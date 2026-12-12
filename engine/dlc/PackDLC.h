#pragma once

#include "DLCCommon.h"

#include <cstdint>
#include <limits>

// DLC:pack: numbers and bytes laid out the way binary formats lay them out (file headers, network packets, the structs of
// C). Every field names its width and kind and, past one byte, its byte order, so a format means the same bytes on every
// machine. Bytes are a str or a list of whole numbers from 0 to 255, as in DLC:hash.

namespace cuff
{

    namespace packing
    {

        static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559,
                      "DLC:pack reads and writes IEEE 754 floats");

        enum class Kind : unsigned char
        {
            Unsigned,
            Signed,
            Float,
            Bytes,
            Text,
            Pad,
        };

        struct Field
        {
            const std::string *name;
            size_t size;
            Kind kind;
            bool bigEndian;
        };

        // The 64-bit fields stop where a number stops being exact.
        constexpr double kExactLimit = 9007199254740992.0;
        constexpr uint64_t kExactLimitBits = 9007199254740992ull;
        // Past the largest float by half a step or more, a double rounds to infinity as a float.
        constexpr double kFloatRoundsToInfinity = 340282356779733661637539395458142568448.0; // 2^128 - 2^103

        inline bool parseCount(const std::string &name, size_t from, size_t &count)
        {
            if (from == name.size())
                return false;
            count = 0;
            for (size_t k = from; k < name.size(); ++k)
            {
                const unsigned char c = static_cast<unsigned char>(name[k]);
                if (!ascii::isDigit(c))
                    return false;
                count = count * 10 + (c - '0');
                if (count > limits::kMaxStringBytes)
                    return false;
            }
            return count > 0;
        }

        inline bool parseField(const std::string &name, Field &field)
        {
            field.name = &name;
            field.bigEndian = false;
            if (name == "u8" || name == "i8")
            {
                field.kind = name[0] == 'u' ? Kind::Unsigned : Kind::Signed;
                field.size = 1;
                return true;
            }
            if (name.size() == 5 && (name.compare(3, 2, "le") == 0 || name.compare(3, 2, "be") == 0))
            {
                const char c = name[0];
                const size_t bits = name.compare(1, 2, "16") == 0 ? 16 : name.compare(1, 2, "32") == 0 ? 32 : name.compare(1, 2, "64") == 0 ? 64 : 0;
                if (bits == 0 || (c != 'u' && c != 'i' && c != 'f') || (c == 'f' && bits == 16))
                    return false;
                field.kind = c == 'u' ? Kind::Unsigned : c == 'i' ? Kind::Signed : Kind::Float;
                field.size = bits / 8;
                field.bigEndian = name[3] == 'b';
                return true;
            }
            struct Counted
            {
                const char *prefix;
                size_t length;
                Kind kind;
            };
            static constexpr Counted counted[] = {{"bytes", 5, Kind::Bytes}, {"str", 3, Kind::Text}, {"pad", 3, Kind::Pad}};
            for (const Counted &c : counted)
                if (name.compare(0, c.length, c.prefix) == 0)
                {
                    field.kind = c.kind;
                    return parseCount(name, c.length, field.size);
                }
            return false;
        }

        inline void integerRange(const Field &field, double &lo, double &hi)
        {
            if (field.size == 8)
            {
                lo = field.kind == Kind::Signed ? -kExactLimit : 0;
                hi = kExactLimit;
                return;
            }
            const double span = std::ldexp(1.0, static_cast<int>(field.size * 8));
            lo = field.kind == Kind::Signed ? -span / 2 : 0;
            hi = (field.kind == Kind::Signed ? span / 2 : span) - 1;
        }

        // ---- the failures ---------------------------------------------------------------------------------------------
        //
        // Out of line and cold, as in DLCCommon.h: on the way, a check is a compare and a branch. Each one works out again
        // what went wrong, so a caller only has to know that something did.

        // A whole number in full: the 64-bit limits are past the point where a number prints in exponent form.
        inline std::string wholeText(double d)
        {
            return std::fabs(d) < 9.2e18 && d == std::floor(d) ? std::to_string(static_cast<long long>(d)) : formatCuffNumber(d);
        }

        // How an error names a field's value: the argument itself when the format is one name, else its place.
        inline std::string valueLabel(bool single, size_t number, const Field &field)
        {
            return (single ? std::string("argument 2") : "value " + std::to_string(number)) + " (" + *field.name + ")";
        }

        inline std::string fieldLabel(bool single, size_t number, const Field &field)
        {
            return single ? "field " + *field.name : "field " + std::to_string(number) + " (" + *field.name + ")";
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badField(const char *fn, const std::string &name, size_t item, const SourceLocation &loc)
        {
            std::string hint = "a field is u8 or i8; u16, u32 or u64, i16, i32 or i64, or f32 or f64 followed by le or be (u32le); "
                               "or bytesN, strN or padN with N from 1 to " + std::to_string(limits::kMaxStringBytes);
            if (item == 0 && name.find_first_of(" ,") != std::string::npos)
                hint = "several fields are given as a list, such as [\"u16le\", \"u8\"]";
            throw ValueError(std::string(fn) + "() does not know the field \"" + name + "\"" +
                                 (item ? " (format item " + std::to_string(item) + ")" : std::string()), loc, 1, hint);
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badFormat(const char *fn, const Value &spec, const SourceLocation &loc)
        {
            if (spec.isList())
            {
                const std::vector<Value> &items = spec.asList()->items;
                for (size_t k = 0; k < items.size(); ++k)
                    if (!items[k].isStr())
                        throw TypeError(std::string(fn) + "() expects format item " + std::to_string(k + 1) + " to be a str, got " +
                                            valueTypeName(items[k].type()), loc, 1);
            }
            throw TypeError(std::string(fn) + "() expects argument 1 to be a str or a list of str, got " + valueTypeName(spec.type()), loc, 1);
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badNumber(const char *fn, const Field &field, bool single, size_t number, const Value &value,
                                                                   const SourceLocation &loc)
        {
            const std::string label = valueLabel(single, number, field);
            if (!value.isNumber())
                throw TypeError(std::string(fn) + "() expects " + label + " to be a number, got " + valueTypeName(value.type()), loc, 2);
            const double d = value.asNumber();
            if (field.kind == Kind::Float)
                throw ValueError(std::string(fn) + "() " + label + " is " + formatCuffNumber(d) + ", too large for a 32-bit float (about 3.4e38 at most)",
                                 loc, 2);
            if (d != std::floor(d))
                throw ValueError(std::string(fn) + "() " + label + " is " + formatCuffNumber(d) + ", which is not a whole number", loc, 2);
            double lo, hi;
            integerRange(field, lo, hi);
            throw ValueError(std::string(fn) + "() " + label + " is " + wholeText(d) + ", outside " + wholeText(lo) + " to " + wholeText(hi), loc, 2);
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badBytes(const char *fn, const Field &field, bool single, size_t number, const Value &value,
                                                                  const SourceLocation &loc)
        {
            const std::string label = valueLabel(single, number, field);
            std::string own;
            if (value.isList())
            {
                const std::vector<Value> &items = value.asList()->items;
                if (const size_t bad = appendByteItems(items, own))
                    throw ValueError(std::string(fn) + "() expects " + label + " to hold bytes, whole numbers from 0 to 255; item " + std::to_string(bad) +
                                         " is " + items[bad - 1].toDisplayString(), loc, 2);
            }
            else if (!value.isStr())
                throw TypeError(std::string(fn) + "() expects " + label + " to be a str or a list of bytes, got " + valueTypeName(value.type()), loc, 2);
            const std::string &bytes = value.isStr() ? value.asStr() : own;
            if (field.kind == Kind::Bytes)
                throw ValueError(std::string(fn) + "() " + label + " is " + std::to_string(bytes.size()) + " bytes long, not " + std::to_string(field.size),
                                 loc, 2);
            if (bytes.size() > field.size)
                throw ValueError(std::string(fn) + "() " + label + " is " + std::to_string(bytes.size()) + " bytes long, more than " +
                                     std::to_string(field.size), loc, 2);
            throw ValueError(std::string(fn) + "() " + label + " has a zero byte at byte " + std::to_string(bytes.find('\0') + 1) +
                                 ", where reading it back would end the text", loc, 2, "use a bytes field for data that is not text");
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badRead(const char *fn, const Field &field, bool single, size_t number, uint64_t bits,
                                                                 const SourceLocation &loc)
        {
            const std::string label = fieldLabel(single, number, field);
            if (field.kind == Kind::Float)
            {
                double d;
                if (field.size == 8)
                    std::memcpy(&d, &bits, sizeof d);
                else
                {
                    const uint32_t low = static_cast<uint32_t>(bits);
                    float f;
                    std::memcpy(&f, &low, sizeof f);
                    d = f;
                }
                throw ValueError(std::string(fn) + "() " + label + " holds " + (std::isnan(d) ? "NaN" : d > 0 ? "infinity" : "-infinity") +
                                     ", which is not a number a program can hold", loc, 2, "read its bytes with a bytes field to look at them");
            }
            const bool negative = field.kind == Kind::Signed && (bits >> 63) != 0;
            throw ValueError(std::string(fn) + "() " + label + " holds " + (negative ? "-" + std::to_string(~bits + 1) : std::to_string(bits)) +
                                 ", more than a number holds exactly (" + std::to_string(kExactLimitBits) + ")", loc, 2,
                             "read the two halves as u32 fields");
        }

        // ---- formats and fields ---------------------------------------------------------------------------------------

        // A format given as one name keeps its field here, so the common call (one field at a position) allocates nothing.
        class Format
        {
        public:
            CUFF_NOINLINE Format(const char *fn, const Value &spec, const SourceLocation &loc)
            {
                if (spec.isStr())
                {
                    single_ = true;
                    if (!parseField(spec.asStr(), one_))
                        badField(fn, spec.asStr(), 0, loc);
                    add(one_);
                    return;
                }
                if (!spec.isList())
                    badFormat(fn, spec, loc);
                const std::vector<Value> &items = spec.asList()->items;
                many_.reserve(items.size());
                for (size_t k = 0; k < items.size(); ++k)
                {
                    if (!items[k].isStr())
                        badFormat(fn, spec, loc);
                    Field field{};
                    if (!parseField(items[k].asStr(), field))
                        badField(fn, items[k].asStr(), k + 1, loc);
                    many_.push_back(field);
                    add(field);
                }
            }

            bool single() const { return single_; }
            const Field *begin() const { return single_ ? &one_ : many_.data(); }
            const Field *end() const { return single_ ? &one_ + 1 : many_.data() + many_.size(); }
            uint64_t bytes() const { return bytes_; }
            size_t values() const { return values_; }

            // One field alone is its value, so a lone pad field, which has none, cannot be read or written by itself.
            void requireValue(const char *fn, const SourceLocation &loc) const
            {
                if (single_ && one_.kind == Kind::Pad)
                    throw ValueError(std::string(fn) + "() cannot take \"" + *one_.name + "\" alone: a pad field holds no value", loc, 1,
                                     "put it in a list with the fields around it");
            }

        private:
            void add(const Field &field)
            {
                bytes_ += field.size;
                if (field.kind != Kind::Pad)
                    ++values_;
            }

            Field one_{};
            std::vector<Field> many_;
            uint64_t bytes_ = 0;
            size_t values_ = 0;
            bool single_ = false;
        };

        inline void storeBits(char *at, uint64_t v, size_t size, bool bigEndian)
        {
            for (size_t k = 0; k < size; ++k)
                at[bigEndian ? size - 1 - k : k] = static_cast<char>(static_cast<unsigned char>(v >> (8 * k)));
        }

        inline uint64_t loadBits(const unsigned char *at, size_t size, bool bigEndian)
        {
            uint64_t v = 0;
            for (size_t k = 0; k < size; ++k)
                v |= static_cast<uint64_t>(at[bigEndian ? size - 1 - k : k]) << (8 * k);
            return v;
        }

        inline void encodeField(const char *fn, const Field &field, const Value &value, bool single, size_t number, char *at,
                                std::string &scratch, const SourceLocation &loc)
        {
            switch (field.kind)
            {
            case Kind::Unsigned:
            case Kind::Signed:
            case Kind::Float:
            {
                if (!value.isNumber())
                    badNumber(fn, field, single, number, value, loc);
                const double d = value.asNumber();
                uint64_t bits;
                if (field.kind == Kind::Float && field.size == 8)
                    std::memcpy(&bits, &d, sizeof bits);
                else if (field.kind == Kind::Float)
                {
                    if (!(std::fabs(d) < kFloatRoundsToInfinity))
                        badNumber(fn, field, single, number, value, loc);
                    // Short of rounding to infinity, a number past the largest float rounds to it; that is set here rather
                    // than left to a conversion the standard does not define.
                    constexpr float kMax = std::numeric_limits<float>::max();
                    const float f = d > kMax ? kMax : d < -kMax ? -kMax : static_cast<float>(d);
                    uint32_t low;
                    std::memcpy(&low, &f, sizeof low);
                    bits = low;
                }
                else
                {
                    double lo, hi;
                    integerRange(field, lo, hi);
                    if (d != std::floor(d) || d < lo || d > hi)
                        badNumber(fn, field, single, number, value, loc);
                    bits = d < 0 ? ~static_cast<uint64_t>(-d) + 1 : static_cast<uint64_t>(d);
                }
                storeBits(at, bits, field.size, field.bigEndian);
                return;
            }
            case Kind::Bytes:
            case Kind::Text:
            {
                const std::string *bytes = &scratch;
                if (value.isStr())
                    bytes = &value.asStr();
                else if (!value.isList() || (scratch.clear(), appendByteItems(value.asList()->items, scratch) != 0))
                    badBytes(fn, field, single, number, value, loc);
                const bool fits = field.kind == Kind::Bytes ? bytes->size() == field.size
                                                            : bytes->size() <= field.size && bytes->find('\0') == std::string::npos;
                if (!fits)
                    badBytes(fn, field, single, number, value, loc);
                if (!bytes->empty())
                    std::memcpy(at, bytes->data(), bytes->size());
                return;
            }
            case Kind::Pad:
                return;
            }
        }

        inline Value decodeField(const char *fn, const Field &field, const unsigned char *at, bool single, size_t number, const SourceLocation &loc)
        {
            switch (field.kind)
            {
            case Kind::Unsigned:
            {
                const uint64_t v = loadBits(at, field.size, field.bigEndian);
                if (v > kExactLimitBits)
                    badRead(fn, field, single, number, v, loc);
                return Value::makeNumber(static_cast<double>(v));
            }
            case Kind::Signed:
            {
                uint64_t v = loadBits(at, field.size, field.bigEndian);
                if (field.size < 8 && (v >> (field.size * 8 - 1)) != 0)
                    v |= ~uint64_t(0) << (field.size * 8);
                const bool negative = (v >> 63) != 0;
                const uint64_t magnitude = negative ? ~v + 1 : v;
                if (magnitude > kExactLimitBits)
                    badRead(fn, field, single, number, v, loc);
                const double d = static_cast<double>(magnitude);
                return Value::makeNumber(negative ? -d : d);
            }
            case Kind::Float:
            {
                const uint64_t bits = loadBits(at, field.size, field.bigEndian);
                double d;
                if (field.size == 8)
                    std::memcpy(&d, &bits, sizeof d);
                else
                {
                    const uint32_t low = static_cast<uint32_t>(bits);
                    float f;
                    std::memcpy(&f, &low, sizeof f);
                    d = f;
                }
                if (!std::isfinite(d))
                    badRead(fn, field, single, number, bits, loc);
                return Value::makeNumber(d);
            }
            case Kind::Bytes:
                return Value::makeStr(std::string(reinterpret_cast<const char *>(at), field.size));
            case Kind::Text:
            {
                const void *zero = std::memchr(at, 0, field.size);
                const size_t n = zero ? static_cast<size_t>(static_cast<const unsigned char *>(zero) - at) : field.size;
                return Value::makeStr(std::string(reinterpret_cast<const char *>(at), n));
            }
            case Kind::Pad:
                break;
            }
            return Value();
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badValues(const Value &values, size_t want, const SourceLocation &loc)
        {
            if (!values.isList())
                throw TypeError("pack_encode() expects argument 2 to be a list of values, got " + valueTypeName(values.type()), loc, 2);
            throw ValueError("pack_encode() was given " + std::to_string(values.asList()->items.size()) + " value(s), but the format has " +
                                 std::to_string(want) + " field(s) that take one", loc, 2, "a pad field takes no value");
        }

        [[noreturn]] CUFF_COLD CUFF_NOINLINE inline void badPosition(long long position, uint64_t need, size_t have, bool given, const SourceLocation &loc)
        {
            if (position < 1)
                throw ValueError("pack_decode() expects a position from 1, got " + std::to_string(position), loc, 3, "the first byte is at position 1");
            throw ValueError("pack_decode() needs " + std::to_string(need) + " byte(s) from position " + std::to_string(position) +
                                 ", but the data has " + std::to_string(have), loc, given ? 3 : 2);
        }

    }

    inline void registerPackDLC(std::unordered_map<std::string, NativeFn> &reg)
    {
        reg["pack_encode"] = [](std::vector<Value> &args, const SourceLocation &loc) -> Value
        {
            using namespace packing;
            expectArgCount("pack_encode", args, 2, loc);
            const Format format("pack_encode", args[0], loc);
            format.requireValue("pack_encode", loc);
            const std::vector<Value> *values = nullptr;
            if (!format.single())
            {
                if (!args[1].isList() || args[1].asList()->items.size() != format.values())
                    badValues(args[1], format.values(), loc);
                values = &args[1].asList()->items;
            }
            ensureStringSize(format.bytes(), loc);
            std::string out(static_cast<size_t>(format.bytes()), '\0');
            std::string scratch;
            size_t offset = 0, number = 0;
            for (const Field &field : format)
            {
                if (field.kind != Kind::Pad)
                {
                    ++number;
                    const Value &value = values ? (*values)[number - 1] : args[1];
                    encodeField("pack_encode", field, value, format.single(), number, &out[offset], scratch, loc);
                }
                offset += field.size;
            }
            return Value::makeStr(std::move(out));
        };

        reg["pack_decode"] = [](std::vector<Value> &args, const SourceLocation &loc) -> Value
        {
            using namespace packing;
            expectArgRange("pack_decode", args, 2, 3, loc);
            const Format format("pack_decode", args[0], loc);
            format.requireValue("pack_decode", loc);
            const Value &data = args[1];
            if (!data.isStr() && !data.isList())
                throw TypeError("pack_decode() expects argument 2 to be a str or a list of bytes, got " + valueTypeName(data.type()), loc, 2);
            const size_t have = data.isStr() ? data.asStr().size() : data.asList()->items.size();
            const long long position = args.size() == 3 ? expectWhole("pack_decode", args, 2, loc) : 1;
            if (position < 1 || static_cast<unsigned long long>(position - 1) > have || have - static_cast<size_t>(position - 1) < format.bytes())
                badPosition(position, format.bytes(), have, args.size() == 3, loc);
            const size_t start = static_cast<size_t>(position - 1);
            // Of a list, only the bytes the format reads are made and checked, so reading it a record at a time stays
            // linear in its length.
            std::string window;
            const unsigned char *at;
            if (data.isStr())
                at = reinterpret_cast<const unsigned char *>(data.asStr().data()) + start;
            else
            {
                const std::vector<Value> &items = data.asList()->items;
                if (const size_t bad = appendByteItems(items.data() + start, static_cast<size_t>(format.bytes()), window))
                    throwNotBytes("pack_decode", 2, start + bad, items[start + bad - 1], loc);
                at = reinterpret_cast<const unsigned char *>(window.data());
            }
            if (format.single())
                return decodeField("pack_decode", *format.begin(), at, true, 1, loc);
            auto list = std::make_shared<ValueList>();
            list->items.reserve(format.values());
            size_t number = 0;
            for (const Field &field : format)
            {
                ++number;
                if (field.kind != Kind::Pad)
                    list->items.push_back(decodeField("pack_decode", field, at, false, number, loc));
                at += field.size;
            }
            return Value::makeList(std::move(list));
        };

        reg["pack_size"] = [](std::vector<Value> &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("pack_size", args, 1, loc);
            return Value::makeNumber(static_cast<double>(packing::Format("pack_size", args[0], loc).bytes()));
        };

        // `length` counts the characters of a str; data is measured in bytes.
        reg["pack_length"] = [](std::vector<Value> &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("pack_length", args, 1, loc);
            return Value::makeNumber(static_cast<double>(BytesArg("pack_length", args, 0, loc).bytes().size()));
        };
    }

}
