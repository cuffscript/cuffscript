#!/usr/bin/env python3
"""Compares CuffScript's libraries with Python's own on random values.

    python3 tests/library_fuzz.py [cuffc] [--count N] [--seed S]

Each round asks some fifty things of the libraries that have a counterpart in Python: JSON, CSV, hashes and encodings,
binary data, dates, texts, numbers, lists and paths. Every answer comes back as JSON and must be the one that Python gives.
Where the two languages differ on purpose, the Python side below says the rule of CuffScript.

Only the Python standard library is used. Exit status 0 when nothing differs, 1 otherwise. A run that differs is made
again with the seed it prints and the same --count.
"""

import argparse
import base64
import calendar
import csv
import datetime
import decimal
import hashlib
import hmac
import io
import json
import math
import os
import posixpath
import random
import struct
import subprocess
import sys
import urllib.parse
import zlib

LIBRARIES = 'json hash csv pack datetime string math list path'.split()
CHARACTERS = 'abcXYZ 019,;"\'\n\t\\/{}[]:\r\u00e9\ud55c\uae00\U0001f600\u00df\u0130\u0131\u03a3\u03c2\u00a0\u200b'
LETTERS = 'abcXYZ\u00e9\u00c0\u00df\u00f1\ud55c\u03a9\u03c9\u0416\u0436'
EDGES = [0.1, 1e15, 1e16, 123456789012345.0, 2.0**53, -2.0**53, 1e21, 1e-7, 5e-324, 1.7976931348623157e308, 1e300, -0.0, 0.5,
         1 / 3, 1e22, 99999999999999.9]
DIGITS = '0123456789abcdefghijklmnopqrstuvwxyz'
INTEGERS = {'B': 'u8', 'b': 'i8', 'H': 'u16', 'h': 'i16', 'I': 'u32', 'i': 'i32', 'Q': 'u64', 'q': 'i64'}


def literal(text):
    """A text as a CuffScript string literal."""
    return '"' + text.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'


def value(v):
    """Any value, handed to the program as JSON in ASCII, so that no character depends on how the source is read."""
    return 'from_json(' + literal(json.dumps(v)) + ')'


