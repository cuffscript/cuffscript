// Memory that runs out at every point of a program: each allocation is refused in turn, alone and with those after it.
// The host gets an Outcome with E6-003 each time, nothing is thrown at it, and nothing is left behind. (The program makes no
// cycles: the last search for those needs a little memory itself, and is given up without it.)

#include <cstdlib>
#include <new>

namespace
{
    // Volatile: an optimizer may assume that `new` and `delete` change no variable of the program. Built by Apple clang 21
    // with -O2, plain variables counted wrong.
    volatile long allowed = -1; // allocations until one is refused; -1: none is
    volatile long refusals = 0; // how many more are refused after that one
    volatile long allocationsMade = 0;
    volatile long allocationsHeld = 0;

    bool refused()
    {
        ++allocationsMade;
        if (allowed < 0 || allowed-- > 0)
            return false;
        if (refusals-- > 0)
            allowed = 0;
        return true;
    }
}

void *operator new(std::size_t size)
{
    void *block = refused() ? nullptr : std::malloc(size == 0 ? 1 : size);
    if (!block)
        throw std::bad_alloc();
    ++allocationsHeld;
    return block;
}

void operator delete(void *block) noexcept
{
    if (block)
        --allocationsHeld;
    std::free(block);
}

void operator delete(void *block, std::size_t) noexcept { operator delete(block); }

#include "engine/CuffEngine.h"
#include "temp_folder.h"
#include <fstream>
#include <iostream>
#include <string>

using cuff::Engine;
using cuff::Value;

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

    const std::string kProgram = R"(use DLC:json, DLC:list
class Shape do:
    str name = "a shape with a name of some length"
    list sides = [1, 2, 3]
    map notes = {}
    func init(any first = 1) do: self.sides[1] = first end
    func to_str() do: return f"<{self.name} {self.sides}>" end
end
class Square extends Shape do:
    func grow(number by) do:
        add [by, to_str(by)] to self.sides
        self.notes[f"grown by {by}"] = copy(self.sides)
        return length(self.sides)
    end
end
func deep(number n, any held) do:
    if n is 0 do: fail "the bottom of the calls was reached" end
    return deep(n - 1, [held, n])
end
async func later(any x) do:
    list kept = [x, [x]]
    return kept + [await soon(f"a text for the task {x}")]
end
async func soon(any x) do: return to_json({"x": x}) end
list all = []
loop repeat number i = 1 ~ 3 do:
    Square s = Square(i)
    s.grow(i)
    add s to all
    any r = deep(5, s) or_else as Error e do: add e.backtrace to all end
end
any tasks = [later(1), later("two")]
loop each any t in tasks do: add await t to all end
str text = to_json(from_json("{\"a\": [1, 2, {\"b\": \"some more text\"}]}")) + to_str(all[1])
all = list_reverse(all) + [replace_all(text, p"[a-z]+", "<$0>")]
str shown = to_str(all) + "a text that is added to where it is, and long enough for that"
map keys = {}
loop repeat number i = 1 ~ 18 do: keys[f"the key with the number {i}"] = i end
loop each str key in keys do:
    remove key from keys
    shown = shown + key + ","
    shown = f"{shown}{key}{keys}"
    all = all + [key] + [shown]
    if length(keys) < 16 do: stop end
end
loop while length(all) > 1 do: remove at 1 from all end
class Kept do:
    constant list PARTS = []
    constant map NAMES = {}
    func init(any whole) do:
        add whole to self.PARTS
        self.NAMES["the name of the whole thing"] = [whole, whole]
    end
end
list whole = [Square(1), {"a key of some length": [1, [2]]}]
constant any SHARED = [whole, whole, Kept(whole)]
any loose = copy(SHARED)
add copy(SHARED[3]) to loose[1]
loose[1][1].grow(2)
SHARED[1][1].grow(2) or_else as Error e do: add e to loose end
loop repeat number i = length(loose) ~ 1 by -2 do: remove at i from loose end
loop each [str name_of, any held_by] in {"a key of some length": whole, "another key of some length": loose} do:
    [any one, list parts, str label] = [held_by, [name_of], name_of]
    label += name_of
    parts += [label]
    loose += [one, parts]
end
)";

    std::string errorOf(const Engine::Outcome &outcome) { return outcome.success ? "" : "error: " + outcome.error; }

    // Whether the strings of the C++ library take their memory from the functions above. A library that is a DLL has its own.
    bool countsEverything()
    {
        const long before = allocationsHeld;
        {
            std::string text;
            for (int i = 0; i < 100; ++i)
                text += "0123456789";
        }
        return allocationsHeld == before;
    }

    // Runs `body` with the k-th allocation refused, for every k. `body` gives "" or the error it met: the engine can do without
    // some of the memory it asks for. `keeps`: what `body` uses lives on and grows.
    template <typename Body>
    void refuseEach(const std::string &what, long alsoRefused, Body &&body, bool keeps = false)
    {
        body();
        body(); // what is made once for the process is made
        allocationsMade = 0;
        const std::string complete = body();
        check(complete.empty(), what + " runs when nothing is refused: " + complete);
        const long total = allocationsMade;
        long thrown = 0, odd = 0, left = 0;
        const bool exact = !keeps && countsEverything();
        const long step = total / 700 + 1;
        for (long k = 0; k < total; k += step)
        {
            const long before = allocationsHeld;
            allowed = k;
            refusals = alsoRefused;
            try
            {
                const std::string error = body();
                allowed = -1;
                odd += !error.empty() && error.find("E6-003") == std::string::npos;
            }
            catch (...)
            {
                allowed = -1;
                ++thrown;
            }
            left += allocationsHeld != before;
        }
        const std::string at = what + ", " + std::to_string(total) + " allocations, " + std::to_string(alsoRefused + 1) + " refused at a time: ";
        check(thrown == 0, at + std::to_string(thrown) + " times the host got an exception");
        check(odd == 0, at + std::to_string(odd) + " times the error was not E6-003");
        check(left == 0 || !exact, at + std::to_string(left) + " times something was left behind");
    }
}

