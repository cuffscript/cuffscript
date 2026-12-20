# `formatter/`

`cufffmt`, the source formatter: it rewrites the whitespace of CuffScript source in the house style and proves each result
against the engine's parser before writing it.

```sh
./formatter/build.sh         # Linux, macOS  ->  formatter/cufffmt
formatter\build.bat          # Windows       ->  formatter\cufffmt.exe
python3 formatter/tests/run.py formatter/cufffmt     # its tests
```

| File | What it holds |
| :--- | :--- |
| `Layout.h` | Reading the source into rows with the engine's scanning functions, and the rules for indentation and spaces. |
| `Verify.h` | The checks a result must pass before it is written. |
| `main.cpp` | The command line: options, files, rewriting in place. |
| `tests/` | `run.py` and the expected results in `cases/`. |

`wasm/bindings.cpp` uses `Layout.h` and `Verify.h` for the npm package's `cuffFormat`. Using `cufffmt`, its style rules
and its checks are described in the [`cufffmt` reference](../docs/reference/cufffmt.md); its tests in
[Testing](../docs/contributing/testing.md#the-formatter-suite).
