// As telas de cada operação. Todas seguem o mesmo roteiro: perguntam o que for preciso, executam a
// operação da biblioteca e mostram o resultado. Esc em qualquer pergunta volta ao menu principal.
#pragma once

#include "terminal/terminal.hpp"

namespace vanta::cli {

void run_pack_screen(Terminal& terminal);
void run_extract_screen(Terminal& terminal);
void run_verify_screen(Terminal& terminal);
void run_list_screen(Terminal& terminal);
void run_inspect_screen(Terminal& terminal);

// Laço do menu principal. Devolve o código de saída do programa.
int run_application();

}  // namespace vanta::cli
