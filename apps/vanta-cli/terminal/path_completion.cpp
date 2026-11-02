#include "terminal/path_completion.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "terminal/text.hpp"

namespace vanta::cli {

namespace fs = std::filesystem;

namespace {

// No Windows, a barra invertida também separa pastas, e os dois-pontos separam o disco do resto,
// como em "C:docs".
#ifdef _WIN32
constexpr std::string_view kNameBoundaries = "/\\:";
constexpr std::string_view kDirectorySeparators = "/\\";
#else
constexpr std::string_view kNameBoundaries = "/";
constexpr std::string_view kDirectorySeparators = "/";
#endif

std::size_t common_prefix_size(std::string_view first, std::string_view second) {
  const auto [first_end, second_end] = std::ranges::mismatch(first, second);
  return static_cast<std::size_t>(first_end - first.begin());
}

// Não corta um caractere UTF-8 ao meio: recua até o início do caractere.
std::size_t keep_whole_characters(std::string_view text, std::size_t size) {
  while (size > 0 && size < text.size() && is_continuation_byte(text[size])) {
    --size;
  }
  return size;
}

struct DirectoryMatches {
  std::vector<std::string> names;
  bool only_match_is_directory = false;
};

DirectoryMatches find_matches(const fs::path& directory, const std::string& prefix) {
  DirectoryMatches matches;
  std::error_code error;
  bool last_is_directory = false;

  fs::directory_iterator iterator(directory, error);
  const fs::directory_iterator end;
  while (!error && iterator != end) {
    const std::string name = path_to_text(iterator->path().filename());
    const bool hidden = name.starts_with('.') && !prefix.starts_with('.');
    if (name.starts_with(prefix) && !hidden) {
      matches.names.push_back(name);
      std::error_code ignored;
      last_is_directory = iterator->is_directory(ignored);
    }
    iterator.increment(error);
  }

  std::ranges::sort(matches.names);
  matches.only_match_is_directory = matches.names.size() == 1 && last_is_directory;
  return matches;
}

std::optional<fs::path> home_directory() {
#ifdef _WIN32
  const wchar_t* home = _wgetenv(L"USERPROFILE");  // a versão em UTF-16 não perde acentos
#else
  const char* home = std::getenv("HOME");
#endif
  if (home == nullptr) {
    return std::nullopt;
  }
  return fs::path(home);
}

}  // namespace

fs::path expand_user_path(const std::string& text) {
  const std::optional<fs::path> home = home_directory();
  if (!home.has_value() || text.empty() || text[0] != '~') {
    return text_to_path(text);
  }
  if (text.size() == 1) {
    return *home;
  }
  if (kDirectorySeparators.contains(text[1])) {
    return *home / text_to_path(text.substr(2));
  }
  return text_to_path(text);  // "~outro" é um nome comum aqui
}

PathCompletion complete_path(const std::string& typed) {
  // Separa o texto em pasta e início do nome: "docs/rel" vira "docs/" e "rel".
  const std::size_t boundary = typed.find_last_of(kNameBoundaries);
  const std::size_t name_start = boundary == std::string::npos ? 0 : boundary + 1;
  const std::string directory_text = typed.substr(0, name_start);
  const std::string prefix = typed.substr(name_start);

  const fs::path directory =
      directory_text.empty() ? fs::path(".") : expand_user_path(directory_text);
  const DirectoryMatches matches = find_matches(directory, prefix);

  if (matches.names.empty()) {
    return {typed, {}};
  }
  if (matches.names.size() == 1) {
    std::string completed = directory_text + matches.names[0];
    if (matches.only_match_is_directory) {
      completed += static_cast<char>(fs::path::preferred_separator);
    }
    return {std::move(completed), {}};
  }

  std::size_t shared = matches.names[0].size();
  for (const std::string& name : matches.names) {
    shared = std::min(shared, common_prefix_size(matches.names[0], name));
  }
  shared = keep_whole_characters(matches.names[0], shared);
  return {directory_text + matches.names[0].substr(0, shared), matches.names};
}

}  // namespace vanta::cli
