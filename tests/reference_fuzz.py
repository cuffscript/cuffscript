#!/usr/bin/env python3
"""Runs random programs with cuffc and with a second interpreter, and reports every program on which the two disagree.

    python3 tests/reference_fuzz.py [cuffc] [--count N] [--seed S] [--jobs N] [--keep DIR]

tests/fuzz.py compares two builds of one engine, so a rule that the engine has wrong is wrong in both. The interpreter in this
file shares no code with the engine: it was written from docs/reference/language.md and works on the syntax tree of a program in
the plainest way there is, without a thought for speed. So where the two disagree, the engine, this file or the reference is wrong.

A program declares classes that extend each other, functions with default values, return types, `pure` and `async`, variables of
every type and constants, and uses them in every kind of statement: places of any depth, `with`, the three loops, `global`,
tasks that are awaited or not, errors of three classes and handlers for one of them, for all or for none. Half of the programs have
one or two modules with functions and variables of their own, whose names are those of the program, and a class each. The files load
each other at the top, in blocks and in functions, also in circles, and some modules fail the first time. Many of the statements fail, and most are protected by an `or_else`. What it prints has to be the same line for line, and so has the
way it ends: the error code and the line of an error that nothing caught.

The check before the run would refuse most of these programs, so they run without it (tests/check_fuzz.py is about the check).
A program that differs is written to the --keep directory (default: reference-failures/) as seed_<n>.cuff; --seed <n> --count 1
makes it again. Exit status 0 when nothing differs, 1 otherwise. Only the Python standard library is used.
"""

import argparse
import concurrent.futures
import copy
import math
import os
import random
import re
import subprocess
import sys
import tempfile
import threading
from collections import Counter

sys.setrecursionlimit(20000)


# ---- values -----------------------------------------------------------------------------------------------------------------
# A number is a float, a str, a boolean and `empty` are what they are in Python, and the others are these classes.

class ListValue:
    __slots__ = ('value', 'const')

    def __init__(self, v):
        self.value = v
        self.const = False


class MapValue:
    __slots__ = ('value', 'const')

    def __init__(self, v):
        self.value = v
        self.const = False


class ObjectValue:
    __slots__ = ('cls', 'own', 'making', 'const')

    def __init__(self, c):
        self.cls = c
        self.own = {}
        self.making = False
        self.const = False


class TaskValue:

    def __init__(self):
        self.state = 'queued'
        self.result = None
        self.failure = None
        self.waiters = []
        self.turn = threading.Semaphore(0)
        self.detached = False
        self.observed = False
        self.line = 0
        self.depth = 0
    cls = None


class CopiedTask(TaskValue):
    """What `copy(task)` gives: another value for the same task."""

    def __init__(self, of):
        object.__setattr__(self, 'of', of)

    def __getattr__(self, k):
        return getattr(object.__getattribute__(self, 'of'), k)

    def __setattr__(self, k, v):
        setattr(self.of, k, v)



def read_only(v, made=None):
    """What a constant holds: a copy of the value and of everything in it, none of which can be changed."""
    made = {} if made is None else made
    if not isinstance(v, (ListValue, MapValue, ObjectValue, ErrorValue)) or v.const or (isinstance(v, ObjectValue) and not v.own):
        return v
    if id(v) in made:
        return made[id(v)]
    if isinstance(v, ErrorValue):
        new = made[id(v)] = v.copied()
    else:
        new = made[id(v)] = ObjectValue(v.cls) if isinstance(v, ObjectValue) else type(v)(None)
        copy_into(new, v, lambda x: read_only(x, made))
    new.const = True
    return new


def ordinary(v, made=None):
    """The value itself, or a copy that can be changed when it belongs to a constant."""
    made = {} if made is None else made
    if not isinstance(v, (ListValue, MapValue, ObjectValue)) or not v.const:
        return v
    if id(v) in made:
        return made[id(v)]
    new = made[id(v)] = ObjectValue(v.cls) if isinstance(v, ObjectValue) else type(v)(None)
    copy_into(new, v, lambda x: ordinary(x, made))
    return new


def copy_into(new, v, part):
    if isinstance(v, ListValue):
        new.value = [part(x) for x in v.value]
    elif isinstance(v, MapValue):
        new.value = {k: part(x) for k, x in v.value.items()}
    else:  # what a constant field holds stays read-only
        new.own = {n: x if isinstance(x, (ListValue, MapValue, ObjectValue)) and x.const and v.cls.field(n)[1][4] else part(x)
                   for n, x in v.own.items()}

# ---- how a statement ends early --------------------------------------------------------------------------------------------


class Killed(BaseException):
    pass


class ProgramFails(Exception):
    """An error in a task that nothing waits for: it ends the program."""

    def __init__(self, e):
        self.error = e


class Raised(Exception):
    """An error of the program: its code, its line, and its object once a handler has seen it."""

    def __init__(self, code, line=None, obj=None, name='Error', msg=None):
        self.code = code
        self.line = line
        self.obj = obj
        self.name = name
        self.msg = msg


class StopLoop(Exception):
    pass


class SkipPass(Exception):
    pass


class Returned(Exception):

    def __init__(self, v):
        self.value = v

# ---- what every value can be asked -----------------------------------------------------------------------------------------


def type_name(v):
    if v is None:
        return 'empty'
    if isinstance(v, bool):
        return 'boolean'
    if isinstance(v, float):
        return 'number'
    if isinstance(v, str):
        return 'str'
    if isinstance(v, ListValue):
        return 'list'
    if isinstance(v, MapValue):
        return 'map'
    if isinstance(v, TaskValue):
        return 'Task'
    if isinstance(v, ErrorValue):
        return v.error.name
    return v.cls.name


def number_text(d):
    if d == int(d) and abs(d) < 1000000000000000.0:
        return str(int(d))
    return '%.15g' % d


def truthy(v):
    if v is None:
        return False
    if isinstance(v, (bool, float, str)):
        return bool(v)
    if isinstance(v, (ListValue, MapValue)):
        return len(v.value) > 0
    return True


def equal(a, b, seen=()):
    if type(a) != type(b):
        return False
    if isinstance(a, (ObjectValue, TaskValue, ErrorValue)):
        return a is b
    if a is b:
        return True
    if isinstance(a, (ListValue, MapValue)):
        if (id(a), id(b)) in seen:
            return True
        seen = seen + ((id(a), id(b)),)
    if isinstance(a, ListValue):
        return len(a.value) == len(b.value) and all(equal(x, y, seen) for x, y in zip(a.value, b.value))
    if isinstance(a, MapValue):
        return a.value.keys() == b.value.keys() and all(equal(a.value[k], b.value[k], seen) for k in a.value)
    return a == b
ERROR_PARENTS = {'Error': ('Error',), 'Oops': ('Oops', 'Error'), 'Worse': ('Worse', 'Oops', 'Error')}

# ---- a program that is being run -------------------------------------------------------------------------------------------


class ClassInfo:

    def __init__(self, name, parent, fields, methods):
        self.name, self.parent, self.fields, self.methods = (name, parent, fields, methods)

    def chain(self):
        c, o = (self, [])
        while c:
            o.append(c)
            c = c.parent
        return o

    def method(self, n):
        for c in self.chain():
            if n in c.methods:
                return (c, c.methods[n])
        return None

    def field(self, n):
        for c in self.chain():
            for f in c.fields:
                if f[0] == n:
                    return (c, f)
        return None

    def isa(self, n):
        return any(c.name == n for c in self.chain())


class File:
    """A file of the program while it runs: the variables of its top level, and the modules that it can read by name."""

    def __init__(self):
        self.scope = Scope()
        self.modules = {}


class Function:
    file = None  # a method: the program's

    def __init__(self, name, params, body, line, private=False, is_async=False, pure=False, returns=None):
        self.returns = returns
        self.name, self.params, self.body, self.line, self.private, self.is_async, self.pure = (name, params, body, line, private, is_async, pure)


class Variable:
    __slots__ = ('t', 'value', 'const')

    def __init__(self, t, v, const=False):
        self.t = t
        self.value = v
        self.const = const


class Scope:
    __slots__ = ('names', 'up', 'holder')

    def __init__(self, up=None, holder=None):
        self.names = {}
        self.up = up
        self.holder = holder


class Frame:

    def __init__(self, scope, self_=None, owner=None, file=None):
        self.scope = scope
        self.file = file
        self.self = self_
        self.owner = owner
        self.pure = False
        self.returns = None


