// Telas "Listar" e "Inspecionar", que só leem informações do arquivo.
#include <format>
#include <string>
#include <vector>

#include "commands/common.hpp"
#include "commands/screens.hpp"
#include "terminal/style.hpp"
#include "terminal/text.hpp"
#include "terminal/widgets.hpp"

namespace vanta::cli {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kListTitle = "Listar";
constexpr std::string_view kInspectTitle = "Inspecionar";

std::string to_text(CompressionAlgorithm algorithm) {
  switch (algorithm) {
    case CompressionAlgorithm::Zstandard:
      return "Zstandard";
    case CompressionAlgorithm::LZ4:
      return "LZ4";
    case CompressionAlgorithm::None:
      return "sem compressão";
  }
  return "desconhecida";
}

std::string format_entry(const format::ManifestEntry& entry) {
  const bool is_directory = entry.type == format::EntryType::Directory;
  const std::string size = is_directory ? "-" : format_bytes(entry.original_size);
  return std::format("{:<6} {:>10}  {}  {}  {}", is_directory ? "pasta" : "arq.", size,
                     format_mode(entry.mode), format_time(entry.mtime_unix), printable(entry.path));
}

std::vector<std::string> describe(const fs::path& path, const ArchiveInfo& info) {
  std::vector<std::string> lines = {
      std::format("Arquivo:            {}", path_to_text(path)),
      std::format("Tamanho:            {}", format_bytes(info.file_size)),
      std::format("Versão do formato:  {}", info.version),
      std::format("Compressão:         {}", to_text(info.compression)),
      std::format("Tamanho do chunk:   {}", format_bytes(info.chunk_size)),
  };
  if (info.encrypted) {
    lines.push_back("Criptografia:       XChaCha20-Poly1305");
    lines.push_back(std::format("Derivação de chave: Argon2id, {} passadas, {}",
                                info.kdf_params.opslimit,
                                format_bytes(info.kdf_params.memlimit_bytes)));
  } else {
    lines.push_back(style::warning("Criptografia:       nenhuma"));
  }

  lines.emplace_back();
  if (!info.details.has_value()) {
    lines.push_back(style::dim("A lista de arquivos está cifrada. Use \"Listar\" com a senha."));
    return lines;
  }
  lines.push_back(std::format("Entradas:           {}", info.details->entries.size()));
  lines.push_back(std::format("Chunks:             {}", info.details->chunk_count));
  lines.push_back(
      std::format("Dados originais:    {}", format_bytes(info.details->total_original_size)));
  return lines;
}

}  // namespace

void run_list_screen(Terminal& terminal) {
  const std::string title(kListTitle);
  SecretBuffer password;

  const auto archive_path = ask_archive_path(terminal, title);
  if (!archive_path.has_value() ||
      !ask_password_if_needed(terminal, title, *archive_path, password)) {
    return;
  }

  ProgressScreen progress(terminal, "Abrindo o arquivo");
  ReadOptions options;
  options.password = password.view();
  options.on_progress = [&](const Progress& update) { return progress.update(update); };

  const auto info = Archive::list(*archive_path, options);
  acknowledge_interrupt();
  if (!info) {
    show_failure(terminal, title, info.error());
    return;
  }

  std::vector<std::string> lines;
  lines.reserve(info->details->entries.size());
  for (const format::ManifestEntry& entry : info->details->entries) {
    lines.push_back(format_entry(entry));
  }
  const std::string header = std::format("{:<6} {:>10}  {:<9}  {:<16}  {}", "tipo", "tamanho",
                                         "permissão", "modificado", "caminho");
  show_scrollable(terminal, path_to_text(archive_path->filename()), {style::dim(header)}, lines);
}

void run_inspect_screen(Terminal& terminal) {
  const std::string title(kInspectTitle);
  const auto archive_path = ask_archive_path(terminal, title);
  if (!archive_path.has_value()) {
    return;
  }
  const auto info = Archive::inspect(*archive_path, {});
  if (!info) {
    show_failure(terminal, title, info.error());
    return;
  }
  show_message(terminal, title, describe(*archive_path, *info));
}

}  // namespace vanta::cli
