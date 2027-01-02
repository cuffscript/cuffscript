# `wasm/`

`bindings.cpp` is the Emscripten entry point. It exposes `cuffRun`, `cuffCheck`, `cuffDump`, `cuffBytecode`, `cuffFormat` (the formatter
of `formatter/`) and `cuffVersion` to JavaScript; the [package's README](../npm/README.md#api) describes them.

`cuffRun` and `cuffBytecode` take the program's own file as an optional last argument ([`scriptFile`](../docs/guide/embedding.md#options)). Everything else runs with the engine's default options; the binding does not expose the budgets or the switches for the network and file libraries.

```sh
make wasm                  # needs the Emscripten SDK; writes npm/dist/
node wasm/tests/run.mjs    # runs the programs of the test suite in it
```

The output is published as the [`cuffscript-wasm`](../npm/README.md) package. Build options are in
[Building](../docs/contributing/building.md); how a host uses the engine, and what to decide before running code you did not write, is in
[Embedding the engine](../docs/guide/embedding.md#webassembly-and-npm).
