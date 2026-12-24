# Security Policy

## Supported versions

Only the latest version of CuffScript receives security fixes. A fix is made on the `main` branch and comes out with the next release; older
releases are not patched. The [changelog](docs/CHANGELOG.md) says what each release contains.

## Reporting a vulnerability

Report it privately, with GitHub's [private vulnerability report](https://github.com/cuffscript/cuffscript/security/advisories/new). Please do not open a public issue,
which would make the problem known before there is a fix.

Include:

- the smallest script or input that shows the problem;
- what happens, and what someone could do with it;
- the operating system, the compiler and its version, and the CuffScript version (`cuffsh --version`).

## What happens next

We review a report as soon as we can and answer in the advisory. Once a fix is released, the details are published in the advisory and in the release notes. If you wish, you are credited there and in [Thanks](THANKS.md).

## Scope

This policy covers what this repository contains: the engine (`engine/`), `cuffc`, `cuffsh`, `cufffmt`, the IDE, the WebAssembly build and the npm package.

| A vulnerability is, for example | It is not |
| :--- | :--- |
| A script that reads or writes outside the folder it is confined to | A mistake in someone's own CuffScript program |
| A script that reaches an address or a library that the host has blocked | A script that uses the network or its own folder where the host has not switched them off |
| A script or a data file that crashes the process or corrupts its memory | A script that runs for ever where no budget is set |
| A budget (`--max-steps`, `--timeout`) that a script can get around | A problem in a compiler or another tool that the project is built with |

If you run scripts that you did not write, [Running untrusted scripts](docs/guide/untrusted-scripts.md) says what to switch off and what to limit.
