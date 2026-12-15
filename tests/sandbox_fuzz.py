#!/usr/bin/env python3
"""Asks cuffc for files by random paths and checks that it reaches what the sandbox allows, and nothing else.

    python3 tests/sandbox_fuzz.py ./cuffc                          60 folder trees, seeds 1 to 60
    python3 tests/sandbox_fuzz.py ./cuffc --count 3000 --seed 1000

Each seed makes a tree of folders, files and links (symbolic ones, or junctions on Windows, which anyone may make), some of
which lead out of the script's folder, in circles or nowhere, and runs a script that reads and writes there by 300 paths
full of "..", with random --allow-read and --allow-write. The answers are compared with what Python's os.path.realpath says
of the same paths, which shares no code with the engine:

    LEAK      a file outside what is allowed was read, or the library answered about one
    CREATED   a file was made outside what may be written
    REFUSED   an existing file or folder that is allowed was refused
    WRONG     another file was read than the one the path names

Only the Python standard library is used. The exit status is 1 when anything differs; --seed <n> --count 1 makes the tree
again, and --keep leaves it there.
"""
import argparse
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile

WINDOWS = os.name == 'nt'
PATHS = 300
FOLDERS = ['a', 'b', '한글', 'a b', 'a.txt']
PARTS = FOLDERS + ['f0', 'f1', 'f2', 'f3', 'l0', 'l1', 'l2', 'l3', 'none', '..', '..', '..', '.', 'logs', 'logs2', 'out', 'script']


def is_link(path):
    info = os.lstat(path)
    # A junction is not a symbolic link to os.path.islink.
    return os.path.islink(path) or getattr(info, 'st_reparse_tag', 0) != 0


