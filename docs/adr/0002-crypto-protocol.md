# ADR-0002: Cryptographic protocol (key schedule, nonces, binding)

Status: accepted for M3; central review required for any change. No custom primitives: libsodium (Argon2id, XChaCha20-Poly1305-IETF, crypto_kdf, randombytes) and official BLAKE3.

## Key schedule
1. `salt` = 16 random bytes (CSPRNG), fresh per archive.
2. `master` = Argon2id13(password, salt, opslimit, memlimit) → 32 bytes. Parameters are stored in the header and bounded on parse: ops 1..20, mem 8 MiB..2 GiB (rejects resource-exhaustion archives *before* running the KDF). Defaults: ops 3, mem 256 MiB.
3. Subkeys via `crypto_kdf_derive_from_key` (context `"VANTA001"`), 32 bytes each: id 1 = manifest, id 2 = chunks, id 3 = footer. The master key is wiped right after derivation.
Because a fresh salt gives a fresh master key per archive, (key, nonce) pairs cannot collide across archives.

## Nonces (XChaCha20, 24 bytes)
`nonce = nonce_prefix(16 random bytes, per archive, stored in header) ‖ LE64(counter)`.
- Chunks: counter = chunk sequence number (0,1,2,…) under the chunk key.
- Manifest and footer use their own subkeys with counter 0, so no (key, nonce) pair is shared across roles.
- The writer assigns sequence numbers monotonically; the reader requires sequence == expected position (detects reorder/duplicate/missing). Counters are limited to < 2^63.

## Associated data
- `header_digest` = BLAKE3(serialized header bytes). Every AEAD operation includes it → header tampering fails authentication of everything.
- Chunk AD = `header_digest ‖ LE64(sequence) ‖ LE32(original_size)`; the sizes are therefore authenticated before decompression.
- Manifest AD = `header_digest ‖ "MANIFEST"`; footer AD = `header_digest ‖ "FOOTER"`.
- Footer plaintext contains chunk count and BLAKE3 of the encrypted manifest, so truncation / chunk removal is detected.

## Unencrypted mode
No confidentiality or authenticity against an attacker; BLAKE3 hashes detect accidental corruption only. `inspect` must say so.

## Non-goals
Password stored nowhere; no key files in 0.x; multi-recipient is post-1.0 (container reserves feature flags).
