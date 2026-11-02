// BLAKE3: gera uma "impressão digital" de 32 bytes para qualquer quantidade de dados.
//
// Qualquer alteração na entrada produz um resultado completamente diferente. É assim que o VANTA
// confere a integridade do conteúdo de cada arquivo.
#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <span>

namespace vanta::crypto {

inline constexpr std::size_t kDigestSize = 32;
using Digest = std::array<std::byte, kDigestSize>;

// Calcula o hash de uma vez, quando todos os dados já estão na memória.
[[nodiscard]] Digest blake3(std::span<const std::byte> data) noexcept;

// Calcula o hash aos poucos, para arquivos grandes demais para a memória. O resultado é o mesmo que
// `blake3()` daria com todos os pedaços juntos.
class Blake3Hasher {
 public:
  Blake3Hasher();
  ~Blake3Hasher();
  Blake3Hasher(Blake3Hasher&&) noexcept;
  Blake3Hasher& operator=(Blake3Hasher&&) noexcept;

  void update(std::span<const std::byte> data) noexcept;
  [[nodiscard]] Digest finalize() const noexcept;

 private:
  // Guardado por ponteiro para que este header público não dependa do header C da biblioteca
  // BLAKE3.
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vanta::crypto
