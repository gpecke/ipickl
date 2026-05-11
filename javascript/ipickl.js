setTimeout(() => console.log("ipickl.js LOADED — version 42 (delayed)"), 0);

///console.log("ipickl.js LOADED — version 4C2");

//
// ipickl.js — EXACT JavaScript port of your uploaded ipickl.py
// ----------------------------------------------------------------------
//  • All numeric values are integers or explicit fractions.
//  • Fractions use tags = 13 (neg) and 15 (pos), same as Python.
//  • Zero integers = POS_INT + zero magnitude (same as Python).
//  • Zero fractions = T_FRAC_POS with numerator = 0 (same as Python).
//  • Sequences (strings, lists, dict-entries) use GUARD framing:
//         [ guard ] <body integers> [ guard ]
//    where guard = sum(body) + 1
//  • Stage 2 varint encoding implemented exactly (unsigned).
//
// This is 100% interoperable with your uploaded ipickl.py.
//
"use strict";

// ----------------------------------------------------------------------
// Type tags (must match ipickl.py exactly)
// ----------------------------------------------------------------------

export const T_POS_INT   = 1;
export const T_NEG_INT   = 2;
export const T_SEQ       = 3;
export const T_STR       = 4;
export const T_DICT      = 8;
export const T_NONE      = 9;
export const T_FRAC_NEG  = 13;
export const T_FRAC_POS  = 15;

// ----------------------------------------------------------------------
// Fraction helper
// ----------------------------------------------------------------------

export function frac(num, den) {
    return { _ip_frac: true, num, den };
}
function isFraction(v) {
    return v && typeof v === "object" && v._ip_frac === true;
}

// ----------------------------------------------------------------------
// Stage 2: Varint (unsigned, LEB128-like)
// ----------------------------------------------------------------------

function encodeVarint(n) {
    if (!Number.isInteger(n) || n < 0) {
        throw new Error("encodeVarint expects non-negative integer");
    }
    const out = [];
    while (n >= 0x80) {
        out.push((n & 0x7F) | 0x80);
        n >>>= 7;
    }
    out.push(n);
    return out;
}

function decodeVarint(bytes, offset) {
    let result = 0;
    let shift = 0;
    let pos = offset;

    while (true) {
        const b = bytes[pos++];
        result |= ((b & 0x7F) << shift);
        if ((b & 0x80) === 0) break;
        shift += 7;
    }
    return [result, pos];
}

// ----------------------------------------------------------------------
// Stage 1: Encode core values (list-of-integers form)
// ----------------------------------------------------------------------

function encodeIntStage1(n) {
    if (n === 0) {
        // Python uses T_POS_INT with magnitude 0 for zero.
        return [T_POS_INT, 0];
    }
    if (n > 0) {
        return [T_POS_INT, n];
    } else {
        return [T_NEG_INT, -n];
    }
}

function encodeFractionStage1(f) {
    let { num, den } = f;
    if (!Number.isInteger(num) || !Number.isInteger(den) || den <= 0) {
        throw new Error("Fraction requires integer numerator and positive integer denominator");
    }
    if (num >= 0) {
        return [T_FRAC_POS, num, den];
    } else {
        return [T_FRAC_NEG, -num, den];
    }
}

function wrapGuarded(body) {
    // guard = sum(body) + 1
    let sum = 0;
    for (const x of body) sum += x;
    const g = sum + 1;
    return [g, ...body, g];
}

function encodeStringStage1(s) {
    // Convert to Unicode codepoints
    const cps = Array.from(s, ch => ch.codePointAt(0));
    return [T_STR, ...wrapGuarded(cps)];
}

function encodeListStage1(arr) {
    let body = [];
    for (const v of arr) {
        const enc = encodeValue(v);           // ✅ structural only
        body.push(...enc);
    }
    return [T_SEQ, ...wrapGuarded(body)];     // ✅ inner guarded block
}

function encodeDictStage1(d) {
    let body = [];
    for (const k of Object.keys(d)) {
        // keys are strings always
        const keyEnc = encodeValue(k);        // ✅ structural
        const valEnc = encodeValue(d[k]);     // ✅ structural
        body.push(...keyEnc, ...valEnc);
    }
    return [T_DICT, ...wrapGuarded(body)];    // ✅ inner guarded block
}


