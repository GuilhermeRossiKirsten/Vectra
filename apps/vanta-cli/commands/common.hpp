// O que as telas têm em comum: escolher um arquivo .vanta, pedir a senha e apresentar erros.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "terminal/secret_buffer.hpp"
#include "terminal/terminal.hpp"
#include "vanta/archive/archive.hpp"

namespace vanta::cli {

// Frase em português para cada tipo de erro. O detalhe técnico vem da biblioteca, em inglês.
[[nodiscard]] std::string explain_error(const Error& error);

void show_failure(Terminal& terminal, const std::string& title, const Error& error);

// Pergunta qual arquivo .vanta abrir.
[[nodiscard]] std::optional<std::filesystem::path> ask_archive_path(Terminal& terminal,
                                                                    const std::string& title);

// Pede a senha se o arquivo for cifrado. Devolve false se o usuário desistir ou se o arquivo não
// puder ser aberto; nesse caso, o erro já foi mostrado.
[[nodiscard]] bool ask_password_if_needed(Terminal& terminal, const std::string& title,
                                          const std::filesystem::path& archive_path,
                                          SecretBuffer& secret);

}  // namespace vanta::cli
