#!/bin/sh
# Executes each test with detector preloaded and compares the line
# "LEAK SUMMARY:" from stderr with "// EXPECT:" from source
#
# Usage: run_tests.sh <lib.so> <binaries_dir> [test_name]
#   REPEAT=N run_tests.sh ... repeats each test N times (useful in concurrency)
#
# Read lines from each tests/<name>.c:
#   // EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
#   // ARGS: 1          (optional)

set -u

LIB=${1:?usage: run_tests.sh <lib.so> <binaries_dir> [test]}
BIN_DIR=${2:?usage: run_tests.sh <lib.so> <binaries_dir> [test]}
ONLY=${3:-}
REPEAT=${REPEAT:-1}
TIMEOUT=${TIMEOUT:-60}
SRC_DIR=tests
LOG_DIR=$(dirname "$BIN_DIR")/test-logs

# Coloured only if output is a terminal
if [ -t 1 ]; then
  GREEN=$(printf '\033[32m'); RED=$(printf '\033[31m'); RESET=$(printf '\033[0m')
else
  GREEN=; RED=; RESET=
fi

# LD_PRELOAD needs an absolute route
case $LIB in /*) ;; *) LIB=$(pwd)/$LIB ;; esac
[ -f "$LIB" ] || { echo "lib doesn't exist: $LIB" >&2; exit 2; }

mkdir -p "$LOG_DIR"
passed=0
failed=0

fail() { # $1 = nombre, $2 = motivo
  printf '%sFAIL%s %s: %s\n' "$RED" "$RESET" "$1" "$2"
  printf '     logs: %s/%s.{out,err}\n' "$LOG_DIR" "$1"
  failed=$((failed + 1))
}

for bin in "$BIN_DIR"/*; do
  [ -x "$bin" ] || continue
  name=$(basename "$bin")
  [ -n "$ONLY" ] && [ "$name" != "$ONLY" ] && continue

  src="$SRC_DIR/$name.c"
  expect=$(sed -n 's|^// EXPECT: *||p' "$src" 2>/dev/null | head -n 1)
  args=$(sed -n 's|^// ARGS: *||p' "$src" 2>/dev/null | head -n 1)

  if [ -z "$expect" ]; then
    fail "$name" "no '// EXPECT:' line in $src"
    continue
  fi

  i=1
  while [ "$i" -le "$REPEAT" ]; do
    out="$LOG_DIR/$name.out"
    err="$LOG_DIR/$name.err"

    # $args without "" on purpose: separated into various arguments
    # shellcheck disable=SC2086
    LD_PRELOAD="$LIB" timeout "$TIMEOUT" "$bin" $args >"$out" 2>"$err"
    code=$?

    run=""
    [ "$REPEAT" -gt 1 ] && run=" (run $i/$REPEAT)"

    if [ "$code" -eq 124 ]; then
      fail "$name$run" "timeout after ${TIMEOUT}s (deadlock?)"
      break
    elif [ "$code" -gt 128 ]; then
      fail "$name$run" "killed by SIG$(kill -l $((code - 128)))"
      break
    elif [ "$code" -ne 0 ]; then
      fail "$name$run" "exit code $code: $(tail -n 1 "$out")"
      break
    fi

    got=$(sed -n 's|^LEAK SUMMARY: *||p' "$err" | tail -n 1)
    if [ -z "$got" ]; then
      fail "$name$run" "no 'LEAK SUMMARY:' in stderr (did the destructor run?)"
      break
    elif [ "$got" != "$expect" ]; then
      fail "$name$run" "summary mismatch"
      printf '     expected: %s\n     got:      %s\n' "$expect" "$got"
      break
    fi

    i=$((i + 1))
  done

  # Only counts as PASS if passed all repetitions
  [ "$i" -gt "$REPEAT" ] && {
    printf '%sPASS%s %s\n' "$GREEN" "$RESET" "$name"
    passed=$((passed + 1))
  }
done

total=$((passed + failed))
printf '\n%d/%d passed\n' "$passed" "$total"
[ "$failed" -eq 0 ]