class Reference:
    """Runs a program as the language reference says. Each task has a thread of its own, and only one runs at a time."""

    def __init__(self, prog):
        self.prog = prog
        self.out = []
        self.file = File()
        self.files = [self.file]
        self.functions = dict(prog.files[''].funcs)
        self.loaded = {}
        self.failed = {}
        self.tries = Counter()
        self.line = 0
        self.depth = 0
        self.steps = 0
        self.ready = []
        self.main = TaskValue()
        self.cur = self.main
        self.tasks = []
        self.kill = False
        self.fatal = None

    def fail(self, code):
        raise Raised(code, self.line)

    def accepts(self, t, v):
        if t == 'any':
            return True
        n = type_name(v)
        if t == n:
            return True
        if isinstance(v, TaskValue):
            return t == 'object'
        if isinstance(v, ErrorValue):
            return t == 'object' or t in ERROR_PARENTS[v.error.name]
        if isinstance(v, ObjectValue):
            return t == 'object' or v.cls.isa(t)
        return False

    def show(self, v, nest=False, seen=()):
        if v is None:
            return 'empty'
        if isinstance(v, bool):
            return 'true' if v else 'false'
        if isinstance(v, float):
            return number_text(v)
        if isinstance(v, str):
            return '"' + v + '"' if nest else v
        if isinstance(v, ListValue):
            if id(v) in seen:
                return '[...]'
            return '[' + ', '.join(self.show(x, True, seen + (id(v),)) for x in v.value) + ']'
        if isinstance(v, MapValue):
            if id(v) in seen:
                return '{...}'
            return '{' + ', '.join('"' + k + '": ' + self.show(x, True, seen + (id(v),)) for k, x in v.value.items()) + '}'
        if isinstance(v, TaskValue):
            return '<Task>'
        if isinstance(v, ErrorValue):
            return '[' + v.error.code + '] ' + (v.error.msg or 'MSG')
        m = v.cls.method('to_str')
        if m:
            r = self.call(m[1], [], v, m[0])
            if not isinstance(r, str):
                self.line = m[1].line
                self.fail('E4-005')
            return r
        return '<' + v.cls.name + '>'

    def find(self, frame, name):
        """-> ('var', Var) or ('field', obj)"""
        sc = frame.scope
        while sc:
            if name in sc.names:
                return ('var', sc.names[name])
            if sc.holder is not None and sc.holder.cls.field(name):
                return ('field', sc.holder)
            sc = sc.up
        return None

    def undefined(self, frame, name):
        self.fail('E4-027' if frame.pure and name in (frame.file or self.file).scope.names else 'E4-001')

    def read_field(self, frame, o, name, code='E4-033'):
        f = o.cls.field(name)
        if not f:
            self.fail('E4-040' if o.cls.method(name) else 'E4-033')
        if f[1][3] and f[0] is not frame.owner:
            self.fail('E4-034')
        return o.own[name]

    def write_field(self, frame, o, name, v):
        f = o.cls.field(name)
        if not f:
            self.fail('E4-040' if o.cls.method(name) else 'E4-033')
        if f[1][3] and f[0] is not frame.owner:
            self.fail('E4-034')
        if not self.accepts(f[1][1], v):
            self.fail('E4-020')
        if o.const or (f[1][4] and (not o.making)):
            self.fail('E4-003')
        o.own[name] = v

    def enter(self, fn, args, self_=None, owner=None, awaited=False, frame=None):
        if frame is not None and frame.pure and (not fn.pure):
            self.fail('E4-029')
        if not fn.is_async or awaited:
            result = self.call(fn, args, self_, owner)
            self.started = None  # a task that the function returns was given to the function, which a statement does not undo
            return result
        for p, a in zip(fn.params, args):
            if not self.accepts(p[1], a):
                self.fail('E4-030')
        need = sum(1 for p in fn.params if p[2] is None)
        if not need <= len(args) <= len(fn.params):
            self.fail('E4-010')
        t = TaskValue()
        t.detached = self.detach
        self.detach = False
        t.line = self.line
        self.started = t
        self.tasks.append(t)
        self.ready.append(t)
        if len(self.tasks) > 60:
            raise Raised('STEPS')

        def go():
            t.turn.acquire()
            try:
                if self.kill:
                    return
                self.line = t.line
                self.depth = 0
                t.state = 'running'
                try:
                    t.result = self.call(fn, args, self_, owner, False)
                    t.state = 'done'
                except Raised as e:
                    t.failure = e
                    t.state = 'failed'
                    if e.code in ('STEPS', 'DEEP', 'NOMETHOD', 'DEADLOCK') or t.detached:
                        self.fatal = e
                self.ready += [w for w in t.waiters if w is not self.main]
                if self.main in t.waiters and (not self.fatal):
                    self.cur = self.main
                    self.main.turn.release()
                    return
                if self.fatal:
                    self.main.turn.release()
                    return
                self.next()
            except Killed:
                pass
            except RecursionError:
                self.fatal = Raised('DEEP')
                self.main.turn.release()
        t.thread = threading.Thread(target=go, daemon=True)
        t.thread.start()
        return t
    detach = False

    def next(self):
        if self.ready:
            t = self.ready.pop(0)
        else:
            self.fatal = Raised('DEADLOCK')
            t = self.main
        self.cur = t
        t.turn.release()

    def wait(self, t):
        me = self.cur
        line, depth = (self.line, self.depth)
        t.waiters.append(me)
        self.next()
        me.turn.acquire()
        if me is self.main and self.fatal:
            raise ProgramFails(self.fatal)
        if self.kill:
            raise Killed()
        self.cur = me
        self.line, self.depth = (line, depth)

    def awaiting(self, t):
        if not isinstance(t, TaskValue):
            self.fail('E4-019')
        while isinstance(t, CopiedTask):
            t = t.of
        if t is self.cur:
            self.fail('E4-043')
        if t.state not in ('done', 'failed'):
            self.wait(t)
        if t.failure:
            t.observed = True
            e = t.failure
            raise Raised(e.code, e.line, e.obj, e.name, e.msg)
        return t.result

    def call(self, fn, args, self_=None, owner=None, runs_here=True):
        need = sum(1 for p in fn.params if p[2] is None)
        for p, a in zip(fn.params, args):
            if not self.accepts(p[1], a):
                self.fail('E4-030')
        if not need <= len(args) <= len(fn.params):
            self.fail('E4-010')
        if self.depth > 60:
            self.fail('DEEP')
        line = self.line
        frame = Frame(Scope(), self_, owner, fn.file)
        frame.pure = fn.pure
        frame.returns = fn.returns
        self.depth += 1
        try:
            for i, p in enumerate(fn.params):
                if i < len(args):
                    v = args[i]
                else:
                    self.line = fn.line
                    v = self.evaluate(p[2], frame)
                    if not self.accepts(p[1], v):
                        self.line = fn.line if fn.is_async and (not runs_here) else line
                        self.fail('E4-030')
                frame.scope.names[p[0]] = Variable(p[1], v)
            self.block(fn.body, frame)
            r = None
            self.line = fn.line
            if fn.returns and (not self.accepts(fn.returns, None)):
                self.fail('E4-045')
        except Returned as e:
            r = e.value
        finally:
            self.depth -= 1
        self.line = line
        return r

    def make(self, c, args, frame):
        o = ObjectValue(c)
        line = self.line
        for k in reversed(c.chain()):
            for n, t, e, priv, const in k.fields:
                self.line = self.prog.field_lines[k.name, n]
                v = self.evaluate(e, Frame(Scope(), None, k))
                if not self.accepts(t, v):
                    self.fail('E4-020')
                o.own[n] = v
        self.line = line
        m = c.method('init')
        if m and frame.pure and (not m[1].pure):
            self.fail('E4-029')
        if not m:
            if args:
                self.fail('E4-010')
            self.finished(o)
            return o
        o.making = True
        try:
            self.call(m[1], args, o, m[0])
        finally:
            self.finished(o)
        return o

    def finished(self, o):
        o.making = False
        for n in o.own:
            if o.cls.field(n)[1][4]:
                o.own[n] = read_only(o.own[n])

    def call_name(self, frame, name, args, aw=False):
        sc = frame.scope
        while sc:
            if sc.holder is not None:
                m = sc.holder.cls.method(name)
                if m:
                    if m[1].private and m[0] is not frame.owner:
                        self.fail('E4-034')
                    return self.enter(m[1], args, sc.holder, m[0], aw, frame)
            sc = sc.up
        if name in self.functions:
            return self.enter(self.functions[name], args, None, None, aw, frame)
        if re.fullmatch('f[0-9]', name):  # of a module that has not been loaded
            self.fail('E4-002')
        if name in self.prog.classes:
            return self.make(self.prog.classes[name], args, frame)
        return self.builtin(name, args)

    def print_line(self, a):
        line = ''
        try:
            for i, v in enumerate(a):
                if i:
                    line += ' '
                line += self.show(v)
            line += '\n'
        finally:
            self.out.append(line)
    METHODS = {'str': ('length', 'contains', 'index_of', 'to_str', 'to_number', 'to_boolean'), 'list': ('length', 'contains', 'index_of', 'to_str',
            'to_boolean', 'copy'), 'map': ('length', 'contains', 'to_str', 'to_boolean', 'copy'), 'number': ('to_str', 'to_number', 'to_boolean'), 'boolean': ('to_str', 'to_number', 'to_boolean'), 'empty': ('to_str', 'to_boolean')}

    def builtin(self, name, a):
        if name == 'index_of':
            x, v = a
            if isinstance(x, ListValue):
                for i, y in enumerate(x.value):
                    if equal(y, v):
                        return i + 1.0
                return None
            if isinstance(x, str):
                if not isinstance(v, str):
                    self.fail('E4-005')
                i = x.find(v)
                return None if i < 0 else i + 1.0
            self.fail('E4-005')
        if name == 'length':
            if not isinstance(a[0], (str, ListValue, MapValue)):
                self.fail('E4-005')
            return float(len(a[0] if isinstance(a[0], str) else a[0].value))
        if name == 'to_str':
            return self.show(a[0])
        if name == 'type_of':
            return type_name(a[0])
        if name == 'to_boolean':
            return truthy(a[0])
        if name == 'copy':
            v = a[0]
            if isinstance(v, TaskValue):
                while hasattr(v, 'of'):
                    v = v.of
                n = CopiedTask(v)
                return n
            if isinstance(v, (ListValue, MapValue, ObjectValue)):
                new, made = ObjectValue(v.cls) if isinstance(v, ObjectValue) else type(v)(None), {}
                copy_into(new, v, lambda x: ordinary(x, made))
                return new
            self.fail('E4-005')
        if name == 'to_number':
            v = a[0]
            if isinstance(v, bool):
                return 1.0 if v else 0.0
            if isinstance(v, float):
                return v
            if isinstance(v, str):
                import re
                if not re.fullmatch('[ \\t\\n\\r\\f\\v]*[+-]?([0-9]+(\\.[0-9]*)?|\\.[0-9]+)([eE][+-]?[0-9]+)?[ \\t\\n\\r\\f\\v]*', v):
                    self.fail('E4-025')
                return float(v)
            self.fail('E4-005')
        if name == 'contains':
            x, v = a
            if isinstance(x, ListValue):
                return any(equal(y, v) for y in x.value)
            if isinstance(x, str) or isinstance(x, MapValue):
                if not isinstance(v, str):
                    self.fail('E4-005')
                return v in x if isinstance(x, str) else v in x.value
            self.fail('E4-005')
        if name == 'print':
            self.print_line(a)
            return None
        self.fail('E4-002')

    def number(self, x):
        if not isinstance(x, float) or isinstance(x, bool):
            self.fail('E4-005')
        return x

    def whole(self, x):
        if x != math.floor(x):
            self.fail('E4-024')
        if abs(x) > 2 ** 53:
            self.fail('E4-025')
        return x

    def finite(self, x):
        if x != x or x in (math.inf, -math.inf):
            self.fail('E4-025')
        return x

    def position(self, i, n):
        if self.whole(i) == 0:
            self.fail('E4-007')
        k = i - 1 if i > 0 else n + i
        if not 0 <= k < n:
            self.fail('E4-008')
        return int(k)

    def index(self, x, i):
        if isinstance(x, (ListValue, str)):
            if not isinstance(i, float):
                self.fail('E4-005')
            seq = x if isinstance(x, str) else x.value
            return seq[self.position(i, len(seq))]
        if isinstance(x, MapValue):
            if not isinstance(i, str):
                self.fail('E4-005')
            if i not in x.value:
                self.fail('E4-009')
            return x.value[i]
        self.fail('E4-005')

    def names_async(self, frame, name):
        sc = frame.scope
        while sc:
            if sc.holder is not None:
                m = sc.holder.cls.method(name)
                if m:
                    return m[1].is_async
            sc = sc.up
        if name not in self.functions and re.fullmatch('f[0-9]', name):
            return True  # of a module that has not been loaded: the call says so, once its arguments are there
        return name in self.functions and self.functions[name].is_async

    def module_variable(self, frame, module, name):
        sc = frame.scope
        while sc:  # a member of the object comes first
            if sc.holder is not None and sc.holder.cls.field(module):
                o = self.read_field(frame, sc.holder, module)
                if not isinstance(o, ObjectValue):
                    self.fail('E4-033' if isinstance(o, (ErrorValue, TaskValue)) else 'E4-035')
                return self.read_field(frame, o, name)
            sc = sc.up
        if frame.pure:
            self.fail('E4-027')
        file = (frame.file or self.file).modules.get(module)
        if file is None or name not in file.scope.names:
            self.fail('E4-001')
        return file.scope.names[name].value

    def use(self, frame, module):
        by = (frame.file or self.file).modules
        if module in self.loaded:
            by[module] = self.loaded[module]
            return
        file = self.loaded[module] = File()
        for f in self.files:  # those that were loaded while it failed read it too
            for name, known in f.modules.items():
                if known and known is self.failed.get(module):
                    f.modules[name] = file
        before = by.get(module)
        by[module] = file
        self.files.append(file)
        for name, fn in self.prog.files[module].funcs.items():
            self.functions[name] = copy.copy(fn)
            self.functions[name].file = file
        try:
            self.block(self.prog.files[module].main, Frame(file.scope, file=file))
        except Raised:
            self.failed[module] = self.loaded.pop(module)
            by[module] = before
            raise

    def evaluate(self, e, frame, aw=False):
        self.steps += 1
        if self.steps > 60000:
            raise Raised('STEPS')
        k = e[0]
        if k == 'lit':
            return e[1]
        if k == 'var':
            r = self.find(frame, e[1])
            if r is None:
                self.undefined(frame, e[1])
            return r[1].value if r[0] == 'var' else self.read_field(frame, r[1], e[1])
        if k == 'known':
            return e[1]
        if k == 'of':
            return self.module_variable(frame, e[1], e[2])
        if k == 'made':  # with the class that a module declares, which is there from the time its loading begins
            if e[1] not in self.loaded and e[1] not in self.failed:
                self.fail('E4-002')
            return self.prog.numbers[e[1]]
        if k == 'self':
            return frame.self
        if k == 'dot':
            sc = frame.scope
            while sc.holder is None:
                sc = sc.up
            return self.read_field(frame, sc.holder, e[1])
        if k == 'fld':
            o = self.evaluate(e[1], frame)
            if not isinstance(o, ObjectValue):
                self.fail('E4-033' if isinstance(o, (ErrorValue, TaskValue)) else 'E4-035')  # objects without the fields used here
            return self.read_field(frame, o, e[2])
        if k == 'mcall':
            o = self.evaluate(e[1], frame)
            args = [self.evaluate(x, frame) for x in e[3]]
            if isinstance(o, TaskValue) and e[2] == 'done' and (not args):
                return o.state in ('done', 'failed')
            if not isinstance(o, ObjectValue):
                if isinstance(o, (TaskValue, ErrorValue)):
                    self.fail('NOMETHOD')
                if e[2] in self.METHODS.get(type_name(o), ()):
                    return self.builtin(e[2], [o] + args)
                self.fail('E4-033')
            m = o.cls.method(e[2])
            if not m:
                if e[2] in ('copy', 'to_str', 'to_boolean'):
                    return self.builtin(e[2], [o] + args)
                self.fail('E4-040' if o.cls.field(e[2]) else 'E4-033')
            if m[1].private and m[0] is not frame.owner:
                self.fail('E4-034')
            if aw and (not m[1].is_async):
                self.fail('E4-019')
            return self.enter(m[1], args, o, m[0], aw, frame)
        if k == 'super':
            args = [self.evaluate(x, frame) for x in e[2]]
            m = frame.owner.parent.method(e[1])
            if not m:
                self.fail('E4-037')
            if m[1].private and m[0] is not frame.owner:
                self.fail('E4-034')
            if aw and (not m[1].is_async):
                self.fail('E4-019')
            return self.enter(m[1], args, frame.self, m[0], aw, frame)
        if k == 'call':
            return self.call_name(frame, e[1], [self.evaluate(x, frame) for x in e[2]], aw)
        if k == 'await':
            line = self.line
            i = e[1]
            if i[0] in ('call', 'mcall', 'super'):
                if i[0] == 'call' and (not self.names_async(frame, i[1])):
                    self.fail('E4-019')
                if i[0] == 'call' and frame.pure and (i[1] in self.functions) and (not self.functions[i[1]].pure):
                    self.fail('E4-029')
                if i[0] == 'mcall' and i[2] == 'done':
                    self.fail('E4-019')
                return self.evaluate(i, frame, True)
            return self.awaiting(self.evaluate(i, frame))
        if k == 'neg':
            return -self.number(self.evaluate(e[1], frame))
        if k == 'not':
            return not truthy(self.evaluate(e[1], frame))
        if k == 'and':
            return truthy(self.evaluate(e[1], frame)) and truthy(self.evaluate(e[2], frame))
        if k == 'or':
            return truthy(self.evaluate(e[1], frame)) or truthy(self.evaluate(e[2], frame))
        if k == 'newerr':
            m = self.evaluate(e[2], frame)
            if not isinstance(m, str):
                self.fail('E4-030')
            return ErrorValue(Raised('E7-001', 0, None, e[1], m))
        if k == 'isa':
            v = self.evaluate(e[1], frame)
            return isinstance(v, ObjectValue) and v.cls.isa(e[2])
        if k == 'list':
            return ListValue([self.evaluate(x, frame) for x in e[1]])
        if k == 'map':
            o = {}
            for kk, x in e[1]:
                o[kk] = self.evaluate(x, frame)
            return MapValue(o)
        if k == 'idx':
            x = self.evaluate(e[1], frame)
            return self.index(x, self.evaluate(e[2], frame))
        if k == 'slice':
            x = self.evaluate(e[1], frame)
            i = self.evaluate(e[2], frame)
            j = self.evaluate(e[3], frame)
            if not isinstance(x, (ListValue, str)):
                self.fail('E4-005')
            if not isinstance(i, float) or not isinstance(j, float):
                self.fail('E4-005')
            if i != math.floor(i) or j != math.floor(j):
                self.fail('E4-024')
            q = x if isinstance(x, str) else x.value
            i = self.position(i, len(q))
            j = self.position(j, len(q))
            r = q[i:j + 1] if i <= j else q[:0]
            return r if isinstance(x, str) else ListValue(list(r))
        if k == 'fstr':
            return ''.join([p if isinstance(p, str) else self.show(self.evaluate(p, frame)) for p in e[1]])
        if k == 'bin':
            op = e[1]
            a = self.evaluate(e[2], frame)
            b = self.evaluate(e[3], frame)
            if op == 'is':
                return equal(a, b)
            if op == 'is not':
                return not equal(a, b)
            if op == '+':
                if type(a) is type(b):
                    if not isinstance(a, (float, bool)) and a is not None and (not isinstance(a, (MapValue, ObjectValue, TaskValue,
                            ErrorValue))) and (len(a if isinstance(a, str) else a.value) > 3000):
                        raise Raised('STEPS')
                    if isinstance(a, float):
                        return self.finite(a + b)
                    if isinstance(a, str):
                        return a + b
                    if isinstance(a, ListValue):
                        return ListValue(a.value + b.value)
                self.fail('E4-005')
            if op in ('<', '>', '<=', '>='):
                if type(a) is not type(b) or not isinstance(a, (float, str)):
                    self.fail('E4-005')
                if isinstance(a, str):
                    a = a.encode()
                    b = b.encode()
                return {'<': a < b, '>': a > b, '<=': a <= b, '>=': a >= b}[op]
            self.number(a)
            self.number(b)
            if op == '-':
                return self.finite(a - b)
            if op == '*':
                return self.finite(a * b)
            if op == '/':
                if b == 0:
                    self.fail('E4-006')
                return self.finite(a / b)
            if op == '%':
                if b == 0:
                    self.fail('E4-006')
                return a % b
            if op == '**':
                if a == 0 and b < 0:
                    self.fail('E4-006')
                if a < 0 and b != math.floor(b):
                    self.fail('E4-025')
                try:
                    return self.finite(a ** b)
                except OverflowError:
                    self.fail('E4-025')
        raise Exception(k)

    def root(self, frame, p):
        k = p[0]
        if k == 'var':
            r = self.find(frame, p[1])
            if r is None:
                self.undefined(frame, p[1])
            return r
        if k == 'dot':
            sc = frame.scope
            while sc.holder is None:
                sc = sc.up
            return ('field', sc.holder)

    def assign(self, frame, p, v):
        k = p[0]
        if k in ('var', 'dot'):
            r, x = self.root(frame, p)
            if r == 'field':
                return self.write_field(frame, x, p[1], v)
            if x.const:
                self.fail('E4-003')
            if not self.accepts(x.t, v):
                self.fail('E4-020')
            x.value = v
            return
        if k == 'fld':
            o = self.evaluate(p[1], frame)
            if not isinstance(o, ObjectValue):
                self.fail('E4-033' if isinstance(o, (ErrorValue, TaskValue)) else 'E4-035')  # objects without the fields used here
            return self.write_field(frame, o, p[2], v)
        if k == 'idx':
            x = self.evaluate(p[1], frame)
            i = self.evaluate(p[2], frame)
            if isinstance(x, (ListValue, MapValue)) and x.const:
                self.fail('E4-003')
            if isinstance(x, ListValue):
                if not isinstance(i, float):
                    self.fail('E4-005')
                x.value[self.position(i, len(x.value))] = v
                return
            if isinstance(x, MapValue):
                if not isinstance(i, str):
                    self.fail('E4-005')
                x.value[i] = v
                return
            self.fail('E4-005')

    def check_root(self, frame, p):
        touch = False
        while p[0] in ('idx', 'fld'):
            touch = touch or p[0] == 'fld'
            p = p[1]
        if p[0] != 'var':
            touch = True
        if p[0] == 'var':
            r = self.find(frame, p[1])
            if r is None:
                self.undefined(frame, p[1])
            if r[0] == 'var' and r[1].const:
                self.fail('E4-003')
            touch = touch or r[0] == 'field'
        if touch and frame.pure:
            self.fail('E4-041')

    def block(self, body, frame):
        for st in body:
            self.statement(st, frame)

    def statement(self, t, frame):
        self.line = t[1]
        k = t[0]
        if k == 'orelse':
            inner = t[2]
            try:
                self.statement(inner, frame)
            except Raised as e:
                if e.code in ('STEPS', 'DEEP', 'NOMETHOD', 'DEADLOCK'):
                    raise
                if e.obj is None:
                    e.obj = ErrorValue(e)
                if t[3] and (not self.accepts(t[3][0], e.obj)):
                    raise
                if inner[0] == 'decl':
                    sc = frame.scope
                    sc.names[inner[3]] = Variable(inner[2], None)
                if inner[0] == 'unpack':
                    for ty, name in inner[2]:
                        frame.scope.names[name] = Variable(ty, None)
                keep = frame.scope
                frame.scope = Scope(keep)
                if t[3]:
                    frame.scope.names[t[3][1]] = Variable(t[3][0], e.obj)
                try:
                    self.block(t[4], frame)
                finally:
                    frame.scope = keep
            return
        if k == 'decl':
            self.declare(frame, t[2], t[3], self.evaluate(t[4], frame), t[5])
        elif k == 'unpack':
            self.unpack(frame, t[2], self.evaluate(t[3], frame), t[4])
        elif k == 'expr':
            self.started = None
            r = self.evaluate(t[2], frame)
            if isinstance(r, TaskValue) and r is self.started and t[2][0] in ('call', 'mcall',
                    'super') and (r is self.tasks[-1]) and (r.state == 'queued') and (not r.waiters):
                r.detached = True
        elif k == 'fail':
            v = self.evaluate(t[2], frame)
            if isinstance(v, str):
                raise Raised('E7-001', self.line, None, 'Error', v)
            if isinstance(v, ErrorValue):
                if v.const:
                    v = v.copied()
                if not v.error.line:
                    v.error.line = self.line
                raise Raised(v.error.code, v.error.line, v, v.error.name, v.error.msg)
            self.fail('E4-005')
        elif k == 'try':
            self.tries[t[2]] += 1
            if self.tries[t[2]] < 2:
                raise Raised('E7-001', self.line, None, 'Error', 'not yet')
        elif k == 'print':
            self.print_line([self.evaluate(x, frame) for x in t[2]])
        elif k == 'errline':
            e = frame.scope
            while t[2] not in e.names:
                e = e.up
            e = e.names[t[2]].value.error
            self.out.append(e.name + ' ' + e.code + ' ' + str(e.line) + '\n')
        elif k == 'assign':
            self.check_root(frame, t[2])
            v = self.evaluate(t[3], frame)
            self.line = t[1]
            self.assign(frame, t[2], v)
        elif k == 'change':  # `place += value`: the indexes of the place first, and once; then the place is read, then the value
            self.check_root(frame, t[2])
            place = self.with_known_indexes(t[2], frame)
            v = self.evaluate(('bin', t[3], place, t[4]), frame)
            self.line = t[1]
            self.assign(frame, place, v)
        elif k == 'add':
            self.check_root(frame, t[3])
            v = self.evaluate(t[2], frame)
            x = self.evaluate(t[3], frame)
            if not isinstance(x, ListValue):
                self.fail('E4-005')
            if x.const:
                self.fail('E4-003')
            x.value.append(v)
        elif k == 'removeat':
            self.check_root(frame, t[3])
            i = self.evaluate(t[2], frame)
            x = self.evaluate(t[3], frame)
            if isinstance(x, (ListValue, MapValue)) and x.const:
                self.fail('E4-003')
            if not isinstance(x, ListValue):
                self.fail('E4-005')
            if not isinstance(i, float):
                self.fail('E4-005')
            del x.value[self.position(i, len(x.value))]
        elif k == 'remove':
            self.check_root(frame, t[3])
            i = self.evaluate(t[2], frame)
            x = self.evaluate(t[3], frame)
            if isinstance(x, (ListValue, MapValue)) and x.const:
                self.fail('E4-003')
            if isinstance(x, MapValue):
                if not isinstance(i, str):
                    self.fail('E4-005')
                x.value.pop(i, None)
                return
            if not isinstance(x, ListValue):
                self.fail('E4-005')
            for n, y in enumerate(x.value):
                if equal(y, i):
                    del x.value[n]
                    break
            else:
                self.fail('E4-015')
        elif k == 'if':
            for line, c, b in t[2]:
                self.line = line
                if c is None or truthy(self.evaluate(c, frame)):
                    self.block(b, frame)
                    break
        elif k == 'repeat':
            a = self.evaluate(t[4], frame)
            b = self.evaluate(t[5], frame)
            step = self.evaluate(t[7], frame) if t[7] else None
            self.number(a)
            self.number(b)
            self.whole(a)
            self.whole(b)
            if t[7] and self.whole(self.number(step)) == 0:
                self.fail('E4-025')
            if not self.accepts(t[3], a):
                self.fail('E4-020')
            step = int(step) if t[7] else 1 if a <= b else -1
            self.loop((float(i) for i in range(int(a), int(b) + (1 if step > 0 else -1), step)), t, frame)
        elif k == 'each':
            c = self.evaluate(t[4], frame)
            if t[3] is None and isinstance(c, MapValue):
                if len(t[2]) != 2:
                    self.fail('E4-025')
                self.loop([ListValue([key, v]) for key, v in c.value.items()], t, frame)
                return
            if not isinstance(c, (ListValue, MapValue, str)) or (t[3] is None and isinstance(c, str)):
                self.fail('E4-005')
            self.loop(list(c if isinstance(c, str) else c.value), t, frame)
        elif k == 'while':
            n = 0
            while True:
                self.line = t[1]
                if not truthy(self.evaluate(t[2], frame)):
                    break
                n += 1
                if n > 3000 or len(self.out) > 5000:
                    raise Raised('STEPS')
                try:
                    self.block(t[3], frame)
                except SkipPass:
                    pass
                except StopLoop:
                    break
        elif k == 'with':
            o = self.evaluate(t[2], frame)
            if isinstance(o, (ErrorValue, TaskValue)):
                raise Raised('NOMETHOD')
            if not isinstance(o, ObjectValue):
                self.fail('E4-035')
            keep = frame.scope
            frame.scope = Scope(keep, o)
            try:
                self.block(t[3], frame)
            finally:
                frame.scope = keep
        elif k == 'stop':
            raise StopLoop()
        elif k == 'skip':
            raise SkipPass()
        elif k == 'return':
            v = None if t[2] is None else self.evaluate(t[2], frame)
            if frame.returns and (not self.accepts(frame.returns, v)):
                self.fail('E4-045')
            raise Returned(v)
        elif k == 'global':
            if frame.pure:
                self.fail('E4-027')
            there = (frame.file or self.file).scope.names
            for n in t[2]:
                if n in there and n not in frame.scope.names:
                    frame.scope.names.setdefault(n, there[n])
        elif k == 'use':
            self.use(frame, t[2])
        else:
            raise Exception(k)

    def declare(self, frame, ty, name, v, const):
        if const and name != name.upper():
            self.fail('E4-004')
        if not self.accepts(ty, v):
            self.fail('E4-020')
        frame.scope.names[name] = Variable(ty, read_only(v) if const else v, const)

    def unpack(self, frame, names, v, const):
        if not isinstance(v, ListValue):
            self.fail('E4-005')
        if len(v.value) != len(names):
            self.fail('E4-025')
        for (ty, name), item in zip(names, list(v.value)):
            self.declare(frame, ty, name, item, const)

    def with_known_indexes(self, p, frame):
        if p[0] == 'fld':
            return ('fld', self.with_known_indexes(p[1], frame), p[2])
        if p[0] == 'idx':
            inner = self.with_known_indexes(p[1], frame)
            return ('idx', inner, ('known', self.evaluate(p[2], frame)))
        return p

    def loop(self, it, t, frame):
        name, ty, body = (t[2], t[3], t[6])
        for v in it:
            self.steps += 1
            if len(self.out) > 5000 or self.steps > 60000:
                raise Raised('STEPS')
            self.line = t[1]
            if ty is None:
                self.unpack(frame, name, v, False)
            else:
                self.declare(frame, ty, name, v, False)
            try:
                self.block(body, frame)
            except SkipPass:
                continue
            except StopLoop:
                break

    def run(self):
        try:
            frame = Frame(self.file.scope)
            self.block(self.prog.files[''].main, frame)
            while self.ready or any(t.state == 'waiting' for t in self.tasks):
                self.main.waiters = []
                self.ready.append(self.main) if not self.ready else None
                t = self.ready.pop(0)
                if t is self.main:
                    break
                self.ready.append(self.main)
                self.cur = t
                t.turn.release()
                self.main.turn.acquire()
                if self.fatal:
                    raise ProgramFails(self.fatal)
                while self.main in self.ready:
                    self.ready.remove(self.main)
            for t in self.tasks:
                if t.state == 'failed' and (not t.observed):
                    raise t.failure
                if t.state not in ('done', 'failed'):
                    return 'DEADLOCK'
            return 'ok'
        except Raised as e:
            return e.code + ' ' + str(e.line)
        except ProgramFails as f:
            return f.error.code + ' ' + str(f.error.line)
        finally:
            self.kill = True
            for t in self.tasks:
                t.turn.release()


