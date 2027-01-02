#!/usr/bin/env bash

set -uo pipefail
shopt -s nullglob
cd "$(dirname "$0")/.."

# CUFFC, CXX and UNIT_FLAGS let a sanitizer build or another compiler be tested, e.g.
#   CUFFC=./cuffc-asan UNIT_FLAGS="-O1 -g -fsanitize=address,undefined" tests/run.sh
BIN=${CUFFC:-./cuffc}
CXX=${CXX:-g++}
UNIT_FLAGS=${UNIT_FLAGS:--O2}
# How many unit tests are compiled at the same time. Each takes up to 2 GB with a sanitizer, so no more than four by itself.
UNIT_JOBS=${UNIT_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)}
if [ "$UNIT_JOBS" -gt 4 ]; then
    UNIT_JOBS=4
fi
PASS=0
FAIL=0

# EXCLUDED_DLC names the libraries the binary was built without, e.g.
#   make -B EXCLUDE_DLC="network hardware" && EXCLUDED_DLC="network hardware" tests/run.sh
# A test that stops because one of them is unknown (`use DLC:<name>` is E5-004, or a flag that only it reads is not an
# option) is counted as left out, not failed; every other test must pass as in the full build. The unit tests that
# name one of them are not built.
EXCLUDED=${EXCLUDED_DLC:-}
DLC_NAMES=$(sed -n 's/^DLC_NAMES = //p' engine/dlc/libraries.txt | tr -d '\r') # the libraries that can be left out
if [ -z "$DLC_NAMES" ]; then
    echo "could not read the DLC_NAMES line of engine/dlc/libraries.txt" >&2
    exit 1
fi
LEFT_OUT=0
for d in $EXCLUDED; do
    case " $DLC_NAMES " in
    *" $d "*) UNIT_FLAGS="$UNIT_FLAGS -DCUFF_EXCLUDE_DLC_$(printf '%s' "$d" | tr '[:lower:]' '[:upper:]')" ;;
    *)
        echo "EXCLUDED_DLC cannot name $d (those that can be left out are: $DLC_NAMES)" >&2
        exit 1
        ;;
    esac
done

# The flags that only one library reads (engine/EngineOptionsCli.h).
dlc_flags() {
    case "$1" in
    network) echo "--no-network --allow-private-network" ;;
    filesystem) echo "--no-filesystem" ;;
    hardware) echo "--hardware" ;;
    esac
}

# Whether a test's output says that it stopped at a library left out of the build.
left_out() {
    local d flag
    for d in $EXCLUDED; do
        if grep -qF "unknown DLC library 'DLC:$d'" <<<"$1"; then
            return 0
        fi
        for flag in $(dlc_flags "$d"); do
            if grep -qF "unknown option '$flag'" <<<"$1"; then
                return 0
            fi
        done
    done
    return 1
}

# macOS has no `timeout` unless coreutils is installed (as `gtimeout`); without either, run unbounded.
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT_CMD=timeout
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT_CMD=gtimeout
else
    TIMEOUT_CMD=
fi

with_timeout() {
    local seconds="$1"
    shift
    if [ -n "$TIMEOUT_CMD" ]; then
        "$TIMEOUT_CMD" "$seconds" "$@"
    else
        "$@"
    fi
}

check_bin() {
    if [ ! -x "$BIN" ]; then
        echo "cuffc not found -- run 'make' first" >&2
        exit 1
    fi
}

run_success_case() {
    local cuff="$1"
    local expected="${cuff%.cuff}.expected"
    local actual
    # shellcheck disable=SC2046
    actual=$(with_timeout 10 "$BIN" $(cat "${cuff%.cuff}.args" 2>/dev/null) "$cuff" 2>&1)
    local code=$?
    if [ $code -ne 0 ] && left_out "$actual"; then
        LEFT_OUT=$((LEFT_OUT + 1))
        return
    fi
    if [ $code -ne 0 ]; then
        echo "FAIL (exit $code): $cuff"
        echo "$actual"
        FAIL=$((FAIL + 1))
        return
    fi
    if [ ! -f "$expected" ]; then
        echo "FAIL (no $expected to compare with): $cuff"
        FAIL=$((FAIL + 1))
        return
    fi
    if [ "$actual" != "$(cat "$expected")" ] && left_out "$actual"; then
        LEFT_OUT=$((LEFT_OUT + 1))
        return
    fi
    if [ "$actual" != "$(cat "$expected")" ]; then
        echo "FAIL (output mismatch): $cuff"
        diff <(echo "$actual") "$expected"
        FAIL=$((FAIL + 1))
        return
    fi
    PASS=$((PASS + 1))
}

# Every one runs twice: the second time without the check before the run, which finds many of these mistakes first.
run_error_case() {
    run_error_case_with "$1"
    run_error_case_with "$1" --no-check
}

