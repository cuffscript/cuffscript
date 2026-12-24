#!/usr/bin/env python3
"""Compares CuffScript's patterns with Python's `re` on random patterns and texts.

Each case is a random pattern (tokens, sets, choices, groups, named captures, anchors, word edges and every kind of
repeat, greedy and lazy), a random text, some short and some long, and a set of flags. The pattern is written once in
CuffScript's syntax and once in Python's, and the two engines are asked the same things: whether the whole text fits,
the first fit with its numbered and named captures, every fit, their count, the pieces between them and the text with
them replaced. Both are backtracking engines that try the same choices in the same order, so any answer that differs
is a fault of one of them. Where the search for the next fit begins after an empty one is CuffScript's rule (one
character on), applied to the fits that Python finds.

    python3 tests/regex_fuzz.py [cuffc] [--count N] [--seed S] [--reference OTHER_CUFFC] [--keep]

The same number of random telephone numbers, most of them nearly right, is given to [phone] and to a second statement of its
rule, written with Python's `re`.

--reference runs the same programs on another build of the engine as well and requires the very same output from it:
for checking a change to the matcher against the build before it. A case that stops at the engine's step, time or depth
budget (E3-101 to E3-103) is counted and not compared. Exit status 0 when nothing differs, 1 otherwise.
"""

import argparse
import json
import os
import random
import re
import subprocess
import sys
import tempfile

TOKENS = {
    '[num]': '[0-9]', '[let]': '[A-Za-z]', '[low]': '[a-z]', '[up]': '[A-Z]', '[str]': '[A-Za-z0-9]',
    '[word]': '[A-Za-z0-9_]', '[sp]': '[ \t]', '[nl]': '[\n\r]', '[hex]': '[0-9A-Fa-f]', '[any]': '[^\n]',
}
SETS = ['abc', 'a-c', 'xA', 'b-x', '1-2_', '-a', '\uac00', 'a\uac00-\ub098', 'x-\u00ff', '\u00c0-\u00de', '\u03c2',
        '\u0430-\u044f', 'b\u1e9e', '\u0178\u2c65']
# Beyond ASCII: Hangul, which has no case, and letters whose cases take as many bytes (e acute, Cyrillic ya), another
# number of bytes (sharp s, y with diaeresis, a with stroke) or are three (sigma).
LITERALS = ['a', 'b', 'c', 'x', 'A', 'B', ' ', '-', ',', '_', '\uac00', '\u00e9', '\u042f', '\u00df', '\u03c3']
WORDS = ['a', 'b', 'ab', 'ba', 'abc', 'x', 'xa', 'c', '\u00c9', 'a\u00df', '\u03c2\u044f', '\u023a']
TEXT_CHARS = ['a', 'b', 'c', 'x', 'A', 'B', 'C', '1', '2', ' ', '\t', '-', ',', '_', '\n', '\uac00', '\ub098', '\u00e9',
              '\u00c9', '\u00df', '\u1e9e', '\u03c3', '\u03c2', '\u03a3', '\u044f', '\u042f', '\u00ff', '\u0178', '\u2c65',
              '\u023a']
# A word character to CuffScript: an ASCII letter, digit or underscore, or any character beyond ASCII.
WORD = '[A-Za-z0-9_\u0080-\U0010ffff]'
EDGE = '(?:(?<=%s)(?!%s)|(?<!%s)(?=%s))' % (WORD, WORD, WORD, WORD)