class ErrorValue:

    def __init__(self, e):
        self.error = e
        self.const = False
    cls = None

    def copied(self):
        e = self.error
        return ErrorValue(Raised(e.code, e.line, None, e.name, e.msg))

# ---- writing a program out -------------------------------------------------------------------------------------------------

# An expression is a tuple of its kind and its parts, such as ('bin', '+', left, right); so is a statement, whose second part is
# the number of its line once it has been written.


def literal_text(v):
    if v is None:
        return 'empty'
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, float):
        return repr(int(v)) if v == int(v) and abs(v) < 1000000000000000.0 else repr(v)
    return '"' + v + '"'
PREC = {'or': 1, 'and': 2, 'not': 3, 'is': 4, 'is not': 4, '<': 4, '>': 4, '<=': 4, '>=': 4, 'isa': 4, '+': 5, '-': 5, '*': 6, '/': 6, '%': 6,
        'neg': 7, '**': 8, 'post': 9}


def precedence(e):
    k = e[0]
    if k == 'bin':
        return PREC[e[1]]
    if k in ('or', 'and', 'not', 'isa', 'neg'):
        return PREC[k]
    if k == 'await':
        return 0
    if k == 'lit' and isinstance(e[1], float) and (e[1] < 0):
        return 7
    return 9


