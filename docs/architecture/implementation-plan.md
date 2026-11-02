# VANTA — Implementation Plan (draft v0)

## 1. Environment findings (2026-11-01)

| Item | State |
|---|---|
| Repo | Empty (single "Initial commit"; README.md deleted in working tree) |
| GCC | 13.3 — `std::expected` OK with `-std=c++23` |
| Clang | 18.1.3 — `std::expected` **not available** with libstdc++ 13 (concepts gate) |
| CMake / Ninja | 3.28.3 / 1.13 |
| libsodium | 1.0.18 dev installed (Argon2id, XChaCha20-Poly1305 available) |
| libzstd | 1.5.5 dev installed |
| liblz4 | runtime only; **dev headers missing** (apt install possible, sudo works) |
| GoogleTest / Benchmark / BLAKE3 | missing (network to GitHub works → FetchContent) |
| clang-tidy | missing (apt) |
| Hardware | 2 cores, 7 GB RAM → parallel speedup claims must be measured honestly |
| Superpowers skills | Not found among the available skills in this session |

## 2. Key architectural decisions (to be recorded as ADRs)

- **ADR-001 Toolchain**: GCC 13 is the primary compiler (CI matrix: GCC, MSVC; Clang once its stdlib has `std::expected`). Sanitizers via GCC/Clang presets.
- **ADR-002 Dependencies**: libsodium, zstd, lz4 via system packages/vcpkg-style `find_package`; GoogleTest, Benchmark, BLAKE3 (official C impl) via pinned FetchContent. BLAKE3 is not in libsodium (it ships BLAKE2b); using the official BLAKE3 library is consistent with the spec.
- **ADR-003 Error model**: `std::expected<T, vanta::Error>`; no exceptions across the public API. Worker threads convert exceptions into `Error`.
- **ADR-004 Key schedule**: Argon2id(password, salt) → master key; `crypto_kdf` (BLAKE2b-based, libsodium) derives independent subkeys (manifest key, chunk key, footer/header MAC key). Header is authenticated (bound as AEAD associated data).
- **ADR-005 Nonce scheme**: XChaCha20 192-bit nonce = 128-bit random per-archive prefix ‖ 64-bit chunk counter. Unique per key by construction; the counter is bound to chunk sequence, and sequence numbers are verified (detects reorder, duplicate, missing, truncation). Manifest and footer use distinct domain-separated subkeys.
- **ADR-006 Container layout**: little-endian, fixed-width fields, explicit limits (max chunk size, KDF memory/ops bounds, max file count, max manifest size, max decompressed size/ratio). Unencrypted mode (`--no-encryption`) still uses BLAKE3 per-chunk hashes + keyed-less footer hash for integrity only (documented as non-authenticated against an attacker).
- **ADR-007 Streaming write**: chunks stream out sequentially; the encrypted manifest is written **after** chunks (needs sizes), and the footer holds its offset/length. The header's "manifest offset" field in the spec is therefore patched/replaced by the footer pointer — **this deviates from spec §5.2 and needs your confirmation** (alternative: seek back and patch the header, which breaks pure-append streaming and non-seekable outputs).
- **ADR-008 Safe extraction**: extract to a temp dir in the destination's filesystem, verify every chunk and per-file hash, reject absolute/`..`/reserved-name paths and symlinks escaping the root, then atomic `rename` publish. Caveat: true atomicity only per-rename; a multi-file tree is published by renaming the whole temp dir.
- **ADR-009 Concurrency**: `std::jthread` pool, bounded MPMC queue, reorder buffer for ordered writing, memory budget = `threads × 2 × chunk_size`. Parallelism kept only if benchmarks show gains (2-core box limits this).

## 3. Module layout & agent ownership

| Owner | Paths |
|---|---|
| Coordinator (me) | root CMake, `include/vanta/core`, ADRs, integration, crypto protocol review |
| Core | `core/`, `io/` |
| Compression | `compression/` (zstd, lz4 adapters) |
| Crypto | `crypto/` (sodium wrappers, BLAKE3, secure memory) |
| Format | `format/` (header/manifest/chunk/footer) |
| Testing | `tests/`, fuzz harness, CI |

Parallel agents only start after M1 fixes the interfaces, with disjoint file ownership. Honest caveat: with a codebase this size and tightly coupled crypto/format, I expect to do M1–M4 mostly sequentially and use agents for M2/M3/test infra only.

## 4. Milestones and exit criteria

| M | Deliverable | Objective exit criteria |
|---|---|---|
| M1 | CMake presets, deps, `Error`/`Result`, logging, file I/O, GoogleTest, CI, ASan/UBSan presets | Clean configure+build on GCC; unit tests green; sanitizer preset green |
| M2 | Compressor interface, zstd + lz4 adapters, streaming | Round-trip tests incl. empty/incompressible/corrupt input; decompression-size limit enforced |
| M3 | libsodium wrappers: Argon2id, AEAD, KDF, CSPRNG, secure wipe | Known-answer tests; wrong key / tampered tag fail; params bounds tested |
| M4 | Header/manifest/chunk/footer serialization + defensive parser | Round-trip + malformed-input suite; libFuzzer target runs N minutes clean (needs Clang) |
| M5 | Archive manager: discovery, pack, read, safe extract | `extract(pack(x)) == x` incl. unicode, empty files, nesting; traversal/symlink tests |
| M6 | Streaming engine | Peak RSS bounded (measured) when packing a file >> RAM budget |
| M7 | Worker pool, bounded queues, ordered writer, cancellation | TSan clean; byte-identical output across thread counts; measured speedup reported |
| M8 | CLI (pack/extract/verify/list/inspect), no-echo password prompt, password-file | CLI integration tests; passwords never on argv |
| M9 | Security hardening | Full §13 security suite; fuzz + sanitizers clean |
| M10 | Benchmarks vs zstd/lz4/7z/age (where installed) | Reproducible scripts; hardware/flags recorded |
| M11 | Docs (format spec, API, security) | Docs build; example compiles |
| M12 | 1.0 | All §17 criteria checked; Windows build verified in CI |

## 5. Risks / open limitations

- No Windows machine here: Windows support is verifiable only via CI (MSVC) once a GitHub remote exists.
- Clang 18 can't build `std::expected` with this libstdc++; the fuzz and tidy builds use Clang with libc++ (decided, see ADR-0001).
- 2-core VM: parallel benchmarks will show limited scaling; reported as-is.
- "Atomic publication" of a directory tree is best-effort across filesystems.

## 6. Status

| Milestone | State |
|---|---|
| M1 Foundation | Done, except CI, which has never run on GitHub |
| Distribution (ADR-0006) | Workflows, packaging and Windows console layer written. Linux x86_64 verified locally; Windows verified with mingw and Wine; MSVC, macOS and arm64 pending the first CI run |
| M2 Compression | Done |
| M3 Cryptography | Done |
| M4 Container format | Done |
| M5 Archive manager | Done |
| M6 Streaming | Done |
| M7 Parallel processing | Not started |
| M8 CLI | Interactive interface done (ADR-0005); non-interactive commands, password file and flags pending |
| M9 to M12 | Not started |
