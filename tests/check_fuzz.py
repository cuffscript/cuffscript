#!/usr/bin/env python3
"""The check before a run against runs: random programs that are right, or wrong in a few places.

Every statement of a program made here is reached when it runs, and none is guarded. So a program that the check refuses
(`cuffc --check`) has to fail when it runs without the check (`--no-check`): one that does not is a mistake of the check, and
the script fails. Mistakes of a type that only the run found are counted, not failures: the check reports what is certain.
A program that runs has to reach its last line, and an engine that refuses none of many programs fails too: it did not look.

    python3 tests/check_fuzz.py [cuffc] [--seed N] [--count N] [--jobs N]
"""

import argparse
import os
import random
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

PRELUDE = """\
use DLC:string, DLC:list, DLC:map, DLC:math
class Animal do:
    str name = "x"
    number legs = 4
    private number secret = 1
    list tags = []
    any extra = empty
    func init(str name = "a") do:
        self.name = name
    end
    func number count_legs() do: return self.legs end
    func str say(str word, number times = 1) do: return word end
    func anything(any v) do: return v end
    private func hidden() do: return 1 end
    async func number slow() do: return 1 end
    pure func number twice(number x) do: return x * 2 end
end
class Dog extends Animal do:
    number age = 3
    func str bark() do: return "woof" end
    func str say(str word, number times = 1) do: return super.say(word, times) end
end
class Oops extends Error do:
    number level = 1
end
class Rock do:
    number weight = 10
end
func number plus(number a, number b) do: return a + b end
func str greet(str name, str greeting = "hi") do: return greeting + name end
func same(any v) do: return v end
func nothing() do: end
func empty quiet(any v) do: end
func Animal make() do: return Dog("d") end
async func number later(number n) do: return n end
pure func number half(number n) do: return n / 2 end
func list numbers(number n) do: return [n, n] end
number gn = 5
str gs = "abc"
boolean gb = true
list gl = [1, 2]
map gm = {"a": 1}
any ga = "any"
Animal gd = Dog("rex")
Rock gr = Rock()
object go = Rock()
pattern gp = p"a"
constant number LIMIT = 3
constant list PRIMES = [2, 3]
constant map CONFIG = {"k": 1}
constant Animal REX = Dog("rex")
number loose = to_number("x") or_else do: end
"""

TYPES = ["number", "str", "boolean", "list", "map", "any", "Animal", "Dog", "Rock", "object", "pattern", "match", "empty", "Error", "Task"]

