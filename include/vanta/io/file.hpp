// Acesso a arquivos binários, com as chamadas de sistema específicas de cada plataforma escondidas.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>

#include "vanta/core/error.hpp"

namespace vanta::io {

enum class OpenMode {
  Read,           // leitura; o arquivo precisa existir
  WriteTruncate,  // escrita; cria o arquivo ou apaga o conteúdo anterior
};

// Arquivo aberto. Ele é fechado sozinho quando o objeto é destruído (RAII). Pode ser movido, mas
// não copiado, porque dois objetos fechariam o mesmo arquivo.
class File {
 public:
  File() = default;
  File(File&&) noexcept = default;
  File& operator=(File&&) noexcept = default;
  File(const File&) = delete;
  File& operator=(const File&) = delete;

  [[nodiscard]] static Result<File> open(const std::filesystem::path& path, OpenMode mode);

  // Lê até `destination.size()` bytes e devolve quantos leu. Devolver 0 significa fim do arquivo.
  [[nodiscard]] Result<std::size_t> read(std::span<std::byte> destination);

  // Lê exatamente `destination.size()` bytes. Um arquivo mais curto é erro de formato.
  [[nodiscard]] Result<void> read_exact(std::span<std::byte> destination);

  [[nodiscard]] Result<void> write(std::span<const std::byte> data);

  // Move a posição de leitura para `offset` bytes a partir do início.
  [[nodiscard]] Result<void> seek(std::uint64_t offset);

  // Entrega os dados em buffer ao sistema operacional.
  [[nodiscard]] Result<void> flush();

  // Como flush, mas também espera os dados chegarem ao disco.
  [[nodiscard]] Result<void> sync();

  [[nodiscard]] Result<std::uint64_t> size() const;

  [[nodiscard]] bool is_open() const noexcept { return static_cast<bool>(handle_); }

 private:
  struct Closer {
    void operator()(std::FILE* file) const noexcept {
      if (file != nullptr) {
        std::fclose(file);
      }
    }
  };

  std::unique_ptr<std::FILE, Closer> handle_;
};

}  // namespace vanta::io
