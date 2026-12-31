// ItemVector, which holds the items of a list: the same as a std::vector after any row of operations, with every item copied,
// moved and destroyed as often as it has to be, and no item moved when the first is taken from many.
#include "engine/CuffEngine.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    int passed = 0, failures = 0;

    void check(bool cond, const std::string &msg)
    {
        if (cond)
            ++passed;
        else
        {
            ++failures;
            std::cout << "FAIL: " << msg << "\n";
        }
    }

    // Owns memory, so that AddressSanitizer sees an item that is lost or destroyed twice, and counts those alive.
    struct Item
    {
        static long alive;
        int *value;
        Item(int v = 0) : value(new int(v)) { ++alive; }
        Item(const Item &o) noexcept : value(new int(*o.value)) { ++alive; }
        Item(Item &&o) noexcept : value(o.value)
        {
            o.value = nullptr;
            ++alive;
        }
        Item &operator=(const Item &o)
        {
            if (this != &o)
            {
                delete value;
                value = new int(*o.value);
            }
            return *this;
        }
        Item &operator=(Item &&o) noexcept
        {
            std::swap(value, o.value);
            return *this;
        }
        ~Item()
        {
            delete value;
            --alive;
        }
        bool operator==(const Item &o) const { return value && o.value && *value == *o.value; }
    };
    long Item::alive = 0;

    using Items = cuff::ItemVector<Item>;

    uint32_t state = 2463534242u;
    size_t below(size_t n)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % n;
    }

    bool same(const Items &a, const std::vector<Item> &b)
    {
        return a.size() == b.size() && a.capacity() >= a.size() && std::equal(a.begin(), a.end(), b.begin());
    }

    void againstVector()
    {
        size_t wrong = 0;
        for (int round = 0; round < 400; ++round)
        {
            Items items;
            std::vector<Item> want;
            const size_t kinds = 1 + below(14); // some rounds are about a few operations only: a queue, a stack
            for (int step = 0; step < 300; ++step)
            {
                const int v = static_cast<int>(below(1000));
                const size_t at = want.empty() ? 0 : below(want.size());
                const auto place = static_cast<std::ptrdiff_t>(at);
                switch (below(kinds))
                {
                case 0:
                case 4:
                    items.push_back(Item(v));
                    want.push_back(Item(v));
                    break;
                case 1:
                case 5:
                    if (!want.empty())
                    {
                        items.erase(items.begin());
                        want.erase(want.begin());
                    }
                    break;
                case 2:
                    if (!want.empty())
                    {
                        items.erase(items.begin() + place);
                        want.erase(want.begin() + place);
                    }
                    break;
                case 3:
                    if (!want.empty())
                    {
                        items.push_back(items[at]); // one of its own
                        want.push_back(Item(want[at]));
                    }
                    break;
                case 6:
                    if (!want.empty())
                    {
                        items.pop_back();
                        want.pop_back();
                    }
                    break;
                case 7:
                {
                    const std::vector<Item> more(below(20), Item(v));
                    items.insert(items.end(), more.begin(), more.end());
                    want.insert(want.end(), more.begin(), more.end());
                    break;
                }
                case 8:
                {
                    const std::vector<Item> more(below(5), Item(v));
                    items.insert(items.begin() + place, more.begin(), more.end());
                    want.insert(want.begin() + place, more.begin(), more.end());
                    break;
                }
                case 9:
                {
                    const auto n = static_cast<std::ptrdiff_t>(want.empty() ? 0 : below(want.size() - at + 1));
                    items.erase(items.begin() + place, items.begin() + place + n);
                    want.erase(want.begin() + place, want.begin() + place + n);
                    break;
                }
                case 10:
                {
                    const Items copy(items);
                    items = copy;
                    if (below(2))
                        items = Items(copy);
                    break;
                }
                case 11:
                    items.reserve(below(100));
                    items.insert(items.begin() + place, Item(v));
                    want.insert(want.begin() + place, Item(v));
                    break;
                case 12:
                {
                    const size_t n = below(30);
                    items.resize(n);
                    want.resize(n);
                    break;
                }
                default:
                    if (below(10) == 0)
                    {
                        items.clear();
                        want.clear();
                    }
                    else
                    {
                        const std::vector<Item> other = items; // to a std::vector and back
                        items = other;
                    }
                }
                if (!same(items, want))
                    ++wrong;
            }
        }
        check(wrong == 0, "as a std::vector: " + std::to_string(wrong) + " steps differ");
        check(Item::alive == 0, "every item is destroyed once: " + std::to_string(Item::alive) + " are left");
    }

    void queue()
    {
        Items items;
        for (int k = 0; k < 1000; ++k)
            items.push_back(Item(k));
        const Item *second = &items[1];
        items.erase(items.begin());
        check(&items[0] == second, "taking the first moves nothing");
        // One in and one out, without end: the room in front is used again.
        const size_t room = items.capacity();
        size_t most = 0;
        for (int k = 0; k < 100000; ++k)
        {
            items.push_back(Item(k));
            items.erase(items.begin());
            most = std::max(most, items.capacity());
        }
        check(most <= 4 * room, "a queue of one length keeps to its room, not " + std::to_string(most));
        items.clear();
        check(items.empty() && Item::alive == 0, "cleared");
    }

    void asAListOfAHost()
    {
        using cuff::Value;
        auto list = std::make_shared<cuff::ValueList>();
        for (const double d : {3.0, 1.0, 2.0})
            list->items.push_back(Value::makeNumber(d));
        std::sort(list->items.begin(), list->items.end(), [](const Value &a, const Value &b) { return a.asNumber() < b.asNumber(); });
        const std::vector<Value> &seen = list->items;
        check(seen.size() == 3 && seen[0].asNumber() == 1, "read as a std::vector");
        list->items = std::vector<Value>{Value::makeStr("a"), Value::makeStr("b")};
        cuff::Engine engine;
        engine.set("xs", Value::makeList(list));
        check(engine.run("remove at 1 from xs\nadd \"c\" to xs").success, "a program takes the first of a host's list");
        check(list->items.size() == 2 && list->items.front().asStr() == "b" && list->items.back().asStr() == "c", "and the host sees what is left");
    }
}

int main()
{
    againstVector();
    queue();
    asAListOfAHost();
    std::cout << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
