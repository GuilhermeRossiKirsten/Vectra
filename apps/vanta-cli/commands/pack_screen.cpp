// Tela "Compactar": cria um arquivo .vanta.
#include <array>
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

constexpr std::string_view kTitle = "Compactar";
constexpr std::string_view kExtension = ".vanta";

// A interface oferece três perfis, em vez de expor os níveis de cada algoritmo.
struct CompressionProfile {
  std::string_view label;
  std::string_view description;
  int zstd_level;
  int lz4_level;
};

constexpr std::array<CompressionProfile, 3> kProfiles{{
    {"Rápido", "comprime menos, em menos tempo", 1, 1},
    {"Equilibrado", "boa escolha para o dia a dia", 3, 6},
    {"Máximo", "comprime mais, mas é bem mais lento", 19, 12},
}};

struct PackRequest {
  fs::path source;
  fs::path destination;
  CompressionAlgorithm compression = CompressionAlgorithm::Zstandard;
  std::size_t profile = 1;
  bool encrypt = false;
  bool replace_existing = false;
};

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

// O nome sugerido vem do nome da origem: "./documentos/" vira "documentos.vanta".
std::string suggest_archive_name(const fs::path& source) {
  std::error_code error;
  fs::path normalized = fs::absolute(source, error).lexically_normal();
  if (!normalized.has_filename()) {
    normalized = normalized.parent_path();
  }
  const std::string name = path_to_text(normalized.filename());
  return (name.empty() ? std::string("arquivo") : name) + std::string(kExtension);
}

std::optional<fs::path> ask_source(Terminal& terminal) {
  TextRequest request;
  request.title = kTitle;
  request.prompt = "O que você quer compactar? Informe um arquivo ou uma pasta.";
  request.complete_paths = true;
  request.validate = [](const std::string& text) -> std::string {
    if (text.empty()) {
      return "Informe um caminho.";
    }
    std::error_code error;
    const fs::file_status status = fs::symlink_status(expand_user_path(text), error);
    if (fs::is_symlink(status)) {
      return "Links simbólicos não são aceitos. Informe o caminho real.";
    }
    if (!fs::is_regular_file(status) && !fs::is_directory(status)) {
      return "Caminho não encontrado.";
    }
    return {};
  };

  const auto text = ask_text(terminal, request);
  if (!text.has_value()) {
    return std::nullopt;
  }
  return expand_user_path(*text);
}

fs::path with_vanta_extension(fs::path path) {
  if (path.extension() != kExtension) {
    path += kExtension;
  }
  return path;
}

std::optional<fs::path> ask_destination(Terminal& terminal, const fs::path& source) {
  TextRequest request;
  request.title = kTitle;
  request.prompt = "Onde salvar o arquivo .vanta?";
  request.initial_text = suggest_archive_name(source);
  request.complete_paths = true;
  request.validate = [](const std::string& text) -> std::string {
    if (text.empty()) {
      return "Informe um caminho.";
    }
    const fs::path path = with_vanta_extension(expand_user_path(text));
    std::error_code error;
    if (fs::is_directory(path, error)) {
      return "Esse caminho é uma pasta. Informe o nome do arquivo.";
    }
    const fs::path parent = path.has_parent_path() ? path.parent_path() : fs::path(".");
    if (!fs::is_directory(parent, error)) {
      return "A pasta de destino não existe.";
    }
    return {};
  };

  const auto text = ask_text(terminal, request);
  if (!text.has_value()) {
    return std::nullopt;
  }
  return with_vanta_extension(expand_user_path(*text));
}

// Devolve false se o usuário preferir não substituir o arquivo existente.
bool confirm_replacement(Terminal& terminal, PackRequest& request) {
  std::error_code error;
  if (!fs::exists(request.destination, error)) {
    return true;
  }
  ChoiceRequest choice;
  choice.title = std::string(kTitle);
  choice.intro = {style::warning("Esse arquivo já existe: " + path_to_text(request.destination))};
  choice.choices = {{"Cancelar", "manter o arquivo atual"},
                    {"Substituir", "o arquivo atual será perdido"}};
  const auto answer = ask_choice(terminal, choice);
  request.replace_existing = answer == 1;
  return request.replace_existing;
}

bool ask_compression(Terminal& terminal, PackRequest& request) {
  ChoiceRequest choice;
  choice.title = std::string(kTitle);
  choice.intro = {"Como comprimir?"};
  choice.choices = {{"Zstandard", "recomendado: boa compressão"},
                    {"LZ4", "muito rápido, comprime menos"},
                    {"Sem compressão", "para dados que já estão comprimidos"}};

  constexpr std::array<CompressionAlgorithm, 3> kAlgorithms{
      CompressionAlgorithm::Zstandard, CompressionAlgorithm::LZ4, CompressionAlgorithm::None};
  const auto answer = ask_choice(terminal, choice);
  if (!answer.has_value()) {
    return false;
  }
  request.compression = kAlgorithms[*answer];
  if (request.compression == CompressionAlgorithm::None) {
    return true;
  }

  ChoiceRequest profile_choice;
  profile_choice.title = std::string(kTitle);
  profile_choice.intro = {"Qual perfil de compressão?"};
  profile_choice.initial = request.profile;
  for (const CompressionProfile& profile : kProfiles) {
    profile_choice.choices.push_back(
        {std::string(profile.label), std::string(profile.description)});
  }
  const auto profile = ask_choice(terminal, profile_choice);
  if (!profile.has_value()) {
    return false;
  }
  request.profile = *profile;
  return true;
}