class Gen:
    def __init__(self, rnd):
        self.r = rnd
        self.names = 0
        self.groups = 0

    def repeat(self, after_literal):
        """A repeat as (CuffScript, Python, whether it may take nothing). After a plain character a digit is text, so
        only +, * and ? are used there."""
        r = self.r
        kinds = ['', '', '', '+', '*', '?'] + ([] if after_literal else ['N', 'N~M', 'N~', '~M'])
        k = r.choice(kinds)
        if k == '':
            return '', '', False
        if k in '+*?':
            c, p, empty = k, k, k != '+'
        elif k == 'N':
            n = r.randint(1, 3)
            c, p, empty = str(n), '{%d}' % n, False
        elif k == 'N~M':
            a = r.randint(0, 2)
            b = a + r.randint(0, 2)
            c, p, empty = '%d~%d' % (a, b), '{%d,%d}' % (a, b), a == 0
        elif k == 'N~':
            a = r.randint(0, 2)
            c, p, empty = '%d~' % a, '{%d,}' % a, a == 0
        else:
            b = r.randint(1, 3)
            c, p, empty = '~%d' % b, '{0,%d}' % b, True
        if r.random() < 0.3:
            c, p = c + '?', p + '?'
        return c, p, empty

    def atom(self, depth, flags):
        """(CuffScript, Python, may take nothing, is a plain character, is a group)."""
        r = self.r
        roll = r.random()
        if roll < 0.28:
            ch = r.choice(LITERALS)
            return ch, re.escape(ch), False, True, False
        if roll < 0.50:
            t = r.choice(list(TOKENS))
            return t, TOKENS[t], False, False, False
        if roll < 0.60:
            body = r.choice(SETS)
            if r.random() < 0.4:
                return '[!' + body + ']', '[^' + body + ']', False, False, False
            return '[' + body + ']', '[' + body + ']', False, False, False
        if roll < 0.67:
            alts = r.sample(WORDS, r.randint(2, 3))
            return '[one:' + '|'.join(alts) + ']', '(?:' + '|'.join(map(re.escape, alts)) + ')', False, False, False
        if roll < 0.73:
            which = r.choice(['[start]', '[end]', '[edge]'])
            multiline = 'm' in flags
            if which == '[start]':
                p = '(?:\\A|(?<=\n))' if multiline else '\\A'
            elif which == '[end]':
                p = '(?=\n|\\Z)' if multiline else '\\Z'
            else:
                p = EDGE
            return which, p, True, True, False
        if depth >= 2:
            return self.atom(depth, flags) if r.random() < 0.5 else ('[let]', TOKENS['[let]'], False, False, False)
        c, p, empty = self.sequence(depth + 1, flags, r.randint(1, 3))
        if roll < 0.87:
            self.groups += 1
            return '(' + c + ')', '(' + p + ')', empty, False, True
        name = 'n%d' % self.names
        self.names += 1
        return '<' + name + ':' + c + '>', '(?P<' + name + '>' + p + ')', empty, False, True

    def sequence(self, depth, flags, length):
        cs, ps, empty = [], [], True
        for _ in range(length):
            c, p, e, literal, group = self.atom(depth, flags)
            if c in ('[start]', '[end]', '[edge]'):
                rc, rp, re_empty = '', '', False
            elif group and e:
                # A repeat of a group that can take nothing is where engines part ways by design: not generated.
                rc, rp, re_empty = '', '', False
            else:
                rc, rp, re_empty = self.repeat(literal)
            if cs and cs[-1].endswith(('[start]', '[end]', '[edge]')) and c[:1].isdigit():
                continue
            cs.append(c + rc)
            ps.append('(?:' + p + ')' + rp if rp else p)
            empty = empty and (e or re_empty)
        return ''.join(cs), ''.join(ps), empty

    def text(self):
        # Mostly short; one in five long enough that the matcher takes the steps after which it records failures.
        r = self.r
        n = r.randint(40, 240) if r.random() < 0.2 else r.randint(0, 14)
        return ''.join(r.choice(TEXT_CHARS) for _ in range(n))


PHONE_GROUPS = {(3, 4, 4), (2, 3, 4), (2, 4, 4), (3, 3, 4), (1, 3, 3, 4), (5, 5), (2, 5, 4), (1, 3, 3, 2, 2)}


def is_phone(s):
    """The rule of [phone] (docs/reference/patterns.md, section 19) for a whole text."""
    m = re.fullmatch(r'(\+?)((?:[0-9]+[ .-]?)?)(?:\(([0-9]+)\)[ .-]?)?([0-9]+(?:[ .-][0-9]+)*)', s)
    separators = re.sub(r'[^ .-]', '', s).lstrip(' ')
    if not m or re.search(r'[ .-][ .-]', s) or len(set(separators)) > 1:
        return False
    groups = [len(g) for g in re.findall('[0-9]+', s)]
    digits, zero = sum(groups), re.search('[0-9]', s)[0] == '0'
    before, area = re.findall('[0-9]+', m[2]), m[3]
    if m[1]:
        return not zero and 7 <= digits <= 15 and (area is None or (len(before) == 1 and len(area) <= 5))
    if area is not None:
        after = re.findall('[0-9]+', m[4])
        return (not before or len(before[0]) == 1) and 2 <= len(area) <= 5 and 9 <= digits <= 12 and min(map(len, after)) > 1
    if zero and len(groups) > 1 and min(groups) > 1 and (9 <= digits <= 11 or groups in ([4, 8], [4, 4, 4])):
        return True
    return tuple(groups) in PHONE_GROUPS


