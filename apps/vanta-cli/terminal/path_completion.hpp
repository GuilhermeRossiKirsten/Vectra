// Completar caminhos com a tecla Tab, como no shell.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace vanta::cli {

// Troca um "~" inicial pela pasta do usuário.
[[nodiscard]] std::filesystem::path expand_user_path(const std::string& text);

struct PathCompletion {
  std::string text;                     // o caminho, completado até onde não há ambiguidade
  std::vector<std::string> candidates;  // nomes possíveis, quando há mais de um
};

// Arquivos ocultos só aparecem se o texto digitado já começar com ponto.
[[nodiscard]] PathCompletion complete_path(const std::string& typed);

}  // namespace vanta::cli
