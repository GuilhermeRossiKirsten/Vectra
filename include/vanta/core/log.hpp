// Log simples em stderr, seguro para uso em várias threads.
//
// Regra de segurança: nunca envie senhas, chaves ou conteúdo de arquivos para o log.
#pragma once

#include <string_view>

namespace vanta::log {

// Em ordem crescente de detalhe: em `Warn`, aparecem as mensagens `Error` e `Warn`.
enum class Level { Quiet = 0, Error, Warn, Info, Debug };

void set_level(Level level) noexcept;
[[nodiscard]] Level level() noexcept;

void write(Level message_level, std::string_view message);

}  // namespace vanta::log