# How to write a value of each type. A part in braces is a value of that type, or of one of several.
FORMS = {
    "number": ["1", "2", "2.5", "gn", "LIMIT", "plus({number}, {number})", "half({number})", "({number} + {number})", "({number} * {number})", "(-{number})",
               "length({str|list|map})", "gd.legs", "gr.weight", "{Animal}.count_legs()", "{Dog}.age", "(await later({number}))", "gl[1]", "{str}.length()",
               "to_number({number|boolean})", "math_abs({number})", "math_max({number}, {number})", "{list}[1]", "same({number})", "{Animal}.twice({number})",
               "list_sum(numbers({number}))", "count({str}, {pattern})", "{number}.round()", "(await gd.slow())", "gm['a']", "{Rock}.weight", "Oops().level"],
    "str": ['"t"', "gs", "greet({str})", "greet({str}, {str})", "({str} + {str})", 'f"{gn}"', "to_str({any})", "type_of({any})", "gd.name", "{Dog}.bark()",
            "{Animal}.say({str})", "{Animal}.say({str}, {number})", "str_upper({str})", "{str}.upper()", "str_repeat({str}, 2)", "gs[1]", "{str}[1~1]", "same({str})",
            "replace({str}, {pattern}, {str})", "{Error}.message", "{any}.to_str()", "{map}.keys()[1]", "{number}.to_str()"],
    "boolean": ["true", "gb", "({number} < {number})", "({str} >= {str})", "({any} is {any})", "({str} matches {pattern})", "({any} isa Dog)", "(!{any})", "contains({list}, {any})",
                "(true and {any})", "(false or {any})", "({any} is {any} and true)", "to_boolean({any})", "{map}.has_key({str})", "contains({map}, {str})", "{str}.starts_with({str})"],
    "list": ["[1, 2]", "gl", "PRIMES", "numbers({number})", "[{any}, {any}]", "({list} + {list})", "gd.tags", "list_sort([1, 2])", "map_keys({map})", "{list}[1~1]", "copy({list})",
             "split({str}, {pattern})", "list_range({number}, {number})", "same({list})", "{list}.reverse()", "find_all({str}, {pattern})"],
    "map": ['{"a": 1}', "gm", "CONFIG", '{{str}: {any}, "a": 2}', "map_merge({map}, {map})", "copy({map})", "{map}.copy()"],
    "pattern": ['p"a"', "gp", "pattern({str})", "same({pattern})"],
    "match": ['match("a", p"a")', 'same(match("a", p"a"))'],
    "empty": ["empty", "quiet({any})", 'find("b", p"x")', "nothing()", "loose"],
    "Animal": ["gd", "REX", "make()", "Animal()", "Animal({str})", "copy({Animal})", "{Dog}"],
    "Dog": ["gd", 'Dog("d")', "Dog({str})", "make()", "same(Dog())"],
    "Rock": ["gr", "Rock()", "go", "copy(gr)"],
    "object": ["go", "gd", "{Rock}", "{Animal}", "{Error}"],
    "Error": ["Error({str})", "Oops()", "Oops({str})", 'same(Error("x"))'],
    "Task": ["later({number})", "gd.slow()", "{Animal}.slow()"],
}
GLOBALS = {"gn": "number", "gs": "str", "gb": "boolean", "gl": "list", "gm": "map", "ga": "any", "gd": "Animal", "gr": "Rock", "go": "object", "gp": "pattern",
           "LIMIT": "number", "PRIMES": "list", "CONFIG": "map", "REX": "Animal", "loose": "number"}
WRONG = ["undefined_name", "no_such({any})", "{any}.nope()", "{Animal}.nope", "{Animal}.hidden()", "{Animal}.secret", "{Animal}.say", "{Dog}.legs({any})", "{str}.name", "plus({number})",
         "greet()", "Rock({any})", "Nope()", "({any} isa Nope)", "(await plus({number}, {number}))", "{number}.upper()", "{list}[{str}]", "{map}[{number}]", "csv_parse({str})",
         "{any}[{any}]", "{any}.to_number()", "{Animal}.age", "{any}.legs", "Task()", "{Rock}.say({str})", "length({any})", "same()", "(await {any})"]
HOLE = re.compile(r"\{([A-Za-z|]+)\}")


