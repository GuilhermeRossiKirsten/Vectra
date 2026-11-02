// Controle direto do terminal: leitura de teclas, sinais e modo de tela.
//
// Normalmente o terminal entrega o texto só depois do Enter e mostra o que é digitado. Uma
// interface com menus precisa do contrário: receber cada tecla na hora, sem eco. Esse é o chamado
// "modo cru".
//
// Teclas especiais não chegam como um único valor. A seta para cima, por exemplo, chega como os
// três bytes ESC [ A. `decode_key` faz essa tradução e é uma função pura, testada sem um terminal
// real.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace vanta::cli {

class SecretBuffer;

enum class KeyType {
  Character,  // texto comum; o caractere UTF-8 está em Key::text
  Enter,
  Escape,
  Backspace,
  Delete,
  Tab,
  Up,
  Down,
  Left,
  Right,
  Home,
  End,
  PageUp,
  PageDown,
  Resized,      // não é uma tecla: a janela mudou de tamanho e a tela precisa ser redesenhada
  Interrupted,  // não é uma tecla: Ctrl+C ou pedido do sistema para encerrar
  Unknown,      // tecla sem uso nesta interface
};

struct Key {
  KeyType type = KeyType::Unknown;
  std::string text;
};

struct DecodedKey {
  Key key;
  std::size_t consumed = 0;  // bytes usados; zero significa que a sequência pode estar incompleta
};

[[nodiscard]] DecodedKey decode_key(std::string_view bytes);

struct TerminalSize {
  int rows = 24;
  int columns = 80;
};

// Verdadeiro quando a entrada e a saída estão ligadas a um terminal, e não a um pipe ou arquivo.
[[nodiscard]] bool is_interactive_terminal();

// Verdadeiro depois de um Ctrl+C ou de um pedido do sistema para encerrar.
[[nodiscard]] bool interrupt_requested();

// Esquece o Ctrl+C depois de tratado. Um pedido de encerramento do sistema nunca é esquecido.
void acknowledge_interrupt();

enum class SecretInput { Confirmed, Cancelled, Interrupted, Resized };

// Enquanto este objeto existir, o terminal fica em modo cru e na tela alternativa, a mesma técnica
// de editores como o vim: ao sair, a tela anterior do usuário reaparece intacta. O destrutor
// restaura tudo, inclusive quando a função termina por um erro (RAII).
class Terminal {
 public:
  Terminal();
  ~Terminal();
  Terminal(const Terminal&) = delete;
  Terminal& operator=(const Terminal&) = delete;

  // Espera a próxima tecla.
  [[nodiscard]] Key read_key();

  // Lê uma senha, sem eco, diretamente para `secret`. Os bytes não passam por std::string, que
  // poderia deixar cópias espalhadas pela memória. Depois de `Resized`, basta chamar de novo para
  // continuar.
  [[nodiscard]] SecretInput read_secret(SecretBuffer& secret);

  void write(std::string_view text);
  [[nodiscard]] TerminalSize size() const;

 private:
  bool fill_pending(int timeout_ms);

  std::string pending_;  // bytes já lidos que ainda não viraram teclas
};

}  // namespace vanta::cli
