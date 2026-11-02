// Footer e tail: o final do arquivo .vanta, que diz onde encontrar o resto.
//
// Layout completo do arquivo:
//
//   Header (64) | Chunks... | Manifesto | Footer | Tail (8)
//
// O leitor abre o arquivo de trás para frente:
//   1. O tail, nos últimos 8 bytes, confirma que o arquivo termina onde deveria e dá o tamanho do
//   footer.
//   2. O footer, autenticado, guarda a posição e o hash do manifesto e o total de chunks.
//
// Se o arquivo for truncado, o tail não aparece no lugar certo. Se um chunk for removido, a
// contagem do footer não bate. O tail em si não é autenticado, mas seu conteúdo é conferido.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "vanta/core/error.hpp"
#include "vanta/crypto/aead.hpp"
#include "vanta/format/header.hpp"
#include "vanta/format/manifest.hpp"

namespace vanta::format {

inline constexpr std::size_t kTailSize = 8;
inline constexpr std::size_t kFooterBodySize = 64;
inline constexpr std::size_t kFooterBlobEncrypted = kFooterBodySize + crypto::kTagSize;
inline constexpr std::size_t kFooterBlobPlain = kFooterBodySize + crypto::kDigestSize;

struct Footer {
  std::uint64_t chunk_count = 0;
  std::uint64_t total_original_size = 0;
  std::uint64_t manifest_offset = 0;  // onde o manifesto começa no arquivo
  std::uint64_t manifest_size = 0;    // tamanho do manifesto como está gravado
  crypto::Digest manifest_hash{};     // BLAKE3 do manifesto como está gravado
};

// Tamanho do footer em disco, conforme o arquivo seja cifrado ou não.
[[nodiscard]] std::size_t footer_blob_size(const Header& header) noexcept;

[[nodiscard]] Result<std::vector<std::byte>> encode_footer(const Footer& footer,
                                                           const crypto::AeadCipher* cipher);
[[nodiscard]] Result<Footer> decode_footer(std::span<const std::byte> footer_blob,
                                           const crypto::AeadCipher* cipher);

[[nodiscard]] std::array<std::byte, kTailSize> encode_tail(std::uint32_t footer_size);

// Devolve o tamanho do footer, que precisa ser o que o header implica.
[[nodiscard]] Result<std::uint32_t> decode_tail(std::span<const std::byte> tail,
                                                const Header& header);

// Confere se o manifesto ocupa exatamente o espaço entre os chunks e o footer. Roda antes de alocar
// memória para o manifesto.
[[nodiscard]] Result<void> validate_manifest_location(const Footer& footer,
                                                      std::uint64_t footer_offset);

// Confere se header, footer, manifesto e tamanho do arquivo contam a mesma história. Assim, uma
// divergência é descoberta antes de qualquer extração.
[[nodiscard]] Result<void> validate_layout(const Header& header, const Footer& footer,
                                           const Manifest& manifest, std::uint64_t file_size);

}  // namespace vanta::format
