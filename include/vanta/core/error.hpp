// Modelo de erros do VANTA.
//
// Funções que podem falhar devolvem `Result<T>`, que guarda OU o valor de sucesso (T) OU um
// `Error`. O compilador obriga quem chama a olhar o resultado, então um erro não passa
// despercebido.
#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace vanta {

enum class ErrorCode {
  Io,                    // o sistema operacional recusou uma operação de arquivo
  InvalidArgument,       // quem chamou a API pediu algo inválido
  InvalidFormat,         // o arquivo .vanta está malformado ou corrompido
  AuthenticationFailed,  // senha errada ou dados adulterados
  LimitExceeded,         // um limite de segurança foi ultrapassado (ver limits.hpp)
  Unsupported,           // formato ou algoritmo que esta versão não conhece
  Cancelled,             // operação interrompida a pedido do usuário
  Internal,              // falha que não deveria acontecer (bug ou falta de memória)
};

[[nodiscard]] std::string_view to_string(ErrorCode code) noexcept;

struct Error {
  ErrorCode code{ErrorCode::Internal};
  std::string message;
};

template <class T>
using Result = std::expected<T, Error>;

// Cria o valor de erro que uma função devolve com `return make_error(...)`.
[[nodiscard]] inline std::unexpected<Error> make_error(ErrorCode code, std::string message) {
  return std::unexpected<Error>(Error{code, std::move(message)});
}

}  // namespace vanta

// Se `result` contém um erro, encerra a função atual devolvendo esse erro a quem a chamou.
// Equivale ao operador `?` do Rust e evita repetir o mesmo `if` depois de cada chamada:
//
//   VANTA_TRY(file.seek(0));              // sem valor de retorno útil
//
//   auto compressor = make_compressor(algorithm, level);
//   VANTA_TRY(compressor);                // daqui em diante, *compressor é válido
#define VANTA_TRY(result)                                \
  do {                                                   \
    if (auto&& vanta_result = (result); !vanta_result) { \
      return std::unexpected(vanta_result.error());      \
    }                                                    \
  } while (false)
