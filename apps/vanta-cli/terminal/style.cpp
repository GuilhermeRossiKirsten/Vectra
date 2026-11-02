#include "terminal/style.hpp"

#include <cstdlib>

namespace vanta::cli::style {

namespace {

bool colors_enabled() {
  static const bool enabled = std::getenv("NO_COLOR") == nullptr;
  return enabled;
}

// `code` é o código ANSI do estilo. Ao final, "\x1b[0m" volta ao texto normal.
std::string styled(std::string_view code, std::string_view text) {
  if (!colors_enabled()) {
    return std::string(text);
  }
  std::string result = "\x1b[";
  result += code;
  result += 'm';
  result += text;
  result += "\x1b[0m";
  return result;
}

}  // namespace

std::string bold(std::string_view text) {
  return styled("1", text);
}
std::string dim(std::string_view text) {
  return styled("2", text);
}
std::string accent(std::string_view text) {
  return styled("36", text);
}
std::string success(std::string_view text) {
  return styled("32", text);
}
std::string warning(std::string_view text) {
  return styled("33", text);
}
std::string failure(std::string_view text) {
  return styled("31", text);
}

}  // namespace vanta::cli::style
