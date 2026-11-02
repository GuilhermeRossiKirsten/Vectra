// Ponto de entrada do programa `vanta`.
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>

#include "commands/screens.hpp"
#include "terminal/console.hpp"
#include "terminal/terminal.hpp"

namespace {

// VANTA_VERSION vem do CMake, que é a única fonte da versão do projeto.
constexpr std::string_view kVersion = VANTA_VERSION;

constexpr std::string_view kHelp =
    "VANTA: compressão e criptografia de arquivos\n"
    "\n"
    "Uso:\n"
    "  vanta              abre a interface interativa\n"
    "  vanta --help       mostra esta ajuda\n"
    "  vanta --version    mostra a versão\n"
    "\n"
    "Comandos como `vanta pack` ainda não existem: estão previstos para o milestone M8.\n";

constexpr int kUsageError = 2;

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2) {
    const std::string_view argument = argv[1];
    if (argument == "--help" || argument == "-h") {
      vanta::cli::console::print_message(kHelp);
      return EXIT_SUCCESS;
    }
    if (argument == "--version" || argument == "-V") {
      vanta::cli::console::print_message("vanta " + std::string(kVersion) + "\n");
      return EXIT_SUCCESS;
    }
  }
  if (argc != 1) {
    vanta::cli::console::print_error("Opção desconhecida.\n\n");
    vanta::cli::console::print_error(kHelp);
    return kUsageError;
  }
  if (!vanta::cli::is_interactive_terminal()) {
    vanta::cli::console::print_error("A interface do VANTA precisa de um terminal interativo.\n");
    return kUsageError;
  }

  try {
    return vanta::cli::run_application();
  } catch (const std::exception& error) {
    // O terminal já foi restaurado pelo destrutor de `Terminal`.
    vanta::cli::console::print_error("Erro inesperado: " + std::string(error.what()) + "\n");
    return EXIT_FAILURE;
  }
}
