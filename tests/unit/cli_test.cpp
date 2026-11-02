// Testes da lógica da interface que não dependem de um terminal real. O comportamento do programa
// completo é testado em tests/interactive/test_cli.py.
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>

#include "terminal/line_editor.hpp"
#include "terminal/path_completion.hpp"
#include "terminal/secret_buffer.hpp"
#include "terminal/terminal.hpp"
#include "terminal/text.hpp"
#include "terminal/widgets.hpp"

using namespace vanta::cli;
namespace fs = std::filesystem;

TEST(DecodeKey, PlainCharacters) {
  const DecodedKey ascii = decode_key("a");
  EXPECT_EQ(ascii.key.type, KeyType::Character);
  EXPECT_EQ(ascii.key.text, "a");
  EXPECT_EQ(ascii.consumed, 1u);

  const DecodedKey accented = decode_key("çx");  // "ç" ocupa dois bytes
  EXPECT_EQ(accented.key.text, "ç");
  EXPECT_EQ(accented.consumed, 2u);
}

TEST(DecodeKey, ControlKeys) {
  EXPECT_EQ(decode_key("\r").key.type, KeyType::Enter);
  EXPECT_EQ(decode_key("\n").key.type, KeyType::Enter);
  EXPECT_EQ(decode_key("\t").key.type, KeyType::Tab);
  EXPECT_EQ(decode_key("\x7f").key.type, KeyType::Backspace);
  EXPECT_EQ(decode_key("\x01").key.type, KeyType::Unknown);
}

TEST(DecodeKey, EscapeSequences) {
  EXPECT_EQ(decode_key("\x1b[A").key.type, KeyType::Up);
  EXPECT_EQ(decode_key("\x1b[B").key.type, KeyType::Down);
  EXPECT_EQ(decode_key("\x1b[C").key.type, KeyType::Right);
  EXPECT_EQ(decode_key("\x1b[D").key.type, KeyType::Left);
  EXPECT_EQ(decode_key("\x1bOA").key.type, KeyType::Up);
  EXPECT_EQ(decode_key("\x1b[H").key.type, KeyType::Home);
  EXPECT_EQ(decode_key("\x1b[1~").key.type, KeyType::Home);
  EXPECT_EQ(decode_key("\x1b[4~").key.type, KeyType::End);
  EXPECT_EQ(decode_key("\x1b[3~").key.type, KeyType::Delete);
  EXPECT_EQ(decode_key("\x1b[5~").key.type, KeyType::PageUp);
  EXPECT_EQ(decode_key("\x1b[6~").key.type, KeyType::PageDown);
  EXPECT_EQ(decode_key("\x1b[1;5C").key.type, KeyType::Right);  // Ctrl+Seta
  EXPECT_EQ(decode_key("\x1b[99~").key.type, KeyType::Unknown);
}

TEST(DecodeKey, IncompleteInputAsksForMoreBytes) {
  EXPECT_EQ(decode_key("").consumed, 0u);
  EXPECT_EQ(decode_key("\x1b").consumed, 0u);
  EXPECT_EQ(decode_key("\x1b[").consumed, 0u);
  EXPECT_EQ(decode_key("\x1b[1").consumed, 0u);
  EXPECT_EQ(decode_key("\xc3").consumed, 0u);  // primeiro byte de "ç"
}

TEST(DecodeKey, SequenceFollowedByMoreInputConsumesOnlyItself) {
  EXPECT_EQ(decode_key("\x1b[Axyz").consumed, 3u);
  EXPECT_EQ(decode_key("\x1bx").key.type, KeyType::Escape);
  EXPECT_EQ(decode_key("\x1bx").consumed, 1u);
}

TEST(DecodeKey, InvalidUtf8IsIgnored) {
  const DecodedKey decoded = decode_key("\xff");
  EXPECT_EQ(decoded.key.type, KeyType::Unknown);
  EXPECT_EQ(decoded.consumed, 1u);
}

TEST(Selection, WrapsAroundBothEnds) {
  EXPECT_EQ(move_selection(0, 1, 3), 1u);
  EXPECT_EQ(move_selection(2, 1, 3), 0u);
  EXPECT_EQ(move_selection(0, -1, 3), 2u);
  EXPECT_EQ(move_selection(0, 1, 0), 0u);
}

