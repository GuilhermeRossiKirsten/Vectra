// O texto de um campo de entrada e a posição do cursor, sem nenhum desenho na tela.
//
// O texto fica em UTF-8, e por isso um caractere pode ocupar vários bytes. O cursor anda de
// caractere em caractere, nunca para o meio de um deles.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace vanta::cli {

class LineEditor {
 public:
  explicit LineEditor(std::string text = {});

  void set_text(std::string text);
  void insert(std::string_view text);
  void erase_before_cursor();  // Backspace
  void erase_at_cursor();      // Delete
  void move_left();
  void move_right();
  void move_home();
  void move_end();

  [[nodiscard]] const std::string& text() const { return text_; }

  // Parte do texto que cabe em `width` caracteres, sempre mantendo o cursor visível.
  struct View {
    std::string text;
    std::size_t cursor_column = 0;
  };
  [[nodiscard]] View view(std::size_t width) const;

 private:
  std::string text_;
  std::size_t cursor_ = 0;  // posição em bytes
};

}  // namespace vanta::cli
