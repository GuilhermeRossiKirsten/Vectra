// Telas "Extrair" e "Verificar".
#include <format>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "commands/common.hpp"
#include "commands/screens.hpp"
#include "terminal/path_completion.hpp"
#include "terminal/style.hpp"
#include "terminal/text.hpp"
#include "terminal/widgets.hpp"

namespace vanta::cli {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kExtractTitle = "Extrair";
constexpr std::string_view kVerifyTitle = "Verificar";

std::optional<fs::path> ask_destination(Terminal& terminal, const fs::path& archive_path) {
  TextRequest request;
  request.title = kExtractTitle;
  request.prompt = "Em qual pasta extrair?";
  request.initial_text = path_to_text(archive_path.stem());
  request.complete_paths = true;
  request.validate = [](const std::string& text) -> std::string {
    if (text.empty()) {
      return "Informe uma pasta.";
    }
    std::error_code error;
    const fs::file_status status = fs::symlink_status(expand_user_path(text), error);
    if (fs::exists(status) && !fs::is_directory(status)) {
      return "Esse caminho existe e não é uma pasta.";
    }
    return {};
  };

  const auto text = ask_text(terminal, request);
  if (!text.has_value()) {
    return std::nullopt;
  }
  return expand_user_path(*text);
}

bool folder_has_content(const fs::path& folder) {
  std::error_code error;
  return fs::is_directory(folder, error) && !fs::is_empty(folder, error);
}

// Uma pasta com conteúdo só recebe os arquivos se o usuário concordar explicitamente com a mescla.
// Devolve sem valor se ele desistir.
std::optional<bool> ask_merge_permission(Terminal& terminal, const fs::path& destination) {
  if (!folder_has_content(destination)) {
    return false;
  }
  ChoiceRequest choice;
  choice.title = std::string(kExtractTitle);
  choice.intro = {style::warning("A pasta já tem conteúdo: " + path_to_text(destination))};
  choice.choices = {{"Cancelar", "não alterar a pasta"},
                    {"Mesclar", "arquivos com o mesmo nome serão substituídos"}};
  if (ask_choice(terminal, choice) != 1) {
    return std::nullopt;
  }
  return true;
}

}  // namespace

void run_extract_screen(Terminal& terminal) {
  const std::string title(kExtractTitle);
  SecretBuffer password;

  const auto archive_path = ask_archive_path(terminal, title);
  if (!archive_path.has_value() ||
      !ask_password_if_needed(terminal, title, *archive_path, password)) {
    return;
  }
  const auto destination = ask_destination(terminal, *archive_path);
  if (!destination.has_value()) {
    return;
  }
  const auto merge = ask_merge_permission(terminal, *destination);
  if (!merge.has_value()) {
    return;
  }

  ProgressScreen progress(terminal, "Extraindo");
  ExtractOptions options;
  options.password = password.view();
  options.force = *merge;
  options.on_progress = [&](const Progress& update) { return progress.update(update); };

  const auto stats = Archive::extract(*archive_path, *destination, options);
  acknowledge_interrupt();

  if (!stats) {
    show_failure(terminal, title, stats.error());
    return;
  }
  show_message(
      terminal, title,
      {style::success("✓ Conteúdo extraído e verificado"), "",
       std::format("Pasta:    {}", destination->string()),
       std::format("Arquivos: {}", stats->files), std::format("Pastas:   {}", stats->directories),
       std::format("Dados:    {}", format_bytes(stats->bytes)),
       std::format("Tempo:    {}", format_duration(progress.elapsed_seconds()))});
}

void run_verify_screen(Terminal& terminal) {
  const std::string title(kVerifyTitle);
  SecretBuffer password;

  const auto archive_path = ask_archive_path(terminal, title);
  if (!archive_path.has_value() ||
      !ask_password_if_needed(terminal, title, *archive_path, password)) {
    return;
  }

  ProgressScreen progress(terminal, "Verificando");
  ReadOptions options;
  options.password = password.view();
  options.on_progress = [&](const Progress& update) { return progress.update(update); };

  const auto stats = Archive::verify(*archive_path, options);
  acknowledge_interrupt();

  if (!stats) {
    show_failure(terminal, title, stats.error());
    return;
  }
  show_message(
      terminal, title,
      {style::success("✓ Arquivo íntegro: todos os dados foram conferidos"), "",
       std::format("Arquivos: {}", stats->files), std::format("Pastas:   {}", stats->directories),
       std::format("Dados:    {}", format_bytes(stats->bytes)),
       std::format("Tempo:    {}", format_duration(progress.elapsed_seconds()))});
}

}  // namespace vanta::cli
