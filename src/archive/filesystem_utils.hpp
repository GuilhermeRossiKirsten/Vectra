// Pequenas ferramentas de sistema de arquivos usadas pelo pack e pelo extract.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

#include "vanta/core/error.hpp"

namespace vanta::detail {

// O manifesto guarda caminhos em UTF-8 com '/', qualquer que seja o sistema operacional.
[[nodiscard]] std::string to_utf8(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path from_utf8(const std::string& text);

// Sufixo imprevisível para nomes de arquivos e pastas temporários.
[[nodiscard]] std::string random_hex_suffix();

// Convertem entre o relógio do sistema de arquivos e segundos desde 1970. `from_unix_seconds` exige
// um valor dentro de limits::kMinModificationTime e limits::kMaxModificationTime.
[[nodiscard]] std::int64_t to_unix_seconds(std::filesystem::file_time_type time);
[[nodiscard]] std::filesystem::file_time_type from_unix_seconds(std::int64_t seconds);

[[nodiscard]] std::unexpected<Error> filesystem_error(const std::string& action,
                                                      const std::filesystem::path& path,
                                                      const std::error_code& cause);

// Apaga um arquivo ou uma pasta ao sair do escopo, inclusive quando a função termina por um erro.
// Depois de `release()`, deixa de apagar.
class ScopedPathRemover {
 public:
  explicit ScopedPathRemover(std::filesystem::path path) : path_(std::move(path)) {}
  ~ScopedPathRemover();
  ScopedPathRemover(const ScopedPathRemover&) = delete;
  ScopedPathRemover& operator=(const ScopedPathRemover&) = delete;

  void release() noexcept { active_ = false; }

 private:
  std::filesystem::path path_;
  bool active_ = true;
};

}  // namespace vanta::detail
