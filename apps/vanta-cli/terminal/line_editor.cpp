#include "terminal/line_editor.hpp"

#include <utility>

#include "terminal/text.hpp"

namespace vanta::cli {

namespace {

std::size_t previous_character(std::string_view text, std::size_t position) {
  while (position > 0) {
    --position;
    if (!is_continuation_byte(text[position])) {
      break;
    }
  }
  return position;
}

std::size_t next_character(std::string_view text, std::size_t position) {
  if (position < text.size()) {
    ++position;
  }
  while (position < text.size() && is_continuation_byte(text[position])) {
    ++position;
  }
  return position;
}

}  // namespace

LineEditor::LineEditor(std::string text) : text_(std::move(text)), cursor_(text_.size()) {}

void LineEditor::set_text(std::string text) {
  text_ = std::move(text);
  cursor_ = text_.size();
}

void LineEditor::insert(std::string_view text) {
  text_.insert(cursor_, text);
  cursor_ += text.size();
}

void LineEditor::erase_before_cursor() {
  const std::size_t start = previous_character(text_, cursor_);
  text_.erase(start, cursor_ - start);
  cursor_ = start;
}

void LineEditor::erase_at_cursor() {
  text_.erase(cursor_, next_character(text_, cursor_) - cursor_);
}

void LineEditor::move_left() {
  cursor_ = previous_character(text_, cursor_);
}
void LineEditor::move_right() {
  cursor_ = next_character(text_, cursor_);
}
void LineEditor::move_home() {
  cursor_ = 0;
}
void LineEditor::move_end() {
  cursor_ = text_.size();
}

LineEditor::View LineEditor::view(std::size_t width) const {
  const std::size_t cursor_column = character_count(std::string_view(text_).substr(0, cursor_));
  // Se o cursor passar da largura, o início do texto sai pela esquerda.
  const std::size_t first_column = cursor_column >= width ? cursor_column - width + 1 : 0;
  return {slice_characters(text_, first_column, width), cursor_column - first_column};
}

}  // namespace vanta::cli
