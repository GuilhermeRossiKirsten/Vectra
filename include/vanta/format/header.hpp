// Header: os primeiros 64 bytes de todo arquivo .vanta.
//
// Fica sem cifrar porque contém o necessário para começar a abri-lo (salt, custo do Argon2id). Não
// guarda nada sobre o conteúdo. O hash dele entra em todas as operações AEAD, então alterar
// qualquer byte do header invalida o arquivo inteiro.
//
// Layout byte a byte: docs/format/vanta-format-v1.md
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/compression/compressor.hpp"
#include "vanta/core/error.hpp"
#include "vanta/crypto/aead.hpp"
#include "vanta/crypto/hash.hpp"
#include "vanta/crypto/kdf.hpp"

namespace vanta::format {

inline constexpr std::array<char, 6> kMagic{'V', 'A', 'N', 'T', 'A', '\0'};
inline constexpr std::size_t kHeaderSize = 64;
inline constexpr std::uint16_t kFormatVersion = 1;

inline constexpr std::uint32_t kFlagEncrypted = 1u << 0;
inline constexpr std::uint32_t kKnownFlags = kFlagEncrypted;

enum class KdfAlgorithm : std::uint8_t { None = 0, Argon2id = 1 };

struct Header {
  std::uint32_t flags = 0;
  CompressionAlgorithm compression = CompressionAlgorithm::Zstandard;
  EncryptionAlgorithm encryption = EncryptionAlgorithm::None;
  KdfAlgorithm kdf = KdfAlgorithm::None;
  crypto::KdfParams kdf_params{0, 0};
  std::array<std::byte, crypto::kSaltSize> salt{};
  std::array<std::byte, crypto::kNoncePrefixSize> nonce_prefix{};
  std::uint32_t chunk_size = 0;

  [[nodiscard]] bool encrypted() const noexcept { return (flags & kFlagEncrypted) != 0; }
};

[[nodiscard]] Result<std::array<std::byte, kHeaderSize>> serialize(const Header& header);

// Só aceita um header perfeito: tamanho, magic, versão e ids conhecidos, campos de criptografia
// coerentes entre si e tamanhos dentro dos limites.
[[nodiscard]] Result<Header> parse_header(std::span<const std::byte> bytes);

// Hash do header gravado, amarrado a todas as operações AEAD do arquivo (ADR-0002).
[[nodiscard]] crypto::Digest header_digest(
    std::span<const std::byte, kHeaderSize> header_bytes) noexcept;

}  // namespace vanta::format