class Questions:
    def __init__(self, rnd):
        self.rnd = rnd
        self.asked = []  # (area, expression, the answer wanted)

    def ask(self, area, expression, wanted):
        self.asked.append((area, expression, wanted))

    def text(self, longest=8, characters=CHARACTERS):
        return ''.join(self.rnd.choice(characters) for _ in range(self.rnd.randint(0, longest)))

    def number(self):
        r = self.rnd.random()
        if r < .3:
            return float(self.rnd.randint(-1000, 1000))
        if r < .5:
            return self.rnd.uniform(-1e3, 1e3)
        if r < .7:
            return self.rnd.choice(EDGES)
        while True:
            x = struct.unpack('<d', self.rnd.getrandbits(64).to_bytes(8, 'little'))[0]
            if math.isfinite(x):
                return x

    def any_value(self, depth):
        r = self.rnd.random()
        if depth == 0 or r < .55:
            return self.rnd.choice([None, True, False, self.number(), self.number(), self.text(), self.text()])
        if r < .8:
            return [self.any_value(depth - 1) for _ in range(self.rnd.randint(0, 4))]
        return {self.text(3): self.any_value(depth - 1) for _ in range(self.rnd.randint(0, 4))}

    def round(self):
        for part in (self.json, self.hashes, self.encodings, self.csv, self.pack, self.dates, self.texts, self.numbers, self.lists):
            part()

    def json(self):
        v = self.any_value(3)
        self.ask('json', value(v), v)
        self.ask('json', 'from_json(to_json(%s, %d))' % (value(v), self.rnd.randint(0, 5)), v)

    def hashes(self):
        text = 'ab\ud55c' * self.rnd.randint(0, 60) + self.text(12)
        data = text.encode()
        for name in ('md5', 'sha1', 'sha256', 'sha512'):
            self.ask('hash', 'hash_%s(%s)' % (name, value(text)), hashlib.new(name, data).hexdigest())
        self.ask('hash', 'hash_crc32(%s)' % value(text), '%08x' % zlib.crc32(data))
        key = self.text(self.rnd.choice([3, 200]))
        for name in ('sha256', 'sha512'):
            self.ask('hash', 'hash_hmac_%s(%s, %s)' % (name, value(key), value(text)), hmac.new(key.encode(), data, name).hexdigest())

    def encodings(self):
        text = self.text(12)
        data = text.encode()
        b64 = base64.b64encode(data).decode()
        self.ask('encoding', 'hash_base64_encode(%s)' % value(text), b64)
        self.ask('encoding', 'hash_base64_decode(%s)' % value(b64), text)
        self.ask('encoding', 'hash_base64url_decode(hash_base64url_encode(%s))' % value(text), text)
        self.ask('encoding', 'hash_hex_encode(%s)' % value(text), data.hex())
        self.ask('encoding', 'hash_hex_decode(%s)' % value(data.hex()), text)
        self.ask('encoding', 'hash_url_encode(%s)' % value(text), urllib.parse.quote(text, safe='-_.~'))
        self.ask('encoding', 'hash_url_decode(%s)' % value(urllib.parse.quote(text, safe='')), text)

    def csv(self):
        rows = [[self.text(5) for _ in range(self.rnd.randint(1, 4))] for _ in range(self.rnd.randint(1, 4))]
        separator = self.rnd.choice(',;\t')
        self.ask('csv', 'csv_parse(csv_write(%s, %s), %s)' % (value(rows), value(separator), value(separator)), rows)
        if all(field and '\r' not in field for row in rows for field in row):
            out = io.StringIO()
            csv.writer(out, delimiter=separator, lineterminator=self.rnd.choice(['\n', '\r\n']),
                       quoting=self.rnd.choice([csv.QUOTE_ALL, csv.QUOTE_MINIMAL])).writerows(rows)
            self.ask('csv', 'csv_parse(%s, %s)' % (value(out.getvalue()), value(separator)), rows)

    def pack(self):
        code, order = self.rnd.choice(list(INTEGERS)), self.rnd.choice('<>')
        size, signed = struct.calcsize(order + code), code.islower()
        largest = min(2**53, 2**(8 * size - signed) - 1)
        n = self.rnd.randint(-largest if signed else 0, largest)
        field = INTEGERS[code] + ('' if size == 1 else 'le' if order == '<' else 'be')
        raw = struct.pack(order + code, n).hex()
        self.ask('pack', 'hash_hex_encode(pack_encode("%s", %d))' % (field, n), raw)
        self.ask('pack', 'pack_decode("%s", hash_hex_decode("%s"))' % (field, raw), n)
        d = self.number()
        self.ask('pack', 'hash_hex_encode(pack_encode("f64be", %s))' % value(d), struct.pack('>d', d).hex())
        if abs(d) < 3e38:
            self.ask('pack', 'pack_decode("f32le", pack_encode("f32le", %s))' % value(d), struct.unpack('<f', struct.pack('<f', d))[0])

    def dates(self):
        seconds, offset = self.rnd.randint(-62135596800, 253402300799), self.rnd.randint(-14 * 60, 14 * 60)
        try:
            t = datetime.datetime(1970, 1, 1) + datetime.timedelta(seconds=seconds, minutes=offset)
        except OverflowError:  # outside the years 1 to 9999 in that zone
            t = None
        if t:
            self.ask('datetime', 'datetime_parts(%d, %d)' % (seconds, offset),
                     {'year': t.year, 'month': t.month, 'day': t.day, 'hour': t.hour, 'minute': t.minute, 'second': t.second,
                      'weekday': t.isoweekday(), 'yearday': t.timetuple().tm_yday})
            zone = 'Z' if offset == 0 else '%s%02d:%02d' % ('+' if offset > 0 else '-', abs(offset) // 60, abs(offset) % 60)
            written = '%04d-%02d-%02dT%02d:%02d:%02d%s' % (t.year, t.month, t.day, t.hour, t.minute, t.second, zone)
            self.ask('datetime', 'datetime_format(%d, "YYYY-MM-DD[T]HH:mm:ssZ", %d)' % (seconds, offset), written)
            self.ask('datetime', 'datetime_parse("%s", "YYYY-MM-DD[T]HH:mm:ssZ")' % written, seconds)
            self.ask('datetime', 'datetime_make(%d, %d, %d, %d, %d, %d, %d)' % (t.year, t.month, t.day, t.hour, t.minute, t.second, offset), seconds)
        year, month, day = self.rnd.randint(1, 9999), self.rnd.randint(0, 13), self.rnd.randint(0, 32)
        try:
            datetime.date(year, month, day)
            wanted = calendar.timegm((year, month, day, 0, 0, 0))
        except ValueError:
            wanted = None
        self.ask('datetime', 'datetime_make(%d, %d, %d)' % (year, month, day), wanted)

    def texts(self):
        text, part = self.text(12), self.text(2)
        t, p = value(text), value(part)
        self.ask('text', 'length(%s)' % t, len(text))
        self.ask('text', 'contains(%s, %s)' % (t, p), part in text)
        self.ask('text', 'index_of(%s, %s)' % (t, p), text.find(part) + 1 or None)
        self.ask('text', 'str_starts_with(%s, %s)' % (t, p), text.startswith(part))
        self.ask('text', 'str_ends_with(%s, %s)' % (t, p), text.endswith(part))
        self.ask('text', 'str_repeat(%s, 3)' % p, part * 3)
        word = self.text(6, LETTERS)
        # A letter whose other case takes more than one character stays as it is.
        self.ask('text', 'str_upper(%s)' % value(word), ''.join(c.upper() if len(c.upper()) == 1 else c for c in word))
        self.ask('text', 'str_lower(%s)' % value(word), ''.join(c.lower() if len(c.lower()) == 1 else c for c in word))
        width = self.rnd.randint(0, 14)
        self.ask('text', 'str_pad_left(%s, %d, "*")' % (t, width), text.rjust(width, '*'))
        self.ask('text', 'str_pad_right(%s, %d, %s)' % (t, width, value('\u00e9')), text.ljust(width, '\u00e9'))
        if text:
            first, last = sorted((self.rnd.randint(1, len(text)), self.rnd.randint(1, len(text))))
            self.ask('text', '%s[%d]' % (t, first), text[first - 1])
            self.ask('text', '%s[%d ~ %d]' % (t, first, last), text[first - 1:last])
            self.ask('text', 'str_char_code(%s)' % value(text[0]), ord(text[0]))

    def numbers(self):
        x, y = self.number(), self.number()
        for name, function in (('floor', math.floor), ('ceil', math.ceil), ('trunc', math.trunc)):
            self.ask('number', 'math_%s(%s)' % (name, value(x)), float(function(x)))
        self.ask('number', 'to_number(%s)' % value(repr(x)), x)
        z = self.rnd.choice([x, self.rnd.randint(-10**7, 10**7) / self.rnd.choice([8, 64, 200, 1000])])
        digits = self.rnd.randint(0, 15)
        with decimal.localcontext() as context:
            context.prec = 400
            rounded = decimal.Decimal(z).quantize(decimal.Decimal(1).scaleb(-digits), decimal.ROUND_HALF_UP)
        written = format(rounded, 'f')
        self.ask('number', 'math_to_fixed(%s, %d)' % (value(z), digits), written if written.strip('-0.') else written.lstrip('-'))
        a, b = self.rnd.randint(-10**9, 10**9), self.rnd.randint(-10**6, 10**6) or 7
        self.ask('number', '%s %% %s' % (value(a), value(b)), a % b)  # the sign of the divisor, as in Python
        a, b = self.rnd.getrandbits(32), self.rnd.getrandbits(32)
        self.ask('number', 'math_bit_and(%d, %d)' % (a, b), a & b)
        self.ask('number', 'math_bit_or(%d, %d)' % (a, b), a | b)
        self.ask('number', 'math_bit_xor(%d, %d)' % (a, b), a ^ b)
        n, base = self.rnd.getrandbits(50), self.rnd.randint(2, 36)
        written, rest = '', n
        while rest:
            written, rest = DIGITS[rest % base] + written, rest // base
        self.ask('number', 'str_lower(math_to_base(%d, %d))' % (n, base), written or '0')
        self.ask('number', 'math_from_base("%s", %d)' % (written or '0', base), n)

    def lists(self):
        numbers = [self.number() for _ in range(self.rnd.randint(1, 9))]
        words = [self.text(4) for _ in range(6)]
        glue = self.text(2)
        self.ask('list', 'list_sort(%s)' % value(numbers), sorted(numbers))
        self.ask('list', 'list_sort(%s)' % value(words), sorted(words, key=str.encode))  # by bytes
        self.ask('list', 'list_reverse(%s)' % value(words), words[::-1])
        self.ask('list', 'list_unique(%s)' % value(words), list(dict.fromkeys(words)))
        self.ask('list', 'list_join(%s, %s)' % (value(words), value(glue)), glue.join(words))
        rows = [[self.rnd.randint(0, 3), self.rnd.choice(words)] for _ in range(self.rnd.randint(1, 7))]
        at = self.rnd.choice([1, 2, -1, -2])
        self.ask('list', 'list_sort_by(%s, %d)' % (value(rows), at),
                 sorted(rows, key=lambda row: str(row[at % 2 - 1 if at > 0 else at]).encode()))
        path = '/'.join(self.rnd.choice(['a', '..', '.', 'b.txt', '', 'c.d']) for _ in range(self.rnd.randint(1, 5)))
        # Python keeps two slashes at the start apart from one, as POSIX lets a system do. CuffScript has one root.
        self.ask('path', 'path_normalize("%s")' % path, posixpath.normpath(path).replace('//', '/'))


def same(wanted, given):
    if isinstance(wanted, bool) or isinstance(given, bool) or wanted is None or given is None:
        return wanted is given
    if isinstance(wanted, list):
        return isinstance(given, list) and len(wanted) == len(given) and all(map(same, wanted, given))
    if isinstance(wanted, dict):
        return isinstance(given, dict) and list(wanted) == list(given) and all(same(wanted[k], given[k]) for k in wanted)
    return wanted == given


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('cuffc', nargs='?', default='./cuffc.exe' if os.name == 'nt' else './cuffc')
    ap.add_argument('--count', type=int, default=600, help='how many rounds of some fifty questions (default 600)')
    ap.add_argument('--seed', type=int, default=None)
    args = ap.parse_args()
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    questions = Questions(random.Random(seed))
    for _ in range(args.count):
        questions.round()
    program = 'use %s\n' % ', '.join('DLC:' + name for name in LIBRARIES)
    for _, expression, _ in questions.asked:
        program += 'print(to_json(%s)) or_else as Error e do: print("failed: " + e.code + " " + e.message) end\n' % expression
    ran = subprocess.run([os.path.abspath(args.cuffc), '-'], input=program.encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    lines = ran.stdout.decode('utf-8', 'replace').replace('\r\n', '\n').split('\n')[:-1]
    if ran.returncode != 0 or len(lines) != len(questions.asked):
        print('the engine stopped (seed %d, exit %d) after %d of %d answers:\n%s'
              % (seed, ran.returncode, len(lines), len(questions.asked), ran.stderr.decode('utf-8', 'replace')[:2000]))
        return 1
    differ = {}
    for (area, expression, wanted), line in zip(questions.asked, lines):
        try:
            given = json.loads(line)
            if same(wanted, given):
                continue
        except ValueError:
            given = line
        differ.setdefault(area, []).append((expression, wanted, given))
    for area, cases in differ.items():
        print('DIFFER in %s: %d' % (area, len(cases)))
        for expression, wanted, given in cases[:3]:
            print('  %s\n    Python: %.200r\n    engine: %.200r' % (expression[:400], wanted, given))
    print('%d questions (seed %d), %d differ' % (len(lines), seed, sum(map(len, differ.values()))))
    return 1 if differ else 0


if __name__ == '__main__':
    sys.exit(main())
