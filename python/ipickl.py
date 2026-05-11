#! /usr/bin/python3
"""
ipickl.py — reference implementation

Representation levels (Option A):
  - rep4: program data (Python values)
  - rep3: structural integer sequence (Stage-1 representation)
  - rep2: varint integers (intermediate while decoding/encoding Stage-2)
  - rep1: units (w-bit symbols, w >= 4). In this implementation w = 8 so units are bytes.

Stages (actions):
  - Stage-1: rep4 -> rep3 (structural encoding/decoding)
  - Stage-2: rep3 -> rep1 (varint/unit transport)
  - Stage-0: optional framing/streaming over rep1 (not implemented here).

This file implements:
  - Stage-1: encode_stage1(value) / decode_stage1(int_stream)
  - Stage-2: encode_stage2_units(int_stream, width=8) / decode_stage2_units(units, width=8)
  - High-level convenience: encode(pyobj, width=8) / decode(data, width=8)
"""

from fractions import Fraction as bruch


# Debug helper ----------------------------------------------------------
def pd(*p):
    # print(*p)
    pass


# Stage-1 tags (rep3 structural integers) -------------------------------
T_POS_INT   = 1
T_NEG_INT   = 2
T_SEQ       = 3
T_STR       = 4
T_DICT      = 8
T_NONE      = 9
T_FRAC_NEG  = 13
T_FRAC_POS  = 15


# Stage-1 utility: guarded blocks inside rep3 ---------------------------
def encode_guarded(ints):
    """
    Encode a guarded block in rep3:
      body -> [guard] body... [guard]
    where guard = sum(body) + 1
    """
    g = sum(ints) + 1
    return [g] + ints + [g]


def decode_guarded(stream, pos):
    """
    Decode a guarded block from a rep3 stream starting at pos.
    Returns (body_list, new_pos).
    """
    if pos >= len(stream):
        raise ValueError("decode_guarded: missing leading guard")

    guard = stream[pos]
    pos += 1
    body = []
    acc = 0

    while True:
        if pos >= len(stream):
            raise ValueError("decode_guarded: missing trailing guard")

        x = stream[pos]

        if x == guard:
            if acc + 1 != guard:
                raise ValueError("decode_guarded: guard mismatch")
            return body, pos + 1

        body.append(x)
        acc += x
        pos += 1


# Stage-1 encoding: rep4 -> rep3 ----------------------------------------
def encode_int_value(n):
    if n == 0:
        return [T_POS_INT, 0]
    elif n > 0:
        return [T_POS_INT, n]
    else:
        return [T_NEG_INT, -n]


def encode_fraction(p, q):
    if q <= 0:
        raise ValueError("encode_fraction: denominator must be > 0")
    if p >= 0:
        return [T_FRAC_POS, p, q]
    else:
        return [T_FRAC_NEG, -p, q]


def encode_none():
    return [T_NONE]


def encode_string(s):
    # rep4 string -> rep3 tag + guarded block of codepoints
    cps = [ord(ch) for ch in s]
    return [T_STR] + encode_guarded(cps)


def encode_sequence(xs):
    # rep4 list/tuple -> rep3 sequence tag + guarded concatenation of element encodings
    body = []
    for x in xs:
        body.extend(encode_value(x))
    return [T_SEQ] + encode_guarded(body)


def encode_dict(d):
    # rep4 dict -> rep3 dict tag + guarded key/value encodings
    body = []
    for k, v in d.items():
        body.extend(encode_value(k))
        body.extend(encode_value(v))
    return [T_DICT] + encode_guarded(body)


def encode_value(x):
    """
    Stage-1 structural encoding: rep4 (Python value) -> rep3 (integer list).
    """
    if x is None:
        return encode_none()
    elif isinstance(x, bool):
        # encoded as 0/1 integer (no separate bool tag)
        return encode_int_value(1 if x else 0)
    elif isinstance(x, int):
        return encode_int_value(x)
    elif isinstance(x, float):
        raise TypeError("ipickl Stage-1: floats unsupported; use Fraction")
    elif isinstance(x, str):
        return encode_string(x)
    elif isinstance(x, (list, tuple)):
        return encode_sequence(list(x))
    elif isinstance(x, dict):
        return encode_dict(x)
    elif hasattr(x, "numerator") and hasattr(x, "denominator"):
        return encode_fraction(x.numerator, x.denominator)
    else:
        raise TypeError(f"ipickl cannot encode type {type(x)}")


