#!/usr/bin/env bash
# Builds cuffc, cuffsh and cufffmt and runs every test suite (docs/contributing/testing.md).
#   bash run_all_tests.sh [engine] [coverage] [shell] [formatter] [sandbox] [patterns] [libraries] [check] [reference] [depth] [docs] [macos]      # no name: all of them
# PYTHON names the Python to use; without it, .venv/bin/python when it exists, then python3.
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

ALL="engine coverage shell formatter sandbox patterns libraries check reference depth docs macos"
WANTED="${*:-$ALL}"
for name in $WANTED; do
    case " $ALL " in
    *" $name "*) ;;
    *)
        echo "unknown suite '$name' (the suites are: $ALL)" >&2
        exit 2
        ;;
    esac
done

if [ -z "${PYTHON:-}" ]; then
    if [ -x .venv/bin/python ]; then PYTHON="$PWD/.venv/bin/python"; else PYTHON=python3; fi
fi
export PYTHON
command -v "$PYTHON" >/dev/null 2>&1 || { echo "$PYTHON not found (set PYTHON to a Python 3 interpreter)" >&2; exit 2; }

echo "== build =="
{ make && bash cli/build.sh && bash formatter/build.sh; } || { echo "the build failed, so nothing was tested" >&2; exit 1; }

run_one() {
    case "$1" in
    engine) bash tests/run.sh ;;
    coverage) "$PYTHON" tests/coverage.py ;;
    shell)
        "$PYTHON" -c "import pyte, wcwidth" 2>/dev/null || {
            echo "missing Python packages. Install them with:"
            echo "    $PYTHON -m pip install -r cli/tests/requirements.txt"
            return 77
        }
        bash cli/tests/run_tests.sh
        ;;
    formatter) "$PYTHON" formatter/tests/run.py formatter/cufffmt ;;
    sandbox) "$PYTHON" tests/sandbox_fuzz.py ./cuffc ;;
    patterns) "$PYTHON" tests/regex_fuzz.py ./cuffc ;;
    libraries) "$PYTHON" tests/library_fuzz.py ./cuffc ;;
    check) "$PYTHON" tests/check_fuzz.py ./cuffc ;;
    reference) "$PYTHON" tests/reference_fuzz.py ./cuffc ;;
    depth) "$PYTHON" tests/depth.py ./cuffc ;;
    docs) "$PYTHON" tools/docs.py check --require-binaries ;;
    macos) "$PYTHON" tests/macos/compile.py ;;
    esac
}

RESULTS=""
FAILED=0
for name in $WANTED; do
    echo
    echo "==== $name ===="
    start=$SECONDS
    run_one "$name"
    status=$?
    case $status in
    0) word=ok ;;
    77) word=SKIPPED ;;
    *)
        word=FAILED
        FAILED=1
        ;;
    esac
    RESULTS="$RESULTS$(printf '%-10s %-8s %5d s' "$name" "$word" $((SECONDS - start)))
"
done

echo
echo "==== results ===="
printf '%s' "$RESULTS"
exit $FAILED