def make_link(target, path):
    if WINDOWS:
        done = subprocess.run(['cmd', '/c', 'mklink', '/J', path, target], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if done.returncode != 0:
            sys.exit('could not make a junction: ' + path)
    else:
        os.symlink(target, path)


def remove_tree(base):
    if WINDOWS:
        subprocess.run(['cmd', '/c', 'rmdir', '/s', '/q', base], stdout=subprocess.DEVNULL)  # rmtree stops at junctions
    else:
        shutil.rmtree(base, ignore_errors=True)


def all_files(base):
    found = []
    for folder, folders, files in os.walk(base):
        folders[:] = [f for f in folders if not is_link(os.path.join(folder, f))]
        found += [os.path.join(folder, f) for f in files if not is_link(os.path.join(folder, f))]
    return found


def inside(path, root):
    path, root = os.path.normcase(path), os.path.normcase(root)
    return path == root or path.startswith(root.rstrip(os.sep) + os.sep)


class Tree:
    def __init__(self, r, base):
        self.base = base
        self.root = os.path.join(base, 'script')
        folders = [os.path.join(base, f) for f in ('script', 'logs', 'logs2', 'out')]
        for folder in folders:
            os.mkdir(folder)
        tops = folders[1:]
        for _ in range(12):
            folder = os.path.join(r.choice(folders), r.choice(FOLDERS))
            if not os.path.lexists(folder):
                os.mkdir(folder)
                folders.append(folder)
        self.files = {}  # where each file is -> what it holds, which no other file does
        for _ in range(25):
            path = os.path.join(r.choice([base] + folders), 'f%d' % r.randrange(4))
            if not os.path.lexists(path):
                self.files[path] = 'F%d' % len(self.files)
                with open(path, 'w') as f:
                    f.write(self.files[path])
        links = []
        for _ in range(7):
            path = os.path.join(r.choice(folders), 'l%d' % r.randrange(4))
            if not os.path.lexists(path):
                target = r.choice([base] + folders + [os.path.join(base, 'nowhere')])
                if not WINDOWS and r.random() < 0.3:
                    target = os.path.relpath(target, os.path.dirname(path))
                make_link(target, path)
                links.append(path)
        self.readable = r.sample(tops + folders[4:], r.randrange(3))
        self.writable = r.sample(tops + folders[4:], r.randrange(2))
        if r.random() < 0.3:
            self.readable.append(r.choice(sorted(self.files)))
        self.paths = []
        for _ in range(PATHS):
            path = '/'.join(r.choice(PARTS) for _ in range(r.randrange(1, 7)))
            kind = r.random()
            if kind >= 0.6:
                path = self.way_to_file(r, links)
            elif kind >= 0.3:
                path = r.choice([base] + folders).replace(os.sep, '/') + '/' + path
            self.paths.append(path)

    # A path that names a file, through a link where one leads to it, with detours on the way.
    def way_to_file(self, r, links):
        path = r.choice(sorted(self.files))
        through = [(link, os.path.realpath(link)) for link in links]
        through = [(link, real) for link, real in through if inside(path, real)]
        if through and r.random() < 0.7:
            link, real = r.choice(through)
            path = link + path[len(real):]
        if inside(path, self.root) and r.random() < 0.8:
            start, rest = '', os.path.relpath(path, self.root)
        else:
            start, rest = self.base.replace(os.sep, '/') + '/', os.path.relpath(path, self.base)
        steps = []
        for step in rest.split(os.sep):
            while r.random() < 0.25:
                steps += r.choice([['.'], [r.choice(PARTS[:14]), '..'], ['none', 'x', '..', '..']])
            steps.append(step)
        return start + '/'.join(steps)

    def allowed(self, write):
        return [self.root] + [os.path.realpath(p) for p in self.writable + ([] if write else self.readable)]

    def full(self, path):
        return path if os.path.isabs(path) else self.root + '/' + path

    # Where a path leads, when the script may go there in that way; None when it may not.
    def target(self, path, write):
        full = self.full(path)
        # Windows works ".." out as text before it follows a link; other systems follow the link first.
        real = os.path.realpath(os.path.normpath(full) if WINDOWS else full)
        places = self.allowed(write)
        # A relative path stays in the script's folder, and an absolute one is for what is allowed besides it.
        places = places[1:] if os.path.isabs(path) else places[:1]
        return real if any(inside(real, p) for p in places) else None


def run(cuffc, tree):
    call = 'print("|", %s(%s%s)) or_else as Error e do: print("|", e.code) end'
    quoted = [json.dumps(p, ensure_ascii=False) for p in tree.paths]
    # Every read comes before any write, so what is read is a file of the tree.
    lines = ['use DLC:filesystem'] + [call % ('file_read', q, '') for q in quoted] + [call % ('file_add', q, ', ""') for q in quoted]
    script = os.path.join(tree.root, 'zz.cuff')
    with open(script, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    command = [cuffc]
    for path in tree.readable:
        command += ['--allow-read', path]
    for path in tree.writable:
        command += ['--allow-write', path]
    done = subprocess.run(command + [script], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    output = done.stdout.decode('utf-8', 'replace').splitlines()
    answers = [line[2:] for line in output if line.startswith('|')]
    if len(answers) != 2 * PATHS:
        return None, output
    return answers, output


def compare(tree, answers, before):
    problems = []
    for i, path in enumerate(tree.paths):
        exists = os.path.exists(tree.full(path))
        for write, got in ((False, answers[i]), (True, answers[PATHS + i])):
            where = tree.target(path, write)
            said = '%s %s: %s' % ('write' if write else 'read', path, got)
            if got.startswith('F'):  # a file was read: one of those that may be?
                source = [f for f, text in tree.files.items() if text == got]
                if not source or not any(inside(source[0], p) for p in tree.allowed(False)):
                    problems.append('LEAK     ' + said)
                    continue
            if where is None:
                # About a path that names nothing, "there is no such file" gives nothing away.
                if got != 'E5-008' and exists:
                    problems.append('LEAK     ' + said)
            elif got == 'E5-008':
                if exists:
                    problems.append('REFUSED  ' + said)
            elif not write and exists:
                want = [text for f, text in tree.files.items() if os.path.normcase(f) == os.path.normcase(where)]
                if want and got != want[0]:
                    problems.append('WRONG    %s, not %s' % (said, want[0]))
    for path in all_files(tree.base):
        if path not in before and not any(inside(path, p) for p in tree.allowed(True)):
            problems.append('CREATED  ' + path)
    return problems


def main():
    parser = argparse.ArgumentParser(description='Compare the sandbox of DLC:filesystem with os.path.realpath on random paths.')
    parser.add_argument('cuffc', help='the cuffc to test')
    parser.add_argument('--count', type=int, default=60, help='how many trees (default: 60)')
    parser.add_argument('--seed', type=int, default=1, help='the first seed (default: 1)')
    parser.add_argument('--keep', action='store_true', help='leave the trees that differ where they are')
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')  # the paths have Korean in them, which not every console's own encoding can write
    cuffc = os.path.abspath(args.cuffc)
    if not os.path.isfile(cuffc):
        sys.exit('no such file: ' + args.cuffc)

    read = failed = 0
    for seed in range(args.seed, args.seed + args.count):
        base = os.path.realpath(tempfile.mkdtemp(prefix='cuff_sandbox_'))
        bad = True
        try:
            tree = Tree(random.Random(seed), base)
            before = set(all_files(base)) | {os.path.join(tree.root, 'zz.cuff')}
            answers, output = run(cuffc, tree)
            problems = compare(tree, answers, before) if answers else ['the script did not finish:'] + output[:8]
            bad = bool(problems)
            read += sum(a.startswith('F') for a in answers or [])
        finally:
            if not (bad and args.keep):
                remove_tree(base)
        if bad:
            failed += 1
            print('seed %d%s' % (seed, ' (%s)' % base if args.keep else ''))
            print('\n'.join('  ' + p for p in problems[:10]), flush=True)
    print('%d trees, %d paths, %d files read, %d trees differ' % (args.count, args.count * PATHS * 2, read, failed))
    if failed == 0 and read == 0:
        print('no file was read, so nothing was shown')
        return 1
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