def random_phone(r):
    if r.random() < 0.3:
        sizes = list(r.choice(sorted(PHONE_GROUPS) + [(4, 8), (4, 4, 4), (3, 7), (2, 2, 2, 2, 2)]))
    else:
        sizes = [r.choice([1, 2, 2, 3, 3, 4, 4, 4, 5, 8]) for _ in range(r.randint(1, 6))]
    groups = [''.join(r.choice('0123456789') for _ in range(n)) for n in sizes]
    if r.random() < 0.3:
        groups[0] = '0' + groups[0][1:]
    if r.random() < 0.3:
        for k in r.sample(range(min(3, len(groups))), r.choice([1, 1, 1, min(2, len(groups))])):
            groups[k] = '(' + groups[k] + ')'
    s = '+' if r.random() < 0.4 else ''
    separator = r.choice(' -.')
    for i, g in enumerate(groups):
        s += (r.choice([separator, ' ', '-', '']) if r.random() < 0.3 else separator) * (i > 0) + g
    if r.random() < 0.1:
        k = r.randint(0, len(s))
        s = s[:k] + r.choice('0 -.()+a') + s[k:]
    return s


def phones_differ(cuffc, rnd, count, work):
    numbers = [random_phone(rnd) for _ in range(count)]
    path = os.path.join(work, 'phones.cuff')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        for s in numbers:
            f.write('print(%s matches p"[phone]")\n' % cuff_str(s))
    code, out, err = run(cuffc, path)
    if code != 0:
        print('the engine stopped on %s (exit %d):\n%s' % (path, code, err[:2000]))
        return count
    wrong = [(s, line) for s, line in zip(numbers, out.splitlines()) if line != ('true' if is_phone(s) else 'false')]
    for s, line in wrong[:10]:
        print('DIFFER [phone] %s: the engine says %s' % (cuff_str(s), line))
    print('%d telephone numbers: %d accepted, %d differ' % (count, sum(map(is_phone, numbers)), len(wrong)))
    return len(wrong)


