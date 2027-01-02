// The grammar, production by production: what the parser accepts, what it rejects, and the hint it gives for
// syntax that no longer exists. The programs are only parsed, never run.
#include "engine/CuffEngine.h"
#include <chrono>
#include <iostream>
#include <iterator>
#include <string>

using cuff::Engine;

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

    bool contains(const std::string &hay, const std::string &needle)
    {
        return hay.find(needle) != std::string::npos;
    }

    void accepts(const std::string &name, const std::string &src)
    {
        Engine::Parsed r = Engine::parse(src, false);
        check(r.success, name + ": should parse, got: " + r.error.substr(0, 200));
    }

    void rejects(const std::string &name, const std::string &src, const std::string &code = "E2-001",
                 const std::string &hint = "", const std::string &message = "")
    {
        Engine::Parsed r = Engine::parse(src, false);
        const bool codeOk = !r.success && contains(r.error, "[" + code + "]");
        check(codeOk, name + ": should fail with " + code + ", got: " + (r.success ? std::string("success") : r.error.substr(0, 200)));
        if (codeOk && !hint.empty())
            check(contains(r.error, "hint: " + hint), name + ": hint should be '" + hint + "', got: " + r.error.substr(0, 300));
        if (codeOk && !message.empty())
            check(contains(r.error, message), name + ": should say '" + message + "', got: " + r.error.substr(0, 300));
    }

    // The text with every line end written as `eol`.
    std::string withLineEnds(const std::string &src, const std::string &eol)
    {
        std::string out;
        for (char c : src)
            out += c == '\n' ? eol : std::string(1, c);
        return out;
    }

    std::string tokensOf(const std::string &src)
    {
        std::string out;
        for (const cuff::Token &t : cuff::Tokenizer(src).tokenize())
            out += std::to_string(static_cast<int>(t.type)) + "<" + t.value + ">";
        return out;
    }

    const std::string kClass = "class Box do:\n    number size = 1\n    func grow() do:\n        self.size = self.size + 1\n    end\nend\n";
}