class Maker:
    def __init__(self, rng, names, method_of):
        self.rng = rng
        self.names = dict(names)  # the variables that the code sees, with their types
        self.method_of = method_of
        self.slip = rng.choice([0.0, 0.0, 0.02, 0.1])

    def value(self, want, depth=0):
        """A value of the type, or now and then of another."""
        r = self.rng
        if "|" in want:
            want = r.choice(want.split("|"))
        if r.random() < self.slip:
            if r.random() < 0.4:
                return self.fill(r.choice(WRONG), depth)
            want = r.choice(TYPES)
        if want == "any":
            want = r.choice([t for t in TYPES if t != "any"])
        if self.method_of and want in self.method_of and r.random() < 0.4:
            return "self"
        own = [n for n, t in self.names.items() if t == want]
        if own and r.random() < 0.35:
            return r.choice(own)
        forms = FORMS[want]
        if depth > 2:
            forms = [f for f in forms if not HOLE.search(f)] or forms
        return self.fill(r.choice(forms), depth)

    def fill(self, form, depth):
        text = HOLE.sub(lambda m: self.value(m.group(1), depth + 1) if m.group(1) != "gn" else m.group(0), form)
        # The names of the prelude are there only if the code sees them.
        for name in set(re.findall(r"\b(?:g[nsblmadrop]|LIMIT|PRIMES|CONFIG|REX|loose)\b", form)) - set(self.names):
            text = re.sub(r"\b%s\b" % name, {"number": "3", "str": '"q"', "boolean": "false", "list": "[1]", "map": '{"a": 5}', "any": "7", "Animal": "Dog()", "Rock": "Rock()",
                                              "object": "Rock()", "pattern": 'p"q"'}[GLOBALS[name]], text)
        return text

    def variable(self, *types):
        fit = [n for n, t in self.names.items() if t in types or self.rng.random() < self.slip]
        return self.rng.choice(fit) if fit else None

    def sign(self, want):
        return self.rng.choice(["=", "=", "+=", {"number": "*=", "any": "-="}.get(want, "+=")])

    def statement(self, number):
        r = self.rng
        k = r.randrange(16)
        if k < 5:
            name, want = "v%d" % number, r.choice(TYPES)
            constant = r.random() < 0.15
            if constant != (r.random() < self.slip):
                name = name.upper()
            if r.random() < 0.2:
                other, wants = ("W%d" if constant else "w%d") % number, r.choice(TYPES)
                value = "[%s, %s]" % (self.value(want), self.value(wants)) if r.random() < 0.8 else self.value("list")
                line = "%s[%s %s, %s %s] = %s" % ("constant " if constant else "", want, name, wants, other, value)
                self.names[other] = wants
            else:
                line = "%s%s %s = %s" % ("constant " if constant else "", want, name, self.value(want))
            self.names[name] = want
            return line
        if k < 7:
            name = self.variable(*TYPES)
            if name and (not name.isupper() or r.random() < self.slip):
                return "%s %s %s" % (name, self.sign(self.names[name]), self.value(self.names[name]))
        if k == 7:
            name = self.variable("list")
            if name:
                return "%s[%s] %s %s" % (name, r.choice(["1", "1", self.value("number")]), self.sign("any"), self.value("any"))
        if k == 8:
            name = self.variable("map")
            if name:
                return "%s[%s] %s %s" % (name, self.value("str"), self.sign("any"), self.value("any"))
        if k == 9:
            name = "self" if self.method_of and r.random() < 0.7 else self.variable("Animal", "Dog")
            if name and (name != "self" or "Animal" in self.method_of or r.random() < self.slip):
                field, want = r.choice([("name", "str"), ("legs", "number"), ("tags", "list"), ("extra", "any"), ("legs", "number")])
                return "%s.%s %s %s" % (name, field, self.sign(want), self.value(want))
        if k == 10:
            name = self.variable("list")
            if name:
                return "add %s to %s" % (self.value("any"), name)
        if k == 11:
            name = self.variable("list")
            if name:
                return "remove at %s from %s" % (r.choice(["1", "-1", self.value("number")]), name)
        if k == 12:
            step = r.choice(["", "", " by 1", " by -1", " by " + self.value("number")])
            return "loop repeat %s i%d = %s ~ %s%s do: %s end" % (r.choice(["number", "any"]), number, r.choice(["1", "2"]), self.value("number"), step, r.choice(["", "stop", "skip"]))
        if k == 13 and r.random() < 0.3:
            value = r.choice([self.value("map"), self.value("list|map|str"), "[[%s, %s]]" % (self.value("any"), self.value("any"))])
            return "loop each [%s e%d, any f%d] in %s do: %s end" % (r.choice(["any", "str", r.choice(TYPES)]), number, number, value, r.choice(["", "print(f%d)" % number]))
        if k == 13:
            return "loop each any e%d in %s do: %s end" % (number, self.value("list|map|str"), r.choice(["", "print(e%d)" % number]))
        if k == 14:
            body = r.choice(["print(%s)" % r.choice(["legs", "count_legs()", ".name", "say(\"w\")", self.value("any")]),
                             "%slegs %s %s" % (r.choice(["", "."]), self.sign("number"), self.value("number")), "%sextra = %s" % (r.choice(["", "."]), self.value("any")),
                             "add %s to tags" % self.value("any"), "tags[1] = %s" % self.value("any")])
            return "with %s do: %s end" % (self.value("Animal"), body)
        return "print(%s)" % ", ".join(self.value("any") for _ in range(r.randrange(3)))


