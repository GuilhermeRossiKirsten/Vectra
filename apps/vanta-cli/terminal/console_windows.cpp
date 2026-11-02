// Implementação do console para Windows.
//
// O console do Windows não entrega bytes, como um terminal Unix. Ele entrega eventos: cada tecla é
// um registro com o código da tecla, o caractere em UTF-16 e o número de repetições. Este arquivo
// transforma esses eventos no que o resto da interface espera: UTF-8 e sequências ANSI.
//
// A saída faz o caminho inverso: o texto em UTF-8 vira UTF-16 antes de ir para o console. Assim, o
// programa não depende da página de código configurada no sistema.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>

#include "terminal/console.hpp"

namespace vanta::cli::console {

namespace {

// Ao fechar a janela, o Windows encerra o processo cerca de 5 segundos depois do aviso. Esse tempo
// permite terminar a operação atual e apagar os arquivos temporários.
constexpr DWORD kCloseGraceMs = 4500;

// A maior tecla traduzida tem 4 bytes: um caractere UTF-8 ou uma sequência como ESC [ 5 ~.
constexpr std::size_t kMaxKeySize = 4;

// A tecla traduzida que ainda não foi entregue. `read_input` pode pedir um byte por vez, como faz a
// leitura de senha, então o restante espera aqui.
struct PendingKey {
  std::array<char, kMaxKeySize> bytes{};
  std::size_t size = 0;
  std::size_t delivered = 0;
  unsigned repetitions_left = 0;
};

DWORD saved_input_mode = 0;
DWORD saved_output_mode = 0;
PendingKey pending_key;
wchar_t high_surrogate = 0;  // primeira metade de um caractere como um emoji

HANDLE input_handle() {
  return GetStdHandle(STD_INPUT_HANDLE);
}

HANDLE output_handle() {
  return GetStdHandle(STD_OUTPUT_HANDLE);
}

// O Windows chama esta função em outra thread, criada só para isso.
BOOL WINAPI on_console_event(DWORD event) {
  switch (event) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
      interrupt_pending = true;
      return TRUE;
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
      termination_pending = true;
      Sleep(kCloseGraceMs);  // o processo termina assim que esta função retorna
      return TRUE;
    default:
      return FALSE;
  }
}

// ---- Tradução de eventos -----------------------------------------------------------------------

// Teclas sem caractere viram a sequência que um terminal Unix enviaria.
std::string_view sequence_for_key(WORD virtual_key) {
  switch (virtual_key) {
    case VK_UP:
      return "\x1b[A";
    case VK_DOWN:
      return "\x1b[B";
    case VK_RIGHT:
      return "\x1b[C";
    case VK_LEFT:
      return "\x1b[D";
    case VK_HOME:
      return "\x1b[H";
    case VK_END:
      return "\x1b[F";
    case VK_DELETE:
      return "\x1b[3~";
    case VK_PRIOR:
      return "\x1b[5~";
    case VK_NEXT:
      return "\x1b[6~";
    case VK_ESCAPE:
      return "\x1b";  // alguns consoles informam a tecla sem o caractere
    default:
      return {};  // teclas como Shift e F1 não têm uso nesta interface
  }
}

void store_key(std::string_view bytes, WORD repeat_count) {
  std::ranges::copy(bytes, pending_key.bytes.begin());
  pending_key.size = bytes.size();
  pending_key.delivered = 0;
  // O console junta repetições da mesma tecla em um único evento. Ignorar a contagem perderia
  // caracteres, e uma senha com "ss" colada viraria outra senha sem nenhum aviso.
  pending_key.repetitions_left = std::max<unsigned>(repeat_count, 1) - 1;
}

// Converte um caractere UTF-16 em UTF-8. Devolve false se ele depende do próximo evento.
bool store_character(wchar_t character, WORD repeat_count) {
  if (IS_HIGH_SURROGATE(character)) {
    high_surrogate = character;
    return false;
  }

  const std::array<wchar_t, 2> surrogate_pair{high_surrogate, character};
  const bool completes_pair = high_surrogate != 0 && IS_LOW_SURROGATE(character);
  high_surrogate = 0;

  std::array<char, kMaxKeySize> utf8{};
  const int size = WideCharToMultiByte(
      CP_UTF8, 0, completes_pair ? surrogate_pair.data() : &character, completes_pair ? 2 : 1,
      utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr);
  if (size <= 0) {
    return false;
  }
  store_key({utf8.data(), static_cast<std::size_t>(size)}, repeat_count);
  return true;
}

// Devolve true se o evento produziu uma tecla para entregar.
bool translate_key_event(const KEY_EVENT_RECORD& event) {
  const wchar_t character = event.uChar.UnicodeChar;

  // A digitação com Alt e números entrega o caractere quando o Alt é solto. Nos demais casos,
  // soltar uma tecla não significa nada aqui.
  const bool typed_with_alt = !event.bKeyDown && event.wVirtualKeyCode == VK_MENU && character != 0;
  if (!event.bKeyDown && !typed_with_alt) {
    return false;
  }

  if (character != 0) {
    return store_character(character, event.wRepeatCount);
  }
  const std::string_view sequence = sequence_for_key(event.wVirtualKeyCode);
  if (sequence.empty()) {
    return false;
  }
  store_key(sequence, event.wRepeatCount);
  return true;
}

bool translate_event(const INPUT_RECORD& record) {
  if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
    resize_pending = true;
    return false;
  }
  return record.EventType == KEY_EVENT && translate_key_event(record.Event.KeyEvent);
}

