// Menu principal.
#include <array>
#include <functional>
#include <string>
#include <vector>

#include "commands/screens.hpp"
#include "terminal/screen.hpp"
#include "terminal/style.hpp"
#include "terminal/widgets.hpp"
#include "vanta/core/log.hpp"

namespace vanta::cli {

namespace {

struct MenuEntry {
  std::string_view label;
  std::string_view description;
  void (*run)(Terminal&);  // nulo na opção "Sair"
};

constexpr std::array<MenuEntry, 6> kMenu{{
    {"Compactar", "criar um arquivo .vanta", run_pack_screen},
    {"Extrair", "restaurar o conteúdo de um arquivo", run_extract_screen},
    {"Verificar", "conferir a integridade sem gravar nada", run_verify_screen},
    {"Listar", "ver os arquivos guardados", run_list_screen},
    {"Inspecionar", "ver as informações públicas de um arquivo", run_inspect_screen},
    {"Sair", "", nullptr},
}};

constexpr std::string_view kQuestion = "O que você quer fazer?";
constexpr std::size_t kMinRowsForBanner = 24;

std::vector<std::string> banner() {
  return {
      style::accent("██╗   ██╗ █████╗ ███╗   ██╗████████╗ █████╗ "),
      style::accent("██║   ██║██╔══██╗████╗  ██║╚══██╔══╝██╔══██╗"),
      style::accent("██║   ██║███████║██╔██╗ ██║   ██║   ███████║"),
      style::accent("╚██╗ ██╔╝██╔══██║██║╚██╗██║   ██║   ██╔══██║"),
      style::accent(" ╚████╔╝ ██║  ██║██║ ╚████║   ██║   ██║  ██║"),
      style::accent("  ╚═══╝  ╚═╝  ╚═╝╚═╝  ╚═══╝   ╚═╝   ╚═╝  ╚═╝"),
      "",
      std::string(kQuestion),
  };
}

}  // namespace

int run_application() {
  // As mensagens do log iriam para a mesma tela da interface e a bagunçariam.
  log::set_level(log::Level::Quiet);

  Terminal terminal;

  ChoiceRequest menu;
  menu.title = "Início";
  menu.back_hint = "Esc sair";
  for (const MenuEntry& entry : kMenu) {
    menu.choices.push_back({std::string(entry.label), std::string(entry.description)});
  }

  while (!interrupt_requested()) {
    if (static_cast<std::size_t>(terminal.size().rows) >= kMinRowsForBanner) {
      menu.intro = banner();
    } else {
      menu.intro = {std::string(kQuestion)};
    }

    const auto selected = ask_choice(terminal, menu);
    if (!selected.has_value() || kMenu[*selected].run == nullptr) {
      break;
    }
    menu.initial = *selected;
    kMenu[*selected].run(terminal);
  }
  return 0;
}

}  // namespace vanta::cli
