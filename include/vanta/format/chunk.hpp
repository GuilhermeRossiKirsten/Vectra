// Chunk: o pedaço de um arquivo depois de comprimido e cifrado.
//
// Em disco, cada chunk é um ChunkHeader de 16 bytes seguido de `stored_size` bytes de payload:
//   - com criptografia:   AEAD(dados comprimidos), que já inclui a tag de autenticação;
//   - sem criptografia:   dados comprimidos ‖ BLAKE3(dados comprimidos).
//
// O checksum do modo sem criptografia detecta corrupção acidental, mas não protege de um atacante,
// que poderia recalculá-lo.
//
// O nonce não é gravado: ele é calculado a partir de `sequence` (ADR-0002).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/core/error.hpp"
#include "vanta/format/header.hpp"

namespace vanta::format {

inline constexpr std::size_t kChunkHeaderSize = 16;
inline constexpr std::size_t kPlainChunkChecksumSize = crypto::kDigestSize;

struct ChunkHeader {
  std::uint64_t sequence = 0;       // posição do chunk no arquivo .vanta: 0, 1, 2...
  std::uint32_t original_size = 0;  // tamanho antes de comprimir
  std::uint32_t stored_size = 0;    // tamanho do payload em disco
};

// Maior payload válido. Dados incompressíveis crescem um pouco ao serem "comprimidos", por isso o
// limite é maior que o tamanho do chunk.
[[nodiscard]] std::uint64_t max_stored_size(std::uint32_t chunk_size) noexcept;

[[nodiscard]] std::array<std::byte, kChunkHeaderSize> serialize(const ChunkHeader& chunk_header);

// `expected_sequence` é a posição que o leitor espera neste ponto. Exigir que coincida faz um chunk
// ausente, duplicado ou fora de ordem falhar logo aqui.
[[nodiscard]] Result<ChunkHeader> parse_chunk_header(std::span<const std::byte> bytes,
                                                     const Header& header,
                                                     std::uint64_t expected_sequence);

}  // namespace vanta::format