def written(e, p=0.5, q='"'):
    t = expression_text(e, q)
    return '(' + t + ')' if precedence(e) < p else t


def expression_text(e, q):
    k = e[0]
    if k == 'lit':
        return literal_text(e[1]) if q == '"' or not isinstance(e[1], str) else "'" + e[1] + "'"
    if k == 'var':
        return e[1]
    if k == 'of':
        return e[1] + '.' + e[2]
    if k == 'made':
        return f'Of_{e[1]}().number_of()'
    if k == 'self':
        return 'self'
    if k == 'newerr':
        return e[1] + '(' + written(e[2], 0, q) + ')'
    if k == 'await':
        return 'await ' + written(e[1], 9, q)
    if k == 'dot':
        return '.' + e[1]
    if k == 'fld':
        return written(e[1], 9, q) + '.' + e[2]
    if k == 'mcall':
        return written(e[1], 9, q) + '.' + e[2] + '(' + ', '.join(written(a, 0, q) for a in e[3]) + ')'
    if k == 'super':
        return 'super.' + e[1] + '(' + ', '.join(written(a, 0, q) for a in e[2]) + ')'
    if k == 'call':
        return e[1] + '(' + ', '.join(written(a, 0, q) for a in e[2]) + ')'
    if k == 'neg':
        return '-' + written(e[1], 8 if not (e[1][0] == 'lit' and isinstance(e[1][1], float) and (e[1][1] < 0)) else 9, q)
    if k == 'not':
        return '!' + written(e[1], 3, q)
    if k in ('and', 'or'):
        return written(e[1], PREC[k], q) + ' ' + k + ' ' + written(e[2], PREC[k] + 1, q)
    if k == 'isa':
        return written(e[1], 5, q) + ' isa ' + e[2]
    if k == 'list':
        return '[' + ', '.join(written(a, 0, q) for a in e[1]) + ']'
    if k == 'map':
        return '{' + ', '.join(q + a + q + ': ' + written(b, 0, q) for a, b in e[1]) + '}'
    if k == 'idx':
        return written(e[1], 9, q) + '[' + written(e[2], 0, q) + ']'
    if k == 'slice':
        return written(e[1], 9, q) + '[' + written(e[2], 0, q) + '~' + written(e[3], 0, q) + ']'
    if k == 'fstr':
        return 'f"' + ''.join(p if isinstance(p, str) else '{' + ('(' + written(p, 0, "'") + ')' if written(p, 0, "'")[0] == '{' or written(p, 0,
                "'")[-1] == '}' else written(p, 0, "'")) + '}' for p in e[1]) + '"'
    if k == 'bin':
        p = PREC[e[1]]
        if e[1] == '**':
            return written(e[2], 9, q) + ' ** ' + written(e[3], 7, q)
        return written(e[2], p, q) + ' ' + e[1] + ' ' + written(e[3], p + 1, q)
    raise Exception(k)


