#!/usr/bin/env python3
"""Runs programs that nest or chain something very deep, and wants each to end as a program may.

    python3 tests/depth.py [cuffc] [--jobs N] [--only NAME]

Whatever walks a nested thing by calling itself, once for each level, overflows the machine's stack when the nesting is
deep enough, and the process dies without a word. So nothing in the engine may, or it has to stop in time and say so.
Two sorts of programs try it:

  values   a list, a map, an object or a task that holds another, a hundred thousand times over, and then everything a
           program can do with such a value: show it, compare it, copy it, write it as JSON, let go of it;
  sources  a text in which one construct stands inside another, or follows it, tens of thousands of times.

A program passes when it runs to its last line, which prints "done", or stops with one of the codes that say "too deep" or "too much". An exit
status of its own (a crash), an internal error and a run that does not end are failures.

Only the Python standard library is used. Exit status 0 when every program passes, 1 otherwise.
"""

import argparse
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

LEVELS = 100000
LONG = 50000
SECONDS = 120

# Source and patterns that nest too deeply, the depth of calls and the native stack, and the limits on sizes. JSON says it
# with a code that has other uses too.
TOO_DEEP = re.compile(r'\[(E2-008|E3-011|E4-017|E4-026)\]|\[E4-025\].*nested too deeply', re.S)

MAKERS = {
    'list': 'h = [h]',
    'map': 'h = {"k": h}',
    'object': 'Box b = Box()\n    b.inside = h\n    h = b',
    'mixed': 'h = [{"a": [h, 2]}]',
}
USES = {
    'show': 'print(length(to_str(h)))',
    'f_string': 'print(length(f"{h}"))',
    'json': 'print(length(to_json(h)))',
    'json_indent': 'print(length(to_json(h, 2)))',
    'equal': 'print(h is g, [h] is not [g])',
    'contains': 'print(contains([h, 1], g), index_of([1, h], g))',
    'unique': 'print(length(list_unique([h, g])))',
    'flatten': 'print(length(list_flatten([h])))',
    'remove': 'list all = [1, h]\nremove h from all\nprint(length(all))',
    'copy': 'any c = copy(h)\nh = empty\nc = empty',
    'constant': 'constant any KEPT = h\nconstant any OWN = nest()\nany c = copy(KEPT)\nh = empty\nc = empty\nprint(type_of(KEPT), type_of(OWN))',
    'unpack': '[any one, list two] = [h, [h]]\nconstant [any ONE] = two\nloop each [str key, any value] in {"k": h} do: two += [value] end\nh = empty\nvalue = empty\none = empty\ntwo = []\nprint(type_of(ONE))',
    'fail': 'fail to_str(h)',
    'cycle': 'any ring = [h]\nadd ring to ring\nring = empty\nh = empty\nloop repeat number i = 1 ~ 30000 do: any z = [i] end',
}
VALUES = '''use DLC:json, DLC:list
class Box do:
    any inside = empty
    func to_str() do: return f"<{{self.inside}}>" end
end
func nest() do:
    any h = 1
    loop repeat number i = 1 ~ {levels} do:
        {maker}
    end
    return h
end
any h = nest()
any g = nest()
{use}
h = empty
g = empty
'''
TASKS = '''async func after(any earlier) do: return [earlier] end
class Step do:
    any before = empty
    async func run(any earlier) do:
        self.before = {{"task": earlier}}
        return self
    end
end
any row = empty
loop repeat number i = 1 ~ {levels} do: row = {next} end
{end}
'''


def nested(before, middle, after, times=LONG):
    return before * times + middle + after * times


def blocks(opened, inside, closed='end', times=1200):
    lines = [' ' * k + opened.replace('%d', str(k)) for k in range(times)] + [' ' * times + inside] + [' ' * k + closed for k in reversed(range(times))]
    return '\n'.join(lines)