TEST(Scroll, KeepsLastPageFull) {
  EXPECT_EQ(clamp_scroll(0, 100, 10), 0u);
  EXPECT_EQ(clamp_scroll(50, 100, 10), 50u);
  EXPECT_EQ(clamp_scroll(95, 100, 10), 90u);
  EXPECT_EQ(clamp_scroll(5, 3, 10), 0u);
}

TEST(Scroll, KeepsSelectedLineVisible) {
  EXPECT_EQ(first_visible_line(0, 5), 0u);
  EXPECT_EQ(first_visible_line(4, 5), 0u);
  EXPECT_EQ(first_visible_line(5, 5), 1u);
  EXPECT_EQ(first_visible_line(7, 5), 3u);
}

TEST(LineEditor, EditsInTheMiddle) {
  LineEditor editor("abc");
  editor.move_left();
  editor.insert("X");
  EXPECT_EQ(editor.text(), "abXc");
  editor.erase_before_cursor();
  EXPECT_EQ(editor.text(), "abc");
  editor.move_home();
  editor.erase_at_cursor();
  EXPECT_EQ(editor.text(), "bc");
  editor.move_end();
  editor.erase_at_cursor();  // nada depois do cursor
  EXPECT_EQ(editor.text(), "bc");
}

TEST(LineEditor, NeverSplitsUtf8Characters) {
  LineEditor editor("ação");  // "ç" e "ã" têm dois bytes
  editor.move_left();
  editor.move_left();
  EXPECT_EQ(editor.view(80).cursor_column, 2u);
  editor.erase_before_cursor();  // apaga o "ç" inteiro, com seus dois bytes
  EXPECT_EQ(editor.text(), "aão");
  editor.erase_at_cursor();  // apaga o "ã" inteiro
  EXPECT_EQ(editor.text(), "ao");

  LineEditor empty;
  empty.erase_before_cursor();
  empty.move_left();
  empty.move_right();
  EXPECT_EQ(empty.text(), "");
}

TEST(LineEditor, LongTextKeepsCursorVisible) {
  const LineEditor editor("0123456789");
  const LineEditor::View view = editor.view(4);
  EXPECT_EQ(view.text, "789");
  EXPECT_EQ(view.cursor_column, 3u);

  LineEditor at_start("0123456789");
  at_start.move_home();
  EXPECT_EQ(at_start.view(4).text, "0123");
  EXPECT_EQ(at_start.view(4).cursor_column, 0u);
}

TEST(SecretBuffer, RemovesWholeCharactersAndRespectsCapacity) {
  SecretBuffer secret;
  for (const char byte : std::string_view("aç")) {
    EXPECT_TRUE(secret.append(byte));
  }
  EXPECT_EQ(secret.view(), "aç");
  secret.remove_last_character();
  EXPECT_EQ(secret.view(), "a");
  secret.clear();
  EXPECT_TRUE(secret.empty());
  secret.remove_last_character();  // não pode falhar com a senha vazia

  for (std::size_t index = 0; index < SecretBuffer::kCapacity; ++index) {
    EXPECT_TRUE(secret.append('x'));
  }
  EXPECT_FALSE(secret.append('x'));
  EXPECT_EQ(secret.view().size(), SecretBuffer::kCapacity);
}

TEST(SecretBuffer, EqualsComparesContent) {
  SecretBuffer first;
  SecretBuffer second;
  first.append('a');
  EXPECT_FALSE(first.equals(second));
  second.append('a');
  EXPECT_TRUE(first.equals(second));
  second.append('b');
  EXPECT_FALSE(first.equals(second));
}

TEST(Text, CountsAndSlicesCharacters) {
  EXPECT_EQ(character_count("ação"), 4u);
  EXPECT_EQ(slice_characters("ação", 1, 2), "çã");
  EXPECT_EQ(slice_characters("abc", 5, 2), "");
  EXPECT_EQ(pad_right("ç", 3), "ç  ");
  EXPECT_EQ(pad_right("abcd", 2), "abcd");
}

TEST(Text, PrintableNeutralizesTerminalCommands) {
  EXPECT_EQ(printable("relatório çã 日本語.txt"), "relatório çã 日本語.txt");
  EXPECT_EQ(printable("a\x1b[2Jb"), "a�[2Jb");  // ESC: limparia a tela
  EXPECT_EQ(printable("a\xc2\x9b"
                      "2Jb"),
            "a�2Jb");  // CSI de 8 bits, codificado em UTF-8
  EXPECT_EQ(printable("a\x7f\n"), "a��");
  EXPECT_EQ(printable("fim\xc2"), "fim\xc2");  // byte solto no final
}