def names_text(names):
    return '[' + ', '.join(f'{ty} {name}' for ty, name in names) + ']'


class Writer:
    """Writes statements as text and gives them back with the numbers of their lines."""

    def __init__(self):
        self.lines = []

    def put(self, d, t):
        self.lines.append('    ' * d + t)
        return len(self.lines)

    def body(self, b, d):
        return [self.statement(t, d) for t in flattened(b)]

    def statement(self, t, d, tail=None):
        """writes a statement, gives it back with its line number"""
        k = t[0]

        def one(text):
            n = self.put(d, text + (' or_else' + (' as ' + tail[3][0] + ' ' + tail[3][1] if tail[3] else '') + ' do:' if tail else ''))
            return n
        if k == 'orelse':
            inner = self.statement(t[2], d, t)
            h = self.body(t[4], d + 1)
            self.put(d, 'end')
            return ('orelse', inner[1], inner, t[3], h)
        if k == 'decl':
            n = one(('constant ' if t[5] else '') + t[2] + ' ' + t[3] + ' = ' + written(t[4]))
        elif k == 'expr':
            n = one(written(t[2]))
        elif k == 'fail':
            n = one('fail ' + written(t[2]))
        elif k == 'try':
            n = one(f'if try_{t[2]}() < 2 do: fail "not yet" end')
        elif k == 'print':
            n = one('print(' + ', '.join(written(a) for a in t[2]) + ')')
        elif k == 'errline':
            n = one(f'print(type_of({t[2]}), {t[2]}.code, {t[2]}.line)')
        elif k == 'assign':
            n = one(written(t[2]) + ' = ' + written(t[3]))
        elif k == 'change':
            n = one(f'{written(t[2])} {t[3]}= {written(t[4])}')
        elif k == 'unpack':
            n = one(('constant ' if t[4] else '') + names_text(t[2]) + ' = ' + written(t[3]))
        elif k == 'add':
            n = one('add ' + written(t[2]) + ' to ' + written(t[3]))
        elif k == 'removeat':
            n = one('remove at ' + written(t[2]) + ' from ' + written(t[3]))
        elif k == 'remove':
            n = one('remove ' + written(t[2]) + ' from ' + written(t[3]))
        elif k in ('stop', 'skip'):
            n = one(k)
        elif k == 'return':
            n = one('return' + ('' if t[2] is None else ' ' + written(t[2])))
        elif k == 'global':
            n = one('global ' + ', '.join(t[2]))
        elif k == 'use':
            n = one(f'use {t[2]} from .')
        elif k == 'if':
            arms = []
            for i, (_, c, b) in enumerate(t[2]):
                n = self.put(d, 'else do:' if c is None else ('if ' if i == 0 else 'else if ') + written(c) + ' do:')
                arms.append((n, c, self.body(b, d + 1)))
            self.finite(d, tail)
            return ('if', arms[0][0], arms)
        elif k == 'repeat':
            step = f' by {written(t[7])}' if t[7] else ''
            n = self.put(d, f'loop repeat {t[3]} {t[2]} = {written(t[4])} ~ {written(t[5])}{step} do:')
            b = self.body(t[6], d + 1)
            self.finite(d, tail)
            return t[:1] + (n,) + t[2:6] + (b, t[7])
        elif k == 'each':
            n = self.put(d, f'loop each {names_text(t[2]) if t[3] is None else t[3] + " " + t[2]} in {written(t[4])} do:')
            b = self.body(t[6], d + 1)
            self.finite(d, tail)
            return t[:1] + (n,) + t[2:6] + (b,)
        elif k == 'while':
            n = self.put(d, f'loop while {written(t[2])} do:')
            b = self.body(t[3], d + 1)
            self.finite(d, tail)
            return (k, n, t[2], b)
        elif k == 'with':
            n = self.put(d, f'with {written(t[2])} do:')
            b = self.body(t[3], d + 1)
            self.finite(d, tail)
            return (k, n, t[2], b)
        else:
            raise Exception(k)
        return (k, n) + t[2:]

    def finite(self, d, tail):
        self.put(d, 'end' + (' or_else' + (' as ' + tail[3][0] + ' ' + tail[3][1] if tail[3] else '') + ' do:' if tail else ''))


class RandomProgram:
    """`files` has the program itself by the name '', and its modules by theirs."""


class RandomFile:

    def __init__(self):
        self.main = []
        self.funcs = {}
        self.src = ''


# ---- making a program ------------------------------------------------------------------------------------------------------


CONSTS = ['KA', 'KB', 'KC']
NAMES = ['a', 'b', 'c', 'd', 'e', 'g', 'h', 'k', 'by']
FIELDS = ['a', 'b', 'c', 'p', 'q', 'r']
MODULES = ['p', 'q', 'lib']  # two of them are names of fields too


class Context:
    """What the code that is being made can use: the names it has seen, the functions it may call."""

    def __init__(self, kind):
        self.kind = kind
        self.held = [{}]
        self.seen = {}
        self.loops = 0
        self.withs = []
        self.cls = None
        self.consts = set()
        self.bridged = {}
        self.modules = []  # those that the file uses somewhere
        self.pure = False


