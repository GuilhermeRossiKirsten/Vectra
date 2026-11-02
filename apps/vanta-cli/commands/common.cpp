#include "commands/common.hpp"

#include <system_error>

#include "terminal/path_completion.hpp"
#include "terminal/style.hpp"
#include "terminal/text.hpp"
#include "terminal/widgets.hpp"

namespace vanta::cli {

namespace fs = std::filesystem;

std::string explain_error(const Error& error) {
  switch (error.code) {
    case ErrorCode::AuthenticationFailed:
      return "Senha incorreta ou arquivo alterado.";
    case ErrorCode::InvalidFormat:
      return "O arquivo está corrompido ou não é um arquivo VANTA.";
    case ErrorCode::Io:
      return "O sistema recusou a operação. Confira o caminho e as permissões.";
    case ErrorCode::InvalidArgument:
      return "O pedido não é válido.";
    case ErrorCode::LimitExceeded:
      return "O arquivo ultrapassa um limite de segurança.";
    case ErrorCode::Unsupported:
      return "Este arquivo usa uma versão ou um algoritmo desconhecido.";
    case ErrorCode::Cancelled:
      return "Operação cancelada. Nenhum arquivo foi criado.";
    case ErrorCode::Internal:
      return "Erro interno.";
  }
  return "Erro desconhecido.";
}

void show_failure(Terminal& terminal, const std::string& title, const Error& error) {
  if (error.code == ErrorCode::Cancelled) {
    show_message(terminal, title, {style::warning(explain_error(error))});
    return;
  }
  show_message(
      terminal, title,
      {style::failure("✗ " + explain_error(error)), "", style::dim(printable(error.message))});
}

std::optional<fs::path> ask_archive_path(Terminal& terminal, const std::string& title) {
  TextRequest request;
  request.title = title;
  request.prompt = "Qual arquivo .vanta?";
  request.complete_paths = true;
  request.validate = [](const std::string& text) -> std::string {
    if (text.empty()) {
      return "Informe um arquivo.";
    }
    std::error_code error;
    if (!fs::is_regular_file(expand_user_path(text), error)) {
      return "Arquivo não encontrado.";
    }
    return {};
  };

  const auto text = ask_text(terminal, request);
  if (!text.has_value()) {
    return std::nullopt;
  }
  return expand_user_path(*text);
}

bool ask_password_if_needed(Terminal& terminal, const std::string& title,
                            const fs::path& archive_path, SecretBuffer& secret) {
  const auto info = Archive::inspect(archive_path, {});
  if (!info) {
    show_failure(terminal, title, info.error());
    return false;
  }
  if (!info->encrypted) {
    return true;
  }
  return ask_password(terminal, title, "Este arquivo é cifrado. Digite a senha:", "", secret);
}

}  // namespace vanta::cli