int main()
{
    // ---- declaration --------------------------------------------------------------------------------------------
    accepts("number", "number n = 1\n");
    accepts("constant", "constant number LIMIT = 3\n");
    accepts("every builtin type", "str a = \"x\"\nboolean b = true\nlist c = []\nmap d = {}\n"
                                  "pattern e = p\"a\"\nmatch f = empty\nobject g = empty\nempty h = empty\n");
    accepts("class type", kClass + "Box b = Box()\n");
    rejects("no initial value", "number n\n", "E2-001", "to declare 'n' write `number n = value`");
    rejects("no initial value of an object", "Player p\n", "E2-001", "to declare 'p' write `Player p = value`");
    for (const char *src : {"for i in [1] do:\n    print(i)\nend\n", "import math\n", "x = new Player()\n"})
        check(!contains(Engine::parse(src, false).error, "to declare"), std::string("a word that is no type declares nothing: ") + src);
    accepts("type names as variables", "number list = 1\nnumber map = 2\nnumber str = 3\nnumber number = 4\n"
                                       "number pattern = 5\nnumber count = 6\nnumber find = 7\nprint(list + map + str + number + pattern + count + find)\n");

    // ---- place: assignment, add, remove -----------------------------------------------------------------------------
    accepts("assign name", "number n = 1\nn = 2\n");
    accepts("assign element", "list g = [[1]]\ng[1][1] = 2\n");
    accepts("assign field", kClass + "Box b = Box()\nb.size = 2\nb.size = b.size + 1\n");
    accepts("assign deep", "map m = {}\nm[\"a\"][\"b\"] = 1\n");
    accepts("add to element", "list g = [[1]]\nadd 5 to g[1]\n");
    accepts("add to field", kClass + "Box b = Box()\nadd 5 to b.size\n");
    accepts("remove from element", "list g = [[1, 2]]\nremove 1 from g[1]\n");
    accepts("remove from field", kClass + "Box b = Box()\nremove 1 from b.size\n");
    rejects("assign to a call", "f() = 1\n", "E2-007");
    rejects("assign to a slice", "list g = [1]\ng[1~2] = 1\n", "E2-007");
    rejects("assign to a literal", "5 = 1\n", "E2-001", "`=` stores a value in a variable; to compare two values write `is`");
    rejects("add to a call", "add 1 to f()\n", "E2-007");
    accepts("assign self field in a method", "class A do:\n    number n = 0\n    func f() do:\n        self.n = 1\n        add 1 to self.n\n    end\nend\n");
    rejects("assign self itself", "class A do:\n    func f() do:\n        self = 1\n    end\nend\n", "E2-007");

    // ---- global ---------------------------------------------------------------------------------------------------
    accepts("global one", "func f() do:\n    global total\nend\n");
    accepts("global several", "func f() do:\n    global a, b, c\nend\n");
    rejects("global with to", "func f() do:\n    global x to 1\nend\n");

    // ---- return, fail, stop, skip -----------------------------------------------------------------------------
    accepts("return", "func f() do:\n    return\nend\nfunc g() do:\n    return 1\nend\n");
    accepts("fail", "fail \"x\"\nfail Error(\"x\")\n");
    accepts("stop and skip", "loop while true do:\n    skip\n    stop\nend\n");
    rejects("fail without a value", "fail\n");

    // ---- blocks ---------------------------------------------------------------------------------------------------
    accepts("if else", "if true do:\n    print(1)\nelse if false do:\n    print(2)\nelse do:\n    print(3)\nend\n");
    accepts("one-line if", "if true do: print(1) end\n");
    accepts("loop repeat", "loop repeat number i = 1 ~ 3 do:\n    print(i)\nend\n");
    accepts("loop repeat by a step", "loop repeat number i = 1 ~ 9 by 2 do: print(i) end\nloop repeat number k = 9 ~ 1 by -(1 + 1) do: print(k) end\n");
    accepts("a variable called by", "number by = 2\nloop repeat number i = by ~ by * 3 by by do: print(by) end\nprint(by - 1)\n");
    accepts("a function and a field called by", "class B do: number by = 1 end\nfunc by(number by) do: return by end\nprint(by(2), B().by)\n");
    for (const std::string word : {"find", "match", "replace", "split", "count"})
    {
        accepts("a range that ends with a variable called " + word, "number " + word + " = 9\nloop repeat number i = 1 ~ " + word + " by 2 do: print(i) end\n");
        rejects("a step written as step behind " + word, "number " + word + " = 9\nloop repeat number i = 1 ~ " + word + " step 2 do: end\n", "E2-001",
                "the step of a loop is written with `by`", "expected 'do' for repeat loop");
    }
    for (const char *written : {"~ 2", "step 2"})
        rejects(std::string("a step written as ") + written, "loop repeat number i = 1 ~ 9 " + std::string(written) + " do: end\n", "E2-001",
                "the step of a loop is written with `by`", "expected 'do' for repeat loop");
    rejects("a step without a number", "loop repeat number i = 1 ~ 9 by do: end\n", "E2-001", "", "unexpected 'do' in expression");
    rejects("a step for loop each", "loop each number x in [1] by 2 do: end\n", "E2-001", "", "expected 'do' for each loop");
    for (const char *place : {"x", "xs[1]", "xs[f(1)][2]", "o.n", "o.xs[1].n"})
        for (const char *sign : {"+=", "-=", "*=", "/="})
            accepts(std::string("a place changed with ") + sign, std::string(place) + " " + sign + " 1 + 2\n" + place + sign + "-x\n");
    accepts("a variable called like a type or an old word, changed", "number number = 1\nnumber += 1\nnumber set = 1\nset += 1\nnumber change = 1\nchange -= 1\n");
    accepts("a negative number is no `-=`", "number x=-1\nx =-1\nfunc f(number a=-1) do: return a end\nprint(1+-1, 2*-1, 2**-1)\n");
    rejects("the result of a call changed", "f() += 1\n", "E2-007");
    rejects("a slice changed", "xs[1~2] += [1]\n", "E2-007");
    rejects("a literal changed", "1 += 1\n", "E2-001", "`x += value` is a statement of its own");
    accepts("names in brackets", "[number a, str b] = [1, \"b\"]\nconstant [any A, Error B] = f()\n[number c,] = [1]\n[\n    number d,\n    number e\n] = [1, 2]\n");
    accepts("names in brackets in a loop", "loop each [str key, any value] in m do: print(key, value) end\nloop each [number a] in xs do: end\n");
    accepts("a list that a line begins with", "[1, 2].length()\n[f(1), [2]]\n[a]\n");
    for (const char *names : {"[]", "[number]", "[number a, b]", "[number a number b]", "[[number a], number b]", "[1]", "[,]", "[number a.b]"})
    {
        rejects(std::string("not names: ") + names, std::string(names) + " = f()\n", "E2-001");
        rejects(std::string("not names in a loop: ") + names, std::string("loop each ") + names + " in xs do: end\n", "E2-001");
    }
    rejects("names in brackets for a counter", "loop repeat [number i] = 1 ~ 2 do: end\n", "E2-001", "", "expected a type");
    rejects("names in brackets without a value", "constant [number A]\n", "E2-001", "", "expected '=' and a list after the names in brackets");
    rejects("a name twice in brackets", "[number a, str a] = f()\n", "E2-010");
    rejects("a name in brackets that is there already", "number a = 1\nloop each [number a, any b] in xs do: end\n", "E2-010");
    accepts("loop while", "loop while false do:\n    print(1)\nend\n");
    accepts("loop each", "loop each number x in [1] do:\n    print(x)\nend\n");
    accepts("loop each one line", "loop each number x in [1] do: print(x) end\n");
    rejects("loop each without in", "loop each number x [1] do:\n    print(x)\nend\n", "E2-001", "", "expected 'in' in each loop");
    rejects("loop each without a type", "loop each x in [1] do:\n    print(x)\nend\n", "E2-001", "", "'x' is read as a type here");
    rejects("loop each without a variable", "loop each in [1] do:\n    print(1)\nend\n", "E2-001", "", "expected a type");
    rejects("loop without a kind", "loop do:\n    print(1)\nend\n");
    accepts("with", kClass + "Box b = Box()\nwith b do:\n    grow()\n    print(.size)\n    size = 3\nend\n");
    accepts("nested with", kClass + "Box b = Box()\nwith b do:\n    with b do:\n        print(.size)\n    end\nend\n");
    rejects("with without do", "with 1\nend\n");
    rejects("dot outside with", "print(.size)\n");
    rejects("dot call outside with", ".grow()\n");
    rejects("dot place outside with", ".size = 1\n");
    accepts("or_else", "print(1) or_else do:\n    print(2)\nend\n");
    accepts("or_else as", "print(1) or_else as Error err do:\n    print(err.message)\nend\n");
    rejects("or_else as Error without a name", "print(1) or_else as Error do:\n    print(2)\nend\n");
    accepts("as is an ordinary name", "number as = 1\nprint(as)\n");

    // ---- indentation: the body of a block on its own lines is one level deeper than the header --------------------
    const std::string indentHint = "indent the body one level deeper than the line that ends with 'do:'";
    rejects("if body not indented", "if true do:\nprint(1)\nend\n", "E2-001", indentHint);
    rejects("else body not indented", "if true do:\n    print(1)\nelse do:\nprint(2)\nend\n", "E2-001", indentHint);
    rejects("loop body not indented", "loop while false do:\nprint(1)\nend\n", "E2-001", indentHint);
    rejects("func body not indented", "func f() do:\nreturn 1\nend\n", "E2-001", indentHint);
    rejects("class body not indented", "class A do:\nnumber n = 1\nend\n", "E2-001", indentHint);
    rejects("or_else body not indented", "print(1) or_else do:\nprint(2)\nend\n", "E2-001", indentHint);
    rejects("nested body at the level of its header", "if true do:\n    if true do:\n    print(1)\n    end\nend\n", "E2-001", indentHint);
    rejects("a line indented deeper than the body", "if true do:\n    print(1)\n        print(2)\nend\n", "E2-001",
            "every line of a block is indented the same, one level deeper than the line that ends with 'do:'");
    accepts("empty bodies need no indentation", "if true do:\nend\nif false do:\nelse do:\nend\nfunc f() do:\nend\nclass A do:\nend\n");
    accepts("tabs indent too", "if true do:\n\tprint(1)\nend\n");

    // ---- functions ------------------------------------------------------------------------------------------------
    accepts("func", "func f(any a, any b) do:\n    return a + b\nend\n");
    accepts("func modifiers", "async func a() do:\n    print(1)\nend\npure func b() do:\n    return 1\nend\nasync pure func c() do:\n    return 1\nend\npure async func d() do:\n    return 1\nend\n");
    accepts("one-line func", "func f() do: return 1 end\n");
    accepts("typed and default parameters", "func f(number a,    str b = \"x\", any c = 1, list d = []) do:\n    return a\nend\n");
    accepts("parameter named like a type", "func f(any list) do:\n    return list\nend\nfunc g(list list) do:\n    return list\nend\n");
    accepts("class typed parameter", kClass + "func f(Box b, object o) do:\n    return b\nend\n");
    rejects("set func", "set func f() do:\nend\n", "E2-001", "write `func name(...) do:` without 'set'");
    rejects("set returnable func", "set returnable func f() do:\n    return 1\nend\n", "E2-001", "write `func name(...) do:` without 'set'; return works in every function");
    rejects("set async func", "set async func f() do:\nend\n", "E2-001", "write `func name(...) do:` without 'set'");
    rejects("returnable after the name", "func f() returnable do:\n    return 1\nend\n");
    accepts("func with a return type", "func number f(number a) do: return a end\nasync pure func list g() do: return [1] end\nfunc empty h() do: end\n");
    accepts("func with a class as its return type", kClass + "func Box f() do: return Box() end\n");
    accepts("func that has the name of a type", "func number() do: return 1 end\nfunc str str() do: return \"a\" end\nprint(number(), str())\n");
    rejects("a return type after the parameters", "func f() number do:\nend\n", "E2-001",
            "the type that a function returns stands before its name: `func number f(...) do:`");
    rejects("a return type behind an arrow", "func f() -> number do:\nend\n", "E2-001",
            "the type that a function returns stands before its name: `func number f(...) do:`");
    rejects("a return type without a name", "func empty() do:\nend\n");
    rejects("a reserved name after a return type", "func number end() do:\nend\n", "E2-001", "'end' is a reserved word");
    rejects("a constructor with a return type", "class A do:\n    func number init() do:\n    end\nend\n", "E2-001", "what its call gives is the object");
    rejects("a parameter with its type behind", "func f(a: number) do:\nend\n", "E2-001", "write the type and then the name, for example: number a");
    rejects("repeated modifier", "async async func f() do:\nend\n");
    rejects("func without a body", "func f()\n");
    rejects("required parameter after a default", "func f(any a = 1, any b) do:\n    return a\nend\n");
    rejects("private outside a class", "private func f() do:\nend\n");

    // ---- class ----------------------------------------------------------------------------------------------------
    accepts("class", kClass);
    accepts("class extends", kClass + "class Crate extends Box do:\nend\n");
    accepts("class members", "class A do:\n    str s = \"\"\n    constant number N = 1\n    private list l = []\n"
                             "    func init(any x) do:\n        self.s = x\n    end\n    private func hidden() do:\n        return 1\n    end\n"
                             "    async func later() do:\n        print(1)\n    end\n    pure func calm() do:\n        return self.N\n    end\nend\n");
    accepts("empty class", "class Empty do:\nend\n");
    rejects("class with a statement", "class A do:\n    print(1)\nend\n");
    rejects("class with an assignment", "class A do:\n    x = 1\nend\n");
    for (const char *field : {"number end = 1", "constant number end = 1", "private number end = 1"})
        rejects(std::string("a reserved word as a field: ") + field, std::string("class Box do:\n    ") + field + "\nend\n", "E2-001",
                "'end' is a reserved word, so it cannot be used as a name", "expected a field name after the type (got 'end')");
    rejects("class without end", "class A do:\n    number n = 1\n");
    rejects("class extends nothing", "class A extends do:\nend\n");
    rejects("class in a block", "if true do:\n    class A do:\n    end\nend\n", "E4-036");
    rejects("an or_else behind a class", "class A do:\nend or_else do:\n    print(1)\nend\n", "E4-036", "there is nothing for it to protect",
            "an 'or_else' cannot follow a class");
    rejects("class in a function", "func f() do:\n    class A do:\n    end\nend\n", "E4-036");
    rejects("self in a field default", "class A do:\n    number a = 1\n    number b = self.a\nend\n");

    // ---- self and super -------------------------------------------------------------------------------------------
    rejects("self outside a method", "print(self)\n", "E2-001", "a method is a func declared in a class body");
    rejects("self in a function", "func f() do:\n    return self\nend\n");
    rejects("super outside a method", "super.go()\n");
    rejects("super without a parent", "class A do:\n    func f() do:\n        super.f()\n    end\nend\n");
    accepts("super with a parent", kClass + "class C extends Box do:\n    func grow() do:\n        super.grow()\n    end\nend\n");
    rejects("super without a call", kClass + "class C extends Box do:\n    func grow() do:\n        return super.grow\n    end\nend\n");

    // ---- expressions ----------------------------------------------------------------------------------------------
    accepts("logic", "print(true and false or !true)\n");
    accepts("comparisons", "print(1 < 2, 1 <= 2, 1 > 2, 1 >= 2, 1 is 1, 1 is not 2)\n");
    accepts("matches", "print(\"a\" matches p\"a\", !(\"a\" matches p\"b\"))\n");
    accepts("not matches without parentheses", "print(!\"a\" matches p\"b\")\n");
    accepts("isa", kClass + "print(Box() isa Box, 1 isa Box)\n");
    rejects("isa needs a class name", "print(1 isa 2)\n");
    accepts("arithmetic", "print(1 + 2 * 3 - 4 / 5 % 6 ** 2, -1, - -1)\n");
    accepts("indexing and slices", "list a = [1, 2, 3]\nprint(a[1], a[-1], a[1 ~ 2], a[2 ~ 3][1])\n");
    accepts("literals", "print([1, 2,], {\"a\": 1,}, [], {}, \"s\", 'single', f\"x{1 + 1}\", empty, true, false)\n");
    accepts("calls", "func f(any a) do:\n    return a\nend\nprint(f(1), f(f(2)))\n");
    accepts("method call on literals", "use DLC:string\nprint(\"a\".upper(), [1].length(), 5.sqrt())\n");
    accepts("keyword as method name", "use DLC:string\nprint(\"a\".repeat(2))\n");
    accepts("await", "async func f() do:\n    return 1\nend\nnumber r = await f()\nawait f()\n");
    rejects("await without an operand", "number r = await\n");
    accepts("await of any value (whether it is a task is known when it runs)", "number r = await 5\n");
    accepts("grouping", "print((1 + 2) * 3)\n");

    // ---- pattern literals -----------------------------------------------------------------------------------------
    accepts("pattern literal", "pattern p = p\"[num]+\"\n");
    accepts("pattern flags", "pattern a = p\"a\"i\npattern b = p\"a\"m\npattern c = p\"a\"im\n");
    accepts("pattern with an escaped quote", "pattern p = p\"a\\\"b\"\n");
    accepts("pattern with a backslash at the end", "pattern p = p\"a\\\\\"\n");
    rejects("pattern with the g flag", "pattern p = p\"a\"g\n");
    rejects("pattern syntax error", "pattern p = p\"[num\"\n", "E3-002");
    rejects("empty token in a pattern", "pattern p = p\"[]\"\n", "E3-006");
    rejects("unterminated pattern", "pattern p = p\"abc\n");
    accepts("p as a name", "number p = 1\nprint(p + 1)\n");

    accepts("use and or_else", "use a from ./b or_else do: end\nif true do: use a from ./end/b-2/do else do: use a from ../x.y end\n");
    rejects("a space in a path", "use a from ./my lib\n", "E2-001", "", "the path of a module cannot contain a space");
    rejects("a space before a slash", "use a from ./b /c\n", "E2-001", "", "the path of a module cannot contain a space");
    rejects("a use without a path", "use a from\nprint(1)\n", "E2-001", "", "expected the path of a folder after 'from'");
    rejects("a space in a path, with what to write", "use a from ./my lib\n", "E2-001", "write a path with a space in quotes, for example \"./my lib\"");
    accepts("a path in quotes", "use a from \"./my lib\"\nuse a from \"./\xEB\x8F\x84\xEA\xB5\xAC\" or_else do: end\n");
    rejects("an empty path in quotes", "use a from \"\"\n", "E2-001", "", "expected the path of a folder after 'from'");
    rejects("a backslash in a path in quotes", "use a from \"..\\\\lib\"\n", "E2-001", "write it with forward slashes", "the path of a module cannot contain a backslash");
    rejects("a word after a path in quotes", "use a from \"./lib\" b\n", "E2-001", "", "expected the end of the line after the statement");
    rejects("a path in an f-string", "use a from f\"./lib\"\n", "E2-001", "", "expected the path of a folder after 'from'");
    rejects("a module with its extension", "use a.cuff from ./lib\n", "E2-001", "", "expected 'from' after the name of the module");
    rejects("a string without an end in an f-string", "print(f\"{it's}\")\n", "E2-001", "", "unterminated string literal in f-string");
    rejects("a brace without an end in an f-string", "print(f\"{'}'\")\n", "E2-001", "", "unterminated '{' in f-string");
    rejects("a bracket closed too often", "print(f\"{1)\n  2}\")\n", "E2-001", "", "unexpected ')'");

    // ---- what the report says about a mistake that is easily made ---------------------------------------------------
    rejects("one end too many", "if true do:\n    print(1)\nend\nend\n", "E2-001", "every block that `do:` opens has one `end`", "this 'end' closes no block");
    rejects("an else after the end of its if", "if true do:\n    print(1)\nend\nelse do:\n    print(2)\nend\n", "E2-001",
            "an `if` has one `end`, after its last `else`", "this 'else' belongs to no 'if'");
    rejects("the same inside a function", "func f() do:\n    if true do:\n        print(1)\n    end\n    else do:\n        print(2)\n    end\nend\n", "E2-001",
            "an `if` has one `end`, after its last `else`", "expected 'end' to close function (got 'else')");
    rejects("an or_else on a line of its own", "print(1)\nor_else do:\n    print(2)\nend\n", "E2-001", "it stands on the line of the statement",
            "this 'or_else' follows no statement");
    rejects("a second or_else", "print(1) or_else as Error e do: print(2) end or_else do: print(3) end\n", "E2-001", "to treat several kinds of errors",
            "a statement has one 'or_else'");
    rejects("a bracket left open before a print", "print(\"a\"\nprint(\"b\")\n", "E2-001", "inside brackets a line break counts as a space", "(got 'print' on line 2)");
    rejects("a quote left out", "print(\"abc)\nprint(\"def\")\n", "E2-001", "a string goes on over line breaks", "at line 2, column 11");
    rejects("a comment without its end", "print(1)\nnote:\nprint(2)\n", "E2-001", "`note:` at the end of a line begins a comment", "at line 2, column 1");
    rejects("curved quotes", "print(\xE2\x80\x9Chi\xE2\x80\x9D)\n", "E2-001", "a string stands between straight quotes");
    rejects("a name in Korean", "str \xEC\x9D\xB4\xEB\xA6\x84 = \"a\"\n", "E2-001", "names and signs are written in English letters and ASCII characters");
    rejects("in as an operator", "if x in xs do:\n    print(1)\nend\n", "E2-001", "to look for a value in a list, a map or a str write `contains(xs, value)`");
    for (const char *src : {"func f(number in) do: end\n", "func f(str a, number in, str b) do: end\n", "number in = 1\n", "loop each str in in xs do: end\n"})
        rejects(std::string("in as a name: ") + src, src, "E2-001", "'in' is a reserved word, so it cannot be used as a name");
    rejects("a reserved word for a parameter", "func f(str from, str to) do: end\n", "E2-001", "'from' is a reserved word, so it cannot be used as a name",
            "expected a name after the type 'str' (got 'from')");
    rejects("a loop variable without its type", "loop each x in xs do: end\n", "E2-001", "write the type and then the name", "'x' is read as a type here");
    {
        const std::string text(500, 'x');
        const Engine::Parsed r = Engine::parse("print(f\"{" + text + " 1}\")\n", false);
        check(!r.success && contains(r.error, "'{" + std::string(97, 'x') + "...}': unexpected '1'"), "a long expression in an f-string is quoted in part: " + r.error.substr(0, 700));
    }

    for (const char *src : {"print(true and not false)\n", "if not true do: print(1) end\n", "boolean b = not true\n"})
        rejects(std::string("not as a negation: ") + src, src, "E2-001", "`not` only follows `is`; to negate a condition write `!`, for example `!ready`");

    // ---- line breaks inside brackets: a break is a space, whatever the brackets are for ----------------------------
    for (const std::string src : {"func f(number a, number b = (1 + 2)) do: return a end\n",
                                  "print(-(1 + 2) * f(3, xs[1], xs[1 ~ 2], m[\"a\"]), [1, [2], {\"a\": 1, \"b\": {}}])\n",
                                  "xs[f(1) + 1] = {\"a\": (!true or false)}\n",
                                  "add (1 + 2) to m[\"a\"][f()]\nremove at (1) from o.items[(2)]\n",
                                  "if (a is 1 and !(b isa Box)) do: print(\"a\".upper()) end\n",
                                  "loop repeat number i = (1) ~ (n - 1) do: print(await go(i)) end\n"})
    {
        accepts("on one line", src);
        const std::string plain = tokensOf(src);
        int depth = 0;
        for (const cuff::Token &t : cuff::Tokenizer(src).tokenize())
        {
            const bool closes = t.value == ")" || t.value == "]" || t.value == "}";
            if (depth > 0 && t.value != ":")
                for (const char *gap : {"\n", "\r\n\r\n        ", " note: here ( [\n  ", "\n    note:\n  )\n    endnote\n\t"})
                {
                    const std::string broken = std::string(src).insert(static_cast<size_t>(t.location.offset), gap);
                    check(tokensOf(broken) == plain && Engine::parse(broken, false).success, "a line break inside brackets: " + broken);
                }
            depth += t.value == "(" || t.value == "[" || t.value == "{" ? 1 : closes ? -1 : 0;
        }
    }
    rejects("a line break before the colon of a map entry", "print({\"a\"\n: 1})\n", "E2-001", "", "space before ':' is not allowed");
    rejects("a line break after a closed bracket", "print(1)\n + 2\n");
    rejects("a bracket open at the end", "if true do:\n    print((1 + 2)\n", "E2-001", "", "expected ')' to close function call (got end of file)");
    rejects("a bracket open before the end of a block", "if true do:\n    print([1, 2)\nend\n", "E2-001", "", "expected ']' to close list literal (got ')')");

    // ---- words and signs of other languages, with the hint that says what to write -----------------------------------
    for (const auto &c : std::initializer_list<std::pair<const char *, const char *>>{
             {"for i in [1] do:\nend\n", "a loop is written"},
             {"while true do:\nend\n", "a loop is written `loop while condition do:`"},
             {"if true do:\n    elif false do:\nend\n", "write `else if condition do:`"},
             {"def f():\nend\n", "a function is written"},
             {"try do:\nend\n", "write `or_else do: ... end`"},
             {"throw \"a\"\n", "raise an error with `fail"},
             {"import math\n", "a library is loaded with `use DLC:math`"},
             {"use math\n", "write `use DLC:math` for a library, or `use math from ./folder` for a file"},
             {"const number X = 1\n", "a declaration starts with its type"},
             {"constant PI = 3\n", "a constant says its type too: `constant number PI = ...`"},
             {"any a = new A()\n", "an object is made by calling its class"},
             {"print \"hi\"\n", "write with `print(...)`, in parentheses"},
             {"number x = 1\nx++\n", "to add one write `x += 1`"},
             {"number x = 1\nx %= 2\n", "there is no short form for this one: write `x = x % value`"},
             {"number x = 1\nx **= 2\n", "there is no short form for this one: write `x = x ** value`"},
             {"number x = 1\nx - = 2\n", "write `-=` without a space in it"},
             {"number x = 1\nif x += 1 do: end\n", "`x += value` is a statement of its own"},
             {"if 1 != 2 do:\nend\n", "to compare two values write `is not`"},
             {"if 1 == 2 do:\nend\n", "`=` stores a value in a variable; to compare two values write `is`"},
             {"if true:\n    print(1)\nend\n", "a block begins with `do:` and ends with `end`"},
             {"# text\n", "a comment is written `note: ...`"},
             {"// text\n", "a comment is written `note: ...`"},
             {"print(1);\n", "a statement ends at the end of its line"}})
        rejects(std::string("another language: ") + c.first, c.first, "E2-001", c.second);
    for (const auto &c : std::initializer_list<std::pair<const char *, const char *>>{
             {"any a = null\n", "E4-001 the value that stands for nothing, and its type, are `empty`"},
             {"int a = 1\n", "E4-031 every number is of the type `number`"},
             {"print(len(\"a\"))\n", "E4-002 the size of a str, a list or a map is `length(x)`"},
             {"print(max(1, 2))\n", "E4-002 did you mean `math_max` of DLC:math?"},
             {"print(join([], \"\"))\n", "E4-002 did you mean `list_join` of DLC:list or `path_join` of DLC:path?"},
             {"[1].push(2)\n", "E4-033 write `add value to list`"},
             {"num = 1\n", "E4-001 declare it first, for example 'number num = 0'"}, // a forgotten declaration, not a type
             {"loop repeat number i = 1 ~ 2 do:\n    break\nend\n", "E4-001 `stop` ends a loop"},
             {"func f() do: end\nany a = f\n", "E4-001 a function is not a value; call it: `f(...)`"}})
    {
        const auto r = Engine::execute(c.first);
        const std::string code(c.second, 6), hint(c.second + 7);
        check(contains(r.error, "[" + code + "]") && contains(r.error, "hint: " + hint), std::string("another language: ") + c.first + r.error.substr(0, 300));
    }

    // ---- removed syntax, with the hint that says what to write ----------------------------------------------------
    rejects("find from", "print(find \"[num]\" from t)\n", "E2-001", "use find(text, p\"[num]\")");
    rejects("find from global", "print(find \"[num]\" from t g)\n", "E2-001", "use find_all(text, p\"[num]\")");
    rejects("match from", "print(match t from \"(a)\")\n", "E2-001", "use match(text, p\"(a)\")");
    rejects("replace in", "print(replace \"a\" in t to \"b\")\n", "E2-001", "use replace(text, p\"a\", \"b\")");
    rejects("replace in global", "print(replace \"a\" in t to \"b\" g)\n", "E2-001", "use replace_all(text, p\"a\", \"b\")");
    rejects("split by", "print(split t by \",\")\n", "E2-001", "use split(text, p\",\")");
    rejects("count in", "print(count \"a\" in t)\n", "E2-001", "use count(text, p\"a\")");
    rejects("dynamic find from", "print(find pat from t)\n", "E2-001", "use find(text, pat)");
    rejects("replace statement", "replace xs[1] to 2\n", "E2-001", "use `xs[...] = value`");
    rejects("IS", "print(t IS \"a\")\n", "E2-001", "use `matches p\"a\"i` for a case-insensitive pattern test");
    rejects("and and", "print(a && b)\n", "E2-001", "write 'and'");
    rejects("or or", "print(a || b)\n", "E2-001", "write 'or'");
    rejects("single ampersand", "print(a & b)\n", "E2-001", "write 'and'");
    rejects("single pipe", "print(a | b)\n", "E2-001", "write 'or'");
    for (const auto &[character, code] : {std::pair<std::string, std::string>{"\xC2\xA0", "U+00A0"}, {"\xE3\x80\x80", "U+3000"}, {"\xE2\x80\x8B", "U+200B"}, {"\xEF\xBB\xBF", "U+FEFF"}})
        rejects("the space " + code, "print(1," + character + "2)\n", "E2-001", "it looks like a space, or like nothing, and is neither", "Unexpected character " + code);
    accepts("any space in a str and in a comment", "print(\"\xC2\xA0\xE3\x80\x80\") note: \xC2\xA0\n");

    // ---- the reserved words ---------------------------------------------------------------------------------------
    // Every keyword is reserved: none of them can be used where a name is expected.
    const char *reserved[] = {"constant", "global", "add", "remove", "if", "else", "loop", "repeat", "while", "each",
                              "stop", "skip", "return", "fail", "await", "use", "from", "in", "to", "at", "do", "end", "func",
                              "class", "extends", "with", "async", "pure", "private", "or_else", "self", "super", "is",
                              "matches", "isa", "not", "and", "or", "true", "false", "empty"};
    // An `else`, an `end` or an `or_else` out of place has a report of its own.
    for (const std::string word : reserved)
        rejects("reserved word " + word + " as a variable", "number " + word + " = 1\n", "E2-001",
                word == "else" || word == "end" || word == "or_else" ? "" : "'" + word + "' is a reserved word, so it cannot be used as a name");
    check(cuff::keywordMap().size() == std::size(reserved) + 2, "the words above, `note` and `endnote` are all there are");
    const char *free[] = {"set", "change", "as", "init", "by", "count", "find", "list", "map", "match", "number", "pattern", "replace",
                          "split", "str", "boolean", "object", "any", "returnable", "IS", "to_str", "copy", "Error"};
    for (const char *word : free)
        accepts(std::string("free word ") + word + " as a variable", std::string("number ") + word + " = 1\nprint(" + word + ")\n");

    // ---- one name, one declaration per function --------------------------------------------------------------------
    rejects("declared twice", "number x = 1\nnumber x = 2\n", "E2-010");
    rejects("declared twice with another type", "number x = 1\nstr x = \"a\"\n", "E2-010");
    rejects("declared again in a nested block", "number x = 1\nif true do:\n    number x = 2\nend\n", "E2-010");
    rejects("a parameter declared again", "func f(number a) do:\n    number a = 1\nend\n", "E2-010");
    rejects("two parameters of one name", "func f(number a, str a) do:\nend\n", "E2-010");
    rejects("a loop variable declared again", "number i = 0\nloop repeat number i = 1 ~ 3 do:\n    print(i)\nend\n", "E2-010");
    rejects("a loop element declared again", "str c = \"\"\nloop each str c in \"ab\" do:\n    print(c)\nend\n", "E2-010");
    rejects("an error name declared again", "any e = 0\nprint(1) or_else as Error e do:\n    print(e)\nend\n", "E2-010");
    accepts("a name is free again after the block that declared it", "if true do:\n    number x = 1\nend\nnumber x = 2\n");
    accepts("sibling blocks reuse a name", "if true do:\n    number x = 1\nelse do:\n    number x = 2\nend\n"
                                           "loop repeat number i = 1 ~ 2 do:\n    print(i)\nend\n"
                                           "loop repeat number i = 1 ~ 2 do:\n    print(i)\nend\n");
    accepts("every function starts with fresh names", "number x = 1\nfunc f(number x) do:\n    number y = x\n    return y\nend\n"
                                                      "func g() do:\n    number x = 2\n    number y = x\n    return y\nend\n");
    accepts("a name used before its type is not a declaration", "number x = 1\nx = 2\nx = x + 1\n");

    // ---- the old spelling of declarations and assignments --------------------------------------------------------
    rejects("set number", "set number x to 1\n", "E2-001", "write the type, the name, '=' and the value, for example: number x = 1");
    rejects("set a name", "set x to 1\n", "E2-001", "write the type, the name, '=' and the value, for example: number x = 1");
    rejects("set constant", "set constant number N to 1\n", "E2-001", "write the type, the name, '=' and the value, for example: number x = 1");
    rejects("change a name", "number x = 1\nchange x to 2\n", "E2-001", "write the name, '=' and the value, for example: x = 1");
    rejects("change an element", "list g = [1]\nchange g[1] to 2\n", "E2-001", "write the name, '=' and the value, for example: x = 1");
    rejects("assignment with to", "number x = 1\nx to 2\n");
    rejects("loop repeat without a type", "loop repeat i to 1 ~ 3 do:\n    print(i)\nend\n", "E2-001",
            "write the type and then the name, for example: loop repeat number i = 1 ~ 3 do:");
    rejects("loop each without a type", "list xs = [1]\nloop each x in xs do:\n    print(x)\nend\n", "E2-001",
            "write the type and then the name, for example: loop each str item in items do:");
    rejects("or_else as without a type", "print(1) or_else as e do:\n    print(e)\nend\n", "E2-001",
            "write the type and then the name, for example: or_else as Error e do:");
    rejects("a parameter without a type", "func f(a) do:\nend\n", "E2-001", "write the type and then the name, for example: any a");
    rejects("a statement that starts with the word set", "number set = 1\nset 5\n");

    // ---- Windows line endings ---------------------------------------------------------------------------------------
    // A line that holds only "\r" (or spaces and "\r") is blank, as it is with "\n" alone.
    const std::string blankInBlocks = "class A do:\n    number n = 0\n\n    func f() do:\n        if true do:\n            print(1)\n"
                                      "\n            print(2)\n        end\n  \n    end\nend\nfunc g() do:\n    print(3)\n\n    print(4)\nend\n"
                                      "note:\nnotes\n\nendnote\nA().f()\ng()\n\n";
    accepts("blank lines in blocks with \\n", blankInBlocks);
    accepts("blank lines in blocks with \\r\\n", withLineEnds(blankInBlocks, "\r\n"));
    // What a file becomes when its line ends are converted twice.
    accepts("blank lines in blocks with \\r\\r\\n", withLineEnds(blankInBlocks, "\r\r\n"));
    accepts("a \\r at the very end", "if true do:\r\n    print(1)\r\n\r\nend\r\n\r");
    rejects("indentation is still checked with \\r\\n", "if true do:\r\n    print(1)\r\n\r\n      print(2)\r\nend\r\n");
    // A literal that spans lines is the same value whatever the file's line ends are.
    for (const std::string text : {"print(\"a\nb\")\n", "print('a\\\nb')\n", "print(f\"a\\\n{1}\nb\")\n", "print(p\"a\nb\")\n", "print(p\"a\\\nb\"i)\n"})
        check(tokensOf(text) == tokensOf(withLineEnds(text, "\r\n")), "the same tokens with \\r\\n: " + text);

    // ---- many names in one place ------------------------------------------------------------------------------------
    // Names are kept in another way once there are many: the same rules hold.
    std::string many, inBlock;
    for (int k = 0; k < 200; ++k)
    {
        const std::string line = "number a" + std::to_string(k) + " = 1\n";
        many += line;
        inBlock += "    " + line;
    }
    accepts("many names", many);
    rejects("the first of many names again", many + "number a0 = 1\n", "E2-010");
    rejects("the last of many names again", many + "number a199 = 1\n", "E2-010");
    accepts("many names are free again after their block", "if true do:\n" + inBlock + "end\n" + many);
    rejects("a name from before blocks with many, in the second of them", "number x = 1\nif true do:\n" + inBlock + "end\nif true do:\n    number x = 2\nend\n", "E2-010");
    accepts("a name of a block with many, in the next block", "number x = 1\nif true do:\n" + inBlock + "end\nif true do:\n    number a7 = 2\nend\n");
    rejects("a name from before a block with many", "number a7 = 1\nif true do:\n" + inBlock + "end\n", "E2-010");
    rejects("a name from before a block with many, after it", "number x = 1\nif true do:\n" + inBlock + "end\nnumber x = 2\n", "E2-010");
    accepts("a function has its own names among many", many + "func f(number a0) do:\n    number a1 = a0\n    return a1\nend\n");
    rejects("many names around a function are still taken after it", many + "func f() do:\n    number a1 = 1\n    return a1\nend\nnumber a1 = 1\n", "E2-010");

    // The time to read a program grows with its size, whatever it is made of: no time limit covers it.
    std::string parameters = "func f(any p0", values = "str s = f\"", blocks;
    for (int k = 1; k < 100000; ++k)
    {
        parameters += ", any p" + std::to_string(k);
        values += "{1}";
        blocks += "if true do:\nend\n";
    }
    for (const auto &[name, text] : {std::pair<std::string, std::string>{"parameters", parameters + ") do:\n    return 1\nend\n"}, {"expressions in an f-string", values + "\"\n"}, {"empty blocks", blocks}})
    {
        const auto start = std::chrono::steady_clock::now();
        accepts("100,000 " + name, text);
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        check(took < 5, "100,000 " + name + " are read in a time that grows with their number: " + std::to_string(took) + " s");
    }

    std::cout << passed << " passed, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