class Generator:
    """Makes a random program. It knows the type of most names, so that much of what it writes can work."""

    def __init__(self, seed):
        self.r = random.Random(seed)
        self.funcs = {}
        self.classes = {}
        self.signatures = {}
        self.n = 0
        self.types = {'': {}}  # of the variables that each file begins with
        self.uses = {'': []}

    def pick(self, *a):
        return a[self.r.randrange(len(a))]

    def chance(self, q):
        return self.r.random() < q

    def vars(self, c, t):
        o = [n for n, ty in c.seen.items() if ty == t or t == 'any']
        return o

    def fields_of(self, cn, t, own=None):
        o = []
        k = self.classes.get(cn)
        while k:
            for f in k['fields']:
                if (f[1] == t or t == 'any') and (not f[3] or own == k['name'] or self.chance(0.02)):
                    o.append(f[0])
            k = self.classes.get(k['parent'])
        return o

    def methods_of(self, cn, t, own=None):
        o = []
        k = self.classes.get(cn)
        while k:
            for n, m in k['methods'].items():
                if n not in ('init', 'to_str') and (m['ret'] == t or t == 'any') and (not m['private'] or own == k['name']):
                    o.append((n, m))
            k = self.classes.get(k['parent'])
        return o

    def objects(self, c):
        """expressions that hold an object, with its class"""
        o = [(('var', n), t) for n, t in c.seen.items() if t in self.classes]
        if c.cls:
            o += [(('self',), c.cls)] * 3
        return o

    def args(self, c, params, d):
        need = sum(1 for p in params if p[2] is None)
        n = self.r.randint(need, len(params))
        if self.chance(0.01):
            n = max(0, n + self.pick(-1, 1))
        return [self.expression(c, p[1] if self.chance(0.98) else self.pick('number', 'str', 'list'), d - 1) for p in (params + [('z', 'number',
                None)])[:n]]

    def expression(self, c, t, d=3):
        r = self.r
        if t == 'any':
            t = self.pick('number', 'number', 'str', 'boolean', 'list', 'map', 'empty', *list(self.classes)[:1])
        if self.any_async and c.kind != 'none' and self.chance(0.06) and (d > 0):
            v = self.vars(c, 'Task')
            if v and self.chance(0.7):
                return ('await', ('var', self.pick(*v))) if self.chance(0.85) else ('mcall', ('var', self.pick(*v)), 'done', [])
            f = self.async_calls(c)
            if f and self.budget > 0:
                self.budget -= 1
                n = self.pick(*f)
                return ('await', ('call', n, self.args(c, self.signatures[n]['params'], d)))
        if t == 'Task':
            f = self.async_calls(c)
            if f:
                n = self.pick(*f)
                return ('call', n, self.args(c, self.signatures[n]['params'], d))
            v = self.vars(c, 'Task')
            return ('var', v[0]) if v else ('lit', None)
        if t == 'object':
            t = self.pick(*self.classes) if self.classes else 'number'
        if self.chance(0.012) and d < 3:
            t = self.pick('number', 'str', 'boolean', 'list', 'map', 'empty')
        if c.modules and self.chance(0.12):
            o = [('of', m, n) for m in c.modules for n, ty in self.types[m].items() if ty == t or self.chance(0.02)]
            if o:
                return self.pick(*o)
        if c.modules and t == 'number' and self.chance(0.06):
            return ('made', self.pick(*c.modules))
        if d > 0:
            for _ in range(3):
                w = r.randrange(9)
                if w <= 2:
                    v = self.vars(c, t)
                    if v:
                        return ('var', self.pick(*v))
                    if self.chance(0.02):
                        return ('var', self.pick(*NAMES))
                if w == 3:
                    o = self.objects(c)
                    if o:
                        e, cn = self.pick(*o)
                        f = self.fields_of(cn, t, c.cls)
                        if f:
                            return ('fld', e, self.pick(*f))
                if w == 4 and self.budget > 0:
                    o = self.objects(c)
                    if o:
                        e, cn = self.pick(*o)
                        f = self.methods_of(cn, t, c.cls)
                        if f:
                            self.budget -= 1
                            n, m = self.pick(*f)
                            if n in self.allowed(c):
                                return ('mcall', e, n, self.args(c, m['params'], d))
                if w == 5 and self.budget > 0:
                    f = [n for n, m in self.signatures.items() if m['ret'] == t and n in self.allowed(c)]
                    if f:
                        self.budget -= 1
                        n = self.pick(*f)
                        return ('call', n, self.args(c, self.signatures[n]['params'], d))
                if w == 6 and c.withs:
                    cn = c.withs[-1]
                    f = self.fields_of(cn, t, c.cls)
                    if f:
                        n = self.pick(*f)
                        return self.pick(('dot', n), ('var', n))
                if w == 7 and c.withs and (self.budget > 0):
                    f = [z for z in self.methods_of(c.withs[-1], t, c.cls) if z[0] in self.allowed(c)]
                    if f:
                        self.budget -= 1
                        n, m = self.pick(*f)
                        return ('call', n, self.args(c, m['params'], d))
                if w == 8:
                    v = self.vars(c, 'list')
                    if v and t in ('number', 'str'):
                        return ('idx', ('var', self.pick(*v)), ('lit', float(self.pick(1, 1, 2, -1, -1, 3)))) if self.chance(0.25) else ('idx',
                                ('list', [self.expression(c, t, 0), self.expression(c, t, 0)]), ('lit', float(self.pick(1, 2, -1, -2))))
        if t == 'number':
            if d <= 0 or self.chance(0.3):
                return ('lit', float(self.pick(0, 1, 2, 3, 4, 5, 7, 10, 0.5, 2.5, 100, 1e+300 if self.chance(0.05) else 6)))
            w = r.randrange(12)
            if w < 7:
                op = self.pick('+', '-', '*', '+', '-', '*', '/', '%', '**' if self.chance(0.4) else '+')
                a, b = (self.expression(c, t, d - 1), self.expression(c, t, d - 1))
                if op in ('/', '%') and self.chance(0.8):
                    b = ('lit', float(self.pick(2, 3, 4, 7)))
                if op == '**':
                    b = ('lit', float(self.pick(2, 0, 1, 3, 0.5, -1)))
                return ('bin', op, a, b)
            if w == 7:
                return ('neg', self.expression(c, t, d - 1))
            if w <= 9:
                a = self.expression(c, self.pick('list', 'str', 'map'), d - 1)
                if self.chance(0.4):
                    return ('mcall', a, 'length', []) if not_a_number(a) else ('call', 'length', [a])
                if self.chance(0.2):
                    return ('call', 'index_of', [self.expression(c, 'list', d - 1), self.expression(c, 'any',
                            d - 1)]) if self.chance(0.5) else ('call', 'index_of', [self.expression(c, 'str', d - 1), self.expression(c, 'str', d - 1)])
                return ('call', 'length', [a])
            if w == 10:
                return ('call', 'to_number', [self.expression(c, self.pick('number', 'boolean'), d - 1) if self.chance(0.7) else ('lit',
                        self.pick('12', ' 3.5 ', 'x', '1e2', '-7'))])
            return ('lit', float(r.randrange(20)))
        if t == 'str':
            if d <= 0 or self.chance(0.3):
                return ('lit', self.pick('', 'a', 'b', 'ab', 'hello', '한글', 'x y', 'zz', 'é'))
            w = r.randrange(8)
            if w < 3:
                return ('bin', '+', self.expression(c, t, d - 1), self.expression(c, t, d - 1))
            if w < 5:
                q = self.nostr
                self.nostr = True
                e = ('fstr', [self.pick('', 'v', ' ')] + [self.expression(c, 'any', d - 1)] + [self.pick('', ':', '-')] + ([self.expression(c,
                        'any', d - 1)] if self.chance(0.4) else []))
                self.nostr = q
                return e if not q and (not has_fstring(e[1])) else ('call', 'to_str', [self.expression(c, 'any', d - 1)])
            if w == 5:
                a = self.expression(c, 'any', d - 1)
                if self.chance(0.3) and not_a_number(a):
                    return ('mcall', a, self.pick('to_str', 'to_str', 'to_str', 'length'), [])
                return ('call', self.pick('to_str', 'type_of'), [a])
            if w == 6:
                return ('slice', self.expression(c, t, d - 1) if self.chance(0.3) else ('lit', 'abcdé한글'), ('lit', float(self.pick(1, 2, 3, -2,
                        -3))), ('lit', float(self.pick(1, 2, 3, 4, -1, -2))))
            return ('idx', ('lit', 'xyz한'), ('lit', float(self.pick(1, 2, 3, 4, -1, -4, 5 if self.chance(0.2) else 1))))
        if t == 'boolean':
            if d <= 0 or self.chance(0.1):
                return ('lit', self.pick(True, False))
            w = r.randrange(9)
            if w < 3:
                ty = self.pick('number', 'number', 'str')
                return ('bin', self.pick('<', '>', '<=', '>='), self.expression(c, ty, d - 1), self.expression(c, ty, d - 1))
            if w < 5:
                ty = self.pick('number', 'str', 'any', 'list', 'map', 'boolean')
                return ('bin', self.pick('is', 'is not'), self.expression(c, ty, d - 1), self.expression(c, ty, d - 1))
            if w == 5:
                return ('not', self.expression(c, 'any', d - 1))
            if w == 6:
                return (self.pick('and', 'or'), self.expression(c, 'any', d - 1), self.expression(c, 'any', d - 1))
            if w == 7 and self.classes:
                return ('isa', self.expression(c, 'any', d - 1), self.pick(*self.classes))
            return ('call', 'contains', [self.expression(c, 'list', d - 1), self.expression(c, 'any', d - 1)])
        if t == 'list':
            if d <= 0:
                return ('list', [])
            w = r.randrange(8)
            if w == 0:
                return ('bin', '+', self.expression(c, t, d - 1), self.expression(c, t, d - 1))
            if w == 1:
                a = self.expression(c, t, d - 1)
                return ('mcall', a, 'copy', []) if self.chance(0.3) and not_a_number(a) else ('call', 'copy', [a])
            if w == 2:
                return ('slice', ('list', [self.expression(c, 'any', d - 2) for _ in range(4)]), ('lit', float(self.pick(1, 2, -3))), ('lit',
                        float(self.pick(1, 3, 4, -1))))
            ty = self.pick('number', 'number', 'any', 'str')
            return ('list', [self.expression(c, ty, d - 1) for _ in range(r.randrange(4))])
        if t == 'map':
            if d > 0 and self.chance(0.1):
                return ('call', 'copy', [self.expression(c, t, d - 1)])
            return ('map', [(k, self.expression(c, 'any', d - 1)) for k in r.sample(['a', 'b', 'k', 'z'], r.randrange(3) if d > 0 else 0)])
        if t == 'empty':
            return ('lit', None)
        if t in self.classes:
            if self.budget > -20 and 'new' + t in self.allowed(c):
                self.budget -= 1
                return ('call', t, self.args(c, self.init_of(t), max(d, 1)))
            v = self.vars(c, t)
            return ('var', v[0]) if v else ('lit', None)
        return ('lit', None)
    nostr = False
    any_async = False
    budget = 0

    def init_of(self, cn):
        k = self.classes[cn]
        while k:
            if 'init' in k['methods']:
                return k['methods']['init']['params']
            k = self.classes.get(k['parent'])
        return []

    def allowed(self, c):
        return c.allowed

    def async_calls(self, c):
        return [n for n, m in self.signatures.items() if m.get('async') and n in c.allowed]

    def fresh(self, c):
        h = set().union(*c.held)
        f = [n for n in NAMES if n not in h]
        return self.pick(*f) if f else None

    def hold(self, c, n, t):
        c.held[-1][n] = t
        c.seen[n] = t

    def nested(self, c, n, d):
        c.held.append({})
        b = self.statements(c, n, d)
        c.held.pop()
        return b

    def place(self, c, t):
        """a place that probably holds a value of the type"""
        o = [('var', n) for n in self.vars(c, t) if n not in c.consts or self.chance(0.3)]
        for e, cn in self.objects(c):
            o += [('fld', e, f) for f in self.fields_of(cn, t, c.cls)]
        if c.withs:
            o += [self.pick(('dot', f), ('var', f)) for f in self.fields_of(c.withs[-1], t, c.cls)] * 2
        return self.pick(*o) if o else None

    def statements(self, c, n, d):
        o = []
        for _ in range(n):
            t = self.random_statement(c, d)
            if t:
                o.append(t)
                if t[0] in ('stop', 'skip', 'return'):
                    break
        return o or [('print', 0, [('lit', 'nothing')])]

    def random_statement(self, c, d):
        r = self.r
        self.budget = 2
        if c.modules and not c.pure and self.chance(0.06):
            st = ('use', 0, self.pick(*c.modules))
            return self.guard(c, st, d) if self.chance(0.6) else st
        w = r.randrange(100)
        if w < 24 and self.chance(0.15):
            const = self.chance(0.15)
            names = self.fresh_names(c, CONSTS if const else NAMES)
            if not names:
                return None
            st = ('unpack', 0, names, self.parts(c, names), const)
            if const:
                c.consts.update(n for _, n in names)
            else:
                c.consts.difference_update(n for _, n in names)
            guarded = self.chance(0.4 if c.kind == 'main' else 0.15)
            for t, n in names:
                self.hold(c, n, t)
            return self.guard(c, st, d, names[0][1], names[0][0]) if guarded else st
        if w < 24:
            t = self.pick('number', 'number', 'str', 'boolean', 'list', 'map', 'any', *self.classes)
            if self.any_async and self.async_calls(c) and self.chance(0.3):
                t = 'Task'
            e = self.expression(c, t)
            n = self.fresh(c)
            const = self.chance(0.2)
            if const:
                n = self.pick(*([z for z in CONSTS if z not in set().union(*c.held)] or [None]))
            if not n:
                return None
            st = ('decl', 0, t, n, e, const)
            if const:
                c.consts.add(n)
                if self.chance(0.02):
                    self.n += 1
                    st = st[:3] + (f'{n.lower()}_{self.n}',) + st[4:]
                    c.consts.discard(n)
                    return self.guard(c, st, d) if self.chance(0.8) else st
            if self.chance(0.35 if c.kind == 'main' else 0.12):
                self.hold(c, n, t)
                return self.guard(c, st, d, n, t)
            self.hold(c, n, t)
            c.consts.discard(n)
            return st
        if w < 42:
            st = ('print', 0, [self.expression(c, 'any') for _ in range(r.randint(1, 3))])
        elif w < 58:
            t = self.pick('number', 'str', 'list', 'any', 'boolean', 'map', *self.classes)
            p = self.place(c, t)
            if not p:
                return None
            st = ('assign', 0, p, self.expression(c, t))
            if t in ('number', 'str', 'list') and self.chance(0.45):
                st = self.change(c, p, t)
        elif w < 64:
            p = self.place(c, 'list')
            if not p:
                return None
            st = ('assign', 0, ('idx', p, ('lit', float(self.pick(1, 1, -1, 2)))), self.expression(c, 'any'))
            if self.chance(0.5):
                at = self.expression(c, 'number', 2) if self.chance(0.15) else st[2][2]
                calls = [n for n, m in self.signatures.items() if m['ret'] == 'number' and n in c.allowed]
                if calls and self.chance(0.5):  # a function that prints shows how often it is called
                    n = self.pick(*calls)
                    at = ('bin', '+', ('bin', '*', ('call', n, self.args(c, self.signatures[n]['params'], 1)), ('lit', 0.0)), at)
                st = self.change(c, ('idx', p, at), self.pick('number', 'number', 'number', 'str', 'list'))
        elif w < 67:
            p = self.place(c, 'map')
            if not p:
                return None
            st = self.pick(('assign', 0, ('idx', p, ('lit', self.pick('a', 'b', 'q'))), self.expression(c, 'any')), ('remove', 0, ('lit',
                    self.pick('a', 'b')), p))
            if self.chance(0.3):
                place = ('idx', p, ('lit', self.pick('a', 'b', 'k', 'z')) if self.chance(0.7) else self.expression(c, 'str', 1))
                if self.chance(0.3):
                    place = ('idx', place, self.pick(('lit', 1.0), ('lit', 'a'), self.expression(c, 'number', 1)))
                st = self.change(c, place, self.pick('number', 'number', 'str', 'list'))
        elif w < 73:
            p = self.place(c, 'list')
            if not p:
                return None
            st = self.pick(('add', 0, self.expression(c, 'any'), p), ('add', 0, self.expression(c, 'number'), p), ('removeat', 0, ('lit',
                    float(self.pick(1, -1))), p), ('remove', 0, self.expression(c, 'number', 1), p))
        elif w < 80 and d > 0:
            arms = [(0, self.expression(c, 'boolean'), self.nested(c, r.randint(1, 3), d - 1))]
            if self.chance(0.3):
                arms.append((0, self.expression(c, 'any'), self.nested(c, r.randint(1, 2), d - 1)))
            if self.chance(0.5):
                arms.append((0, None, self.nested(c, r.randint(1, 2), d - 1)))
            st = ('if', 0, arms)
        elif w < 85 and d > 0:
            n = self.fresh(c)
            if not n:
                return None
            a, b = (('lit', float(r.randrange(-1, 4))), ('lit', float(r.randrange(0, 4))))
            if self.chance(0.2):
                b = self.expression(c, 'number', 1)
                b = ('bin', '%', b, ('lit', 4.0))
            t = self.pick('number', 'number', 'any')
            c.loops += 1
            c.held.append({})
            self.hold(c, n, t)
            body = self.statements(c, r.randint(1, 3), d - 1)
            c.held.pop()
            c.loops -= 1
            step = None
            if self.chance(0.4):
                step = ('lit', float(self.pick(1, 1, 1, 2, 3, -1, -1, -2))) if self.chance(0.9) else self.expression(c, 'number', 1)
            st = ('repeat', 0, n, t, a, b, body, step)
        elif w < 89 and d > 0:
            n = self.fresh(c)
            if not n:
                return None
            if self.chance(0.4):
                names = self.fresh_names(c, NAMES)
                if self.chance(0.4):
                    e = self.expression(c, 'map', 2)
                    names = [(self.pick('any', 'str', 'str'), names[0][1])] + [('any', n) for _, n in names[1:]]
                elif self.chance(0.9):
                    e = ('list', [self.parts(c, names) for _ in range(r.randrange(4))])
                else:
                    e = self.expression(c, self.pick('list', 'str'), 2)
                c.loops += 1
                c.held.append({})
                for t, n in names:
                    self.hold(c, n, t)
                body = self.statements(c, r.randint(1, 3), d - 1)
                c.held.pop()
                c.loops -= 1
                return self.guard(c, ('each', 0, names, None, e, None, body), d) if self.chance(0.4) else ('each', 0, names, None, e, None, body)
            over = self.pick('list', 'list', 'str', 'map')
            e = self.expression(c, over, 2)
            t = 'any' if over == 'list' and self.chance(0.8) else 'number' if over == 'list' else self.pick('any', 'str')
            c.loops += 1
            c.held.append({})
            self.hold(c, n, t)
            body = self.statements(c, r.randint(1, 3), d - 1)
            c.held.pop()
            c.loops -= 1
            st = ('each', 0, n, t, e, None, body)
        elif w < 91 and d > 0:
            n = self.fresh(c)
            if not n:
                return None
            self.hold(c, n, 'number')
            c.loops += 1
            body = self.nested(c, r.randint(1, 3), d - 1)
            c.loops -= 1
            self.pre = ('decl', 0, 'number', n, ('lit', 0.0), False)
            return ('seq', [self.pre, ('while', 0, ('bin', '<', ('var', n), ('lit', float(r.randint(1, 4)))), [('assign', 0, ('var', n), ('bin',
                    '+', ('var', n), ('lit', 1.0)))] + body)])
        elif w < 95 and d > 0:
            o = self.objects(c)
            if not o:
                return None
            e, cn = self.pick(*o)
            c.withs.append(cn)
            keep = dict(c.seen)
            body = self.nested(c, r.randint(1, 4), d - 1)
            c.withs.pop()
            if not self.chance(0.05):
                c.seen = keep
            st = ('with', 0, e, body)
        elif w < 97 and self.chance(0.5):
            st = ('fail', 0, self.expression(c, 'str') if self.chance(0.4) else ('newerr', self.pick('Oops', 'Worse', 'Error'), self.expression(c,
                    'str')))
        elif w < 97 and c.loops:
            return (self.pick('stop', 'skip'), 0)
        elif w < 98 and c.kind == 'func':
            return ('return', 0, self.expression(c, c.ret))
        else:
            o = self.objects(c)
            f = [n for n in self.signatures if n in c.allowed]
            if not f:
                return None
            n = self.pick(*f)
            st = ('expr', 0, ('call', n, self.args(c, self.signatures[n]['params'], 2)))
        if self.chance(0.5 if c.kind == 'main' else 0.15):
            return self.guard(c, st, d)
        return st

    def change(self, c, p, t):
        op = '+' if t != 'number' else self.pick('+', '+', '-', '*', '/')
        return ('change', 0, p, op, self.expression(c, t if self.chance(0.97) else 'any'))

    def fresh_names(self, c, among):
        """some names that are free, each with a type"""
        h = set().union(*c.held)
        free = [n for n in among if n not in h]
        chosen = self.r.sample(free, min(len(free), self.pick(1, 2, 2, 2, 3)))
        return [(self.pick('number', 'number', 'str', 'list', 'map', 'any', 'any', *self.classes), n) for n in chosen]

    def parts(self, c, names):
        """a list for the names, which nearly always fits them"""
        if self.chance(0.06):
            return self.expression(c, self.pick('list', 'list', 'any'), 2)
        e = [self.expression(c, t, 2) for t, _ in names]
        if self.chance(0.03):
            e = e[1:] if self.chance(0.5) else e + [('lit', 1.0)]
        return ('list', e)

    def guard(self, c, st, d, name=None, t=None):
        self.n += 1
        e = self.pick(None, f'err{self.n}')
        keep = dict(c.seen)
        c.held.append({})
        body = [('errline', 0, e)] if e else []
        if name and self.chance(0.6):
            body.append(('assign', 0, ('var', name), self.expression(c, t)))
        body += self.statements(c, self.r.randint(1, 2), max(0, d - 1))
        c.held.pop()
        c.seen = keep
        if e:
            e = (self.r.choice(['Error'] * 5 + ['any', 'object', 'Oops', 'Oops', 'Oops', 'Worse']), e)
        if e and self.chance(0.12):
            body.append(('fail', 0, ('var', e[1])))
        return ('orelse', 0, st, e, body)

    def params(self, c):
        o = []
        opt = False
        for n in self.r.sample(NAMES, self.r.randrange(4)):
            t = self.pick('number', 'number', 'str', 'list', 'any', 'boolean', *list(self.classes)[:1])
            if self.chance(0.25):
                opt = True
            e = None
            if opt:
                k = Context('func')
                k.allowed = set()
                k.seen = {p[0]: p[1] for p in o}
                self.budget = 0
                e = self.expression(k, t if t not in self.classes else 'empty', 1)
                if t in self.classes:
                    t = 'any'
            o.append((n, t, e))
        return o

    def func(self, c, params, ret, allowed, cls=None, file='', pure=False):
        k = Context('func')
        k.pure = pure
        k.modules = self.uses[file]
        types = self.types[file]
        k.allowed = allowed
        k.ret = ret
        k.cls = cls
        for p in params:
            self.hold(k, p[0], p[1])
        body = []
        g = [n for n, t in types.items() if n not in k.held[0]]
        if g and self.chance(0.7 if file else 0.4):
            b = self.r.sample(g, 1)
            body.append(('global', 0, b))
            for n in b:
                k.seen[n] = types[n]
                k.held[0][n] = types[n]
        for t in self.statements(k, self.r.randint(1, 5), 2):
            body += t[1] if t[0] == 'seq' else [t]
        if body[-1][0] != 'return':
            if self.chance(0.95):
                self.budget = 1
                body.append(('return', 0, self.expression(k, ret)))
        return body

    def make(self):
        r = self.r
        for n, t in zip(r.sample(NAMES, 3), ['number', 'list', 'str']):
            self.types[''][n] = t
        cn = r.sample(['Box', 'Cat', 'Dog'], r.randrange(4))
        for i, n in enumerate(cn):
            self.classes[n] = {'name': n, 'parent': self.pick(None, *cn[:i]), 'fields': [], 'methods': {}}
        for i in range(r.randrange(4)):
            isa = self.chance(0.4)
            self.any_async = self.any_async or isa
            self.signatures[f'f{i}'] = {'async': isa, 'pure': self.chance(0.25), 'params': self.params(None), 'ret': self.pick('number', 'str',
                    'list', 'any', 'boolean', *cn)}
        modules = r.sample(MODULES, self.pick(1, 1, 2)) if self.chance(0.5) else []
        for m in modules:
            self.types[m] = {n: self.pick('number', 'number', 'str', 'list', 'map', 'any') for n in r.sample(NAMES, 2) + [self.pick(*CONSTS)]}
        for file in ['', *modules]:
            self.uses[file] = [m for m in modules if m != file and (file == '' or self.chance(0.7))]
        home = {n: self.pick('', *modules) for n in self.signatures}
        self.numbers = {m: float(r.randrange(100)) for m in modules}
        self.fail_first = [m for m in modules if self.chance(0.4)]
        mn = ['m1', 'm2', 'm3']
        for n in cn:
            k = self.classes[n]
            par = k['parent']
            taken = set()
            q = par
            while q:
                taken |= {f[0] for f in self.classes[q]['fields']}
                q = self.classes[q]['parent']
            for f in r.sample(FIELDS, r.randrange(1, 4)):
                if f in taken or f.upper() in taken:
                    continue
                t = self.pick('number', 'number', 'str', 'list', 'any', 'map')
                e = Context('func')
                e.allowed = set()
                self.budget = 0
                const = self.chance(0.15)
                k['fields'].append((f.upper() if const else f, t, self.expression(e, t, 1), self.chance(0.2), const))
            for m in r.sample(mn, r.randrange(3)):
                inh = self.methods_of(par, 'any', 'zz') if par else []
                same = [z for a, z in inh if a == m]
                k['methods'][m] = {'params': self.params(None), 'ret': same[0]['ret'] if same else self.pick('number', 'str', 'any', 'list'),
                        'private': self.chance(0.2) and (not same), 'pure': self.chance(0.2)}
            if self.chance(0.5):
                k['methods']['init'] = {'params': self.params(None), 'ret': 'any', 'private': False, 'pure': self.chance(0.05)}
            if self.chance(0.4):
                k['methods']['to_str'] = {'params': [], 'ret': 'str', 'private': False, 'pure': self.chance(0.3)}
        for z in list(self.signatures.values()) + [z for n in cn for m, z in self.classes[n]['methods'].items() if m != 'init']:
            z['returns'] = self.pick(None, None, z['ret'], z['ret'], z['ret'], 'any', 'number') if z['ret'] != 'any' else self.pick(None, 'any',
                    'number', 'object')
        W = Writer()
        P = RandomProgram()
        P.files = {file: RandomFile() for file in self.types}
        P.numbers = self.numbers
        W.put(0, 'class Oops extends Error do: end')
        W.put(0, 'class Worse extends Oops do: end')
        P.classes = {}
        P.field_lines = {}
        order = list(self.signatures)
        for n in cn:
            k = self.classes[n]
            h = W.put(0, f'class {n}' + (f" extends {k['parent']}" if k['parent'] else '') + ' do:')
            for f in k['fields']:
                P.field_lines[n, f[0]] = W.put(1, ('private ' if f[3] else '') + ('constant ' if f[4] else '') + f'{f[1]} {f[0]} = {written(f[2])}')
            ms = {}
            for m, z in k['methods'].items():
                new = {'new' + q for q in cn}
                allow = {'init': set(), 'to_str': set(), 'm1': new, 'm2': {'m1'} | new, 'm3': {'m1', 'm2'} | new}[m]
                self.withs = []
                body = self.func(None, z['params'], z['ret'], allow, n, pure=z['pure'])
                if k['parent'] and m not in ('to_str',) and self.chance(0.4):
                    q = [w for a, w in self.methods_of(k['parent'], 'any', 'zz') if a == m]
                    if m == 'init':
                        q = [{'params': self.init_of(k['parent'])}] if has_init(self, k['parent']) else []
                    if q:
                        e = Context('func')
                        e.allowed = set()
                        e.seen = {p[0]: p[1] for p in z['params']}
                        self.budget = 0
                        body.insert(0, ('expr', 0, ('super', m, self.args(e, q[0]['params'], 1))))
                l = W.put(1, header(m, z))
                b = W.body(body, 2)
                W.put(1, 'end')
                ms[m] = Function(m, z['params'], b, l, z['private'], False, z['pure'], z.get('returns'))
            W.put(0, 'end')
            P.classes[n] = ClassInfo(n, P.classes.get(k['parent']), k['fields'], ms)
        for file, writer in [('', W)] + [(m, Writer()) for m in modules]:
            self.file(P.files[file], file, writer, order, home, set(mn) | {'new' + q for q in cn})
        P.src = '\n'.join(f'note: {m}.cuff\n{f.src}' if m else f.src for m, f in P.files.items())
        return P

    def file(self, made, name, W, order, home, classes):
        """The top level of a file, and its functions. Nothing waits at the top level of a module: the tasks that run meanwhile are
        another matter (docs/internals/how-it-works.md)."""
        r = self.r
        main = []
        c = Context('main')
        c.allowed = {n for n in order if name == '' or not self.any_async} | classes
        c.modules = self.uses[name]
        for n, t in self.types[name].items():
            self.hold(c, n, t)
            if n in CONSTS:
                c.consts.add(n)
        for m in c.modules:
            use = ('use', 0, m)
            main.append(self.guard(c, use, 1) if self.chance(0.4) else use)
        for n, t in self.types[name].items():
            k = Context('func')
            k.allowed = set()
            self.budget = 0
            main.insert(r.randint(0, len(main)), ('decl', 0, t, n, self.expression(k, t, 1), n in CONSTS))
        waits, self.any_async = self.any_async, self.any_async and name == ''
        for t in self.statements(c, r.randint(5, 16) if name == '' else r.randint(1, 6), 3):
            main += t[1] if t[0] == 'seq' else [t]
        self.any_async = waits
        if name and self.chance(0.1):
            main.append(('fail', 0, ('lit', 'boom')))
        if name in self.fail_first:
            main.insert(r.randint(0, len(main)), ('try', 0, name))
        if name:
            W.put(0, f'class Of_{name} do:')
            W.put(1, f'pure func number number_of() do: return {self.numbers[name]:g} end')
            W.put(0, 'end')
        else:
            for m in self.fail_first:
                W.put(0, f'number tries_{m} = 0')
                W.put(0, f'func number try_{m}() do:')
                W.put(1, f'global tries_{m}')
                W.put(1, f'tries_{m} += 1')
                W.put(1, f'return tries_{m}')
                W.put(0, 'end')
        made.main = W.body(flattened(main), 0)
        for i, n in enumerate(order):
            if home[n] != name:
                continue
            z = self.signatures[n]
            body = self.func(None, z['params'], z['ret'], set(order[:i]) | classes, file=name, pure=z['pure'])
            l = W.put(0, header(n, z))
            b = W.body(flattened(body), 1)
            W.put(0, 'end')
            made.funcs[n] = Function(n, z['params'], b, l, False, z['async'], z['pure'], z.get('returns'))
        made.src = '\n'.join(W.lines) + '\n'