function encodeValue(v) {
    if (isFraction(v)) {
        return encodeFractionStage1(v);
    }

    if (typeof v === "number") {
        if (!Number.isInteger(v)) {
            throw new Error("Non-integer number passed; use frac(num,den) for rationals");
        }
        return encodeIntStage1(v);
    }

    if (typeof v === "string") {
        return encodeStringStage1(v);
    }

    if (v === null) {
        return [T_NONE];
    }

    if (Array.isArray(v)) {
        return encodeListStage1(v);
    }

    if (typeof v === "object") {
        return encodeDictStage1(v);
    }

    throw new Error("Unsupported value for ipickl: " + v);
}

function encodeStage1(v) {
    const body = encodeValue(v);  // ✅ structural only
    return wrapGuarded(body);     // ✅ single top-level guard
}
    
//    let body;
//    if (isFraction(v)) {
//        body = encodeFractionStage1(v);
//    } else if (typeof v === "number") {
//        body = encodeIntStage1(v);
//    } else if (typeof v === "string") {
//        body = encodeStringStage1(v);
//    } else if (Array.isArray(v)) {
//        body = encodeListStage1(v);
//    } else if (typeof v === "object" && v !== null) {
//        body = encodeDictStage1(v);
//    } else {
//        throw new Error("encodeStage1: unsupported type: " + v);
//    }
//
//    // ★★★ THIS IS THE FIX ★★★
//    return wrapGuarded(body);
//}
    


// ----------------------------------------------------------------------
// Stage 2: Encode the Stage1 integer list as varints
// ----------------------------------------------------------------------

export function encode(value) {
    const ints = encodeStage1(value);
    const out = [];
    for (const i of ints) {
        out.push(...encodeVarint(i));
    }
    return new Uint8Array(out).buffer;
}

// ----------------------------------------------------------------------
// Stage 2: Decode varints → integer list
// ----------------------------------------------------------------------

function decodeToIntegers(buffer) {
    const bytes = new Uint8Array(buffer);
    const out = [];
    let pos = 0;
    while (pos < bytes.length) {
        const [n, p2] = decodeVarint(bytes, pos);
        out.push(n);
        pos = p2;
    }
    return out;
}

// ----------------------------------------------------------------------
// Stage 1: Decode guarded lists, sequences, fractions, etc.
// ----------------------------------------------------------------------

function decodeStage1(ints, offset=0) {
    const tag = ints[offset++];
    switch (tag) {

        // ---- Integers ----
        case T_POS_INT: {
            const mag = ints[offset++];
            return [mag, offset];
        }
        case T_NEG_INT: {
            const mag = ints[offset++];
            return [-mag, offset];
        }

        // ---- Fractions ----
        case T_FRAC_POS: {
            const num = ints[offset++];
            const den = ints[offset++];
            return [frac(num, den), offset];
        }
        case T_FRAC_NEG: {
            const num = ints[offset++];
            const den = ints[offset++];
            return [frac(-num, den), offset];
        }

        // ---- None ----
        case T_NONE:
            return [null, offset];

        // ---- String ----
        case T_STR: {
            const [body, pos2] = decodeGuardedList(ints, offset);
            // body = list of codepoints
            const s = String.fromCodePoint(...body);
            return [s, pos2];
        }

        // ---- Sequence (list) ----
        case T_SEQ: {
            const [body, pos2] = decodeGuardedList(ints, offset);
            // body is a concatenation of sub-encodings
            const arr = [];
            let p = 0;
            while (p < body.length) {
                const [val, newp] = decodeStage1(body, p);
                arr.push(val);
                p = newp;
            }
            return [arr, pos2];
        }

        // ---- Dictionary ----
        case T_DICT: {
            const [body, pos2] = decodeGuardedList(ints, offset);
            let p = 0;
            const d = {};
            while (p < body.length) {
                const [key, p2] = decodeStage1(body, p);
                const [val, p3] = decodeStage1(body, p2);
                d[key] = val;
                p = p3;
            }
            return [d, pos2];
        }

        default:
            throw new Error("Unknown ipickl tag: " + tag);
    }
}

function decodeGuardedList(ints, offset) {
    const guard = ints[offset++];
    let sum = 0;
    const body = [];

    // read ints until we see a second copy of guard
    let pos = offset;
    while (true) {
        if (ints[pos] === guard && sum === guard - 1) {
            pos++;
            return [body, pos];
        }
        const v = ints[pos++];
        sum += v;
        body.push(v);
    }
}

// ----------------------------------------------------------------------
// Full decode (Stage 2 → Stage 1 → value)
// ----------------------------------------------------------------------

export function decode(buffer) {
    const ints = decodeToIntegers(buffer);
    const [value, pos] = decodeStage1(ints, 0);
    if (pos !== ints.length) {
        throw new Error("Trailing ints after decoding ipickl value");
    }
    return value;
}

