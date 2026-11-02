# ADR-0001: Toolchain, error model, manifest placement

- **Toolchain**: GCC 13 primary. Clang 18 builds with `-stdlib=libc++` (libstdc++ 13 lacks `std::expected` under Clang 18); used for libFuzzer.
- **Errors**: `std::expected<T, vanta::Error>`; no exceptions in the public API.
- **Manifest placement**: the encrypted manifest is written *after* the chunks and located via the footer (deviates from spec §5.2, which puts its offset in the header). Reason: append-only streaming with sizes known only at the end. Confirmed by the project owner.
- See `docs/architecture/implementation-plan.md` for ADR-004..009 (key schedule, nonces, extraction, concurrency), still to be finalized in M3/M4.
