// The check of a program before it runs (engine/check). What it knows about the library functions is compared with what
// the functions do, and what it reports with what a run without it raises.
#include "engine/CuffEngine.h"
#include "temp_folder.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    int failures = 0;

    void expect(bool ok, const std::string &what)
    {
        if (ok)
            return;
        ++failures;
        std::printf("FAIL: %s\n", what.c_str());
    }

    // The code of the first error of a report, such as "E4-005"; "" for success.
    std::string codeOf(const cuff::Engine::Outcome &outcome)
    {
        return outcome.success ? std::string() : outcome.error.substr(1, outcome.error.find(']') - 1);
    }

    bool refused(const cuff::Engine::Outcome &outcome) { return !outcome.success && outcome.error.find("Check Error") != std::string::npos; }

    // ---- the table of signatures against the functions ----------------------------------------------------------------

    struct Literal
    {
        cuff::Kinds kind;
        const char *text;
    };

    // One value of each type. The list and the str are such that most functions take them.
    const Literal kLiterals[] = {
        {cuff::kEmptyKind, "empty"},         {cuff::kNumberKind, "2"},         {cuff::kBooleanKind, "true"},
        {cuff::kStrKind, "\"u8\""},          {cuff::kListKind, "[2]"},         {cuff::kMapKind, "{\"a\": \"1\"}"},
        {cuff::kMatchKind, "match(\"a\", p\"a\")"}, {cuff::kPatternKind, "p\"a\""}, {cuff::kObjectKind, "Thing()"},
    };

    const char *literalOf(cuff::Kinds kinds)
    {
        for (const Literal &l : kLiterals)
            if ((kinds & l.kind) && (l.kind != cuff::kEmptyKind || kinds == cuff::kEmptyKind))
                return l.text;
        return "empty";
    }

    class Signatures
    {
    public:
        Signatures() : root_(tempFolder("cuff_check_test"))
        {
            std::filesystem::create_directories(root_);
            options_.rootDir = root_.string();
            options_.networkEnabled = false;
            options_.check = false;
            engine_ = std::make_unique<cuff::Engine>(options_);
            std::string use = "class Thing do: end\n";
            for (const cuff::DLCEntry &library : cuff::dlcTable())
                use += std::string("use DLC:") + library.name + "\n";
            prelude_ = use;
            expect(engine_->run(use, options_.rootDir).success, "loading every library");
        }
        ~Signatures()
        {
            std::error_code ignored;
            std::filesystem::remove_all(root_, ignored);
        }

        void run()
        {
            const char *last = "";
            for (const cuff::Signature &s : cuff::kSignatures)
            {
                expect(std::strcmp(last, s.name) < 0, std::string("the table is in order at ") + s.name);
                last = s.name;
                const bool there = *s.library == 0 || cuff::dlcInBuild(s.library);
                if (there)
                    function(s);
            }
            // Every function has its row.
            cuff::NativeTable natives;
            cuff::registerBuiltins(natives);
            for (const cuff::DLCEntry &library : cuff::dlcTable())
                library.registerFn(natives, cuff::DLCOptions());
            for (const auto &entry : natives)
                expect(cuff::signatureOf(entry.first.c_str()) != nullptr, "no row in kSignatures for " + entry.first);
        }

    private:
        std::filesystem::path root_;
        cuff::Engine::Options options_;
        std::unique_ptr<cuff::Engine> engine_;
        std::string prelude_;
        int calls_ = 0;

        void function(const cuff::Signature &s)
        {
            std::vector<cuff::Kinds> params;
            size_t least = 0;
            bool endless = false;
            cuff::SignatureReader word(s);
            const cuff::Kinds result = word.kinds;
            while (word.next())
            {
                params.push_back(word.kinds);
                least += word.optional || word.repeated ? 0 : 1;
                endless = endless || word.repeated;
            }
            const size_t most = endless ? params.size() + 1 : params.size();
            for (size_t count = 0; count <= most + 1; ++count)
            {
                std::vector<std::string> args;
                for (size_t k = 0; k < count; ++k)
                    args.push_back(literalOf(params.empty() ? cuff::kAnyKind : params[std::min(k, params.size() - 1)]));
                const std::string code = call(s, args, result);
                const bool fits = count >= least && (endless || count <= params.size());
                expect((code == "E4-010") == !fits, std::string(s.name) + " with " + std::to_string(count) + " arguments gives " + code);
                if (!fits)
                    continue;
                for (size_t k = 0; k < count; ++k)
                    for (const Literal &l : kLiterals)
                    {
                        std::vector<std::string> other = args;
                        other[k] = l.text;
                        const std::string got = call(s, other, result);
                        const bool takes = (params[std::min(k, params.size() - 1)] & l.kind) != 0;
                        const bool networkOff = std::string(s.library) == "network" && got == "E5-005";
                        const bool earlier = got == "E4-025" && k > 0; // the value of an argument before it
                        expect(takes || got == "E4-005" || networkOff || earlier,
                               std::string(s.name) + "(" + join(other) + ") is refused by the table, and gives " + (got.empty() ? "a value" : got));
                        // What the table lets through and the function refuses by its type alone: the row could say more.
                        if (takes && got == "E4-005" && !inside(s.name))
                            expect(false, std::string(s.name) + "(" + join(other) + ") passes the table, and gives E4-005");
                    }
            }
        }

        // Functions that look at the types inside a list, or at one argument together with another.
        static bool inside(const std::string &name)
        {
            for (const char *other : {"contains", "csv_write", "csv_write_records", "list_join", "list_sort_by", "math_max", "math_min", "pack_decode", "pack_encode",
                                      "pack_size", "index_of", "task_done"})
                if (name == other)
                    return true;
            return false;
        }

        static std::string join(const std::vector<std::string> &args)
        {
            std::string out;
            for (const std::string &a : args)
                out += (out.empty() ? "" : ", ") + a;
            return out;
        }

        // The code of the error of name(args); "" when it gives a value, which must be of a type in `result`.
        std::string call(const cuff::Signature &s, const std::vector<std::string> &args, cuff::Kinds result)
        {
            ++calls_;
            const std::string name = s.name;
            if (name == "input" && (args.empty() || (args.size() == 1 && args[0][0] == '"')))
                return ""; // reads what is not there
            const std::string text = name + "(" + join(args) + ")";
            const cuff::Engine::Outcome outcome = engine_->run("func any f" + std::to_string(calls_) + "() do: return type_of(" + text + ") end", options_.rootDir);
            expect(outcome.success, "declaring a call of " + text);
            const cuff::Engine::Outcome ran = engine_->call("f" + std::to_string(calls_));
            const std::string code = codeOf(ran);
            const cuff::Engine::Outcome looked = cuff::Engine::check(prelude_ + text + "\n");
            const std::string found = codeOf(looked);
            expect(found.empty() || found == code || code == "E5-005" || code == "E4-025", text + " is reported as " + found + " and gives " + (code.empty() ? "a value" : code));
            if (code.empty() && !ran.exited)
            {
                bool known = false;
                for (unsigned k = 0; k <= static_cast<unsigned>(cuff::ValueType::Object); ++k)
                    known = known || ((result & (1u << k)) && ran.value.asStr() == (k == static_cast<unsigned>(cuff::ValueType::Object) ? "Thing" : cuff::valueTypeName(static_cast<cuff::ValueType>(k))));
                expect(known, text + " gives a " + ran.value.asStr() + ", which its row does not say");
            }
            return code;
        }
    };

    // ---- what is reported, and what is not ------------------------------------------------------------------------------

    using Texts = std::vector<std::string>;

    std::string folder; // of the modules below

    // Runs the texts one after the other in one engine; the outcome of the last one that ran.
    cuff::Engine::Outcome runAll(const Texts &texts, bool last, const cuff::Engine::Options &options = {}, void (*prepare)(cuff::Engine &) = nullptr)
    {
        cuff::Engine engine(options);
        if (prepare)
            prepare(engine);
        cuff::Engine::Outcome outcome;
        for (size_t k = 0; k < texts.size(); ++k)
        {
            outcome = engine.run(texts[k], folder, last && k + 1 == texts.size());
            if (!outcome.success)
                break;
        }
        return outcome;
    }

    void module(const std::string &name, const std::string &text) { std::ofstream(std::filesystem::path(folder) / (name + ".cuff"), std::ios::binary) << text; }

    // Programs that are right as far as can be known: the check says nothing, and they run.
    void accepted()
    {
        const Texts programs = {
            // a function that a block of the top level declares, and may declare in two ways
            "if true do: func f(number a) do: return a end else do: func f(str a, str b) do: return a end end\nprint(f(1))\n",
            // or that has an `or_else`
            "func f() do: return 1 end or_else do: print(2) end\nfunc g() do: return f() end\nprint(f() + g())\n",
            // a name that a loop declares on its first pass and uses on the next
            "loop repeat number i = 1 ~ 3 do:\n    if i > 1 do: print(late) end\n    if i is 1 do: number late = 5 end\nend\n",
            // the same in the handler of a statement, which has names of its own
            "loop repeat number j = 1 ~ 2 do:\n    print(1 / 0) or_else do:\n        loop repeat number i = 1 ~ 3 do:\n            if i > 1 do: print(late) end\n"
            "            number late = i\n        end\n    end\nend\n",
            // Where a handler or a `with` block may have declared a name of its own, the name can still be the one outside:
            // behind a branch that was not taken, on the first pass of a loop, after a loop over nothing
            "if true do: list xs = [1] end\nprint(1 / 0) or_else do:\n    if false do: number xs = 5 end\n    add 2 to xs\nend\nprint(xs)\n",
            "if true do: list xs = [1] end\nprint(1 / 0) or_else do:\n    loop repeat number i = 1 ~ 1 do:\n        add 2 to xs\n        number xs = 5\n    end\nend\n"
            "print(xs)\n",
            "if true do: list xs = [1] end\nprint(1 / 0) or_else do:\n    loop each number xs in [] do: end\n    add 2 to xs\nend\nprint(xs)\n",
            "func f(boolean b) do:\n    if true do: list v = [1] end\n    print(1 / 0) or_else do:\n        if b do: str v = \"a\" end\n        add 2 to v\n        return v\n    end\nend\n"
            "print(f(false))\n",
            "if true do: constant list KA = [1] end\nprint(1 / 0) or_else do:\n    loop repeat number i = 1 ~ 1 do:\n        print(KA[1])\n        constant number KA = 5\n    end\nend\n",
            // or a member of the object
            "class P do: list n = [] end\nP p = P()\nwith p do:\n    if false do: number n = 1 end\n    add 2 to n\n    print(n)\nend\n",
            "class P do: list n = [] end\nP p = P()\nwith p do:\n    loop repeat number i = 1 ~ 1 do:\n        add 2 to n\n        number n = 1\n    end\nend\nprint(p.n)\n",
            // a bridge that a handler or a `with` block makes is there for the rest of the call
            "class O do: end\nnumber g = 1\nnumber h = 2\nfunc f() do:\n    print(1 / 0) or_else do: global g end\n    with O() do: global h end\n    return g + h\nend\nprint(f())\n",
            // and a name that the handler declares after it is another variable
            "number g = 1\nfunc f() do:\n    print(1 / 0) or_else do:\n        global g\n        g = 5\n        str g = \"x\"\n        g = \"y\"\n    end\n    return g + 1\nend\nprint(f())\n",
            // one name with two types in two blocks
            "if false do: number x = 1 else do: str x = \"a\" end\nx = \"b\"\nprint(x + \"c\")\n",
            // what a failed declaration leaves
            "number n = to_number(\"x\") or_else do: end\nempty e = n\nif n is empty do: n = 1 end\nprint(n + 1)\n",
            // guarded, also by the handler of an outer statement
            "print(\"a\" + 1) or_else do: end\nif true do: print(missing) end or_else as Error e do: print(e.code) end\nnope() or_else as any e do: end\n",
            // a handler that itself uses what the statement declared
            "number a = \"x\" or_else do: a = 1 end\nprint(a * 2)\n",
            // a name in a `with` block can be a member of an object of a class that extends the declared one
            "class A do: end\nclass B extends A do:\n    number size = 1\n    func grow(number by) do: self.size = self.size + by end\nend\nA a = B()\n"
            "with a do:\n    print(size)\n    grow(2)\n    print(.size)\nend\nprint(a.size)\na.grow(1)\na.size = 4\n",
            // methods that a child has in another form, and members that only a child has
            "class A do:\n    func f() do: return 1 end\n    func g() do: return self.f(1) + self.only end\nend\n"
            "class B extends A do:\n    number only = 2\n    func f(number n) do: return n end\nend\nA a = B()\nprint(a.g(), a.f(3))\n",
            // a function of the program in place of a built-in one
            "func length(str a, str b) do: return a + b end\nprint(length(\"a\", \"b\"))\n",
            // `any` holds everything, and a value of several types may be the right one
            "any v = \"5\"\nprint(v + \"1\")\nv = 5\nprint(v + 1)\nstr s = find(\"abc\", p\"b\")\nprint(s.length())\n",
            // a function that ends in other ways than `return`
            "func number never() do: fail \"no\" end\nfunc number leaves() do: exit(0) end\nfunc number other() do: never() end\n"
            "func number turns() do: loop while true do: return 1 end end\nprint(turns())\nnever() or_else do: end\n",
            // variables that have the names of functions, types and members
            "number count = 2\nlist list = [count]\nnumber number = list[1]\nprint(list.length(), number)\n",
            // a task is an object; its result can be anything
            "async func number later() do: return 1 end\nTask t = later()\nnumber n = await t\nany u = later()\nprint(n, await u, t.done())\n",
            // an error can be of a class of the program
            "class Mine extends Error do: number level = 2 end\nfail Mine(\"m\") or_else as Error e do: if e isa Mine do: print(e.level) end end\n",
            // a constant whose value could not be worked out can be given another
            "constant number A = to_number(\"x\") or_else do: A = 1 end\nconstant list B = [1][5] or_else do: end\nB = [2]\nadd A to B\nprint(A, B)\n",
            // what a constant's value was made from, and a copy of the constant, can be changed
            "list row = [1]\nconstant list ROWS = [row, {}]\nadd 2 to row\nlist mine = copy(ROWS)\nadd 3 to mine[1]\nmine[2][\"k\"] = 1\nprint(ROWS, mine)\n",
            // names in a `with` block around a constant that are variables of the block, or members only of the class of the object
            "class P do: number n = 1 end\nclass Q extends P do: number m = 1 end\nconstant P KP = Q()\nnumber m = 5\nwith KP do:\n    number n = 2\n    n = 3\n    print(n, m)\nend\n"
            "with P() do:\n    n = 2\n    .n = 3\nend\n",
            "class P do: list n = [1] end\nconstant P KP = P()\nwith copy(KP) do:\n    add 1 to n\n    n[1] = 2\n    n = []\nend\nP p = KP\nif false do: p.n = [] end\nprint(KP.n)\n",
            // names in brackets: whether an item fits is known for a list that is written there, and nothing else; a loop over nothing takes
            // nothing apart
            "any pair = [1, \"x\"]\n[number a, str b] = pair\nfunc f() do: return [1] end\n[any c] = f()\na += c\nprint(a, b)\n",
            "map m = {}\nloop each [number k, number v] in m do: print(k + v) end\nlist xs = []\nloop each [str a, str b, str c] in xs do: print(a) end\n",
            "[number a, number b] = [1, 2, 3] or_else do:\n    a = 1\n    b = 2\nend\nprint(a + b)\n",
            "if true do: [str a, list b] = [\"x\", []] end\nif false do: [number c, any d] = [1, 2] else do: [str c, any d] = [\"c\", 2] end\nprint(c + \"d\", b)\n",
            "func list f(list rows) do:\n    loop each [number a, number b] in rows do: number late = a end\n    return [a, b, late]\nend\nprint(f([[1, 2]]))\n",
            "constant [number A, list B] = [1, [2]]\nlist c = copy(B)\nc[1] += A\nprint(c)\n",
            // a place that is changed is read before it is written, and an item can be of any type
            "list xs = [1, \"a\", [1]]\nxs[1] += 1\nxs[2] += \"b\"\nxs[3] += [2]\nmap m = {\"k\": \"a\"}\nm[\"k\"] += \"b\"\nany v = 1\nv = \"a\"\nv += \"b\"\nprint(xs, m, v)\n",
            "class P do:\n    number n = 1\n    any v = \"a\"\n    func up() do: self.n += 1 end\nend\nP p = P()\np.up()\nwith p do:\n    n += 1\n    .v += \"b\"\nend\nprint(p.n, p.v)\n",
            // a loop with a step may not run at all, so what it declares may not be there
            "loop repeat number i = 1 ~ 0 by 1 do: number late = 1 end\nstr i = \"a\"\nprint(i)\n",
            "if true do: str i = \"a\" end\nprint(1 / 0) or_else do:\n    loop repeat number i = 1 ~ 0 by 1 do: end\n    print(i + \"b\")\nend\n",
            "func f(number a, number b = a * 2) do: return a + b end\nprint(f(1), f(1, 2))\n",
            "map m = {to_str(1): 2}\nloop each str k in m do: print(k, m[k]) end\nprint(match(\"ab\", p\"<x:a>\")[\"x\"])\n",
            // a function that never gets to its end, by way of others
            "class Bomb do: func str to_str() do: fail \"no text\" end end\nclass Dog extends Bomb do: func str to_str() do: super.to_str() end end\n"
            "func number a(any x) do: print(x) end\nfunc number b(list xs) do: str s = f\"{xs}\" end\nfunc number c(any t) do: await t end\n"
            "async func stops() do: fail \"stopped\" end\n"
            "a(Bomb()) or_else do: end\nb([Dog()]) or_else do: end\nc(stops()) or_else do: end\n",
            // a library that a function loads
            "func load() do: use DLC:math end\nload()\nprint(math_sqrt(4), (9).sqrt())\n",
        };
        for (const std::string &text : programs)
        {
            const cuff::Engine::Outcome looked = cuff::Engine::check("print(1)\n" + text);
            expect(looked.success, "nothing to report in:\n" + text + looked.error);
            const cuff::Engine::Outcome ran = runAll({text}, true);
            expect(ran.success, "runs:\n" + text + ran.error);
        }
    }

    // Programs with one mistake: the check finds it, and a run without the check fails with the same code.
    void reported()
    {
        struct Case
        {
            const char *code;
            const char *text;
        };
        const std::string classes = "class A do:\n    private number hidden = 1\n    constant number TOP = 1\n    number n = 1\n    func f(number x) do: return x end\n    private func p() do: end\n"
                                    "    func str s() do: return \"s\" end\nend\nclass C do: private func init() do: end end\nA a = A()\n";
        const Case cases[] = {
            {"E4-001", "print(x)\nnumber x = 1\n"},
            {"E4-001", "func f() do:\n    y = 1\nend\nf()\n"},
            {"E4-001", "number g = 1\nfunc f() do: return g end\nf()\n"},
            {"E4-001", "func f() do:\n    global nowhere\n    return nowhere\nend\nf()\n"},
            {"E4-001", "add 1 to nothing\n"},
            {"E4-002", "no_such(1)\n"},
            // what a handler, or a branch or a loop in it, has certainly declared
            {"E4-020", "print(1 / 0) or_else do:\n    number n = 1\n    n = \"a\"\nend\n"},
            {"E4-020", "if true do: str n = \"a\" end\nprint(1 / 0) or_else do:\n    if true do:\n        number n = 1\n        n = \"a\"\n    end\nend\n"},
            {"E4-020", "print(1 / 0) or_else do:\n    loop each any x in [1] do:\n        number n = 1\n        n = \"a\"\n    end\nend\n"},
            {"E4-001", "print(1 / 0) or_else do:\n    print(n)\n    number n = 1\nend\n"},
            {"E4-002", "print(math_sqrt(4))\n"},
            {"E4-002", "number f = 1\nf()\n"},
            {"E4-003", "constant number X = 1\nX = 2\n"},
            {"E4-003", "constant list XS = [1]\nXS[1] = 2\n"},
            {"E4-003", "constant map M = {}\nM[\"a\"] = 2\n"},
            {"E4-003", "constant list XS = [[1]]\nXS[1][1] = 2\n"},
            {"E4-003", "constant list XS = [[1]]\nadd 2 to XS[1]\n"},
            {"E4-003", "class P do: number n = 1 end\nconstant P KP = P()\nKP.n = 2\n"},
            {"E4-003", "class P do: number n = 1 end\nconstant P KP = P()\nwith KP do: n = 2 end\n"},
            {"E4-003", "class P do: number n = 1 end\nconstant P KP = P()\nwith KP do: .n = 2 end\n"},
            {"E4-003", "class P do: list n = [1] end\nconstant P KP = P()\nwith KP do: n[1] = 2 end\n"},
            {"E4-003", "class P do: list n = [1] end\nconstant P KP = P()\nwith KP do: add 2 to n end\n"},
            {"E4-003", "class P do: map n = {} end\nconstant P KP = P()\nwith KP do: remove \"a\" from n end\n"},
            {"E4-003", "class P do: map n = {} end\nclass Q do: P p = P() end\nconstant Q KQ = Q()\nwith KQ.p do: n[1] = 2 end\n"},
            {"E4-003", "constant number X = 1\nfunc f() do:\n    global X\n    X = 3\nend\nf()\n"},
            {"E4-004", "constant number low = 1\n"},
            {"E4-004", "constant [number A, number low] = [1, 2]\n"},
            {"E4-003", "constant [number A, list B] = [1, [2]]\nB[1] += 1\n"},
            {"E4-001", "missing += 1\n"},
            {"E4-001", "[number a, number b] = [1, missing]\n"},
            {"E4-005", "number n = 1\nn += \"a\"\n"},
            {"E4-005", "list xs = [1]\nxs[\"a\"] += 1\n"},
            {"E4-005", "list xs = [1]\nxs -= [1]\n"},
            {"E4-033", "class P do: number n = 1 end\nP p = P()\np.m += 1\n"},
            {"E4-041", "class P do: number n = 1 end\npure func f(P p) do: p.n += 1 end\nf(P())\n"},
            {"E4-005", "[number a, number b] = 5\n"},
            {"E4-020", "[number a, number b] = [1, \"b\"]\n"},
            {"E4-025", "[number a, number b] = [1]\n"},
            {"E4-005", "loop each [str a, str b] in \"ab\" do: end\n"},
            {"E4-025", "map m = {}\nloop each [str a, any b, any c] in m do: end\n"},
            {"E4-005", "print(\"a\" + 1)\n"},
            {"E4-005", "print(1 < \"a\")\n"},
            {"E4-005", "print(1 < 2 < 3)\n"},
            {"E4-005", "print(-\"a\")\n"},
            {"E4-005", "print(\"a\" matches \"a\")\n"},
            {"E4-005", "list xs = [1]\nprint(xs[\"a\"])\n"},
            {"E4-005", "str s = \"abc\"\ns[1] = \"x\"\n"},
            {"E4-005", "print({1: 2})\n"},
            {"E4-005", "print(5[1])\n"},
            {"E4-005", "print([1][\"a\"~2])\n"},
            {"E4-005", "loop each any x in 5 do: end\n"},
            {"E4-005", "loop repeat number i = \"a\" ~ 2 do: end\n"},
            {"E4-005", "loop repeat number i = 1 ~ 2 by \"a\" do: end\n"},
            {"E4-020", "loop repeat str s = 1 ~ 0 by 1 do: end\n"},
            {"E4-005", "number n = 1\nadd 1 to n\n"},
            {"E4-005", "map m = {}\nremove 1 from m\n"},
            {"E4-005", "fail 5\n"},
            {"E4-005", "print(length(5))\n"},
            {"E4-005", "print(find(\"a\", \"a\"))\n"},
            {"E4-010", "func f(number a) do: end\nf()\n"},
            {"E4-010", "print(length())\n"},
            {"E4-010", "print(\"a\".length(1))\n"},
            {"E4-010", "class E do: end\nprint(E(1))\n"},
            {"E4-016", "return 5\n"},
            {"E4-018", "func f() do:\n    func g() do: end\nend\nf()\n"},
            {"E4-019", "func f() do: end\nawait f()\n"},
            {"E4-019", "number n = 1\nawait n\n"},
            {"E4-020", "number age = input()\n"},
            {"E4-020", "number n = 1\nn = \"a\"\n"},
            {"E4-020", "async func number f() do: return 1 end\nnumber n = f()\n"},
            {"E4-020", "loop repeat str i = 1 ~ 2 do: end\n"},
            {"E4-021", "global x\n"},
            {"E4-022", "return\n"},
            {"E4-023", "stop\n"},
            {"E4-023", "func f() do: skip end\nf()\n"},
            {"E4-027", "number g = 1\npure func f() do:\n    global g\nend\nf()\n"},
            {"E4-029", "func g() do: end\npure func f() do: g() end\nf()\n"},
            {"E4-030", "func f(number a) do: end\nf(\"a\")\n"},
            {"E4-030", "func f(number a = \"x\") do: end\nf()\n"},
            {"E4-030", "class A do: end\nclass B do: end\nfunc f(A a) do: end\nf(B())\n"},
            {"E4-031", "Nope n = 1\n"},
            {"E4-031", "func Nope f() do: return 1 end\nf()\n"},
            {"E4-031", "print(1 isa Nope)\n"},
            {"E4-033", "print(\"a\".nope())\n"},
            {"E4-033", "print((4).sqrt())\n"},
            {"E4-035", "print(\"a\".length)\n"},
            {"E4-035", "with 5 do: end\n"},
            {"E4-045", "func number f() do: return \"a\" end\nf()\n"},
            {"E4-045", "func number f() do: return end\nf()\n"},
            {"E4-045", "func number f() do: print(1) end\nf()\n"},
            {"E4-045", "func empty f() do: return 1 end\nf()\n"},
            {"E5-004", "use DLC:nope\n"},
        };
        const Case ofClasses[] = {
            {"E4-010", "a.f()\n"},
            {"E4-020", "a.n = \"x\"\n"},
            {"E4-030", "a.f(\"x\")\n"},
            {"E4-033", "print(a.nope)\n"},
            {"E4-033", "a.nope()\n"},
            {"E4-033", "a.nope = 1\n"},
            {"E4-034", "print(a.hidden)\n"},
            {"E4-034", "a.hidden = 2\n"},
            {"E4-034", "a.p()\n"},
            {"E4-034", "C()\n"},
            {"E4-040", "print(a.f)\n"},
            {"E4-005", "print(a.s() + 1)\n"},
            {"E4-005", "print(a.to_number())\n"},
            {"E4-005", "with a do: print(.to_number()) end\n"},
            {"E4-010", "with a do: print(.copy(1, 2)) end\n"},
            {"E4-041", "class D do:\n    number n = 1\n    pure func f() do: self.n = 2 end\nend\nD().f()\n"},
            {"E4-020", "class D do: number n = \"x\" end\nD()\n"},
            {"E4-001", "number outside = 1\nclass D do: number n = outside end\nD()\n"},
            {"E4-033", "class D extends A do: func g() do: super.nope() end end\nD().g()\n"},
        };
        cuff::Engine::Options unchecked;
        unchecked.check = false;
        const auto one = [&](const std::string &code, const std::string &text)
        {
            const cuff::Engine::Outcome looked = cuff::Engine::check("print(1)\n" + text);
            expect(refused(looked) && codeOf(looked) == code, "the check reports " + code + " for:\n" + text + looked.error);
            const cuff::Engine::Outcome started = runAll({"print(\"before\")\n" + text}, true);
            expect(refused(started) && codeOf(started) == code, "a run starts with the check, which reports " + code + " for:\n" + text + started.error);
            const cuff::Engine::Outcome ran = runAll({text}, true, unchecked);
            expect(!refused(ran) && codeOf(ran) == code, "without the check the run gives " + code + " for:\n" + text + ran.error);
        };
        for (const Case &c : cases)
            one(c.code, c.text);
        for (const Case &c : ofClasses)
            one(c.code, classes + c.text);

        // A handler that could never run: the error itself goes past it.
        const std::string handler = "print(1 / 0) or_else as number n do: end\n";
        expect(codeOf(cuff::Engine::check(handler)) == "E4-020" && codeOf(runAll({handler}, true, unchecked)) == "E4-006", "a handler of a type that no error has");
        expect(codeOf(cuff::Engine::check("class A do: end\nprint(1 / 0) or_else as A n do: end\n")) == "E4-020", "or of a class that is no error's");
        expect(codeOf(cuff::Engine::check("class A extends Error do: end\nprint(\"a\" + 1) or_else as A n do: end\n")) == "E4-005", "a handler for other errors guards nothing");

        const cuff::Engine::Outcome several = cuff::Engine::check("print(b)\nprint(\"x\" - 1)\nno_such()\n");
        expect(several.error.find("[E4-001] Check Error at line 1") == 0 && several.error.find("\n\nERROR: [E4-005] Check Error at line 2") != std::string::npos &&
                   several.error.find("\n\nERROR: [E4-002] Check Error at line 3") != std::string::npos,
               "every mistake is reported, in the order of the lines: " + several.error);
        std::string many;
        for (int k = 0; k < 30; ++k)
            many += "print(-\"a\")\n";
        std::string report = cuff::Engine::check(many).error;
        expect(report.find("... and 10 more") != std::string::npos, "a long list of mistakes is cut");
        report = cuff::Engine::check(many + "number g = 1\nfunc f() do:\n    global g\n    g = 2\nend\n").error;
        expect(report.find("... and 10 more") != std::string::npos, "and what is right is not counted");
        expect(cuff::Engine::check("func f( do:").error.find("Syntax Error") != std::string::npos, "check() reports a syntax error");
        expect(codeOf(cuff::Engine::check("number x = 1 / 0\n[1][9]\n")).empty(), "a mistake of a value is left to the run");
    }

    // Texts that follow one another, functions of the host, and modules.
    void pieces()
    {
        expect(runAll({"func f() do:\n    global LATE\n    return g() + LATE\nend\n", "constant number LATE = 1\nfunc g() do: return 1 end\nprint(f())\n"}, false).success, "a later text may declare what a function uses");
        expect(runAll({"func f(Later l) do: return l isa Later end\n", "class Later do: end\nprint(f(Later()))\n"}, false).success, "and the class of a parameter");
        expect(codeOf(runAll({"func f() do: return g() end\n"}, true)) == "E4-002", "with no later text the function is undefined");
        expect(codeOf(runAll({"number n = 1\n", "n = \"a\"\n"}, false)) == "E4-020", "a variable of an earlier text keeps its type");
        expect(codeOf(runAll({"func f(number a) do: end\n", "f()\n"}, false)) == "E4-010", "a function of an earlier text");
        expect(runAll({"class A do: end\nfunc get(A a) do: return a.late end\n", "class B extends A do: number late = 2 end\nprint(get(B()))\n"}, false).success,
               "a later class may have what a class lacks");

        cuff::Engine engine;
        expect(codeOf(engine.run("func helper() do: return 1 end\nprint(helper(1))\n")) == "E4-010", "a text that is refused");
        expect(engine.run("func helper() do: return 1 end\nprint(helper())\n").success, "leaves its names free for the corrected one");

        const auto host = [](cuff::Engine &e)
        {
            e.addFunction("str_upper", [](cuff::Args &args) { return cuff::Value::makeNumber(static_cast<double>(args.size())); });
            e.addFunction("device", [](cuff::Args &) { return cuff::Value(); });
            e.set("given", cuff::Value::makeStr("x"));
        };
        expect(runAll({"number n = str_upper(1, 2, 3)\ndevice()\nprint(given + \"y\")\ngiven = 5\n"}, true, {}, host).success, "functions and variables of the host");

        module("shapes", "class Shape do: number sides = 3 end\nfunc number area(number a, number b = 1) do: return a * b end\nstr unit = \"cm\"\n");
        module("wrong", "print(\"loaded\")\nfunc f() do:\n    number n = \"a\"\nend\n");
        module("calls_back", "func ask() do: return answer(1) end\nfunc other() do: return not_yet() end\n");
        module("chain", "use shapes from .\nfunc twice(number a) do: return area(a, 2) end\nprint(twice(2), shapes.unit)\n");
        module("number_unit", "number unit = 5\n");
        expect(runAll({"use shapes from .\nShape s = Shape()\nprint(area(s.sides), shapes.unit + \"!\")\n"}, true).success, "what a module declares is there after its `use`");
        expect(runAll({"use chain from .\nprint(twice(4))\n"}, true).success, "a module that loads another");
        expect(codeOf(runAll({"use shapes from .\nprint(area())\n"}, true)) == "E4-010", "a call of a module's function is checked");
        expect(codeOf(runAll({"use shapes from .\nprint(shapes.unit + 1)\n"}, true)) == "E4-005", "and what is done with its variables");
        expect(codeOf(runAll({"use shapes from .\nprint(nowhere())\n"}, true)) == "E4-002", "a name that no module declared");
        expect(runAll({"func answer(number n) do: return n end\nuse calls_back from .\nprint(ask())\n"}, true).success, "a module's functions may use names that come later");
        expect(runAll({"str unit = \"a\"\nuse number_unit from .\nprint(unit + \"b\", number_unit.unit + 1)\n"}, true).success, "a module's variable leaves the program's alone");
        expect(codeOf(runAll({"use shapes from .\nprint(1 / 0) or_else do:\n    print(shapes.unit)\n    number shapes = 5\nend\n"}, true)) == "E2-011", "a name is a module or a variable in the whole of a function");
        expect(runAll({"use shapes from .\nfunc f(number shapes) do: return shapes + 1 end\nclass A do: str u = shapes.unit end\nnumber shapes = 1\nprint(f(shapes), A().u)\n"}, true).success, "but other functions, and the fields of a class, have names of their own");
        module("half", "class Half do:\n    number n = 1\n    func init(number n) do: self.n = n end\nend\nfail \"no\"\n");
        module("whole", "class Half do:\n    str name = \"\"\n    func init(str name) do: self.name = name end\nend\n");
        expect(runAll({"use half from . or_else do: end\n", "func f(Half h) do: return h.name end\nfunc g() do:\n    use whole from .\n    return f(Half(\"a\"))\nend\nprint(g())\n"}, true).success,
               "a class of a module that failed may become another class");
        expect(codeOf(runAll({"use half from . or_else do: end\n", "use whole from .\nprint(Half(1))\n"}, true)) == "E4-030", "and is checked as that one from then on");
        expect(runAll({"func f() do:\n    use shapes from .\n    print(shapes.unit, area(2))\nend\nf()\nprint(area(3), shapes.unit)\n"}, true).success, "a function that loads a module");
        const cuff::Engine::Outcome wrong = runAll({"use wrong from .\n"}, true);
        expect(refused(wrong) && wrong.error.find("in './wrong.cuff' at line 3") != std::string::npos, "a module is checked before its code runs: " + wrong.error);
        expect(runAll({"use wrong from . or_else as Error e do: print(e.code) end\n"}, true).success, "and what is wrong in it can be caught where it is loaded");
        const cuff::Engine::Outcome unloaded = cuff::Engine::check("use shapes from .\nprint(area(1), shapes.unit)\nShape s = Shape()\n");
        expect(unloaded.success, "check() loads no module, and says nothing about what one can declare: " + unloaded.error);
        expect(codeOf(cuff::Engine::check("use shapes from .\nprint(\"a\" + 1)\n")) == "E4-005", "and reports the rest");
        // The variables of a module, and those that it does not have.
        const auto refusedWith = [](const Texts &texts, const std::string &code, const std::string &hint)
        {
            const cuff::Engine::Outcome o = runAll(texts, true);
            return refused(o) && codeOf(o) == code && o.error.find(hint) != std::string::npos;
        };
        module("total", "number total = 0\nfunc more() do:\n    global total\n    total += 1\n    return total\nend\nmore()\n");
        module("outer", "func read() do:\n    global count\n    return count\nend\n");
        expect(refusedWith({"use shapes from .\nprint(unit)\n"}, "E4-001", "read it as `shapes.unit`"), "a variable of a module without the name of the module");
        expect(refusedWith({"use shapes from .\nunit = \"mm\"\n"}, "E4-001", "only the module can change it"), "nor can it be assigned to");
        expect(refusedWith({"use shapes from .\nfunc f() do:\n    global unit\n    return unit\nend\n"}, "E4-001", "read it as `shapes.unit`"), "nor reached with `global`");
        expect(refusedWith({"use shapes from .\nprint(shapes.size)\n"}, "E4-001", "the module 'shapes' has no variable 'size'"), "a variable that the module does not have");
        expect(refusedWith({"use shapes from .\nprint(shapes.area)\n"}, "E4-001", "called by its name alone: `area(...)`"), "a function is none");
        expect(refusedWith({"use shapes from .\nprint(shapes.area(1))\n"}, "E4-001", "it is a module"), "nor is it called through the module");
        expect(refusedWith({"use shapes from .\npure func f() do: return shapes.unit end\n"}, "E4-027", "'shapes.unit'"), "a pure function reads no variable of a module");
        expect(runAll({"use shapes from .\nclass Form do: number size = 2 end\nclass Box do: Form shapes = Form() end\nfunc f(Box b) do:\n    with b do: return shapes.size end\nend\nassert(f(Box()) is 2)\n"}, true).success,
               "in a `with` block the member of the object comes first");
        expect(refusedWith({"number count = 1\nuse outer from .\n"}, "E4-001", "a module sees only its own variables"), "a module does not see the variables of the program");
        expect(codeOf(cuff::Engine::check("use shapes from .\nprint(unit)\n")) == "E4-001", "which is known before the module is loaded");
        expect(codeOf(cuff::Engine::check("func read() do:\n    global count\n    return count\nend\n")) == "E4-001", "also in a file that only declares: a variable cannot come from elsewhere");
        expect(cuff::Engine::check("use shapes from .\nfunc read() do: return shapes.anything + area(1) end\n").success, "what a module has is not known yet then");
        expect(cuff::Engine::check("use shapes from .\nprint(unit)\n").error.find("`module.unit`") != std::string::npos, "and the hint says how it is written");
        expect(runAll({"use total from .\n", "print(total.total)\nfunc f() do: return total.total + more() end\n", "print(f())\n"}, true).success, "a later text reads the module that an earlier one uses");
        expect(codeOf(runAll({"number total = 1\n", "use total from .\nprint(total.total)\n"}, true)) == "E2-011", "a variable of an earlier text with the name of the module");
        {
            // A name goes on meaning a variable when the module could not be loaded.
            cuff::Engine pieces;
            expect(codeOf(pieces.run("use not_there from .\n", folder)) == "E5-001", "a module that is not there");
            expect(pieces.run("class Box do: number size = 1 end\nBox not_there = Box()\nprint(not_there.size)\n", folder).success, "leaves its name to a variable");
            // Functions of an earlier text, when a later one uses another module of the name.
            std::filesystem::create_directories(std::filesystem::path(folder) / "other");
            std::ofstream(std::filesystem::path(folder) / "other" / "total.cuff", std::ios::binary) << "number total = 100\n";
            pieces.run("use total from .\nfunc f() do: return total.total end\n", folder);
            expect(pieces.run("number before = f()\n", folder).success && pieces.get("before")->asNumber() == 1, "a later text calls a function that reads a module");
            expect(!pieces.get("total"), "the variables of a module are none of the program's");
            const cuff::Engine::Outcome two = pieces.run("use total from ./other\nprint(f())\n", folder);
            expect(codeOf(two) == "E4-001" && two.error.find("the name of two modules") != std::string::npos, "and the function is not left with the first: " + two.error);
            expect(pieces.run("print(more())\n", folder).success, "whose functions go on working");
        }
        // The program's own file.
        {
            module("main_file", "");
            module("asks_back", "use main_file from .\nfunc number ask_back() do: return main_file.level end\n");
            cuff::Engine::Options fromFile;
            fromFile.scriptFile = (std::filesystem::path(folder) / "main_file.cuff").string();
            expect(runAll({"number level = 1\nuse asks_back from .\nlevel = 2\nassert(ask_back() is 2, \"the program's variable\")\n"}, true, fromFile).success, "a module that uses the program reads its variables");
        }
        // A text that only declares is taken for a module.
        const std::string part = "use DLC:list\nuse shapes from . or_else do: end\nnumber limit = most()\nfunc f(list xs) do: return pick(xs, Shape()) end\n";
        expect(cuff::Engine::check(part).success, "the names of a module can come from elsewhere: " + cuff::Engine::check(part).error);
        expect(cuff::Engine::check(part + "class Square extends Shape do: number side = 1 end\nfunc g() do: return Square().sides end\n").success, "and so can its classes");
        expect(codeOf(cuff::Engine::check(part + "func g() do: return length(5) end\n")) == "E4-005", "the rest of a module is checked");
        expect(codeOf(cuff::Engine::check(part + "func g() do: return xs end\n")) == "E4-001", "a variable that a function has not declared is no name of a module");
        expect(codeOf(cuff::Engine::check("func f() do: return pick() end\nprint(f())\n")) == "E4-002", "a text that does something is a program");
        expect(codeOf(cuff::Engine::check("class Square extends Shape do: end\nprint(1)\n")) == "E4-031", "and all its classes have to be there");
    }
}

int main()
{
    folder = tempFolder("cuff_check_modules").string();
    std::filesystem::create_directories(folder);
    std::ostringstream printed; // what print and its like write
    std::streambuf *const out = std::cout.rdbuf(printed.rdbuf());
    std::streambuf *const err = std::cerr.rdbuf(printed.rdbuf());
    std::istringstream nothing; // for input()
    std::streambuf *const in = std::cin.rdbuf(nothing.rdbuf());
    Signatures().run();
    accepted();
    reported();
    pieces();
    std::cout.rdbuf(out);
    std::cerr.rdbuf(err);
    std::cin.rdbuf(in);
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    if (failures == 0)
        std::printf("check: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