def cuff_str(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t').replace('\r', '\\r') + '"'


def as_json(v):
    return json.dumps(v, ensure_ascii=False, separators=(',', ':'))


def expected(case):
    """What Python says, as the lines the CuffScript program prints for the case."""
    cid, _, py, text, flags, groups, names = case
    rx = re.compile(py, re.IGNORECASE if 'i' in flags else 0)
    out = ['C%d full %s' % (cid, as_json(rx.fullmatch(text) is not None))]
    m = rx.search(text)
    if m is None:
        out.append('C%d find null' % cid)
    else:
        out.append('C%d find %s' % (cid, as_json(m.group(0))))
        numbered = [k for k in range(1, rx.groups + 1) if k not in rx.groupindex.values()]
        for i, k in enumerate(numbered, 1):
            out.append('C%d cap%d %s' % (cid, i, as_json(m.group(k) or '')))
        for name in names:
            v = m.group(name)
            out.append('C%d %s %s' % (cid, name, as_json(v if v is not None else '<absent>')))
    # Every fit is found by Python; where the next search begins is CuffScript's rule (JavaScript's too): at the end of a
    # fit, or one character past an empty one. Python's own finditer looks again at the same place for a fit that is
    # not empty, so it is not used.
    spans, pos = [], 0
    while pos <= len(text):
        m = rx.search(text, pos)
        if m is None:
            break
        spans.append(m.span())
        pos = m.end() if m.end() > m.start() else m.end() + 1
    pieces, replaced, cut, at = [], [], 0, 0
    for a, b in spans:
        replaced.append(text[at:a] + '<>' + (text[b:b + 1] if a == b else ''))
        at = b + 1 if a == b else b
        if a < b:  # split cuts only at a fit that takes something
            pieces.append(text[cut:a])
            cut = b
    pieces.append(text[cut:])
    replaced.append(text[at:])
    out.append('C%d all %s' % (cid, as_json([text[a:b] for a, b in spans])))
    out.append('C%d count %s' % (cid, len(spans)))
    out.append('C%d split %s' % (cid, as_json(pieces)))
    out.append('C%d repl %s' % (cid, as_json(''.join(replaced))))
    return out


def program(cases):
    lines = ['use DLC:json']
    for cid, c, _, text, flags, groups, names in cases:
        lines.append('pattern p%d = pattern(%s, %s)' % (cid, cuff_str(c), cuff_str(flags)))
        lines.append('str t%d = %s' % (cid, cuff_str(text)))
        lines.append('any f%d = (t%d matches p%d) or_else as Error e do: f%d = e.code end' % (cid, cid, cid, cid))
        lines.append('print("C%d full " + to_json(f%d))' % (cid, cid))
        lines.append('any m%d = match(t%d, p%d) or_else as Error e do: m%d = e.code end' % (cid, cid, cid, cid))
        lines.append('if m%d is empty do:' % cid)
        lines.append('    print("C%d find null")' % cid)
        lines.append('else if type_of(m%d) is "str" do:' % cid)
        lines.append('    print("C%d find " + to_json(m%d))' % (cid, cid))
        lines.append('else do:')
        lines.append('    print("C%d find " + to_json(find(t%d, p%d)))' % (cid, cid, cid))
        for k in range(1, groups + 1):
            lines.append('    print("C%d cap%d " + to_json(m%d[%d]))' % (cid, k, cid, k))
        for name in names:
            lines.append('    any v%d%s = m%d["%s"] or_else as Error e do: v%d%s = "<absent>" end' % (cid, name, cid, name, cid, name))
            lines.append('    print("C%d %s " + to_json(v%d%s))' % (cid, name, cid, name))
        lines.append('end')
        for op, call in (('all', 'to_json(find_all(t%d, p%d))'), ('count', 'to_str(count(t%d, p%d))'),
                         ('split', 'to_json(split(t%d, p%d))'), ('repl', 'to_json(replace_all(t%d, p%d, "<>"))')):
            lines.append('any %s%d = %s or_else as Error e do: %s%d = to_json(e.code) end' % (op, cid, call % (cid, cid), op, cid))
            lines.append('print("C%d %s " + %s%d)' % (cid, op, op, cid))
    return '\n'.join(lines) + '\n'


def run(cuffc, path):
    r = subprocess.run([cuffc, path], capture_output=True)
    return r.returncode, r.stdout.decode('utf-8', 'replace').replace('\r\n', '\n'), r.stderr.decode('utf-8', 'replace')


def by_case(text):
    lines = {}
    for line in text.splitlines():
        cid = line.split(' ', 1)[0]
        lines.setdefault(cid, []).append(line)
    return lines


LIMIT = re.compile(r'"E3-10[123]"$')


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('cuffc', nargs='?', default='./cuffc.exe' if os.name == 'nt' else './cuffc')
    ap.add_argument('--count', type=int, default=3000)
    ap.add_argument('--seed', type=int, default=None)
    ap.add_argument('--reference', default=None)
    ap.add_argument('--keep', action='store_true', help='keep the generated programs')
    args = ap.parse_args()
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    rnd = random.Random(seed)
    work = tempfile.mkdtemp(prefix='regex_fuzz_')
    differ = limits = compared = 0
    shown = 0
    batch = 150
    for start in range(0, args.count, batch):
        cases = []
        for cid in range(start, min(args.count, start + batch)):
            g = Gen(rnd)
            flags = rnd.choice(['', '', 'i', 'm', 'im'])
            c, p, _ = g.sequence(0, flags, rnd.randint(1, 8))
            cases.append((cid, c, p, g.text(), flags, g.groups, ['n%d' % k for k in range(g.names)]))
        path = os.path.join(work, 'batch%d.cuff' % start)
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(program(cases))
        code, out, err = run(args.cuffc, path)
        if code != 0:
            print('the engine stopped on %s (exit %d):\n%s' % (path, code, err[:2000]))
            return 1
        got = by_case(out)
        ref = by_case(run(args.reference, path)[1]) if args.reference else None
        for case in cases:
            cid = 'C%d' % case[0]
            mine = got.get(cid, [])
            if any(LIMIT.search(line) for line in mine):
                limits += 1
                continue
            compared += 1
            want = expected(case)
            problems = []
            if mine != want:
                problems.append(('Python', want))
            if ref is not None:
                theirs = ref.get(cid, [])
                if theirs != mine and not any(LIMIT.search(line) for line in theirs):
                    problems.append(('the reference build', theirs))
            if problems:
                differ += 1
                if shown < 10:
                    shown += 1
                    print('DIFFER %s  pattern %s  flags %r  text %r' % (cid, cuff_str(case[1]), case[4], case[3]))
                    print('  python pattern %r' % case[2])
                    for line in mine:
                        print('  engine:    ' + line)
                    for who, lines in problems:
                        for line in lines:
                            print('  %-10s ' % (who.split()[-1] + ':') + line)
    differ += phones_differ(args.cuffc, rnd, args.count, work)
    if not args.keep:
        for name in os.listdir(work):
            os.remove(os.path.join(work, name))
        os.rmdir(work)
    else:
        print('programs kept in ' + work)
    print('%d cases (seed %d): %d compared, %d stopped at a matching budget, %d differ in all' % (args.count, seed, compared, limits, differ))
    return 1 if differ else 0


if __name__ == '__main__':
    sys.exit(main())