# Stage-1 decoding: rep3 -> rep4 ----------------------------------------
def decode_value(stream, pos):
    """
    Decode a single Stage-1 value from rep3 starting at pos.
    Returns (value, new_pos).
    """
    if pos >= len(stream):
        raise ValueError("decode_value: truncated")

    tag = stream[pos]
    pos += 1

    if tag == T_POS_INT:
        val = stream[pos]; pos += 1
        return val, pos

    elif tag == T_NEG_INT:
        val = stream[pos]; pos += 1
        return -val, pos

    elif tag == T_NONE:
        return None, pos

    elif tag == T_STR:
        body, pos = decode_guarded(stream, pos)
        return "".join(chr(cp) for cp in body), pos

    elif tag == T_SEQ:
        body, pos = decode_guarded(stream, pos)
        xs = []
        i = 0
        while i < len(body):
            v, nxt = decode_value(body, i)
            xs.append(v)
            i = nxt
        return xs, pos

    elif tag == T_DICT:
        body, pos = decode_guarded(stream, pos)
        d = {}
        i = 0
        while i < len(body):
            k, nxt = decode_value(body, i)
            v, nxt2 = decode_value(body, nxt)
            d[k] = v
            i = nxt2
        return d, pos

    elif tag == T_FRAC_POS:
        p = stream[pos]; q = stream[pos+1]; pos += 2
        return bruch(p, q), pos

    elif tag == T_FRAC_NEG:
        p = stream[pos]; q = stream[pos+1]; pos += 2
        return -bruch(p, q), pos

    else:
        raise ValueError(f"decode_value: unknown tag {tag}")




# IMPORTANT:
#   Top-level rep3 has NO extra guard.
#   Only inner structures (STR/SEQ/DICT) use encode_guarded/decode_guarded.
#   Packet boundaries are a Stage-0 concern, not Stage-1.

def encode_stage1(value):
    """
    Stage-1 (rep4 -> rep3): structural encoding with NO extra top-level guard.
    """
    return encode_value(value)


def decode_stage1(stream):
    """
    Stage-1 (rep3 -> rep4): decode a single value from the entire rep3 stream.
    """
    v, pos = decode_value(stream, 0)
    if pos != len(stream):
        raise ValueError("decode_stage1: extra data after top-level value")
    return v


# Stage-2 varints over rep1 units ---------------------------------------
def _encode_single_int_to_units(n, width):
    """
    Encode a non-negative integer n as a varint over rep1 units of bit-width 'width'.
    rep2 is the conceptual level of these integers; here we operate directly from rep3.
    """
    if n < 0:
        raise ValueError("varint: negative integers not supported")
    if width < 4:
        raise ValueError("varint: width must be >= 4 bits")

    if n == 0:
        return [0]

    units = []
    payload_bits = width - 1
    mask = (1 << payload_bits) - 1
    cont = 1 << payload_bits

    while n:
        chunk = n & mask
        n >>= payload_bits
        if n:
            units.append(chunk | cont)
        else:
            units.append(chunk)
    return units


def _decode_single_int_from_units(units, pos, width):
    """
    Decode a varint from rep1 units[ pos ... ] -> (integer, new_pos).
    """
    if width < 4:
        raise ValueError("varint: width must be >= 4 bits")

    payload_bits = width - 1
    mask = (1 << payload_bits) - 1
    cont = 1 << payload_bits

    value = 0
    shift = 0

    while True:
        if pos >= len(units):
            raise ValueError("varint decode: truncated")

        u = units[pos]
        pos += 1

        value |= (u & mask) << shift
        shift += payload_bits

        if not (u & cont):
            return value, pos


def encode_stage2_units(ints, width=8):
    """
    Stage-2 (rep3 -> rep1): encode a list of integers as a sequence of units (w=width).
    """
    units = []
    for n in ints:
        units.extend(_encode_single_int_to_units(n, width))
    return units


def decode_stage2_units(units, width=8):
    """
    Stage-2 (rep1 -> rep3): decode units into the integer sequence (rep3).
    """
    res = []
    pos = 0
    while pos < len(units):
        n, pos = _decode_single_int_from_units(units, pos, width)
        res.append(n)
    return res


# Convenience: rep3 <-> bytes (rep1 with width=8) -----------------------
def encode_to_bytes(int_stream):
    """
    Shortcut: rep3 -> rep1 as 8-bit bytes (Python bytes object).
    """
    return bytes(encode_stage2_units(int_stream, width=8))


