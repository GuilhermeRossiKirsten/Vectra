// Cores e destaques do texto, feitos com códigos ANSI. Respeitam a convenção NO_COLOR: se essa
// variável de ambiente existir, nenhuma cor é usada.
#pragma once

#include <string>
#include <string_view>

namespace vanta::cli::style {

[[nodiscard]] std::string bold(std::string_view text);
[[nodiscard]] std::string dim(std::string_view text);
[[nodiscard]] std::string accent(std::string_view text);
[[nodiscard]] std::string success(std::string_view text);
[[nodiscard]] std::string warning(std::string_view text);
[[nodiscard]] std::string failure(std::string_view text);

}  // namespace vanta::cli::style