// Lê eventos até obter uma tecla. Devolve false se o tempo acabar antes disso.
bool wait_for_key(int timeout_ms) {
  using Clock = std::chrono::steady_clock;
  const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);

  while (true) {
    const auto remaining =
        std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    const DWORD wait_ms = remaining > 0 ? static_cast<DWORD>(remaining) : 0;

    const DWORD wait_result = WaitForSingleObject(input_handle(), wait_ms);
    if (wait_result == WAIT_TIMEOUT) {
      return false;
    }
    INPUT_RECORD record{};
    DWORD events_read = 0;
    if (wait_result != WAIT_OBJECT_0 ||
        !ReadConsoleInputW(input_handle(), &record, 1, &events_read)) {
      termination_pending = true;  // o console deixou de existir
      return false;
    }
    if (events_read == 1 && translate_event(record)) {
      return true;
    }
  }
}

bool has_pending_key() {
  return pending_key.delivered < pending_key.size || pending_key.repetitions_left > 0;
}

std::size_t deliver_pending_key(std::span<char> destination) {
  std::size_t copied = 0;
  while (copied < destination.size() && has_pending_key()) {
    if (pending_key.delivered == pending_key.size) {
      --pending_key.repetitions_left;
      pending_key.delivered = 0;
    }
    destination[copied] = pending_key.bytes[pending_key.delivered];
    ++copied;
    ++pending_key.delivered;
  }
  if (!has_pending_key()) {
    pending_key = PendingKey{};  // pode ser parte de uma senha: não deixa os bytes na memória
  }
  return copied;
}

// ---- Saída -------------------------------------------------------------------------------------

std::wstring to_wide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int text_size = static_cast<int>(text.size());
  const int wide_size = MultiByteToWideChar(CP_UTF8, 0, text.data(), text_size, nullptr, 0);
  std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), text_size, wide.data(), wide_size);
  return wide;
}

void write_to_console(HANDLE console, std::string_view text) {
  const std::wstring wide = to_wide(text);
  const wchar_t* next = wide.data();
  DWORD remaining = static_cast<DWORD>(wide.size());
  while (remaining > 0) {
    DWORD written = 0;
    if (!WriteConsoleW(console, next, remaining, &written, nullptr) || written == 0) {
      return;  // o console foi fechado: não há para onde escrever
    }
    next += written;
    remaining -= written;
  }
}

// Mensagens de `--help` e de erro também podem ir para um arquivo ou pipe. Nesse caso, não há
// console, e os bytes em UTF-8 seguem como estão.
void print_to(DWORD standard_handle, std::string_view text) {
  const HANDLE handle = GetStdHandle(standard_handle);
  DWORD mode = 0;
  if (GetConsoleMode(handle, &mode)) {
    write_to_console(handle, text);
    return;
  }
  DWORD written = 0;
  WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

}  // namespace

bool is_interactive() {
  DWORD input_mode = 0;
  DWORD output_mode = 0;
  if (!GetConsoleMode(input_handle(), &input_mode) ||
      !GetConsoleMode(output_handle(), &output_mode)) {
    return false;
  }
  // Consoles anteriores ao Windows 10 recusam esta opção, sem a qual os códigos ANSI apareceriam
  // como texto na tela.
  if (!SetConsoleMode(output_handle(), output_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
    return false;
  }
  SetConsoleMode(output_handle(), output_mode);
  return true;
}

void enter_raw_mode() {
  GetConsoleMode(input_handle(), &saved_input_mode);
  GetConsoleMode(output_handle(), &saved_output_mode);

  // Sem ENABLE_LINE_INPUT e ENABLE_ECHO_INPUT, cada tecla chega na hora e sem eco.
  // ENABLE_PROCESSED_INPUT faz o Ctrl+C virar um evento do sistema, inclusive durante uma operação
  // longa. ENABLE_WINDOW_INPUT avisa quando a janela muda de tamanho.
  SetConsoleMode(input_handle(), ENABLE_PROCESSED_INPUT | ENABLE_WINDOW_INPUT);
  SetConsoleMode(output_handle(),
                 saved_output_mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

  SetConsoleCtrlHandler(on_console_event, TRUE);
  FlushConsoleInputBuffer(input_handle());
}

void leave_raw_mode() {
  FlushConsoleInputBuffer(input_handle());
  SetConsoleMode(input_handle(), saved_input_mode);
  SetConsoleMode(output_handle(), saved_output_mode);
}

std::size_t read_input(std::span<char> destination, int timeout_ms) {
  if (!has_pending_key() && !wait_for_key(timeout_ms)) {
    return 0;
  }
  return deliver_pending_key(destination);
}

void write_output(std::string_view text) {
  write_to_console(output_handle(), text);
}

std::optional<TerminalSize> window_size() {
  CONSOLE_SCREEN_BUFFER_INFO information{};
  if (!GetConsoleScreenBufferInfo(output_handle(), &information)) {
    return std::nullopt;
  }
  const SMALL_RECT& window = information.srWindow;
  return TerminalSize{window.Bottom - window.Top + 1, window.Right - window.Left + 1};
}

void print_message(std::string_view text) {
  print_to(STD_OUTPUT_HANDLE, text);
}

void print_error(std::string_view text) {
  print_to(STD_ERROR_HANDLE, text);
}

}  // namespace vanta::cli::console