def programs():
    for made, maker in MAKERS.items():
        for used, use in USES.items():
            yield 'values_%s_%s' % (made, used), VALUES.format(levels=LEVELS, maker=maker.replace('\n', '\n    '), use=use)
    for made, step in (('function', 'after(row)'), ('method', 'Step().run(row)')):
        for ended, end in (('awaited', 'await row\nrow = empty'), ('failed', 'fail "stop"'), ('exit', 'print("done")\nexit(0)'), ('left', '')):
            yield 'tasks_%s_%s' % (made, ended), TASKS.format(levels=LEVELS, next=step, end=end)

    yield 'source_parentheses', 'print(%s)' % nested('(', '1', ')')
    yield 'source_lists', 'any x = %s' % nested('[', '', ']')
    yield 'source_maps', 'any x = %s' % nested('{"a": ', '1', '}')
    yield 'source_minus', 'print(%s)' % nested('-', '1', '')
    yield 'source_not', 'print(%s)' % nested('!', 'true', '')
    yield 'source_calls', 'print(%s)' % nested('to_str(', '1', ')')
    yield 'source_awaits', 'async func a(any x) do: return x end\nprint(await %s)' % nested('a(', '1', ')', 5000)
    yield 'source_sum', 'print(%s)' % ' + '.join(['1'] * LONG)
    yield 'source_power', 'print(%s)' % ' ** '.join(['1'] * LONG)
    yield 'source_and', 'print(%s)' % ' and '.join(['true'] * LONG)
    yield 'source_index', 'list x = [1]\nx[1] = x\nprint(length(x%s))' % ('[1]' * LONG)
    yield 'source_place', 'list x = [1]\nx[1] = x\nx%s = 1\nprint(x)' % ('[1]' * LONG)
    yield 'source_fields', 'class A do:\n    any a = 1\nend\nA x = A()\nx.a = x\nprint(x%s)' % ('.a' * LONG)
    yield 'source_methods', 'use DLC:string\nstr s = "a"\nprint(s%s)' % ('.upper()' * LONG)
    yield 'source_ifs', blocks('if true do:', 'print(1)')
    yield 'source_loops', blocks('loop repeat number i%d = 1 ~ 1 do:', 'print(1)')
    yield 'source_or_else', blocks('fail "x" or_else do:', 'print(1)')
    yield 'source_statements', 'print(1)\n' * LONG
    yield 'source_classes', ''.join('class C%d%s do:\n    number f%d = 1\nend\n' % (i, ' extends C%d' % (i - 1) if i else '', i)
                                    for i in range(2000)) + 'print(C1999().f0)'
    yield 'pattern_groups', 'print(find("a", p"%s"))' % nested('(', 'a', ')', 5000)
    yield 'pattern_choices', 'print(find("a", p"%s"))' % '|'.join(['b'] * 20000)
    yield 'json_text', 'use DLC:json, DLC:string\nprint(length(from_json(str_repeat("[", 100000) + str_repeat("]", 100000))))'

    yield 'endless_calls', 'func f(any x) do: return f([x]) end\nf(1)'
    yield 'endless_default', 'func f(any x = f()) do: return x end\nf()'
    yield 'endless_to_str', 'class A do:\n    any n = empty\n    func to_str() do: return f"{self.n}" end\nend\nA a = A()\na.n = a\nprint(a)'
    yield 'list_in_itself', 'list a = []\nadd a to a\nlist b = []\nadd b to b\nprint(length(to_str(a)), a is a, a is b)'


def problem(cuffc, path):
    """What is wrong with how the program ended, or None."""
    try:
        ran = subprocess.run([cuffc, path], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=SECONDS)
    except subprocess.TimeoutExpired:
        return 'still running after %d s' % SECONDS
    report = ran.stderr.decode('utf-8', 'replace')
    if ran.returncode == 0:
        return None if ran.stdout.split()[-1:] == [b'done'] else 'ended before its last line'
    if ran.returncode != 1:
        return 'ended with status %d: %s' % (ran.returncode, report[:300] or 'no report')
    fails_itself = os.path.basename(path).endswith(('_fail.cuff', '_failed.cuff'))
    if TOO_DEEP.search(report) or fails_itself and '[E7-001]' in report:
        return None
    return report[:600]


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('cuffc', nargs='?', default='./cuffc.exe' if os.name == 'nt' else './cuffc')
    ap.add_argument('--jobs', type=int, default=min(os.cpu_count() or 1, 8), help='how many programs to run at once')
    ap.add_argument('--only', default='', help='only the programs with this in their name')
    args = ap.parse_args()
    cuffc = os.path.abspath(args.cuffc)
    chosen = [(name, text) for name, text in programs() if args.only in name]
    failed = 0
    with tempfile.TemporaryDirectory(prefix='cuff_depth_') as work:
        paths = []
        for name, text in chosen:
            paths.append(os.path.join(work, name + '.cuff'))
            with open(paths[-1], 'w', encoding='utf-8', newline='\n') as f:
                f.write(text.rstrip('\n') + '\nprint("done")\n')
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            for (name, _), wrong in zip(chosen, pool.map(lambda path: problem(cuffc, path), paths)):
                if wrong:
                    failed += 1
                    print('FAIL %s: %s' % (name, wrong), flush=True)
    print('%d programs, %d failed' % (len(chosen), failed))
    return 1 if failed or not chosen else 0


if __name__ == '__main__':
    sys.exit(main())