# .expected_code holds how it ends: the code of the first error reported (`E4-006`, and the exit status is then 1), or
# `exit 5` for a program that ends itself.
FIRST_ERROR=$'\n''ERROR: \[(E[0-9]-[0-9]+)\]'
run_error_case_with() {
    local cuff="$1"
    local expected_code_file="${cuff%.cuff}.expected_code"
    local args_file="${cuff%.cuff}.args"
    local extra_args=()
    if [ -f "$args_file" ]; then
        # shellcheck disable=SC2207
        extra_args=($(cat "$args_file"))
    fi
    extra_args+=("${@:2}")
    local actual
    if [ "${#extra_args[@]}" -gt 0 ]; then
        actual=$(with_timeout 10 "$BIN" "${extra_args[@]}" "$cuff" 2>&1)
    else
        actual=$(with_timeout 10 "$BIN" "$cuff" 2>&1)
    fi
    local ended="exit $?" expected
    if [ "$ended" = "exit 1" ] && [[ $'\n'"$actual" =~ $FIRST_ERROR ]]; then
        ended=${BASH_REMATCH[1]}
    fi
    expected=$(tr -d '\r' 2>/dev/null <"$expected_code_file")
    if [ "$ended" = "$expected" ]; then
        PASS=$((PASS + 1))
    elif left_out "$actual"; then
        LEFT_OUT=$((LEFT_OUT + 1))
    else
        echo "FAIL (expected ${expected:-a code in $expected_code_file}, got $ended): $cuff ${*:2}"
        echo "$actual"
        FAIL=$((FAIL + 1))
    fi
}

check_bin

# A binary that still has a library named in EXCLUDED_DLC would pass every test without showing anything.
for d in $EXCLUDED; do
    if ! grep -qF "unknown DLC library 'DLC:$d'" <<<"$(printf 'use DLC:%s\n' "$d" | "$BIN" 2>&1)"; then
        echo "$BIN still has DLC:$d: build it with EXCLUDE_DLC first" >&2
        exit 1
    fi
done

