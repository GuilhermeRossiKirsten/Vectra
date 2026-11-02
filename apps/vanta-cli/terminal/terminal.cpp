#include "terminal/terminal.hpp"

#include <array>
#include <utility>

#include "terminal/console.hpp"
#include "terminal/secret_buffer.hpp"

namespace vanta::cli {

namespace {

// De quanto em quanto tempo a espera por uma tecla acorda para conferir os sinais.
constexpr int kPollIntervalMs = 200;

// Tempo para o resto de uma sequência chegar. Depois disso, um ESC sozinho é a própria tecla Esc.
constexpr int kSequenceTimeoutMs = 50;

// Códigos de controle ANSI. "\x1b[" inicia a maioria dos comandos enviados ao terminal.
constexpr std::string_view kEnterInterface =
    "\x1b[?1049h"  // muda para a tela alternativa
    "\x1b[?7l"     // linhas longas são cortadas na borda, em vez de quebrar
    "\x1b[2J";     // limpa a tela
constexpr std::string_view kLeaveInterface =
    "\x1b[?7h"      // volta a quebrar linhas longas
    "\x1b[?25h"     // mostra o cursor
    "\x1b[0m"       // volta às cores normais
    "\x1b[?1049l";  // volta à tela original

bool consume_resize() {
  return console::resize_pending.exchange(false);
}

// ---- Tradução de teclas ------------------------------------------------------------------------

constexpr unsigned char kEscape = 0x1b;
constexpr unsigned char kDeleteCharacter = 0x7f;
constexpr unsigned char kBackspaceCharacter = 0x08;

DecodedKey incomplete_sequence() {
  return {};
}

KeyType key_from_letter(char letter) {
  switch (letter) {
    case 'A':
      return KeyType::Up;
    case 'B':
      return KeyType::Down;
    case 'C':
      return KeyType::Right;
    case 'D':
      return KeyType::Left;
    case 'H':
      return KeyType::Home;
    case 'F':
      return KeyType::End;
    default:
      return KeyType::Unknown;
  }
}

// Sequências como ESC [ 5 ~, em que o número identifica a tecla.
KeyType key_from_number(std::string_view parameters) {
  const std::string_view number = parameters.substr(0, parameters.find(';'));
  if (number == "1" || number == "7") {
    return KeyType::Home;
  }
  if (number == "4" || number == "8") {
    return KeyType::End;
  }
  if (number == "3") {
    return KeyType::Delete;
  }
  if (number == "5") {
    return KeyType::PageUp;
  }
  if (number == "6") {
    return KeyType::PageDown;
  }
  return KeyType::Unknown;
}

// Formato: ESC, depois '[' ou 'O', depois parâmetros opcionais e por fim uma letra ou '~'.
DecodedKey decode_escape_sequence(std::string_view bytes) {
  if (bytes.size() == 1) {
    return incomplete_sequence();
  }
  if (bytes[1] != '[' && bytes[1] != 'O') {
    return {{KeyType::Escape, {}}, 1};  // Esc seguido de outra tecla, digitados rapidamente
  }

  constexpr std::size_t kParametersStart = 2;
  for (std::size_t index = kParametersStart; index < bytes.size(); ++index) {
    const char byte = bytes[index];
    const bool is_final_byte = byte >= 0x40 && byte <= 0x7e;
    if (is_final_byte) {
      const std::string_view parameters = bytes.substr(kParametersStart, index - kParametersStart);
      const KeyType type = byte == '~' ? key_from_number(parameters) : key_from_letter(byte);
      return {{type, {}}, index + 1};
    }
  }
  return incomplete_sequence();
}

// Quantos bytes tem o caractere UTF-8 que começa com `first_byte`. Zero indica um byte inválido.
std::size_t utf8_character_size(unsigned char first_byte) {
  if (first_byte < 0x80) {
    return 1;
  }
  if ((first_byte & 0xe0) == 0xc0) {
    return 2;
  }
  if ((first_byte & 0xf0) == 0xe0) {
    return 3;
  }
  if ((first_byte & 0xf8) == 0xf0) {
    return 4;
  }
  return 0;
}

}  // namespace

DecodedKey decode_key(std::string_view bytes) {
  if (bytes.empty()) {
    return incomplete_sequence();
  }

  const auto first_byte = static_cast<unsigned char>(bytes[0]);
  if (first_byte == kEscape) {
    return decode_escape_sequence(bytes);
  }
  if (first_byte == '\r' || first_byte == '\n') {
    return {{KeyType::Enter, {}}, 1};
  }
  if (first_byte == '\t') {
    return {{KeyType::Tab, {}}, 1};
  }
  if (first_byte == kDeleteCharacter || first_byte == kBackspaceCharacter) {
    return {{KeyType::Backspace, {}}, 1};
  }
  if (first_byte < 0x20) {
    return {{KeyType::Unknown, {}}, 1};
  }

  const std::size_t size = utf8_character_size(first_byte);
  if (size == 0) {
    return {{KeyType::Unknown, {}}, 1};
  }
  if (bytes.size() < size) {
    return incomplete_sequence();
  }
  return {{KeyType::Character, std::string(bytes.substr(0, size))}, size};
}

bool is_interactive_terminal() {
  return console::is_interactive();
}

bool interrupt_requested() {
  return console::interrupt_pending || console::termination_pending;
}

void acknowledge_interrupt() {
  console::interrupt_pending = false;
}

Terminal::Terminal() {
  console::enter_raw_mode();
  write(kEnterInterface);
}

Terminal::~Terminal() {
  write(kLeaveInterface);
  console::leave_raw_mode();
}

bool Terminal::fill_pending(int timeout_ms) {
  std::array<char, 64> buffer;
  const std::size_t bytes_read = console::read_input(buffer, timeout_ms);
  pending_.append(buffer.data(), bytes_read);
  return bytes_read > 0;
}

Key Terminal::read_key() {
  while (true) {
    if (interrupt_requested()) {
      return {KeyType::Interrupted, {}};
    }
    if (consume_resize()) {
      return {KeyType::Resized, {}};
    }
    if (pending_.empty()) {
      fill_pending(kPollIntervalMs);
      continue;
    }

    DecodedKey decoded = decode_key(pending_);
    if (decoded.consumed > 0) {
      pending_.erase(0, decoded.consumed);
      return std::move(decoded.key);
    }

    // Sequência incompleta: o resto pode estar a caminho. Se não chegar, era um Esc de verdade.
    if (!fill_pending(kSequenceTimeoutMs)) {
      const bool was_escape = static_cast<unsigned char>(pending_[0]) == kEscape;
      pending_.clear();
      if (was_escape) {
        return {KeyType::Escape, {}};
      }
    }
  }
}

SecretInput Terminal::read_secret(SecretBuffer& secret) {
  pending_.clear();
  while (true) {
    if (interrupt_requested()) {
      return SecretInput::Interrupted;
    }
    if (consume_resize()) {
      return SecretInput::Resized;
    }

    char byte = 0;
    if (console::read_input({&byte, 1}, kPollIntervalMs) == 0) {
      continue;
    }

    const auto value = static_cast<unsigned char>(byte);
    if (value == '\r' || value == '\n') {
      return SecretInput::Confirmed;
    }
    if (value == kDeleteCharacter || value == kBackspaceCharacter) {
      secret.remove_last_character();
    } else if (value == kEscape) {
      // Setas e outras sequências não fazem parte da senha: são descartadas. Um Esc sozinho
      // cancela.
      std::array<char, 16> discarded;
      if (console::read_input(discarded, kSequenceTimeoutMs) == 0) {
        return SecretInput::Cancelled;
      }
    } else if (value >= 0x20) {
      secret.append(byte);
    }
  }
}

void Terminal::write(std::string_view text) {
  console::write_output(text);
}

TerminalSize Terminal::size() const {
  // Sem tamanho conhecido, valem os valores padrão de TerminalSize.
  return console::window_size().value_or(TerminalSize{});
}

}  // namespace vanta::cli