def header(name, z):
    words = ''.join(word + ' ' for word in ('private', 'async', 'pure') if z.get(word)) + 'func ' + (z['returns'] + ' ' if z.get('returns') else '')
    given = ', '.join(p[1] + ' ' + p[0] + ('' if p[2] is None else ' = ' + written(p[2])) for p in z['params'])
    return f'{words}{name}({given}) do:'


def has_init(s, cn):
    k = s.classes[cn]
    while k:
        if 'init' in k['methods']:
            return True
        k = s.classes.get(k['parent'])
    return False


def not_a_number(e):
    return not (e[0] == 'lit' and isinstance(e[1], float) and (not isinstance(e[1], bool)))


def has_fstring(e):
    if isinstance(e, tuple) and e and (e[0] == 'fstr'):
        return True
    return isinstance(e, (tuple, list)) and any(has_fstring(y) for y in e)


def flattened(b):
    o = []
    for t in b:
        if t[0] == 'seq':
            o += flattened(t[1])
            continue
        if t[0] == 'if':
            t = ('if', 0, [(l, c, flattened(q)) for l, c, q in t[2]])
        elif t[0] in ('repeat', 'each'):
            t = t[:6] + (flattened(t[6]),) + t[7:]
        elif t[0] in ('while', 'with'):
            t = t[:3] + (flattened(t[3]),)
        elif t[0] == 'orelse':
            t = t[:2] + (flattened([t[2]])[0], t[3], flattened(t[4]))
        o.append(t)
    return o