echo "== tests/unit (C++ unit tests) =="
UNIT_DIR=$(mktemp -d "${TMPDIR:-/tmp}/cuff_unit.XXXXXX")
trap 'rm -rf "$UNIT_DIR"' EXIT
SOURCES=()
for src in tests/unit/*.cpp; do
    skip=
    for d in $EXCLUDED; do
        if grep -qF "DLC:$d" "$src"; then
            skip=$d
        fi
    done
    if [ -n "$skip" ]; then
        echo "  $(basename "$src"): left out (DLC:$skip)"
        LEFT_OUT=$((LEFT_OUT + 1))
        continue
    fi
    SOURCES+=("$src")
done
# All are compiled first, and then run one after the other: a test that measures time has the machine for itself.
export UNIT_DIR CXX UNIT_FLAGS
# shellcheck disable=SC2016
printf '%s\n' "${SOURCES[@]}" | xargs -P "$UNIT_JOBS" -n 1 sh -c '
    bin="$UNIT_DIR/$(basename "${1%.cpp}")"
    "$CXX" -std=c++17 -Wall -Wextra -pthread $UNIT_FLAGS -I. "$1" -o "$bin" 2>"$bin.log" || rm -f "$bin"' sh
for src in "${SOURCES[@]}"; do
    bin="$UNIT_DIR/$(basename "${src%.cpp}")"
    if [ ! -x "$bin" ]; then
        echo "FAIL (build): $src"
        cat "$bin.log"
        FAIL=$((FAIL + 1))
        continue
    fi
    if out=$(with_timeout 60 "$bin" 2>&1); then
        grep '^SKIP' <<<"$out" | sed "s/^/  $(basename "$src"): /"
        echo "  $(basename "$src"): $(echo "$out" | tail -1)"
        PASS=$((PASS + 1))
    else
        echo "FAIL: $src"
        echo "$out"
        FAIL=$((FAIL + 1))
    fi
done

echo "== tests/cases (output diff) =="
while IFS= read -r f; do
    run_success_case "$f"
done < <(find tests/cases -name '*.cuff' ! -path '*/fixtures/*' | LC_ALL=C sort)

echo "== tests/errors (error code check) =="
while IFS= read -r f; do
    run_error_case "$f"
done < <(find tests/errors -name '*.cuff' ! -path '*/fixtures/*' | LC_ALL=C sort)

echo "== examples (output diff) =="
for f in examples/[0-9]*.cuff; do
    run_success_case "$f"
done

echo "== examples/error_cases (error code check) =="
for f in examples/error_cases/*.cuff; do
    run_error_case "$f"
done

echo "== cuffc command line =="
# The same cases as in tests/run.ps1.
# cli_case NAME EXPECTED_STATUS EXPECTED_TEXT ARGS... : stdin is empty unless CLI_STDIN is set.
cli_case() {
    local name="$1" want_code="$2" want_text="$3"
    shift 3
    local actual code
    actual=$(printf '%s' "${CLI_STDIN:-}" | with_timeout 10 "$BIN" "$@" 2>&1)
    code=$?
    if [ "$code" -ne "$want_code" ] || ! grep -qF -- "$want_text" <<<"$actual"; then
        echo "FAIL (cuffc command line): $name: exit $code, wanted $want_code and '$want_text'"
        echo "$actual"
        FAIL=$((FAIL + 1))
        return
    fi
    PASS=$((PASS + 1))
}
CLI_DIR=$(mktemp -d "${TMPDIR:-/tmp}/cuff_cli.XXXXXX")
trap 'rm -rf "$UNIT_DIR" "$CLI_DIR"' EXIT
mkdir "$CLI_DIR/한글 폴더"
printf 'print("ok")\n' >"$CLI_DIR/한글 폴더/스크립트.cuff"
printf 'print(args())\nexit(length(args()))\n' >"$CLI_DIR/args.cuff"
printf 'print([input(), input()])\n' >"$CLI_DIR/input.cuff"
cli_case "a folder is not a script" 1 "Cannot open file '$CLI_DIR'" "$CLI_DIR"
cli_case "a file that is not there" 1 "Cannot open file '$CLI_DIR/none.cuff'" "$CLI_DIR/none.cuff"
cli_case "an empty file name" 1 "Cannot open file ''" ""
cli_case "a name with Korean and a space" 0 "ok" "$CLI_DIR/한글 폴더/스크립트.cuff"
printf 'str NAME = "imported"\n' >"$CLI_DIR/한글 폴더/module.cuff"
printf 'use module from "./한글 폴더"\nprint(module.NAME)\n' >"$CLI_DIR/use.cuff"
cli_case "a module in a folder with a Korean name and a space" 0 "imported" "$CLI_DIR/use.cuff"
cli_case "the syntax tree of a variable of a module" 0 "Module(module)" --ast "$CLI_DIR/use.cuff"
printf 'number level = 4\nuse back from .\n' >"$CLI_DIR/한글 폴더/main.cuff"
printf 'use main from .\nprint("level", main.level)\n' >"$CLI_DIR/한글 폴더/back.cuff"
cli_case "a module that uses the program" 0 "level 4" "$CLI_DIR/한글 폴더/main.cuff"
cli_case "the bytecode of a variable of a module" 0 "; main.level" --bytecode "$CLI_DIR/한글 폴더/main.cuff"
cli_case "a file name after --" 0 "ok" -- "$CLI_DIR/한글 폴더/스크립트.cuff"
CLI_STDIN='print("from stdin")' cli_case "the script from stdin (-)" 0 "from stdin" -
cli_case "an unknown option" 2 "unknown option '--nope'" --nope
cli_case "arguments after the script, and exit()" 3 '["a b", "--nope", "한글"]' "$CLI_DIR/args.cuff" "a b" --nope 한글
CLI_STDIN='print(args())' cli_case "arguments after - (stdin)" 0 '["x"]' - x
CLI_STDIN=$'abc\ndef\n' cli_case "input() reads stdin as it was sent" 0 '["abc", "def"]' "$CLI_DIR/input.cuff"
case " $EXCLUDED " in
*" filesystem "*) ;;
*)
    printf 'use DLC:filesystem\nprint(file_read("%s"))\n' "$CLI_DIR/args.cuff" >"$CLI_DIR/한글 폴더/read.cuff"
    cli_case "a file outside the script's folder" 1 "E5-008" "$CLI_DIR/한글 폴더/read.cuff"
    cli_case "--allow-read, given twice" 0 "print(args())" --allow-read "$CLI_DIR/한글 폴더" --allow-read "$CLI_DIR/args.cuff" "$CLI_DIR/한글 폴더/read.cuff"
    # The system gives the size of such a file as 0 and as 4096, whatever is in it.
    for f in /proc/version /sys/kernel/mm/transparent_hugepage/enabled; do
        if [ -r "$f" ]; then
            printf 'use DLC:filesystem\nprint(file_read("%s"))\n' "$f" >"$CLI_DIR/system.cuff"
            cli_case "a file of the system ($f)" 0 "$(cat "$f")" --allow-read "$f" "$CLI_DIR/system.cuff"
        fi
    done
    cli_case "--allow-read of what is not there" 2 "there is no file or folder" --allow-read "$CLI_DIR/none" "$CLI_DIR/args.cuff"
    cli_case "--allow-write without a path" 2 "--allow-write requires a value" --allow-write
    ;;
esac

echo ""
if [ -n "$EXCLUDED" ]; then
    echo "$PASS passed, $FAIL failed, $LEFT_OUT left out (built without: $EXCLUDED)"
else
    echo "$PASS passed, $FAIL failed"
fi
[ "$FAIL" -eq 0 ]
