// Derivação de chaves: transforma a senha do usuário nas chaves que cifram o arquivo.
//
// Passo 1: Argon2id(senha, salt) produz a chave mestra. O Argon2id é lento e consome muita memória
// de
//          propósito, para tornar caro testar milhões de senhas.
// Passo 2: a chave mestra gera uma subchave independente para cada finalidade. Assim, um mesmo par
//          (chave, nonce) nunca é usado em dois papéis diferentes.
//
// O protocolo completo está em docs/adr/0002-crypto-protocol.md.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "vanta/core/error.hpp"
#include "vanta/crypto/secure.hpp"

namespace vanta::crypto {

inline constexpr std::size_t kSaltSize = 16;
inline constexpr std::size_t kKeySize = 32;

// Custo do Argon2id. Esses valores ficam gravados no header, pois são necessários para abrir o
// arquivo.
struct KdfParams {
  std::uint32_t opslimit = 3;                   // número de passadas pela memória
  std::uint64_t memlimit_bytes = 256ull << 20;  // memória usada (padrão: 256 MiB)
};

// Limites aceitos. O máximo impede que um arquivo malicioso force a vítima a gastar memória e tempo
// sem limite; o mínimo impede arquivos com proteção fraca demais.
inline constexpr std::uint32_t kMinOps = 1;
inline constexpr std::uint32_t kMaxOps = 20;
inline constexpr std::uint64_t kMinMem = 8ull << 20;  // 8 MiB
inline constexpr std::uint64_t kMaxMem = 2ull << 30;  // 2 GiB

// Precisa ser chamada para qualquer parâmetro lido de um arquivo, antes de executar o Argon2id.
[[nodiscard]] Result<void> validate(const KdfParams& params);

// Executa o Argon2id. Senhas vazias e parâmetros fora dos limites são recusados.
[[nodiscard]] Result<SecureBytes> derive_master_key(std::string_view password,
                                                    std::span<const std::byte, kSaltSize> salt,
                                                    const KdfParams& params);

// Os números fazem parte do formato: mudá-los tornaria ilegíveis os arquivos existentes.
enum class KeyPurpose : std::uint64_t { Manifest = 1, Chunks = 2, Footer = 3 };

[[nodiscard]] Result<SecureBytes> derive_subkey(const SecureBytes& master_key, KeyPurpose purpose);

}  // namespace vanta::crypto