def decode_from_bytes(b):
    """
    Shortcut: rep1 (8-bit bytes) -> rep3 integer sequence.
    """
    return decode_stage2_units(list(b), width=8)


# High-level API: rep4 <-> rep1 (bytes) ---------------------------------
def encode(pyobj, width=8):
    """
    High-level encoding: rep4 -> rep1.

    For width == 8:
        returns a bytes object (rep1 as bytes).
    For width != 8:
        returns a list of units (rep1 as integer units of given width).
    """
    rep3 = encode_stage1(pyobj)

    if width == 8:
        return encode_to_bytes(rep3)
    else:
        return encode_stage2_units(rep3, width)


def decode(data, width=8):
    """
    High-level decoding: rep1 -> rep4.

    For width == 8:
        'data' should be a bytes object.
    For width != 8:
        'data' should be a list of units.
    """
    if width == 8:
        rep3 = decode_from_bytes(data)
    else:
        rep3 = decode_stage2_units(data, width)

    return decode_stage1(rep3)

class UnitStreamDecoder:
    """
    Stage-2 streaming helper: rep1 units -> rep3 integers incrementally.

    - width: bit-width of each unit (w >= 4). Here we normally use w = 8 (bytes).
    - start_stream()/reset(): clear state before a new message.
    - accept_unit(u): feed one unit; returns True if accepted, raises on malformed input.

    This class does NOT try to guess packet/message boundaries.
    It only converts a stream of rep1 units into rep3 integers (varints).
    You decide when a packet is complete (e.g. at WebSocket message boundary),
    then pass `decoder.int_buffer` to decode_stage1().
    """

    def __init__(self, width=8):
        if width < 4:
            raise ValueError("UnitStreamDecoder: width must be >= 4 bits")
        self.width = width
        self.payload_bits = width - 1
        self.mask = (1 << self.payload_bits) - 1
        self.cont_bit = 1 << self.payload_bits
        self.reset()

    def reset(self):
        """Reset decoder state for a new message (rep1 stream -> rep3 integers)."""
        self.partial = 0   # current rep2 integer being accumulated
        self.shift = 0
        self.int_buffer = []  # accumulated rep3 integers

    def start_stream(self):
        """Alias for reset(), matches your terminology."""
        self.reset()

    def accept_unit(self, u):
        """
        Accept a single rep1 unit (e.g. a byte 0..255 when width=8).

        Returns:
            True if the unit was accepted and state updated.

        Raises:
            ValueError if the unit is out of range or the stream is malformed.
        """
        if not isinstance(u, int):
            raise TypeError("accept_unit expects an int unit")
        if u < 0 or u >= (1 << self.width):
            raise ValueError(f"unit {u} out of range for width={self.width}")

        # Accumulate into current varint (rep2 integer)
        self.partial |= (u & self.mask) << self.shift
        self.shift += self.payload_bits

        # If continuation bit is set, varint not finished yet
        if u & self.cont_bit:
            return True

        # Varint finished: emit integer at rep3 level
        self.int_buffer.append(self.partial)
        self.partial = 0
        self.shift = 0
        return True


# Self-test harness ------------------------------------------------------
def _run_self_tests():
    print("ipickl self-test: Stage-1 and Stage-2 round-trips")

    test_values = [
        0, 1, -1,
        123456789, -987654321,
        True, False,
        bruch(1, 2), bruch(-1, 2), bruch(-1, -2),
        "",
        "hello",
        "hé𝄞",
        [],
        [1, 2, 3],
        ["a", "b", "c"],
        [bruch(1,3), bruch(-2,5)],
        {},
        {"msg": "hello", "nums": [1,2,3]},
        {"nested":{"a":10,"b":[20,30]}, "none":None},
        [7,1033,3],
    ]

    for idx, v in enumerate(test_values):
        print(f"\n=== Test {idx} ===")
        print("Original:", repr(v))

        # Stage-1 round-trip (rep4 <-> rep3)
        rep3 = encode_stage1(v)
        v1 = decode_stage1(rep3)
        assert v1 == v

        # Stage-2 round-trip (rep3 <-> rep1 as bytes)
        units = encode_stage2_units(rep3, width=8)
        rep3_back = decode_stage2_units(units, width=8)
        assert rep3_back == rep3

        # High-level round-trip (rep4 <-> rep1)
        encoded = encode(v)
        decoded = decode(encoded)
        assert decoded == v

        print("OK ✔")

    print("\nAll tests passed ✔")


if __name__ == "__main__":
    _run_self_tests()

