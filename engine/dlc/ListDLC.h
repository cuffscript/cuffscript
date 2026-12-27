#pragma once

#include "../common/Arithmetic.h"
#include "DLCCommon.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cuff
{

    // A hash for list_unique: equal values have equal hashes. All of a list or a map is looked at, but only some of what is
    // inside its elements, so that the work stays in proportion to the value; values that differ only further down share a
    // hash and are told apart by comparing them.
    inline uint64_t valueHash(const Value &v, int depth = 0)
    {
        constexpr size_t kInside = 8;
        constexpr int kDepth = 3;
        const texthash::Key &key = texthash::key();
        uint64_t h = texthash::mix64(key.k0 ^ static_cast<uint64_t>(v.type()));
        auto add = [&h](uint64_t x) { h = texthash::mix64(h * 31 + x); };
        switch (v.type())
        {
        case ValueType::Number:
        {
            const double d = v.asNumber() == 0 ? 0 : v.asNumber(); // -0 is equal to 0
            uint64_t bits;
            std::memcpy(&bits, &d, sizeof bits);
            add(bits);
            break;
        }
        case ValueType::Boolean:
            add(v.asBool() ? 1 : 2);
            break;
        case ValueType::Str:
            add(v.asStrData().hash());
            break;
        case ValueType::List:
        {
            const auto &items = v.asList()->items;
            add(items.size());
            if (depth < kDepth)
                for (size_t k = 0; k < items.size() && (depth == 0 || k < kInside); ++k)
                    add(valueHash(items[k], depth + 1));
            break;
        }
        case ValueType::Map:
        {
            const ValueMap &map = *v.asMap();
            const auto &keys = map.keys();
            const auto &values = map.values();
            uint64_t sum = keys.size(); // a sum, since two equal maps may hold their keys in different orders
            if (depth < kDepth && (depth == 0 || keys.size() <= kInside))
                for (size_t k = 0; k < keys.size(); ++k)
                    sum += texthash::mix64(texthash::of(keys[k]) * 31ULL + valueHash(values[k], depth + 1));
            add(sum);
            break;
        }
        case ValueType::Match:
            add(texthash::of(v.asMatch()->wholeMatch));
            break;
        case ValueType::Pattern:
            add(texthash::of(v.asPattern()->source));
            break;
        case ValueType::Object:
            add(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(v.asObject().get())));
            break;
        default:
            break;
        }
        return h;
    }

    // What `item`, a list, has at `position`, counted as an index is.
    inline const Value &sortKeyAt(const Value &item, long long position, size_t at, const SourceLocation &loc)
    {
        if (!item.isList())
            throw TypeError("list_sort_by() sorts by a position in a list of lists, and item " + std::to_string(at + 1) + " is " + withArticle(item), loc, 1,
                            item.isMap() || item.isObject() ? "a list of maps or objects is sorted by the name of a key or field" : "");
        const auto &items = item.asList()->items;
        const long long real = position > 0 ? position - 1 : static_cast<long long>(items.size()) + position;
        if (real < 0 || static_cast<unsigned long long>(real) >= items.size())
            throw IndexError(ErrorCode::IndexOutOfRange,
                             "list_sort_by(): item " + std::to_string(at + 1) + " has no position " + std::to_string(position) + " (length " +
                                 std::to_string(items.size()) + ")",
                             loc, "every item needs the position that the list is sorted by");
        return items[static_cast<size_t>(real)];
    }

    // What `item` has under `key`: the value of a map's key or of an object's field. The messages count the items from 1.
    inline const Value &sortKeyOf(const Value &item, const std::string &key, size_t at, const SourceLocation &loc)
    {
        const std::string where = "list_sort_by(): item " + std::to_string(at + 1);
        if (item.isMap())
        {
            if (const Value *v = item.asMap()->get(key))
                return *v;
            throw KeyError(where + " has no key " + utf8::quoted(key), loc, "every item needs the key that the list is sorted by");
        }
        if (!item.isObject())
            throw TypeError("list_sort_by() sorts a list of maps or objects, and item " + std::to_string(at + 1) + " is " + withArticle(item), loc, 1,
                            item.isList() ? "a list of lists is sorted by a position in them, such as list_sort_by(xs, 2)"
                                          : "a list of numbers or of strings is sorted by list_sort()");
        const ObjectData &object = *item.asObject();
        for (size_t k = 0; k < object.cls->fields.size() && k < object.fields.size(); ++k)
        {
            const ClassInfo::Field &field = object.cls->fields[k];
            if (field.name != key)
                continue;
            if (field.isPrivate)
                throw CuffRuntimeError(ErrorCode::PrivateMemberAccess, where + ": '" + key + "' is a private field of '" + field.declaredIn->name + "'", loc,
                                       "a list is sorted by a field that the whole program can see");
            return object.fields[k];
        }
        throw CuffRuntimeError(ErrorCode::UnknownMember, where + ": class '" + object.cls->name + "' has no field '" + utf8::clip(key, utf8::kQuotedChars) + "'", loc);
    }

    // A program has no NaN, but a list that its host made can: it is neither before nor after any number, so a list with one
    // has no order.
    CUFF_NOINLINE inline void requireOrder(const char *fn, const Value &v, const SourceLocation &loc)
    {
        if (v.isNumber() && std::isnan(v.asNumber()))
            throw ValueError(std::string(fn) + "() cannot order a list that contains NaN", loc);
    }

    inline void registerListDLC(std::unordered_map<std::string, NativeFn> &reg)
    {
        reg["list_sort"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_sort", args, 1, loc);
            const auto &src = expectList("list_sort", args, 0, loc).items;
            auto out = makeRef<ValueList>();
            out->items = src;

            // Only homogeneous number or string lists are orderable.
            bool allNumbers = std::all_of(src.begin(), src.end(), [](const Value &v)
                                          { return v.isNumber(); });
            bool allStrings = std::all_of(src.begin(), src.end(), [](const Value &v)
                                          { return v.isStr(); });
            if (allNumbers)
            {
                for (const Value &v : src)
                    requireOrder("list_sort", v, loc);
                std::sort(out->items.begin(), out->items.end(), [](const Value &a, const Value &b)
                          { return a.asNumber() < b.asNumber(); });
            }
            else if (allStrings)
            {
                std::sort(out->items.begin(), out->items.end(), [](const Value &a, const Value &b)
                          { return a.asStr() < b.asStr(); });
            }
            else
            {
                throw TypeError("list_sort() requires a list of all numbers or all strings (mixed/other types aren't orderable)", loc);
            }
            return Value::makeList(std::move(out));
        };

        reg["list_sort_by"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_sort_by", args, 2, loc);
            const auto &src = expectList("list_sort_by", args, 0, loc).items;
            const bool byPosition = args[1].isNumber();
            if (!byPosition && !args[1].isStr())
                throw TypeError("list_sort_by() expects argument 2 to be a str (a key or a field) or a number (a position), got " + typeNameOf(args[1]), loc, 2);
            const long long position = byPosition ? expectWhole("list_sort_by", args, 1, loc) : 0;
            if (byPosition && position == 0)
                throw IndexError(ErrorCode::ZeroIndexAccess, "list_sort_by(): position 0 does not exist — CuffScript indexing starts at 1", loc,
                                 "use 1 for the first element, or -1 for the last");
            const std::string key = byPosition ? "position " + std::to_string(position) : expectStr("list_sort_by", args, 1, loc);
            const std::string shown = byPosition ? key : utf8::quoted(key);
            // The keys are looked up once, and the places sorted by them. Items whose keys are equal keep their order,
            // which the place decides.
            std::vector<std::pair<const Value *, size_t>> order;
            order.reserve(src.size());
            for (size_t i = 0; i < src.size(); ++i)
            {
                const Value &v = byPosition ? sortKeyAt(src[i], position, i, loc) : sortKeyOf(src[i], key, i, loc);
                const bool first = i == 0;
                if ((!v.isNumber() && !v.isStr()) || (!first && v.type() != order[0].first->type()))
                    throw TypeError("list_sort_by() needs all numbers or all strings to sort by; the type of " + shown + " is " + typeNameOf(v) + " in item " +
                                        std::to_string(i + 1) + (first ? "" : " and " + typeNameOf(*order[0].first) + " in item 1"),
                                    loc);
                requireOrder("list_sort_by", v, loc);
                order.emplace_back(&v, i);
            }
            std::sort(order.begin(), order.end(), [](const auto &a, const auto &b)
                      {
                          if (a.first->isNumber())
                          {
                              const double x = a.first->asNumber(), y = b.first->asNumber();
                              return x < y || (!(y < x) && a.second < b.second);
                          }
                          const int c = a.first->asStr().compare(b.first->asStr());
                          return c < 0 || (c == 0 && a.second < b.second);
                      });
            auto out = makeRef<ValueList>();
            out->items.reserve(src.size());
            for (const auto &place : order)
                out->items.push_back(src[place.second]);
            return Value::makeList(std::move(out));
        };

        reg["list_reverse"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_reverse", args, 1, loc);
            auto out = makeRef<ValueList>();
            out->items = expectList("list_reverse", args, 0, loc).items;
            std::reverse(out->items.begin(), out->items.end());
            return Value::makeList(std::move(out));
        };

        reg["list_join"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_join", args, 2, loc);
            const auto &items = expectList("list_join", args, 0, loc).items;
            const std::string &sep = expectStr("list_join", args, 1, loc);
            // Added up a piece at a time, so the total never passes twice the limit: separator times count could wrap
            // around a 32-bit size_t (WebAssembly, 32-bit Android) and slip past the check.
            size_t total = 0;
            for (size_t i = 0; i < items.size(); ++i)
            {
                if (!items[i].isStr())
                    throw TypeError("list_join() requires every element to be a str (index " + std::to_string(i + 1) +
                                        " is " + withArticle(items[i]) + ") — use to_str() first",
                                    loc);
                total += (i ? sep.size() : 0) + items[i].asStr().size();
                ensureStringSize(total, loc);
            }
            std::string out;
            out.reserve(total);
            for (size_t i = 0; i < items.size(); ++i)
            {
                if (i)
                    out += sep;
                out += items[i].asStr();
            }
            return Value::makeStr(std::move(out));
        };

        reg["list_unique"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_unique", args, 1, loc);
            const auto &src = expectList("list_unique", args, 0, loc).items;
            auto out = makeRef<ValueList>();

            // Values of two types are never equal, so each type is kept apart: numbers and strings in hash sets (a str's
            // hash is keyed per process, so text from outside cannot crowd one place), booleans and `empty` by a flag,
            // and lists, maps and the rest by a hash of what they hold. One list that stands in many places is looked
            // at once.
            std::unordered_set<double> numbers;
            std::unordered_set<std::string_view, texthash::Hasher> strings;
            bool seenTrue = false, seenFalse = false, seenEmpty = false;
            std::unordered_multimap<uint64_t, const Value *> others;
            std::unordered_set<const void *> met;
            for (const auto &v : src)
            {
                bool fresh;
                switch (v.type())
                {
                case ValueType::Number:
                    fresh = numbers.insert(v.asNumber()).second;
                    break;
                case ValueType::Str:
                    fresh = strings.insert(std::string_view(v.asStr())).second;
                    break;
                case ValueType::Boolean:
                    fresh = !(v.asBool() ? seenTrue : seenFalse);
                    (v.asBool() ? seenTrue : seenFalse) = true;
                    break;
                case ValueType::Empty:
                    fresh = !seenEmpty;
                    seenEmpty = true;
                    break;
                default:
                {
                    const void *where = v.isList() ? static_cast<const void *>(v.asList().get())
                                        : v.isMap() ? static_cast<const void *>(v.asMap().get())
                                                    : nullptr;
                    fresh = !where || met.insert(where).second;
                    if (!fresh)
                        break;
                    const uint64_t h = valueHash(v);
                    const auto alike = others.equal_range(h);
                    fresh = std::none_of(alike.first, alike.second, [&](const auto &known)
                                         { return valuesEqual(*known.second, v, loc); });
                    if (fresh)
                        others.emplace(h, &v);
                    break;
                }
                }
                if (fresh)
                    out->items.push_back(v);
            }
            return Value::makeList(std::move(out));
        };

        reg["list_sum"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_sum", args, 1, loc);
            double total = 0;
            for (const auto &v : expectList("list_sum", args, 0, loc).items)
            {
                if (!v.isNumber())
                    throw TypeError("list_sum() requires a list of numbers, found " + withArticle(v), loc);
                total += v.asNumber();
            }
            return Value::makeNumber(checkedResult("list_sum", total, "result is too large to represent", loc));
        };

        reg["list_average"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_average", args, 1, loc);
            const auto &items = expectList("list_average", args, 0, loc).items;
            if (items.empty())
                throw ValueError("list_average() cannot take an empty list", loc);
            double total = 0;
            for (const auto &v : items)
            {
                if (!v.isNumber())
                    throw TypeError("list_average() requires a list of numbers, found " + withArticle(v), loc);
                total += v.asNumber();
            }
            return Value::makeNumber(checkedResult("list_average", total, "found a sum that is too large to represent", loc) / static_cast<double>(items.size()));
        };

        // Flattens exactly one level; nested lists inside child lists are preserved.
        reg["list_flatten"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgCount("list_flatten", args, 1, loc);
            auto out = makeRef<ValueList>();
            for (const auto &v : expectList("list_flatten", args, 0, loc).items)
            {
                if (v.isList())
                {
                    ensureItemCount(out->items.size() + v.asList()->items.size(), loc);
                    out->items.insert(out->items.end(), v.asList()->items.begin(), v.asList()->items.end());
                }
                else
                {
                    ensureItemCount(out->items.size() + 1, loc);
                    out->items.push_back(v);
                }
            }
            return Value::makeList(std::move(out));
        };

        // Inclusive range; defaults to ±1 based on the direction of start and end.
        reg["list_range"] = [](Arguments &args, const SourceLocation &loc) -> Value
        {
            expectArgRange("list_range", args, 2, 3, loc);
            double start = expectNumber("list_range", args, 0, loc);
            double end = expectNumber("list_range", args, 1, loc);
            double step = start <= end ? 1.0 : -1.0;
            if (args.size() == 3)
            {
                step = expectNumber("list_range", args, 2, loc);
                if (step == 0.0)
                    throw ValueError("list_range()'s step must not be 0", loc);
            }
            auto out = makeRef<ValueList>();
            if ((step > 0 && start > end) || (step < 0 && start < end))
                return Value::makeList(std::move(out));
            // Decimal steps are rounded, so a whole number of them can miss the end by the rounding of the numbers that
            // go into it (0.3 / 0.1 is a little less than 3). That counts as reaching it, and the last item is the end.
            // Whole numbers are not rounded.
            const double span = end - start;
            const double whole = std::round(span / step);
            const double rounding = (std::fabs(start) + std::fabs(end) + std::fabs(span)) * std::numeric_limits<double>::epsilon();
            const bool rounded = start != std::floor(start) || step != std::floor(step);
            const bool reaches = rounded && std::fabs(arith::product(whole, step) - span) <= rounding;
            const double count = (reaches ? whole : std::floor(span / step)) + 1;
            if (!(count <= static_cast<double>(limits::kMaxCollectionItems)))
                throw CuffRuntimeError(ErrorCode::SizeLimitExceeded, "collection exceeds the maximum allowed size", loc);
            size_t n = static_cast<size_t>(count);
            out->items.reserve(n);
            for (size_t i = 0; i < n; ++i)
                out->items.push_back(Value::makeNumber(start + arith::product(static_cast<double>(i), step)));
            if (reaches && n > 1)
                out->items.back() = Value::makeNumber(end);
            return Value::makeList(std::move(out));
        };
    }

}
