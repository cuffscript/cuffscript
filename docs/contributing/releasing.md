# Releasing

## Before you tag

1. Run everything: `bash run_all_tests.sh`, and on Windows `run_all_tests.ps1` ([Testing](testing.md#everything-at-once)). Nothing may be skipped.
2. Build with the strict flags on each compiler family you support (see [Building](building.md#checking-a-build-the-way-ci-does)).
3. Set the version with `python3 sync-version.py 1.2.3`, run from the repository root (with no number it shows the version and
   fails if a copy of it differs). The version is set in `VERSION.txt` at the root, one line such as `1.2.3`; the Windows
   installer reads it when it is compiled and the IDE's About box when it starts (PyInstaller packs it into the program). Two
   files keep a copy, which the script writes and in which it changes nothing else:
   - `engine/Version.h` (`kVersion`), so that the engine needs nothing outside its folder. `cuffc --version`, `cuffsh --version`
     and its banner, `cufffmt --version`, a host's [`cuff::kVersion`](../reference/cpp-api.md#the-version) and the npm
     package's `cuffVersion()` show it;
   - `npm/package.json` (`version`), because npm reads only that file.

   The documentation check fails when a copy differs from `VERSION.txt`, or the top entry of the changelog does.
   The changelog is not written by the script: its entry is written when the release is published (see below). Until that entry is merged,
   the documentation check fails on the version, so the commit that sets it also lists `docs-check.yaml` in `.workflowignore`
   ([Continuous integration](ci.md#skipping-a-workflow-for-one-commit)), and the changelog pull request takes that line out again in a commit of its own.
4. Regenerate the docs if anything they are generated from changed: `python3 tools/docs.py generate`.

### A release that breaks programs

When a change makes programs that worked stop working or behave differently, say so where an upgrader will look:

- Label it **Behavior change** in the release notes, and list every removed or changed form with what to write instead (the 4.0.0 entry's migration table is the model).
- Where the old form can be recognised, make the engine report it with an error that names the new form (a syntax error with a hint), and give that hint a case in `tests/errors/syntax/` and in `tests/unit/syntax_test.cpp`, so that an old program never quietly means something else.
- Check the examples, the tests and the documentation against the new syntax: the documentation check runs every example in the docs.

## Versioning

A version is `MAJOR.MINOR.PATCH`, written with a leading `v` in tags and in the changelog (`v1.2.3`). The [changelog](../CHANGELOG.md) shows how the numbers are used:

| Part | Used for |
| :--- | :--- |
| Patch | Fixes: corrections to what a feature does, and to what the documentation says it does |
| Minor | New features, libraries and options, together with fixes; a change to the language that a program can notice is called out |
| Major | A larger break, such as renaming a keyword or a library function |

This is not Semantic Versioning to the letter. Instead, every change that can make a program that worked behave differently is labelled
**Behavior change** in the release notes, whatever the number, so that someone upgrading can find them by searching for those words. The number is
chosen from the list of changes when the release is made.

The version is set in `VERSION.txt`, with copies in `engine/Version.h` and `npm/package.json` (`sync-version.py` writes all three), and must agree with the top entry of the changelog; the documentation check enforces it.

## The changelog

`docs/CHANGELOG.md` is written when a GitHub release is **published**: the workflow `update-changelog.yaml` takes the release's
title and body, puts them at the top of the file under `## <tag> - <date>`, and opens a pull request. Write the release body in
the style of the existing entries:

```text
## Description

- **Fixed: a short, bold statement of the problem.** One or two sentences on what was wrong and what happens now.
- **Added: ...** / **Changed: ...** for the rest. Name behaviour changes plainly ("**Behavior change:** ...").
```

End with one sentence that says what the release was checked with. Describe what a user will see, not which files changed. Group related changes in one bullet. If you add the entry by hand
instead of through the release, do not also publish a release with the same body, or the workflow will add it a second time.

## npm

The npm package holds build output only. After the version is set:

```sh
make wasm          # needs the Emscripten SDK; writes npm/dist/
node wasm/tests/run.mjs
cd npm && npm publish
```

## After

The changelog pull request is opened by GitHub's bot, so it needs a maintainer:

1. Its checks wait until somebody with write access approves running them, on the page of the pull request.
2. A macOS check that ends with no steps got no machine. Start it again with **Re-run failed jobs**; it is also started again
   on its own, but that can take hours ([Retry Unassigned Jobs](ci.md#retry-unassigned-jobs)).
3. Approve the pull request, which its author, the bot, cannot do, and merge it with **Squash and merge**.

Then check that `python3 tools/docs.py check` passes on `main`.
