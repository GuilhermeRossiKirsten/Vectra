// Transforma dados originais em payload de chunk e vice-versa.
//
//   encode: dados originais -> comprimir -> cifrar (ou acrescentar checksum) -> payload
//   decode: payload -> autenticar e decifrar (ou conferir checksum) -> descomprimir -> dados
//   originais
//
// A ordem do decode é uma regra de segurança: o descompressor é um código complexo, então nunca
// recebe dados cuja autenticidade não tenha sido confirmada.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "vanta/compression/compressor.hpp"
#include "vanta/crypto/aead.hpp"
#include "vanta/format/chunk.hpp"

namespace vanta::detail {

class ChunkCodec {
 public:
  // `cipher` nulo significa arquivo sem criptografia. O ponteiro não é dono da cifra, que precisa
  // continuar existindo enquanto este objeto for usado.
  ChunkCodec(std::unique_ptr<Compressor> compressor, const crypto::AeadCipher* cipher);

  [[nodiscard]] Result<std::vector<std::byte>> encode(
      std::uint64_t sequence, std::span<const std::byte> original_data) const;

  [[nodiscard]] Result<std::vector<std::byte>> decode(const format::ChunkHeader& chunk_header,
                                                      std::span<const std::byte> payload) const;

 private:
  std::unique_ptr<Compressor> compressor_;
  const crypto::AeadCipher* cipher_;
};

}  // namespace vanta::detail
