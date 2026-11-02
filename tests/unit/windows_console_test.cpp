// Testa a tradução dos eventos do console do Windows.
//
// O teste interativo em Python usa um pseudoterminal, que não existe no Windows. Aqui, os eventos
// são colocados diretamente na fila do console com WriteConsoleInputW, como se alguém tivesse
// apertado as teclas, e `read_input` precisa entregar o mesmo que um terminal Unix entregaria.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <gtest/gtest.h>
#include <windows.h>

#include <array>
#include <string>
#include <vector>

#include "terminal/console.hpp"

namespace console = vanta::cli::console;

namespace {

constexpr int kShortWaitMs = 200;

// Dá ao processo um console próprio, caso ele não tenha um, e o usa como entrada padrão. Sem isso,
// o teste dependeria de como foi iniciado: no CI, a entrada padrão não é um console.
HANDLE console_input() {
  static const HANDLE input = [] {
    AllocConsole();  // falha se já existir um console, e nesse caso ele é aproveitado
    const HANDLE handle =
        CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    SetStdHandle(STD_INPUT_HANDLE, handle);
    return handle;
  }();
  return input;
}

INPUT_RECORD key_event(WORD virtual_key, wchar_t character, bool key_down, WORD repeat_count = 1) {
  INPUT_RECORD record{};
  record.EventType = KEY_EVENT;
  record.Event.KeyEvent.bKeyDown = key_down;
  record.Event.KeyEvent.wRepeatCount = repeat_count;
  record.Event.KeyEvent.wVirtualKeyCode = virtual_key;
  record.Event.KeyEvent.uChar.UnicodeChar = character;
  return record;
}

INPUT_RECORD press(WORD virtual_key, wchar_t character = 0, WORD repeat_count = 1) {
  return key_event(virtual_key, character, true, repeat_count);
}

void send_events(const std::vector<INPUT_RECORD>& events) {
  DWORD written = 0;
  ASSERT_TRUE(WriteConsoleInputW(console_input(), events.data(), static_cast<DWORD>(events.size()),
                                 &written));
  ASSERT_EQ(written, events.size());
}

// Lê até a fila ficar vazia, como faz a interface.
std::string read_everything() {
  std::string text;
  std::array<char, 64> buffer;
  while (true) {
    const std::size_t size = console::read_input(buffer, kShortWaitMs);
    if (size == 0) {
      return text;
    }
    text.append(buffer.data(), size);
  }
}

class WindowsConsole : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NE(console_input(), INVALID_HANDLE_VALUE) << "sem console neste processo";
    FlushConsoleInputBuffer(console_input());
  }
};

}  // namespace

TEST_F(WindowsConsole, TextBecomesUtf8) {
  send_events({press('A', L'a'), press(VK_OEM_1, L'ç'), press(0, L'€')});
  EXPECT_EQ(read_everything(), "a\xc3\xa7\xe2\x82\xac");
}

TEST_F(WindowsConsole, SurrogatePairBecomesOneCharacter) {
  send_events({press(0, 0xd83d), press(0, 0xde00)});  // U+1F600, um emoji
  EXPECT_EQ(read_everything(), "\xf0\x9f\x98\x80");
}

TEST_F(WindowsConsole, SpecialKeysBecomeAnsiSequences) {
  send_events({press(VK_UP), press(VK_DOWN), press(VK_RIGHT), press(VK_LEFT), press(VK_HOME),
               press(VK_END), press(VK_DELETE), press(VK_PRIOR), press(VK_NEXT)});
  EXPECT_EQ(read_everything(), "\x1b[A\x1b[B\x1b[C\x1b[D\x1b[H\x1b[F\x1b[3~\x1b[5~\x1b[6~");
}

TEST_F(WindowsConsole, EscapeArrivesAlone) {
  send_events({press(VK_ESCAPE, 0x1b)});
  EXPECT_EQ(read_everything(), "\x1b");
}

// Alguns consoles informam a tecla Esc sem o caractere correspondente.
TEST_F(WindowsConsole, EscapeArrivesEvenWithoutItsCharacter) {
  send_events({press(VK_ESCAPE)});
  EXPECT_EQ(read_everything(), "\x1b");
}

TEST_F(WindowsConsole, EnterTabAndBackspaceKeepTheirControlCodes) {
  send_events({press(VK_RETURN, L'\r'), press(VK_TAB, L'\t'), press(VK_BACK, L'\b')});
  EXPECT_EQ(read_everything(), "\r\t\b");
}

TEST_F(WindowsConsole, ReleasingAKeyProducesNothing) {
  send_events({press('A', L'a'), key_event('A', L'a', false)});
  EXPECT_EQ(read_everything(), "a");
}

TEST_F(WindowsConsole, KeysWithoutMeaningProduceNothing) {
  send_events({press(VK_SHIFT), press(VK_F1)});
  EXPECT_EQ(read_everything(), "");
}

// O console junta repetições da mesma tecla em um único evento. Sem tratar a contagem, a senha
// "ssh" colada viraria "sh".
TEST_F(WindowsConsole, RepeatCountIsHonored) {
  send_events({press('S', L's', 3), press(VK_UP, 0, 2)});
  EXPECT_EQ(read_everything(), "sss\x1b[A\x1b[A");
}

// A leitura de senha pede um byte por vez.
TEST_F(WindowsConsole, DeliversOneByteAtATime) {
  send_events({press(VK_OEM_1, L'ç', 2)});
  std::string text;
  char byte = 0;
  while (console::read_input({&byte, 1}, kShortWaitMs) == 1) {
    text += byte;
  }
  EXPECT_EQ(text, "\xc3\xa7\xc3\xa7");
}

// Com Alt e números, o caractere chega quando o Alt é solto.
TEST_F(WindowsConsole, CharacterTypedWithAltArrivesOnRelease) {
  send_events({key_event(VK_MENU, L'ç', false)});
  EXPECT_EQ(read_everything(), "\xc3\xa7");
}

TEST_F(WindowsConsole, WindowResizeIsReported) {
  console::resize_pending = false;
  INPUT_RECORD resize{};
  resize.EventType = WINDOW_BUFFER_SIZE_EVENT;
  resize.Event.WindowBufferSizeEvent.dwSize = COORD{120, 40};
  send_events({resize});
  EXPECT_EQ(read_everything(), "");
  EXPECT_TRUE(console::resize_pending.exchange(false));
}
