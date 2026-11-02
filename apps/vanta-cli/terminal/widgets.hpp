// Componentes da interface: lista de opções, campo de texto, senha, mensagem, lista com rolagem e
// barra de progresso.
//
// Os componentes interativos seguem o mesmo ciclo: desenham o estado atual, esperam uma tecla,
// atualizam o estado e repetem. As funções `ask_*` devolvem "sem valor" quando o usuário desiste
// com Esc ou Ctrl+C.
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "terminal/secret_buffer.hpp"
#include "terminal/terminal.hpp"
#include "vanta/archive/archive.hpp"

namespace vanta::cli {

// ---- Lógica pura, testada sem terminal
// -----------------------------------------------------------

// Move a seleção, dando a volta nas pontas da lista.
[[nodiscard]] std::size_t move_selection(std::size_t current, int delta, std::size_t count);

// Limita a rolagem para a última página continuar cheia.
[[nodiscard]] std::size_t clamp_scroll(std::size_t top, std::size_t line_count,
                                       std::size_t page_size);

// Primeira linha a mostrar para que `line` fique visível em uma janela de `page_size` linhas.
[[nodiscard]] std::size_t first_visible_line(std::size_t line, std::size_t page_size);

// ---- Componentes
// ---------------------------------------------------------------------------------

struct Choice {
  std::string label;
  std::string description;
};

struct ChoiceRequest {
  std::string title;
  std::vector<std::string> intro;  // texto mostrado antes das opções
  std::vector<Choice> choices;
  std::size_t initial = 0;
  std::string back_hint = "Esc voltar";
};

[[nodiscard]] std::optional<std::size_t> ask_choice(Terminal& terminal,
                                                    const ChoiceRequest& request);

struct TextRequest {
  std::string title;
  std::string prompt;
  std::string initial_text;
  bool complete_paths = false;  // Tab completa nomes de arquivos

  // Devolve a mensagem de erro, ou um texto vazio se o valor for aceito.
  std::function<std::string(const std::string&)> validate;
};

[[nodiscard]] std::optional<std::string> ask_text(Terminal& terminal, const TextRequest& request);

// Devolve true com a senha em `secret`. Nada aparece na tela, nem asteriscos, para não revelar o
// tamanho da senha. `error` é mostrado acima do campo.
[[nodiscard]] bool ask_password(Terminal& terminal, const std::string& title,
                                const std::string& prompt, const std::string& error,
                                SecretBuffer& secret);

// Mostra um texto e espera uma tecla.
void show_message(Terminal& terminal, const std::string& title,
                  const std::vector<std::string>& lines);

// Lista navegável. O cabeçalho permanece visível durante a rolagem.
void show_scrollable(Terminal& terminal, const std::string& title,
                     const std::vector<std::string>& header, const std::vector<std::string>& lines);

// Tela de progresso de uma operação longa.
class ProgressScreen {
 public:
  ProgressScreen(Terminal& terminal, std::string title);

  // Recebe os avisos da biblioteca. Devolve false quando o usuário pede para cancelar.
  [[nodiscard]] bool update(const Progress& progress);

  [[nodiscard]] double elapsed_seconds() const;

 private:
  void draw_deriving_keys();
  void draw_processing(const Progress& progress);

  using Clock = std::chrono::steady_clock;

  Terminal& terminal_;
  std::string title_;
  Clock::time_point started_at_;
  std::optional<Clock::time_point> processing_started_at_;
  std::optional<Clock::time_point> last_draw_;
};

}  // namespace vanta::cli