def program(seed):
    rng = random.Random(seed)
    where = rng.randrange(4)
    count = rng.choice([1, 2, 3, 4])
    if where == 0:  # the top level
        maker = Maker(rng, GLOBALS, ())
        return PRELUDE + "\n".join(maker.statement(k) for k in range(count)) + "\n"

    bridged = {n: t for n, t in GLOBALS.items() if rng.random() < 0.6}
    parent = rng.choice(["", " extends Animal", " extends Dog"]) if where > 1 else ""
    kinds = {"": ("object",), " extends Animal": ("object", "Animal"), " extends Dog": ("object", "Animal", "Dog")}[parent] if where > 1 else ()
    maker = Maker(rng, bridged, kinds)
    maker.names["p1"] = "number"
    fallback = maker.value("any") if where == 1 else ""
    if where == 1:
        maker.names["p2"] = "any"
    pure = "pure " if rng.random() < 0.05 else ""
    want = rng.choice(["", ""] + TYPES)
    body = [maker.statement(k) for k in range(count)]
    if bridged and not (pure and rng.random() < 0.8):
        body.insert(0, "global " + ", ".join(bridged))
    if want not in ("", "any", "empty") or rng.random() < 0.3:
        if rng.random() >= maker.slip:
            body.append("return " + maker.value(want or "any"))
    returns = want + " " if want else ""
    if where == 1:  # a function
        return PRELUDE + "%sfunc %swork(number p1, any p2 = %s) do:\n    %s\nend\nprint(work(1))\n" % (pure, returns, fallback, "\n    ".join(body))
    return PRELUDE + "class Own%s do:\n    any made = %s\n    %sfunc %swork(number p1) do:\n        %s\n    end\nend\nprint(Own().work(1))\n" % (
        parent, Maker(rng, {}, ()).value("any"), pure, returns, "\n        ".join(body))


CODE = re.compile(r"^ERROR: \[(E\d-\d+)\]", re.M)
OF_TYPES = {"E4-001", "E4-002", "E4-003", "E4-005", "E4-010", "E4-019", "E4-020", "E4-030", "E4-031", "E4-033", "E4-034", "E4-035", "E4-040", "E4-045"}


def run(cuffc, option, text):
    done = subprocess.run([cuffc, option, "--max-steps", "100000", "-"], input=text.encode(), capture_output=True, timeout=60)
    errors = done.stderr.decode("utf-8", "replace").replace("\r", "")
    status = done.returncode
    if status == 0 and option == "--no-check" and done.stdout.split()[-1:] != [b"done"]:
        status = "0 before the last line"
    return status, errors


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("cuffc", nargs="?", default=str(ROOT / ("cuffc.exe" if os.name == "nt" else "cuffc")))
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=3000)
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    parser.add_argument("--missed", type=int, default=0, help="print this many of the mistakes that only the run found")
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    def one(seed):
        text = program(seed) + 'print("done")\n'
        checked, report = run(args.cuffc, "--check", text)
        ran, errors = run(args.cuffc, "--no-check", text)
        return seed, text, checked, report, ran, errors

    tally = Counter()
    bad = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        for seed, text, checked, report, ran, errors in pool.map(one, range(args.seed, args.seed + args.count)):
            found, code = CODE.findall(report), (CODE.findall(errors) or [""])[0]
            tail = text[len(PRELUDE):]
            if checked not in (0, 1) or ran not in (0, 1) or bool(found) != (checked == 1) or "E2-" in report or "E9-" in report + errors:
                bad += 1
                print("seed %d: exit %s with the check, %s without\n%s%s%s" % (seed, checked, ran, tail, report, errors))
            elif found and ran == 0:
                bad += 1
                print("seed %d: refused, and runs\n%s%s\n" % (seed, tail, report))
            elif found and code not in found:
                tally["refused, and fails before that with another error"] += 1
            elif found:
                tally["refused, and fails as reported"] += 1
            elif code in OF_TYPES:
                tally["only the run finds it"] += 1
                if args.missed > 0:
                    args.missed -= 1
                    print("seed %d: only the run finds it\n%s%s" % (seed, tail, errors))
            else:
                tally["fine, or fails for a value"] += 1
    for what, count in tally.most_common():
        print("%6d  %s" % (count, what))
    print("check_fuzz: %d programs, %d mistakes of the check" % (args.count, bad))
    if args.count >= 200 and not tally["refused, and fails as reported"]:
        print("the check refused none of them")
        return 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
