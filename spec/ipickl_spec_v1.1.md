# ipickl Specification (Version 1.1)

## 1. Representation Levels (Option A)

ipickl uses a layered representation model. Each layer is a distinct data form, not an action.

| Rep Level | Name                 | Meaning |
|----------|----------------------|---------|
| **rep4** | Program Data         | High-level values (Python/JS objects). |
| **rep3** | Structural Integers  | Stage-1 output: tags, magnitudes, codepoints, and guarded blocks. **No top-level guard.** |
| **rep2** | Varint Integers      | Intermediate integers produced during Stage-2 decoding (each varint → one integer). |
| **rep1** | Units                | Raw w-bit symbols (w ≥ 4). Reference implementation uses w = 8 (bytes). |

---

## 2. Stages (Actions)

Each Stage transforms between representation levels.

| Stage     | Mapping         | Description |
|-----------|----------------|-------------|
| **Stage-1** | rep4 ⇄ rep3     | Structural encoding/decoding. Converts program data into integer-tagged structure. No top-level guard. |
| **Stage-2** | rep3 ⇄ rep1     | Varint/unit transport encoding. Each integer encoded as a variable-length group of units (w ≥ 4 bits). |
| **Stage-0** | (Optional)      | Incremental rep1 ingestion (streaming). Does *not* define packet boundaries or structure. |

---

## 3. Structural Guards and Top-Level Rule

### 3.1 Definition of GUARD integer

For any **guarded structure** (string, list, dictionary), the guard integer **G** is:

G = 1 + Σ Bᵢ

Where:

- Bᵢ are the rep3 integers comprising the structure body  
- k = number of body integers  
- The sum uses fully expanded rep3 integers (not rep2 or rep1)

### 3.2 Structural layout

```
TAG   GUARD   B1  B2  …  Bk   GUARD
```

Properties:

- GUARD = 1 if body is empty  
- Trailing GUARD must match leading GUARD  
- Mismatch = structural error  

### 3.3 Top-level rule

The top-level value is **not** enclosed in a guard block.

This ensures:

- Deterministic decoding  
- Compatibility with JavaScript implementation  
- Avoidance of unintended framing semantics  

---

## 4. Packet Boundaries

ipickl **does not define** packet/message boundaries.

Transport layer defines boundaries:

- WebSocket message = one ipickl packet  
- File = one ipickl packet  
- TCP/serial streams must provide boundaries externally  

ipickl stays transport-agnostic.

---

## 5. Canonical High-Level Interfaces

### 5.1 Encoding (rep4 → rep1)

```python
ipickl.encode(value, width=8) → rep1
```

Internally:

1. Stage‑1: rep4 → rep3  
2. Stage‑2: rep3 → rep1  

Output (width=8) is `bytes`.

---

## 5.2 Decoding (rep1 → rep4)

### (A) One-shot decoding

```python
value = ipickl.decode(rep1_data, width=8)
```

Equivalent:

```python
rep3 = decode_stage2_units(rep1_units, width)
value = decode_stage1(rep3)
```

---

### (B) Streaming decoding (optional)

Used when rep1 units arrive in fragments:

```python
decoder = ipickl.UnitStreamDecoder(width=8)
decoder.start_stream()

for unit in incoming_units:
    decoder.accept_unit(unit)
```

At packet boundary:

```python
rep3 = decoder.int_buffer[:]
value = decode_stage1(rep3)
decoder.start_stream()
```

Streaming:

- Operates only at Stage‑2  
- Does *not* infer packet boundaries  
- Purely incremental varint decoding  

---

## 6. Stage‑2 Varint Encoding / Decoding (rep3 ↔ rep1)

### 6.1 For w‑bit units (w ≥ 4)

- High bit = continuation  
- Low w‑1 bits = payload  

Definitions:

```
CONT = 1 << (w - 1)
MASK = CONT - 1
```

### 6.2 Encoding

While value remains:

```
u = (value & MASK) | CONT
value >>= (w - 1)
```

Final unit:

```
u = value & MASK
```

### 6.3 Decoding

```
acc = 0
shift = 0
```

For each unit u:

```
acc |= (u & MASK) << shift
if (u & CONT) == 0:
    emit acc
    acc = 0
    shift = 0
else:
    shift += (w - 1)
```

---

## 7. Example (w = 8)

Encode rep3 integer **300**.

300 = 0b1 0010 1100

7‑bit groups (LSB first):

- 44  
- 18  
- 1  

Emit:

```
0xAC   # 44 | 0x80
0x92   # 18 | 0x80
0x01   # final
```

Final rep1:

```
[172, 146, 1]
```

---

## 8. Structural Guarantees

1. Stage‑1 always consumes exactly one full top-level value  
2. rep3 is self‑delimiting via guard symmetry  
3. Stage‑2 varints are independent and incremental  
4. Streaming preserves semantics  
5. No top-level guard ⇒ no framing ambiguity  

---

## 9. Reference Implementations

### Python (`ipickl.py`)

- encode_stage1 / decode_stage1  
- encode_stage2_units / decode_stage2_units  
- encode / decode  
- UnitStreamDecoder  

### JavaScript (`ipickl.js`)  
Semantically identical.

---

## 10. Philosophy

Minimalist protocol:

- No framing  
- No length fields  
- No dependencies  
- No packet semantics  
- Perfect parity across languages  

---

## 11. Future Extensions

Valid future additions include:

- New tags  
- Typed arrays  
- Binary blobs  
- Metadata blocks  

All must preserve Stage‑1 rules.

---

**End of ipickl Specification v1.1**
