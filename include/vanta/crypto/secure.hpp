// Ferramentas básicas para lidar com segredos, sobre a biblioteca libsodium.
#pragma once

#include <cstddef>
#include <span>

namespace vanta::crypto {

// Inicializa a libsodium. Pode ser chamada várias vezes e de várias threads. As funções deste
// módulo já a chamam, então normalmente não é preciso chamá-la diretamente.
void init() noexcept;

// Preenche `destination` com bytes imprevisíveis vindos do gerador seguro do sistema operacional.
void random_bytes(std::span<std::byte> destination) noexcept;

// Compara em tempo constante: a duração não revela em qual byte surgiu a primeira diferença, o que
// impede um atacante de descobrir um valor secreto medindo o tempo das tentativas.
// Tamanhos diferentes contam como desiguais.
[[nodiscard]] bool ct_equal(std::span<const std::byte> first,
                            std::span<const std::byte> second) noexcept;

// Apaga a memória de um jeito que o compilador não pode remover como "otimização".
void wipe(std::span<std::byte> data) noexcept;

// Bloco de memória para chaves. Comparado a um vetor comum, ele:
//   - começa zerado;
//   - é apagado ao ser destruído;
//   - é protegido por páginas de guarda, e a libsodium pede ao sistema que não o envie para o swap.
// Pode ser movido, mas não copiado, para que não existam cópias soltas de uma chave.
class SecureBytes {
 public:
  SecureBytes() = default;
  explicit SecureBytes(std::size_t size);
  ~SecureBytes();
  SecureBytes(SecureBytes&& other) noexcept;
  SecureBytes& operator=(SecureBytes&& other) noexcept;
  SecureBytes(const SecureBytes&) = delete;
  SecureBytes& operator=(const SecureBytes&) = delete;

  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] std::span<std::byte> span() noexcept { return {data_, size_}; }
  [[nodiscard]] std::span<const std::byte> span() const noexcept { return {data_, size_}; }

 private:
  void release() noexcept;

  std::byte* data_ = nullptr;
  std::size_t size_ = 0;
};

}  // namespace vanta::crypto
