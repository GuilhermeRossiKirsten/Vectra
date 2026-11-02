// Criptografia autenticada (AEAD) com XChaCha20-Poly1305.
//
// "Autenticada" significa que a cifra faz duas coisas ao mesmo tempo:
//   - sigilo: sem a chave, ninguém lê o conteúdo;
//   - autenticidade: uma tag de 16 bytes prova que nada foi alterado. Se um único bit mudar, abrir
//     os dados falha, e nenhum byte não verificado chega a quem chamou.
//
// Dois conceitos usados aqui:
//   - Nonce: valor que nunca pode se repetir com a mesma chave. Se repetir, o sigilo é quebrado.
//   - Dados associados: não são cifrados, mas entram na tag. Servem para "amarrar" os dados a um
//     contexto. Um chunk copiado para outra posição, por exemplo, falha ao ser aberto.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "vanta/core/error.hpp"
#include "vanta/crypto/hash.hpp"
#include "vanta/crypto/kdf.hpp"
#include "vanta/crypto/secure.hpp"

namespace vanta {

// Os valores numéricos são gravados no header do arquivo. Nunca os altere.
enum class EncryptionAlgorithm : std::uint8_t { None = 0, XChaCha20Poly1305 = 1 };

namespace crypto {

inline constexpr std::size_t kNoncePrefixSize = 16;
inline constexpr std::size_t kNonceSize = 24;
inline constexpr std::size_t kTagSize = 16;
inline constexpr std::uint64_t kMaxCounter = 1ull << 63;

// Cifra ligada a um único arquivo .vanta, seguindo o ADR-0002:
//   nonce            = prefixo aleatório do arquivo ‖ contador (8 bytes, little-endian)
//   dados associados = hash do header ‖ `associated_data` recebido na chamada
// Como o hash do header entra em toda operação, alterar o header invalida todo o arquivo.
class AeadCipher {
 public:
  AeadCipher(SecureBytes key, std::array<std::byte, kNoncePrefixSize> nonce_prefix,
             const Digest& header_digest);

  // Devolve os dados cifrados seguidos da tag de 16 bytes. Quem chama garante que o contador nunca
  // se repete para esta chave: é ele que torna o nonce único.
  [[nodiscard]] Result<std::vector<std::byte>> seal(std::uint64_t counter,
                                                    std::span<const std::byte> associated_data,
                                                    std::span<const std::byte> plaintext) const;

  // Verifica a tag e decifra. Qualquer divergência resulta em ErrorCode::AuthenticationFailed.
  [[nodiscard]] Result<std::vector<std::byte>> open(std::uint64_t counter,
                                                    std::span<const std::byte> associated_data,
                                                    std::span<const std::byte> ciphertext) const;

 private:
  SecureBytes key_;
  std::array<std::byte, kNoncePrefixSize> nonce_prefix_;
  Digest header_digest_;
};

// Dados associados de um chunk: sequência (8 bytes) ‖ tamanho original (4 bytes). Isso autentica a
// posição e o tamanho do chunk antes de qualquer descompressão.
[[nodiscard]] std::array<std::byte, 12> chunk_associated_data(std::uint64_t sequence,
                                                              std::uint32_t original_size);

}  // namespace crypto
}  // namespace vanta