TEST(Text, ShortensLongPathsInTheMiddle) {
  EXPECT_EQ(shorten_middle("curto", 10), "curto");
  EXPECT_EQ(shorten_middle("0123456789", 5), "01…89");
  EXPECT_EQ(character_count(shorten_middle("açãoaçãoação", 5)), 5u);
}

TEST(Text, FormatsNumbers) {
  EXPECT_EQ(format_bytes(0), "0 B");
  EXPECT_EQ(format_bytes(1023), "1023 B");
  EXPECT_EQ(format_bytes(1536), "1.5 KiB");
  EXPECT_EQ(format_bytes(5ull << 30), "5.0 GiB");
  EXPECT_EQ(format_duration(0.2), "0 s");
  EXPECT_EQ(format_duration(59), "59 s");
  EXPECT_EQ(format_duration(65), "1 min 05 s");
  EXPECT_EQ(format_duration(3700), "1 h 01 min");
  EXPECT_EQ(format_mode(0644), "rw-r--r--");
  EXPECT_EQ(format_mode(0750), "rwxr-x---");
}

TEST(Text, ProgressBarFillsProportionally) {
  EXPECT_EQ(render_progress_bar(0.0, 4), "░░░░");
  EXPECT_EQ(render_progress_bar(0.5, 4), "██░░");
  EXPECT_EQ(render_progress_bar(1.0, 4), "████");
  EXPECT_EQ(render_progress_bar(7.0, 2), "██");   // além do limite
  EXPECT_EQ(render_progress_bar(-1.0, 2), "░░");  // abaixo do limite
}

TEST(PathConversion, KeepsAccentsInBothDirections) {
  const std::string name = "pasta \xc3\xa7\xc3\xa3o \xf0\x9f\x98\x80.txt";
  const fs::path path = text_to_path(name);
  EXPECT_EQ(path_to_text(path), name);
  EXPECT_EQ(path.extension(), fs::path(".txt"));
}

const char kSeparator = static_cast<char>(fs::path::preferred_separator);

class PathCompletionTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ =
        fs::temp_directory_path() / ("vanta_cli_test_" + std::to_string(std::random_device{}()));
    fs::create_directories(root_ / "documentos");
    fs::create_directories(root_ / "dados");
    std::ofstream(root_ / "relatorio.txt") << "x";
    std::ofstream(root_ / ".oculto") << "x";
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string typed(const std::string& text) const {
    return path_to_text(root_) + kSeparator + text;
  }

  fs::path root_;
};

TEST_F(PathCompletionTest, SingleMatchIsCompleted) {
  EXPECT_EQ(complete_path(typed("rel")).text, typed("relatorio.txt"));
  EXPECT_TRUE(complete_path(typed("rel")).candidates.empty());
}

TEST_F(PathCompletionTest, DirectoriesGetATrailingSlash) {
  EXPECT_EQ(complete_path(typed("doc")).text, typed("documentos") + kSeparator);
}

TEST_F(PathCompletionTest, AmbiguousNamesStopAtSharedPrefix) {
  const PathCompletion completion = complete_path(typed("d"));
  EXPECT_EQ(completion.text, typed("d"));
  ASSERT_EQ(completion.candidates.size(), 2u);
  EXPECT_EQ(completion.candidates[0], "dados");
  EXPECT_EQ(completion.candidates[1], "documentos");
}

TEST_F(PathCompletionTest, NoMatchKeepsText) {
  EXPECT_EQ(complete_path(typed("zzz")).text, typed("zzz"));
}

TEST_F(PathCompletionTest, HiddenFilesRequireLeadingDot) {
  EXPECT_EQ(complete_path(typed("")).candidates.size(), 3u);
  EXPECT_EQ(complete_path(typed(".ocu")).text, typed(".oculto"));
}

TEST(PathExpansion, ReplacesLeadingTilde) {
#ifdef _WIN32
  _putenv_s("USERPROFILE", "/casa/usuario");
#else
  setenv("HOME", "/casa/usuario", 1);
#endif
  EXPECT_EQ(expand_user_path("~"), fs::path("/casa/usuario"));
  EXPECT_EQ(expand_user_path("~/docs"), fs::path("/casa/usuario/docs"));
  EXPECT_EQ(expand_user_path("~outro"), fs::path("~outro"));
  EXPECT_EQ(expand_user_path("docs/~"), fs::path("docs/~"));
}
