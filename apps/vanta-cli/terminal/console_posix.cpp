// Implementação do console para Linux e macOS, com termios e sinais.
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <iostream>

#include "terminal/console.hpp"

namespace vanta::cli::console {

namespace {

termios saved_settings;

extern "C" void on_interrupt(int) {
  interrupt_pending = true;
}
extern "C" void on_termination(int) {
  termination_pending = true;
}
extern "C" void on_resize(int) {
  resize_pending = true;
}

void install_signal_handler(int signal_number, void (*handler)(int)) {
  struct sigaction action {};
  action.sa_handler = handler;
  sigemptyset(&action.sa_mask);
  sigaction(signal_number, &action, nullptr);
}

void install_signal_handlers() {
  install_signal_handler(SIGINT, on_interrupt);
  install_signal_handler(SIGTERM, on_termination);
  install_signal_handler(SIGHUP, on_termination);
  install_signal_handler(SIGWINCH, on_resize);
}

// Espera até haver bytes para ler. Devolve false se o tempo acabar ou um sinal chegar.
//
// Usa select, e não poll, porque o manual do macOS avisa que poll não funciona com dispositivos, e
// um terminal é um dispositivo.
bool wait_for_input(int timeout_ms) {
  fd_set descriptors;
  FD_ZERO(&descriptors);
  FD_SET(STDIN_FILENO, &descriptors);

  timeval timeout{};
  timeout.tv_sec = timeout_ms / 1000;
  timeout.tv_usec = (timeout_ms % 1000) * 1000;

  const int ready = select(STDIN_FILENO + 1, &descriptors, nullptr, nullptr, &timeout);
  if (ready < 0 && errno != EINTR) {
    termination_pending = true;
  }
  return ready > 0;
}

}  // namespace

bool is_interactive() {
  return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;
}

void enter_raw_mode() {
  tcgetattr(STDIN_FILENO, &saved_settings);

  termios raw = saved_settings;
  raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | IEXTEN);  // cada tecla na hora, sem eco
  raw.c_iflag &= ~static_cast<tcflag_t>(IXON | ICRNL);  // Ctrl+S livre; Enter chega como \r
  raw.c_cc[VMIN] = 1;
  raw.c_cc[VTIME] = 0;
  raw.c_cc[VSUSP] = _POSIX_VDISABLE;  // Ctrl+Z pararia o programa com o terminal em modo cru
  // ISIG continua ligado: Ctrl+C gera SIGINT, inclusive durante uma operação longa.
  tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

  install_signal_handlers();
}

void leave_raw_mode() {
  tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_settings);
}

std::size_t read_input(std::span<char> destination, int timeout_ms) {
  if (!wait_for_input(timeout_ms)) {
    return 0;
  }
  const ssize_t bytes_read = read(STDIN_FILENO, destination.data(), destination.size());
  if (bytes_read > 0) {
    return static_cast<std::size_t>(bytes_read);
  }
  // O fim da entrada significa que a janela do terminal foi fechada.
  if (bytes_read == 0 || errno != EINTR) {
    termination_pending = true;
  }
  return 0;
}

void write_output(std::string_view text) {
  while (!text.empty()) {
    const ssize_t written = write(STDOUT_FILENO, text.data(), text.size());
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      return;  // o terminal foi fechado: não há para onde escrever
    }
    text.remove_prefix(static_cast<std::size_t>(written));
  }
}

std::optional<TerminalSize> window_size() {
  winsize window{};
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &window) != 0 || window.ws_row == 0 || window.ws_col == 0) {
    return std::nullopt;
  }
  return TerminalSize{window.ws_row, window.ws_col};
}

void print_message(std::string_view text) {
  std::cout << text;
}

void print_error(std::string_view text) {
  std::cerr << text;
}

}  // namespace vanta::cli::console