// Pede a senha duas vezes até as duas coincidirem: um erro de digitação aqui deixaria o arquivo
// impossível de abrir.
bool ask_new_password(Terminal& terminal, SecretBuffer& password) {
  SecretBuffer confirmation;
  std::string error;
  while (true) {
    if (!ask_password(terminal, std::string(kTitle), "Escolha uma senha para o arquivo:", error,
                      password)) {
      return false;
    }
    if (!ask_password(terminal, std::string(kTitle), "Digite a senha novamente:", "",
                      confirmation)) {
      password.clear();
      return false;
    }
    if (password.equals(confirmation)) {
      return true;
    }
    error = "As senhas não coincidem. Tente de novo.";
  }
}

bool ask_encryption(Terminal& terminal, PackRequest& request, SecretBuffer& password) {
  ChoiceRequest choice;
  choice.title = std::string(kTitle);
  choice.intro = {"Proteger com senha?"};
  choice.choices = {{"Sim", "cifra o conteúdo e os nomes dos arquivos"},
                    {"Não", "qualquer pessoa com o arquivo poderá lê-lo"}};
  const auto answer = ask_choice(terminal, choice);
  if (!answer.has_value()) {
    return false;
  }
  request.encrypt = *answer == 0;
  return !request.encrypt || ask_new_password(terminal, password);
}

bool confirm_start(Terminal& terminal, const PackRequest& request) {
  std::string compression = to_text(request.compression);
  if (request.compression != CompressionAlgorithm::None) {
    compression += std::format(" ({})", kProfiles[request.profile].label);
  }

  ChoiceRequest choice;
  choice.title = std::string(kTitle);
  choice.intro = {
      std::format("Origem:     {}", path_to_text(request.source)),
      std::format("Destino:    {}", path_to_text(request.destination)),
      std::format("Compressão: {}", compression),
      std::format("Senha:      {}", request.encrypt ? "sim" : "não"),
  };
  choice.choices = {{"Começar", ""}, {"Cancelar", ""}};
  return ask_choice(terminal, choice) == 0;
}

ArchiveOptions make_options(const PackRequest& request, std::string_view password) {
  ArchiveOptions options;
  options.compression = request.compression;
  const CompressionProfile& profile = kProfiles[request.profile];
  options.compression_level =
      request.compression == CompressionAlgorithm::LZ4 ? profile.lz4_level : profile.zstd_level;
  options.force = request.replace_existing;
  if (request.encrypt) {
    options.encryption = EncryptionAlgorithm::XChaCha20Poly1305;
    options.password = password;
  }
  return options;
}

std::vector<std::string> summarize(const PackStats& stats, double seconds) {
  std::vector<std::string> lines = {
      style::success("✓ Arquivo criado"),
      "",
      std::format("Arquivos:       {}", stats.files),
      std::format("Pastas:         {}", stats.directories),
      std::format("Dados:          {}", format_bytes(stats.original_bytes)),
      std::format("Arquivo final:  {}", format_bytes(stats.archive_bytes)),
      std::format("Tempo:          {}", format_duration(seconds)),
  };
  if (stats.skipped > 0) {
    lines.emplace_back();
    lines.push_back(style::warning(
        std::format("Links simbólicos e arquivos especiais ignorados: {}", stats.skipped)));
  }
  return lines;
}

}  // namespace

void run_pack_screen(Terminal& terminal) {
  PackRequest request;
  SecretBuffer password;

  const auto source = ask_source(terminal);
  if (!source.has_value()) {
    return;
  }
  request.source = *source;

  const auto destination = ask_destination(terminal, request.source);
  if (!destination.has_value()) {
    return;
  }
  request.destination = *destination;

  if (!confirm_replacement(terminal, request) || !ask_compression(terminal, request) ||
      !ask_encryption(terminal, request, password) || !confirm_start(terminal, request)) {
    return;
  }

  ProgressScreen progress(terminal, "Compactando");
  ArchiveOptions options = make_options(request, password.view());
  options.on_progress = [&](const Progress& update) { return progress.update(update); };

  const auto stats = Archive(options).pack(request.source, request.destination);
  acknowledge_interrupt();

  if (!stats) {
    show_failure(terminal, std::string(kTitle), stats.error());
    return;
  }
  show_message(terminal, std::string(kTitle), summarize(*stats, progress.elapsed_seconds()));
}

}  // namespace vanta::cli