int main()
{
    for (const long alsoRefused : {0L, 3L})
    {
        refuseEach("execute", alsoRefused, [] { return errorOf(Engine::execute(kProgram)); });
        refuseEach("execute with a text of its own", alsoRefused, []
                   {
                       std::string mine;
                       const long keep = std::exchange(allowed, -1);
                       mine = kProgram;
                       allowed = keep;
                       return errorOf(Engine::execute(std::move(mine), "."));
                   });
    }
    {
        Engine engine;
        check(engine.run("func twice(any x) do: return [x, x] end\nlist seen = []\n").success, "the engine is ready");
        const std::string line = "add twice(\"a text that is longer than a few letters\") to seen\nseen = []\n", name = "twice", dir = ".";
        refuseEach("run", 0, [&] { return errorOf(engine.run(line, dir)); }, true);
        refuseEach("parse", 0, []
                   {
                       const Engine::Parsed parsed = Engine::parse(kProgram);
                       return parsed.success ? std::string() : "error: " + parsed.error;
                   });
        refuseEach("call", 0, [&]
                   {
                       const long keep = std::exchange(allowed, -1);
                       std::vector<Value> arguments{Value::makeNumber(1)};
                       allowed = keep;
                       return errorOf(engine.call(name, std::move(arguments)));
                   }, true);
    }

    // Modules: one that fails and is loaded again, one that reads it meanwhile, and one that takes its place.
    {
        const std::filesystem::path folder = tempFolder("cuff_memory_modules");
        std::filesystem::create_directories(folder / "other");
        const auto module = [&](const char *name, const char *text) { std::ofstream(folder / name, std::ios::binary) << text; };
        module("shape.cuff", "str unit = \"a unit with a name of some length\"\nclass Shape do:\n    list sides = [1, 2, 3]\nend\nlist made = [Shape()]\nuse reader from .\n"
                             "if next_try() < 2 do: fail \"this is not the time to load the module\" end\n");
        module("reader.cuff", "use shape from .\nfunc read() do: return shape.unit + shape.unit end\n");
        module("other/plan.cuff", "class Plan do: str name = \"the class of the module that did not fail\" end\n");
        module("plan.cuff", "class Plan do: end\nclass Second extends Plan do: end\nlist kept = [Plan(), Second()]\nfail \"this one fails every time it is loaded\"\n");
        const std::string program = "number tries = 0\nfunc number next_try() do:\n    global tries\n    tries += 1\n    return tries\nend\n"
                                    "use shape from . or_else do: end\nany old = Shape()\nuse shape from .\nassert(length(read()) > 20 and !(old isa Shape), \"loaded again\")\n"
                                    "use plan from . or_else do:\n    use plan from ./other\nend\nassert(length(Plan().name) > 20, \"in its place\")\n";
        const std::string dir = folder.string();
        for (const long alsoRefused : {0L, 3L})
            refuseEach("modules", alsoRefused, [&] { return errorOf(Engine::execute(program, dir)); });
        std::filesystem::remove_all(folder);
    }

    // A call that is refused lets go of its arguments, wherever they had been put by then. Such a call stands in a loop: what it
    // leaves in a register that is known to hold numbers only is written over by the next pass.
    const std::string head = "class Bare do: end\nclass Two do:\n    func init(number a, str b = \"\") do: end\n    func m(number a) do: end\nend\nclass Never do: any v = 1 / 0 end\n"
                             "func f(any a, any b) do: return a end\nfunc number wrong(any a) do: return [a] end\nnumber c = 1\nTwo two = Two(1)\n";
    for (const char *call : {"f(c, Bare([c, c], c, c))", "Bare([c], c)", "Two([c], c)", "Two(c, c, [c])", "Never([c], c)", "Two(c, [c], c)", "two.m([c], c)", "two.none([c], c)", "f([c], c, c)",
                             "wrong([c])", "length([c], c)", "f(Two(1, [c]), c)", "print([c], Bare([c, c], c))"})
        for (const char *where : {"", "func run() do:\n    global c, two\n"})
        {
            const std::string program = head + where + "loop repeat number i = 1 ~ 20 do:\n    number before = c * 2 + c\n    any x = " + call + " or_else do: end\nend\n" + (*where ? "end\nrun()\n" : "");
            Engine::Options options;
            options.check = false;
            Engine::execute(program, ".", options); // what is made once and kept, such as the names
            const long before = allocationsHeld;
            const bool ran = Engine::execute(program, ".", options).success;
            const long left = allocationsHeld - before;
            check(ran && (left == 0 || !countsEverything()), std::string("a refused call leaves nothing behind: ") + call + ": " + std::to_string(left) + " blocks");
        }

    std::cout << "\n" << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
