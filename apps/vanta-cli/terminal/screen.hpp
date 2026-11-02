// Desenho de uma tela completa.
//
// A interface não altera partes da tela. A cada mudança, ela monta uma descrição do estado atual
// (um `Frame`) e desenha tudo de novo. Assim, cada componente só precisa saber como seu estado se
// parece.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "terminal/terminal.hpp"

namespace vanta::cli {

struct CursorPosition {
  std::size_t body_line = 0;  // linha dentro de Frame::body
  std::size_t column = 0;     // coluna nessa linha, a partir de zero
};

struct Frame {
  std::string title;
  std::vector<std::string> body;
  std::string hints;                     // atalhos de teclado, mostrados na última linha
  std::optional<CursorPosition> cursor;  // sem valor, o cursor fica escondido
};

void draw(Terminal& terminal, const Frame& frame);

// Quantas linhas de corpo cabem na tela agora.
[[nodiscard]] std::size_t body_capacity(const Terminal& terminal);

}  // namespace vanta::cli
