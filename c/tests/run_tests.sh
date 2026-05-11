#!/bin/bash
# run_tests.sh — build and run all ipickl-c tests
#
# Usage:
#   cd ~/linwrk/bpickl/ipickl/ipickl-c
#   bash run_tests.sh
#
# ipickl project — MIT Licence — G. Eckersley

set -euo pipefail

PASS=0
FAIL=0
ERRORS=()

# ---- Colours (suppress if not a terminal) ----
if [ -t 1 ]; then
    GRN='\033[0;32m'; RED='\033[0;31m'; YLW='\033[0;33m'; RST='\033[0m'
else
    GRN=''; RED=''; YLW=''; RST=''
fi

pass() { echo -e "${GRN}  PASS${RST}  $1"; PASS=$((PASS+1)); }
fail() { echo -e "${RED}  FAIL${RST}  $1"; FAIL=$((FAIL+1)); ERRORS+=("$1"); }
info() { echo -e "${YLW}  ----${RST}  $1"; }

# ---- Helper: compile and run a binary ----
build_and_run() {
    local name="$1"; shift
    local bin="$1";  shift
    # remaining args are source files

    info "Building $name"
    if gcc -Wall -Wextra -o "$bin" "$@" 2>/tmp/ipickl_build_err; then
        if ./"$bin" > /tmp/ipickl_run_out 2>&1; then
            pass "$name"
            return 0
        else
            fail "$name (runtime)"
            echo "    Output:"
            sed 's/^/      /' /tmp/ipickl_run_out
            return 1
        fi
    else
        fail "$name (build)"
        echo "    Build errors:"
        sed 's/^/      /' /tmp/ipickl_build_err
        return 1
    fi
}

# ---- Helper: run without building ----
run_only() {
    local name="$1"; shift
    if "$@" > /tmp/ipickl_run_out 2>&1; then
        pass "$name"
    else
        fail "$name"
        echo "    Output:"
        sed 's/^/      /' /tmp/ipickl_run_out
    fi
}

# =========================================================================
echo ""
echo "ipickl test suite"
echo "================="

# ---- 1. bigint tests ----
echo ""
echo "[ bigint ]"
build_and_run \
    "bigint compile+test" \
    "./testbigint_bin" \
    testbigint.c bigint.c || true

# ---- 2. ipickl round-trip tests ----
echo ""
echo "[ ipickl round-trip ]"
build_and_run \
    "ipickl round-trip compile+test" \
    "./test_ipickl_bin" \
    test_ipickl.c ipickl.c bigint.c || true

# ---- 3. ipickl_str tests (build smoke test — checks it links) ----
echo ""
echo "[ ipickl_str ]"
if gcc -Wall -Wextra -o ./test_str_bin \
       test_str.c ipickl.c ipickl_str.c bigint.c \
       2>/tmp/ipickl_build_err; then
    # run and check output contains expected strings
    ./test_str_bin > /tmp/ipickl_str_out 2>&1
    if grep -q '\*None\*' /tmp/ipickl_str_out && \
       grep -q '"hello world"' /tmp/ipickl_str_out && \
       grep -q 'cmd.*shift_dr' /tmp/ipickl_str_out; then
        pass "ipickl_str compile+output"
    else
        fail "ipickl_str output mismatch"
        cat /tmp/ipickl_str_out
    fi
else
    fail "ipickl_str build"
    cat /tmp/ipickl_build_err
fi

# ---- 4. Python self-check ----
echo ""
echo "[ Python ipickl ]"
if command -v python3 &>/dev/null; then
    # find ipickl.py — try local, then installed package
    IPICKL_PY=""
    for p in ipickl.py ../ipickl/ipickl.py; do
        [ -f "$p" ] && IPICKL_PY="$p" && break
    done

    if python3 -c "import ipickl" 2>/dev/null; then
        info "Using installed ipickl package"
        PYCHECK_CMD="python3 -c \"
import ipickl, sys
from fractions import Fraction
tests = [0, 1, -1, 123456789, '', 'hello', [], [1,2,3], {}, {'a':1}, Fraction(1,2), None]
for v in tests:
    enc = ipickl.encode(v)
    dec = ipickl.decode(enc)
    assert dec == v, f'mismatch: {v!r} -> {dec!r}'
print('Python self-check: all passed')
\""
    elif [ -n "$IPICKL_PY" ]; then
        info "Using $IPICKL_PY"
        PYCHECK_CMD="python3 -c \"
import sys; sys.path.insert(0, '$(dirname $IPICKL_PY)')
import ipickl
from fractions import Fraction
tests = [0, 1, -1, 123456789, '', 'hello', [], [1,2,3], {}, {'a':1}, Fraction(1,2), None]
for v in tests:
    enc = ipickl.encode(v)
    dec = ipickl.decode(enc)
    assert dec == v, f'mismatch: {v!r} -> {dec!r}'
print('Python self-check: all passed')
\""
    else
        fail "ipickl.py not found (pip install ipickl or copy ipickl.py here)"
        PYCHECK_CMD=""
    fi

    if [ -n "$PYCHECK_CMD" ]; then
        if eval "$PYCHECK_CMD" > /tmp/ipickl_py_out 2>&1; then
            pass "Python ipickl self-check"
        else
            fail "Python ipickl self-check"
            cat /tmp/ipickl_py_out
        fi
    fi
else
    info "python3 not found — skipping Python tests"
fi

# ---- 5. Cross-check: Python encode <-> C decode ----
echo ""
echo "[ Python <-> C cross-check ]"
if [ -f "test_crosscheck.py" ] && command -v python3 &>/dev/null; then
    # Build the C helper
    if gcc -Wall -Wextra -o ./test_crosscheck_c \
           test_crosscheck_c.c ipickl.c bigint.c \
           2>/tmp/ipickl_build_err; then
        if python3 test_crosscheck.py > /tmp/ipickl_cross_out 2>&1; then
            # Extract result line
            RESULT=$(grep "Results:" /tmp/ipickl_cross_out || echo "unknown")
            pass "Python<->C cross-check ($RESULT)"
        else
            fail "Python<->C cross-check"
            tail -5 /tmp/ipickl_cross_out
        fi
    else
        fail "cross-check C binary build"
        cat /tmp/ipickl_build_err
    fi
else
    info "test_crosscheck.py or python3 not found — skipping cross-check"
fi

# ---- Summary ----
echo ""
echo "================="
TOTAL=$((PASS+FAIL))
if [ $FAIL -eq 0 ]; then
    echo -e "${GRN}All $TOTAL tests passed ✔${RST}"
else
    echo -e "${RED}$FAIL/$TOTAL tests FAILED${RST}"
    for e in "${ERRORS[@]}"; do
        echo "  - $e"
    done
fi
echo ""

# ---- Cleanup binaries ----
rm -f ./testbigint_bin ./test_ipickl_bin ./test_str_bin ./test_crosscheck_c

exit $FAIL
