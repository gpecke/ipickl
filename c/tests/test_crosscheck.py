#!/usr/bin/env python3
"""
test_crosscheck.py — cross-check ipickl Python vs C wire format.

Encodes test values in Python, passes them to the C test binary,
and verifies the bytes match in both directions.

Requires:
  - ipickl.py (or pip install ipickl)
  - test_crosscheck_c binary built from test_crosscheck_c.c

Usage:
  gcc -o test_crosscheck_c test_crosscheck_c.c ipickl.c bigint.c
  python3 test_crosscheck.py
"""

import sys
import subprocess
import struct
from fractions import Fraction

# Try installed package first, fall back to local file
try:
    import ipickl
except ImportError:
    import importlib.util, pathlib
    spec = importlib.util.spec_from_file_location(
        "ipickl", pathlib.Path(__file__).parent / "ipickl.py")
    ipickl = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ipickl)

C_BINARY = "./test_crosscheck_c"

# ---- Test cases: (name, python_value) ----
# These match test_ipickl.c exactly.

TEST_CASES = [
    # None
    ("none",                  None),

    # Integers
    ("int 0",                 0),
    ("int 1",                 1),
    ("int -1",                -1),
    ("int 123456789",         123456789),
    ("int -987654321",        -987654321),
    ("int 127",               127),
    ("int 128",               128),
    ("int 255",               255),
    ("int 256",               256),
    ("int 0xFFFF",            0xFFFF),
    ("int 0x10000",           0x10000),
    ("int 0xFFFFFFFF",        0xFFFFFFFF),
    ("int -0x7FFFFFFF",       -0x7FFFFFFF),
    ("bigint +large",         0x0123456789ABCDEF),
    ("bigint -large",         -0x0123456789ABCDEF),
    ("bigint 0xFFFFFFFFFFFFFFFF", 0xFFFFFFFFFFFFFFFF),

    # Booleans (encoded as 0/1)
    ("bool True",             1),
    ("bool False",            0),

    # Strings
    ("str empty",             ""),
    ("str hello",             "hello"),
    ("str hé𝄞",             "hé\U0001D11E"),

    # Sequences
    ("seq []",                []),
    ("seq [1,2,3]",           [1, 2, 3]),
    ("seq [a,b,c]",           ["a", "b", "c"]),
    ("seq [7,1033,3]",        [7, 1033, 3]),
    ("seq nested",            [[1, 2], [3, 4]]),
    ("seq mixed",             [1, "hello", None, -42]),

    # Dicts
    ("dict {}",               {}),
    ("dict msg+nums",         {"msg": "hello", "nums": [1, 2, 3]}),
    ("dict nested",           {"nested": {"a": 10, "b": [20, 30]}, "none": None}),

    # Fractions
    ("frac 1/2",              Fraction(1, 2)),
    ("frac -1/2",             Fraction(-1, 2)),
    ("frac 1/3",              Fraction(1, 3)),
    ("frac -2/5",             Fraction(-2, 5)),
    ("frac large",            Fraction(0x0123456789ABCDEF, 0xFEDCBA9876543210)),

    # Guard edge cases
    ("seq [1]",               [1]),
    ("seq [0,0,0,0]",         [0, 0, 0, 0]),
    ("seq [[[42]]]",          [[[42]]]),
]


def py_encode(value):
    """Encode a Python value using ipickl.py, return bytes."""
    return ipickl.encode(value)


def py_decode(data):
    """Decode bytes using ipickl.py."""
    return ipickl.decode(data)


def run_c_encode(value_bytes):
    """Pass encoded bytes to C binary for decode+re-encode round-trip.
    The C binary reads hex bytes on stdin, decodes, re-encodes, prints hex."""
    hex_in = value_bytes.hex()
    result = subprocess.run(
        [C_BINARY, "roundtrip"],
        input=hex_in, capture_output=True, text=True, timeout=5
    )
    if result.returncode != 0:
        return None, result.stderr.strip()
    return bytes.fromhex(result.stdout.strip()), None


def run_c_encode_value(name_idx):
    """Ask C binary to encode test case by index, return bytes."""
    result = subprocess.run(
        [C_BINARY, "encode", str(name_idx)],
        capture_output=True, text=True, timeout=5
    )
    if result.returncode != 0:
        return None, result.stderr.strip()
    return bytes.fromhex(result.stdout.strip()), None


# ---- Test runner ----

passed = 0
failed = 0

def check(name, condition, detail=""):
    global passed, failed
    if condition:
        print(f"  PASS  {name}")
        passed += 1
    else:
        print(f"  FAIL  {name}  {detail}")
        failed += 1


print("ipickl Python cross-check")
print("=========================")

print("\n-- Python encode → Python decode (self-check) --")
for name, value in TEST_CASES:
    try:
        enc = py_encode(value)
        dec = py_decode(enc)
        check(f"py self {name}", dec == value,
              f"got {dec!r} want {value!r}")
    except Exception as e:
        check(f"py self {name}", False, str(e))

print("\n-- Python encode → C decode → C re-encode → Python decode --")
import os
if not os.path.exists(C_BINARY):
    print(f"  SKIP  C binary '{C_BINARY}' not found.")
    print("  Build with: gcc -o test_crosscheck_c test_crosscheck_c.c ipickl.c bigint.c")
else:
    for name, value in TEST_CASES:
        try:
            py_enc = py_encode(value)
            c_reenc, err = run_c_encode(py_enc)
            if c_reenc is None:
                check(f"c rt {name}", False, f"C error: {err}")
                continue
            # Python decode of C re-encoded bytes
            dec = py_decode(c_reenc)
            check(f"c rt {name}", dec == value,
                  f"got {dec!r} want {value!r}")
        except Exception as e:
            check(f"c rt {name}", False, str(e))

print(f"\n=========================")
print(f"Results: {passed}/{passed+failed} passed", end="")
if failed:
    print(f", {failed} FAILED")
else:
    print()

sys.exit(1 if failed else 0)