# ---- the comparison ---------------------------------------------------------------------------------------------------------

def compare(cuffc, seed):
    """(seed, 'same', 'different' or 'left out', how it ends or what differs, the program)"""
    program = Generator(seed).make()
    reference = Reference(program)
    ends = []

    def run():
        try:
            ends.append(reference.run())
        except RecursionError:
            ends.append('DEEP')

    threading.stack_size(32 * 1024 * 1024)
    thread = threading.Thread(target=run)
    thread.start()
    thread.join()
    end = ends[0] if ends else 'CRASH'
    if end.split()[0] in ('STEPS', 'DEEP', 'NOMETHOD', 'CRASH', 'DEADLOCK'):
        return seed, 'left out', end, program.src  # too long, too deep, or something that the reference does not know
    with tempfile.TemporaryDirectory(prefix='cuff_reference_') as folder:
        for name, part in program.files.items():
            with open(os.path.join(folder, (name or 'program') + '.cuff'), 'w', encoding='utf-8', newline='\n') as file:
                file.write(part.src)
        result = subprocess.run([cuffc, '--no-check', os.path.join(folder, 'program.cuff')], capture_output=True, timeout=60)
    printed = result.stdout.decode('utf-8', 'replace').replace('\r\n', '\n')
    report = result.stderr.decode('utf-8', 'replace')
    where = re.search(r'\[(E\d-\d+)\].*?line (\d+)', report)
    if result.returncode == 0:
        got = 'ok'
    else:
        got = f'{where[1]} {where[2]}' if where else f'exit {result.returncode}'
    wanted = ''.join(reference.out)
    if printed == wanted and got == end:
        return seed, 'same', end, program.src
    ours, theirs = printed.split('\n'), wanted.split('\n')
    line = next((k for k, pair in enumerate(zip(ours, theirs)) if pair[0] != pair[1]), min(len(ours), len(theirs)))
    shown = [text[line] if line < len(text) else None for text in (ours, theirs)]
    return seed, 'different', (f'cuffc ends: {got}, the reference: {end}\nline {line + 1} of the output\n  cuffc:     {shown[0]!r}\n'
                               f'  reference: {shown[1]!r}\n{report[:400]}'), program.src


def main():
    sys.stdout.reconfigure(errors='replace')  # a console that cannot show a letter of a report
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('cuffc', nargs='?', default='./cuffc.exe' if os.name == 'nt' else './cuffc')
    parser.add_argument('--count', type=int, default=3000)
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=min(6, os.cpu_count() or 1))
    parser.add_argument('--keep', default='reference-failures')
    options = parser.parse_args()
    cuffc = os.path.abspath(options.cuffc)
    counts, codes = Counter(), Counter()
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.seed, options.seed + options.count)
        for seed, outcome, text, source in pool.map(lambda k: compare(cuffc, k), seeds):
            counts[outcome] += 1
            if outcome == 'same':
                codes[text.split()[0]] += 1
            elif outcome == 'different':
                os.makedirs(options.keep, exist_ok=True)
                with open(os.path.join(options.keep, f'seed_{seed}.cuff'), 'w', encoding='utf-8', newline='\n') as file:
                    file.write(source)
                if counts['different'] <= 5:
                    print(f'seed {seed} differs\n{text}\n')
    print(f"{options.count} programs (seed {options.seed}): {counts['same']} the same, {counts['different']} differ, {counts['left out']} left out")
    print('they end with: ' + ', '.join(f'{code} {number}' for code, number in codes.most_common()))
    return 1 if counts['different'] or not counts['same'] else 0


if __name__ == '__main__':
    sys.exit(main())
