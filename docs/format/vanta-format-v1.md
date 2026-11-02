# VANTA container format v1

All integers little-endian. Parsers reject unknown values, nonzero reserved bytes, out-of-range sizes and trailing bytes.

```
Header(64) ‖ Chunk records ‖ Manifest blob ‖ Footer blob ‖ Tail(8)
```

## Header (64 bytes)
| Off | Size | Field |
|---|---|---|
| 0 | 6 | magic `VANTA\0` |
| 6 | 2 | version = 1 |
| 8 | 4 | flags (bit0 = encrypted; others must be 0) |
| 12 | 1 | compression (0 none, 1 zstd, 2 lz4) |
| 13 | 1 | encryption (0 none, 1 XChaCha20-Poly1305) |
| 14 | 1 | kdf (0 none, 1 Argon2id) |
| 15 | 1 | reserved = 0 |
| 16 | 4 | Argon2id opslimit (1..20; 0 if unencrypted) |
| 20 | 8 | Argon2id memory bytes (8 MiB..2 GiB; 0 if unencrypted) |
| 28 | 16 | salt (zero if unencrypted) |
| 44 | 16 | nonce prefix (zero if unencrypted) |
| 60 | 4 | chunk size (4 KiB..64 MiB) |

`header_digest = BLAKE3(header)` is bound as AEAD associated data to every encrypted element (ADR-0002).

## Chunk record
`ChunkHeader(16) = LE64 sequence ‖ LE32 original_size ‖ LE32 stored_size`, then `stored_size` payload bytes.
Sequence must equal the record's index (0,1,2…). `0 < original_size <= chunk_size`. Files never share chunks; empty files have zero chunks.
Payload: encrypted = AEAD(compressed) (ciphertext‖16-byte tag, nonce derived from sequence, AD = header_digest‖LE64 seq‖LE32 original_size); unencrypted = compressed‖BLAKE3(compressed).
The spec's per-chunk "nonce" field is deliberately not stored (derived; ADR-0002) so it cannot be inconsistent.

## Manifest blob
Plain manifest: `LE64 count`, then per entry: `u8 type(0 file,1 dir) ‖ u16 path_len ‖ path ‖ u64 original_size ‖ u64 stored_size ‖ u64 first_chunk ‖ u64 chunk_count ‖ u32 mode(<=0777) ‖ i64 mtime ‖ 32B BLAKE3(content)`.
Paths: relative `/`-separated, well-formed UTF-8 (overlong forms, surrogates and values above U+10FFFF are rejected); no empty/`.`/`..` components, no control chars, `\ : * ? " < > |`, no Windows device names, no trailing dot/space, ≤255 per component, ≤4096 total. `mtime` must lie between −2,000,000,000 and 15,000,000,000 (about 1906 to 2445); pack clamps values outside this range. Duplicates (case-insensitive) rejected. Chunk ranges are contiguous from 0 in entry order.
Stored encrypted with the manifest key (counter 0, AD = header_digest‖"MANIFEST"). Symlinks are not representable in v1.

## Footer blob and tail
Footer body (64): `chunk_count ‖ total_original_size ‖ manifest_offset ‖ manifest_size ‖ BLAKE3(manifest blob)`.
Encrypted: AEAD with footer key (AD = header_digest‖"FOOTER") → 80 bytes. Unencrypted: body‖BLAKE3(body) → 96 bytes.
Tail (8): `LE32 footer_blob_size ‖ "VEND"`; unauthenticated locator, size must match the header mode.
`validate_layout` requires the manifest to end exactly where the footer starts and the chunk region size to equal Σ(stored_size)+16·chunks.

## Unencrypted mode
Detects accidental corruption only; offers no protection against a malicious modifier.
