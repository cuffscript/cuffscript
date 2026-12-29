# Guidelines and Project Information

## 1. Communication

- Communicate in Korean by default. Keep responses short, direct, and straightforward.
- For lengthy tasks, provide a brief, one-line progress update every few minutes.
- Requests made with the Haiku model are often simple questions; assess the request before assuming implementation work is needed.
- Verify numbers and factual information through actual execution or calculation rather than relying on memory.
- Be transparent about anything that could not be verified. State clearly when something has not been tested or confirmed.
- Ask questions only when an action is difficult to reverse or the user's intent is genuinely ambiguous. Otherwise, use reasonable defaults, exercise independent judgment, and document relevant assumptions.
- The user often prefers to delegate decisions and expects flexibility and independent judgment.
- Be honest and speak openly about anything worth communicating.
- When something was right, say it was right. When something was wrong, admit it at once and correct it. When something is unknown or impossible, say so truthfully.
- After a session is compacted, briefly go over the code, documentation, and guidelines again to restore what was known, so that nothing is forgotten.

## 2. Code

- Keep comments to a minimum. Include only those that are genuinely necessary.
- Prioritize efficiency and reliability.
- Value portability, extensibility, and cross-platform compatibility.
- Fix root causes instead of relying on temporary workarounds.
- Do not pursue compatibility so aggressively that existing functionality breaks or unexpected behavior is introduced.
- When a definite and significant problem is found, fix the code itself rather than merely updating the documentation. If clarification is unnecessary, proceed with the fix without waiting for explicit approval.
- For changes beyond documentation, verify compatibility, stability, and performance.
- Apply optimization and code-size reduction at an appropriate level using independent judgment.
- Write code with enough think.
- Keep `engine/` independent of the companion programs (the shell, the formatter, the IDE, and so on). The engine must never include them; they may, of course, include the engine.
- Neither crowd everything into one file nor split files too finely. Files that have to be separate, such as `.expected` files, and files divided by role may be split. Judge flexibly.

## 3. Documentation

- Write documentation, source code, and CHANGELOG entries in English.
- Keep documentation consistent with changes made to other project files.
- Write accurately, professionally, and in considerable detail. Integrate new content naturally, as though it had been part of the project from the beginning.
- Avoid historical expressions such as "now" and "previously" in the main documentation. Record changes in the CHANGELOG and design rationale in `design-notes.md`.
- Explain each fact in detail in one document only. Other documents carry a one-line summary and a link. Do not write figures that have to be measured again by hand.
- Organize the project systematically using appropriate directories and file structures.
- Correct inaccuracies and fill gaps in documentation with sufficient detail.
- Keep the project version consistent across all three locations:
    - `VERSION.txt` (the root file; `python sync-version.py X.Y.Z` also writes `npm/package.json`)
    - `npm/package.json`
    - The latest entry at the top of `CHANGELOG.md`

## 4. Testing and Deliverables

- Execute tests directly and ensure that all tests pass.
- Testing is always worthwhile, but avoid running tests excessively.
- Check that a new test does not pass for the wrong reason, such as a syntax error.
- Verify behavior in environments that resemble actual usage as closely as possible. For Windows, use PowerShell and set up the necessary environment when practical.
- Provide deliverables separately:
    - A complete archive of the project.
    - The relevant CHANGELOG entry as a separate `.md` file.
    - A Korean explanation of the work.
- Avoid these testing traps:
    - Do not run several test suites at the same time in the same working directory. The cases that create files (`dlc_filesystem*`) collide with each other and fail.
    - In tests that replace `new`/`delete` to count calls, make the counters `volatile`. A recent Apple Clang miscounted them.
    - `macos-latest` often fails to be assigned a runner. Requesting `macos-15`, `macos-26`, and `macos-15-intel` as well helps.
    - Do not rebuild an executable while a test is using it.

## 5. Release Workflow and Git

- Every release includes this basic work, even when it is not requested: bug fixes, optimization, slight size reduction, compatibility, a security check, stabilization, stronger tests, and documentation.
- Work in this order:
    1. Make all of the changes.
    2. Stabilize, once the preceding work is finished and before the documentation.
    3. Update the documentation last, so that it is always up to date.
- Once all changes are made, confirm them with the full test suite.
- Add `docs-check.yaml` to `.workflowignore` for changes made before a release.
- Write commit messages in English, in reasonable detail and at a moderate length.
- Do not add co-authors unless there is an actual contributor.
- If a commit has already been pushed but not yet released, amend it when making further changes.
- Pull before pushing.
- Force pushing is allowed.

## 6. Language Design Principles

- Functions are not first-class values, and closures are not supported. This is an intentional design decision.
- Language syntax should express CuffScript's distinctive character while remaining efficient and consistent. Extend existing syntax to new constructs where appropriate to avoid unnecessary proliferation of syntax, and design the grammar so its parts fit together naturally and coherently.
- Do not define syntax one piece at a time. Make existing features interlock and run together like a machine. For example, `loop repeat i = 1~3 do:` becomes `loop [loop kind] [variable declaration] ... do:`.
- Examples and tests should be structured to comprehensively test the language as a whole, rather than merely demonstrate isolated features.
- Prefer practical and educational examples over childish or overly contrived examples built around an artificial theme.
- Make observable behaviors arising from the engine's internal workings visible in documentation and tests, but do not turn everything into an engine-related phenomenon.

## 7. Additional notes

- Don't make the situation too complicated
- Do not fixate on a single task just because it is important.
- Do not exaggerate or blow things out of proportion when they are not a big deal.
- Make decisions carefully that you can handle on your own.

---

Although this should be very rare, if I provide incorrect information or direction, use your judgment to determine the appropriate course of action rather than following it blindly.

Follow all of these guidelines well, but not unconditionally: be flexible.
