// Guarda uma senha enquanto ela é digitada e usada.
//
// Usa memória protegida da libsodium, com tamanho fixo. Um std::string realocaria ao crescer e
// deixaria para trás cópias da senha que ninguém apagaria. Aqui a memória nunca muda de lugar e é
// zerada ao final.
#pragma once

#include <cstddef>
#include <string_view>

#include "vanta/crypto/secure.hpp"

namespace vanta::cli {

class SecretBuffer {
 public:
  static constexpr std::size_t kCapacity = 1024;

  SecretBuffer() : memory_(kCapacity) {}

  // Devolve false se a senha já ocupa toda a capacidade.
  bool append(char byte);

  // Remove o último caractere, que pode ter vários bytes em UTF-8.
  void remove_last_character();

  void clear();

  [[nodiscard]] bool empty() const { return size_ == 0; }
  [[nodiscard]] std::string_view view() const;

  // Comparação em tempo constante.
  [[nodiscard]] bool equals(const SecretBuffer& other) const;

 private:
  crypto::SecureBytes memory_;
  std::size_t size_ = 0;
};

}  // namespace vanta::cli
