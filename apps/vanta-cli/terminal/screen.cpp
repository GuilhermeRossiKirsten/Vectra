#include "terminal/screen.hpp"

#include <algorithm>
#include <format>
#include <string_view>

#include "terminal/style.hpp"

namespace vanta::cli {

namespace {

constexpr std::size_t kHeaderRows = 4;  // marca, régua, título e uma linha em branco
constexpr std::size_t kFooterRows = 2;  // uma linha em branco e os atalhos

constexpr std::string_view kHideCursor = "\x1b[?25l";
constexpr std::string_view kShowCursor = "\x1b[?25h";
constexpr std::string_view kMoveToTop = "\x1b[H";
constexpr std::string_view kClearToEndOfLine = "\x1b[K";
constexpr std::string_view kClearToEndOfScreen = "\x1b[J";

std::string move_to(std::size_t row, std::size_t column) {
  return std::format("\x1b[{};{}H", row, column);  // o terminal conta a partir de 1
}

void append_line(std::string& output, std::string_view line) {
  output += line;
  output += kClearToEndOfLine;
  output += "\r\n";
}

std::string horizontal_rule(int columns) {
  std::string rule;
  for (int column = 0; column < columns; ++column) {
    rule += "─";
  }
  return rule;
}

}  // namespace

std::size_t body_capacity(const Terminal& terminal) {
  const auto rows = static_cast<std::size_t>(terminal.size().rows);
  const std::size_t reserved = kHeaderRows + kFooterRows;
  return rows > reserved ? rows - reserved : 1;
}

void draw(Terminal& terminal, const Frame& frame) {
  const TerminalSize size = terminal.size();
  const std::size_t visible_lines = std::min(frame.body.size(), body_capacity(terminal));

  // Tudo é montado antes e escrito de uma só vez, para a tela não piscar.
  std::string output(kHideCursor);
  output += kMoveToTop;
  append_line(output, " " + style::bold(style::accent("VANTA")) + "  " +
                          style::dim("Compress. Encrypt. Preserve."));
  append_line(output, style::dim(horizontal_rule(size.columns)));
  append_line(output, " " + style::bold(frame.title));
  append_line(output, "");
  for (std::size_t line = 0; line < visible_lines; ++line) {
    append_line(output, " " + frame.body[line]);
  }
  output += kClearToEndOfScreen;

  output += move_to(static_cast<std::size_t>(size.rows), 1);
  output += " " + style::dim(frame.hints);

  if (frame.cursor.has_value() && frame.cursor->body_line < visible_lines) {
    constexpr std::size_t kLeftMargin = 1;  // o espaço antes de cada linha do corpo
    output +=
        move_to(kHeaderRows + frame.cursor->body_line + 1, kLeftMargin + frame.cursor->column + 1);
    output += kShowCursor;
  }
  terminal.write(output);
}

}  // namespace vanta::cli
