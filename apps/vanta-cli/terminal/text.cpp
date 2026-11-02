#include "terminal/text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <format>

namespace vanta::cli {

namespace {

// Posição em bytes do caractere de número `index`, ou o fim do texto.
std::size_t byte_offset(std::string_view text, std::size_t index) {
  std::size_t offset = 0;
  for (std::size_t skipped = 0; skipped < index && offset < text.size(); ++skipped) {
    ++offset;
    while (offset < text.size() && is_continuation_byte(text[offset])) {
      ++offset;
    }
  }
  return offset;
}

// As duas funções fazem o mesmo, mas cada sistema tem a sua, com os argumentos em outra ordem.
bool to_local_time(std::time_t time, std::tm& result) {
#ifdef _WIN32
  return localtime_s(&result, &time) == 0;
#else
  return localtime_r(&time, &result) != nullptr;
#endif
}

}  // namespace

std::string path_to_text(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

std::filesystem::path text_to_path(std::string_view text) {
  const auto* characters = reinterpret_cast<const char8_t*>(text.data());
  return std::filesystem::path(std::u8string_view(characters, text.size()));
}

bool is_continuation_byte(char byte) {
  return (static_cast<unsigned char>(byte) & 0xc0u) == 0x80u;
}

std::size_t character_count(std::string_view text) {
  return static_cast<std::size_t>(
      std::ranges::count_if(text, [](char byte) { return !is_continuation_byte(byte); }));
}

std::string slice_characters(std::string_view text, std::size_t first, std::size_t count) {
  const std::size_t start = byte_offset(text, first);
  const std::string_view rest = text.substr(start);
  return std::string(rest.substr(0, byte_offset(rest, count)));
}

std::string printable(std::string_view text) {
  constexpr std::string_view kReplacement = "�";
  std::string result;
  result.reserve(text.size());
  for (std::size_t index = 0; index < text.size(); ++index) {
    const auto byte = static_cast<unsigned char>(text[index]);
    const bool is_ascii_control = byte < 0x20 || byte == 0x7f;

    // Os controles C1 (U+0080 a U+009F) ocupam dois bytes em UTF-8: 0xC2 seguido de 0x80 a 0x9F.
    const bool is_c1_control = byte == 0xc2 && index + 1 < text.size() &&
                               static_cast<unsigned char>(text[index + 1]) >= 0x80 &&
                               static_cast<unsigned char>(text[index + 1]) <= 0x9f;
    if (is_c1_control) {
      ++index;
    }
    if (is_ascii_control || is_c1_control) {
      result += kReplacement;
    } else {
      result += text[index];
    }
  }
  return result;
}

std::string pad_right(std::string_view text, std::size_t width) {
  const std::size_t length = character_count(text);
  std::string result(text);
  if (length < width) {
    result.append(width - length, ' ');
  }
  return result;
}

std::string shorten_middle(std::string_view text, std::size_t max_characters) {
  const std::size_t length = character_count(text);
  if (length <= max_characters) {
    return std::string(text);
  }
  if (max_characters == 0) {
    return {};
  }
  const std::size_t kept = max_characters - 1;  // um caractere fica para as reticências
  const std::size_t head = kept / 2;
  const std::size_t tail = kept - head;
  return slice_characters(text, 0, head) + "…" + slice_characters(text, length - tail, tail);
}

std::string format_bytes(std::uint64_t bytes) {
  constexpr std::array<std::string_view, 5> kUnits{"B", "KiB", "MiB", "GiB", "TiB"};
  auto value = static_cast<double>(bytes);
  std::size_t unit = 0;
  while (value >= 1024.0 && unit + 1 < kUnits.size()) {
    value /= 1024.0;
    ++unit;
  }
  if (unit == 0) {
    return std::format("{} B", bytes);
  }
  return std::format("{:.1f} {}", value, kUnits[unit]);
}

std::string format_duration(double seconds) {
  const auto total = static_cast<std::uint64_t>(std::llround(std::max(seconds, 0.0)));
  if (total < 60) {
    return std::format("{} s", total);
  }
  if (total < 3600) {
    return std::format("{} min {:02} s", total / 60, total % 60);
  }
  return std::format("{} h {:02} min", total / 3600, (total % 3600) / 60);
}

std::string format_mode(std::uint32_t mode) {
  std::string result = "---------";
  constexpr std::string_view kLetters = "rwx";
  for (std::size_t bit = 0; bit < result.size(); ++bit) {
    const std::uint32_t mask = 0400u >> bit;
    if ((mode & mask) != 0) {
      result[bit] = kLetters[bit % kLetters.size()];
    }
  }
  return result;
}

std::string format_time(std::int64_t unix_time) {
  const auto time = static_cast<std::time_t>(unix_time);
  std::tm local_time{};
  if (!to_local_time(time, local_time)) {
    return "?";
  }
  std::array<char, 32> buffer;
  const std::size_t size =
      std::strftime(buffer.data(), buffer.size(), "%Y-%m-%d %H:%M", &local_time);
  return std::string(buffer.data(), size);
}

std::string render_progress_bar(double fraction, std::size_t width) {
  const double clamped = std::clamp(fraction, 0.0, 1.0);
  const auto filled = static_cast<std::size_t>(std::llround(clamped * static_cast<double>(width)));

  std::string bar;
  for (std::size_t cell = 0; cell < width; ++cell) {
    bar += cell < filled ? "█" : "░";
  }
  return bar;
}

}  // namespace vanta::cli
