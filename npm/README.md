# cuffscript-wasm

Prebuilt WebAssembly build of the [CuffScript](https://github.com/cuffscript/cuffscript)
language engine (tokenizer → parser → bytecode compiler → machine) and its formatter, compiled with
[Emscripten](https://emscripten.org) from `engine/`, `formatter/` and `wasm/bindings.cpp` in
the main repository.

It contains `cuffscript.mjs` (an ES module) and `cuffscript.wasm` (the compiled
engine), with TypeScript types.

## Install

```bash
npm install cuffscript-wasm
```

## Usage

```ts
import createCuffScriptModule from "cuffscript-wasm";

const mod = await createCuffScriptModule({
  print: (line) => console.log(line),
  printErr: (line) => console.error(line),
  stdin: () => null, // no input available
});

const result = mod.cuffRun('print("Hello, CuffScript!")', "/");
if (!result.success) {
  console.error(result.error);
}
```

To run a script that uses `use <name> from <path>`, write every source file
into `mod.FS` (e.g. `mod.FS.mkdirTree("/project/lib")`,
`mod.FS.writeFile("/project/lib/foo.cuff", "...")`) before calling `cuffRun`,
then pass the entry file's directory as `scriptDir`. When a module uses the entry file itself
(`use main from .`), pass that file's path as `scriptFile` too:

```ts
mod.cuffRun(source, "/project", "/project/main.cuff");
```

## API

| Member | What it does |
| :--- | :--- |
| `mod.cuffRun(source, scriptDir, scriptFile?)` | Parses and runs the program. `scriptDir` is the directory in the virtual file system that `use <name> from <path>` is resolved against. `scriptFile`, which can be left out, is the path of the file there that `source` was read from: a [module that uses it](https://github.com/cuffscript/cuffscript/blob/main/docs/guide/modules.md#the-program-itself) reads the program's variables, where it would otherwise run the file again. Returns `{ success, error, exited, exitStatus }`; on failure `error` is the complete report, with the source line and a caret. |
| `mod.cuffCheck(source)` | Parses the program and looks for mistakes that are certain, as `cuffRun` does before the program starts, and does not run it, like `cuffc --check`. Returns `{ success, error, exited, exitStatus }`; `error` has a report for each mistake. |
| `mod.cuffDump(source)` | Parses without running and writes the token and syntax-tree dump through `print`. Returns `{ success, error, exited, exitStatus }`. |
| `mod.cuffBytecode(source, scriptDir, scriptFile?)` | Runs the script, with the arguments of `cuffRun`, and writes each piece of bytecode through `print` at the moment it is compiled, in order with what the program prints, like `cuffc --bytecode`. Returns `{ success, error, exited, exitStatus }`. |
| `mod.cuffFormat(source)` | Formats the source as [`cufffmt`](https://github.com/cuffscript/cuffscript/blob/main/docs/reference/cufffmt.md) does, with the same checks; nothing is run or printed. Returns `{ success, text, error }`: the formatted source, or on failure the reason (a syntax error with its source line, or a failed check) and an empty `text`. |
| `mod.cuffVersion()` | The version of the engine in the module, such as `"6.11.0"`; the package's own version. |
| `mod.FS` | Emscripten's virtual file system, for the files of a multi-file project. |

The module configuration takes `print` (called once per line a program prints), `printErr`, `stdin` (called once per byte that `input()` reads; return a byte from 0 to 255, or `null` at the end of the input) and `locateFile` (to fetch the `.wasm` file from somewhere else). Full types: `dist/cuffscript.d.ts`.

## Limits of the browser build

The module runs a program with the engine's default options: no step or time budget, and every library enabled. A browser cannot make ordinary network connections, so `DLC:network` is not usable there. Memory is capped by the build flags in the repository's `Makefile`.
A page that runs code it did not write should run the module in a Web Worker that it can terminate. [Embedding the engine](https://github.com/cuffscript/cuffscript/blob/main/docs/guide/embedding.md#webassembly-and-npm) says more.

The package is built from the [main repository](https://github.com/cuffscript/cuffscript), which says how to
[build](https://github.com/cuffscript/cuffscript/blob/main/docs/contributing/building.md) and
[release](https://github.com/cuffscript/cuffscript/blob/main/docs/contributing/releasing.md#npm) it.

## License

Apache-2.0, same as the parent [cuffscript](https://github.com/cuffscript/cuffscript)
repository — see `LICENSE`.
