// Extração segura. As regras adotadas estão explicadas em docs/adr/0003-extracao-segura.md.
//
// Um arquivo .vanta pode ser malicioso, e nada do que está nele é gravado no destino final antes de
// ser totalmente verificado. O ponto de entrada, Archive::extract, fica no final deste arquivo.
#include <cerrno>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "archive/archive_reader.hpp"
#include "archive/filesystem_utils.hpp"
#include "vanta/archive/archive.hpp"

namespace vanta {

namespace fs = std::filesystem;
using detail::filesystem_error;

namespace {

constexpr std::uint32_t kPermissionBits = 0777;

fs::perms to_perms(std::uint32_t mode) {
  return static_cast<fs::perms>(mode & kPermissionBits);
}

// Devolve o caminho absoluto, sem "." nem ".." e sem barra final. A barra final importa: em
// "saida/", o `parent_path()` é a própria "saida", e a área temporária acabaria dentro do destino.
Result<fs::path> normalize_destination(const fs::path& destination) {
  std::error_code error;
  fs::path normalized = fs::absolute(destination, error).lexically_normal();
  if (error) {
    return filesystem_error("cannot resolve", destination, error);
  }
  if (!normalized.has_filename()) {
    normalized = normalized.parent_path();
  }
  return normalized;
}

enum class PublishMode {
  Rename,  // o destino não existe ou está vazio: um único rename, atômico
  Merge,   // o destino tem conteúdo e `force` foi pedido: um arquivo de cada vez
};

Result<PublishMode> choose_publish_mode(const fs::path& destination, bool force) {
  std::error_code error;
  const fs::file_status status = fs::symlink_status(destination, error);
  if (status.type() == fs::file_type::not_found) {
    return PublishMode::Rename;
  }
  if (status.type() == fs::file_type::none) {
    return filesystem_error("cannot access", destination, error);
  }
  if (fs::is_symlink(status)) {
    return make_error(ErrorCode::InvalidArgument, "destination is a symbolic link");
  }
  if (!fs::is_directory(status)) {
    return make_error(ErrorCode::InvalidArgument, "destination exists and is not a directory");
  }

  const bool is_empty = fs::is_empty(destination, error);
  if (error) {
    return filesystem_error("cannot read", destination, error);
  }
  if (is_empty) {
    return PublishMode::Rename;
  }
  if (!force) {
    return make_error(ErrorCode::InvalidArgument, "destination is not empty (use force to merge)");
  }
  return PublishMode::Merge;
}

// Cria uma pasta acessível só pelo dono. No Unix, a permissão vem já no `mkdir`, sem um instante em
// que a pasta exista aberta. No Windows, ela herda as permissões da pasta pai.
Result<void> create_private_directory(const fs::path& path) {
#ifdef _WIN32
  std::error_code error;
  if (!fs::create_directory(path, error)) {
    return filesystem_error("cannot create directory", path, error);
  }
#else
  if (::mkdir(path.c_str(), 0700) != 0) {
    const std::error_code error(errno, std::generic_category());
    return filesystem_error("cannot create directory", path, error);
  }
#endif
  return {};
}

// Grava as entradas do arquivo .vanta na área temporária.
class StagingWriter final : public detail::ContentVisitor {
 public:
  explicit StagingWriter(fs::path root) : root_(std::move(root)) {}

  Result<void> begin_entry(const format::ManifestEntry& entry) override {
    const auto target = resolve(entry);
    VANTA_TRY(target);
    if (entry.type == format::EntryType::Directory) {
      return create_directory(*target, entry);
    }
    return open_file(*target);
  }

  Result<void> write_data(std::span<const std::byte> data) override {
    return current_file_.write(data);
  }

  Result<void> end_entry(const format::ManifestEntry& entry) override {
    if (entry.type == format::EntryType::Directory) {
      return {};
    }
    VANTA_TRY(current_file_.flush());
    current_file_ = io::File{};
    return apply_metadata(root_ / detail::from_utf8(entry.path), entry.mode, entry.mtime_unix);
  }

  // Aplica permissões e datas das pastas. Fica para o final por dois motivos: uma pasta somente
  // leitura impediria gravar dentro dela, e cada arquivo criado alteraria a data da pasta. A ordem
  // inversa trata as pastas mais internas primeiro.
  Result<void> apply_directory_metadata() {
    for (auto directory = directories_.rbegin(); directory != directories_.rend(); ++directory) {
      VANTA_TRY(apply_metadata(directory->path, directory->mode, directory->mtime_unix));
    }
    return {};
  }

 private:
  struct StagedDirectory {
    fs::path path;
    std::uint32_t mode;
    std::int64_t mtime_unix;
  };

  // A política de caminhos do manifesto já recusa ".." e caminhos absolutos. Esta verificação é uma
  // segunda barreira. Links simbólicos não são um risco aqui, porque só este código escreve nesta
  // área temporária e ele nunca cria links.
  Result<fs::path> resolve(const format::ManifestEntry& entry) const {
    fs::path target = root_ / detail::from_utf8(entry.path);
    const fs::path relative = target.lexically_relative(root_);
    if (relative.empty() || *relative.begin() == "..") {
      return make_error(ErrorCode::InvalidFormat, "path escapes destination: " + entry.path);
    }
    return target;
  }

  Result<void> create_directory(const fs::path& target, const format::ManifestEntry& entry) {
    std::error_code error;
    fs::create_directories(target, error);
    if (error) {
      return filesystem_error("cannot create directory", target, error);
    }
    directories_.push_back({target, entry.mode, entry.mtime_unix});
    return {};
  }

  Result<void> open_file(const fs::path& target) {
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    if (error) {
      return filesystem_error("cannot create directory", target.parent_path(), error);
    }
    // Dois nomes podem levar ao mesmo arquivo em sistemas que ignoram maiúsculas ou normalizam
    // Unicode.
    if (fs::exists(fs::symlink_status(target, error))) {
      return make_error(ErrorCode::InvalidFormat, "conflicting path: " + detail::to_utf8(target));
    }
    auto file = io::File::open(target, io::OpenMode::WriteTruncate);
    VANTA_TRY(file);
    current_file_ = std::move(*file);
    return {};
  }

  static Result<void> apply_metadata(const fs::path& path, std::uint32_t mode,
                                     std::int64_t mtime_unix) {
    std::error_code error;
    // A data vem primeiro porque a permissão final pode ser mais restrita. Uma falha aqui é
    // tolerada: alguns sistemas de arquivos não aceitam certas datas, e o conteúdo continua
    // correto.
    fs::last_write_time(path, detail::from_unix_seconds(mtime_unix), error);

    fs::permissions(path, to_perms(mode), fs::perm_options::replace, error);
    if (error) {
      return filesystem_error("cannot set permissions of", path, error);
    }
    return {};
  }

  fs::path root_;
  io::File current_file_;
  std::vector<StagedDirectory> directories_;
};

// Lista tudo o que há em `root`, em caminhos relativos. Uma pasta sempre aparece antes do conteúdo
// dela.
Result<std::vector<fs::path>> list_tree(const fs::path& root) {
  std::error_code error;
  fs::recursive_directory_iterator iterator(root, error);
  if (error) {
    return filesystem_error("cannot read", root, error);
  }

  std::vector<fs::path> items;
  const fs::recursive_directory_iterator end;
  while (iterator != end) {
    items.push_back(iterator->path().lexically_relative(root));
    iterator.increment(error);
    if (error) {
      return filesystem_error("cannot read", root, error);
    }
  }
  return items;
}

// Recusa escrever através de um link simbólico, o que poderia alterar arquivos fora do destino, e
// recusa trocar uma pasta por um arquivo, ou o contrário.
Result<void> check_merge_target(const fs::path& staged_item, const fs::path& target) {
  std::error_code ignored;  // um destino inexistente é o caso normal, sem conflito
  const fs::file_status target_status = fs::symlink_status(target, ignored);
  if (!fs::exists(target_status)) {
    return {};
  }
  if (fs::is_symlink(target_status)) {
    return make_error(ErrorCode::InvalidArgument,
                      "refusing to write through symbolic link: " + detail::to_utf8(target));
  }
  if (fs::is_directory(staged_item, ignored) != fs::is_directory(target_status)) {
    return make_error(ErrorCode::InvalidArgument,
                      "file and directory conflict: " + detail::to_utf8(target));
  }
  return {};
}

Result<void> move_merged_item(const fs::path& staged_item, const fs::path& target) {
  std::error_code error;
  if (fs::is_directory(staged_item, error)) {
    fs::create_directories(target, error);
  } else {
    fs::rename(staged_item, target, error);
  }
  if (error) {
    return filesystem_error("cannot publish", target, error);
  }
  return {};
}

// Todas as verificações rodam antes da primeira alteração: um conflito não deixa o destino pela
// metade.
Result<void> publish_by_merging(const fs::path& content_root, const fs::path& destination) {
  const auto items = list_tree(content_root);
  VANTA_TRY(items);
  for (const fs::path& item : *items) {
    VANTA_TRY(check_merge_target(content_root / item, destination / item));
  }
  for (const fs::path& item : *items) {
    VANTA_TRY(move_merged_item(content_root / item, destination / item));
  }
  return {};
}

Result<void> publish_by_renaming(const fs::path& content_root, const fs::path& destination) {
  std::error_code error;
  fs::remove(destination,
             error);  // só apaga uma pasta vazia; a causa de uma falha aparece no rename
  fs::rename(content_root, destination, error);
  if (error) {
    return filesystem_error("cannot publish", destination, error);
  }
  return {};
}

}  // namespace

Result<ExtractStats> Archive::extract(const fs::path& archive_path, const fs::path& destination,
                                      const ExtractOptions& options) {
  // 1. Confere o destino e os metadados, antes de criar qualquer coisa no disco.
  const auto target = normalize_destination(destination);
  VANTA_TRY(target);
  const auto publish_mode = choose_publish_mode(*target, options.force);
  VANTA_TRY(publish_mode);
  auto archive = detail::open_archive(archive_path, options);
  VANTA_TRY(archive);

  // 2. Prepara a área temporária ao lado do destino, para que o rename final fique no mesmo sistema
  //    de arquivos. São duas pastas: a externa, privada, esconde dos outros usuários os dados ainda
  //    não verificados; a interna ("content") é a que vira o destino, com as permissões normais.
  std::error_code error;
  fs::create_directories(target->parent_path(), error);
  if (error) {
    return filesystem_error("cannot create directory", target->parent_path(), error);
  }
  const fs::path staging_root =
      target->parent_path() / (".vanta-extract-" + detail::random_hex_suffix());
  VANTA_TRY(create_private_directory(staging_root));
  const detail::ScopedPathRemover remove_staging(staging_root);

  const fs::path content_root = staging_root / "content";
  fs::create_directory(content_root, error);
  if (error) {
    return filesystem_error("cannot create directory", content_root, error);
  }

  // 3. Extrai e verifica tudo na área temporária.
  StagingWriter writer(content_root);
  const auto stats = detail::stream_contents(*archive, writer, options.on_progress);
  VANTA_TRY(stats);

  // 4. Publica, agora que tudo foi verificado. Na mescla, as pastas de destino mantêm as permissões
  //    que já tinham, e aplicar as do arquivo agora impediria mover o conteúdo para fora delas.
  if (*publish_mode == PublishMode::Merge) {
    VANTA_TRY(publish_by_merging(content_root, *target));
    return *stats;
  }
  VANTA_TRY(writer.apply_directory_metadata());
  VANTA_TRY(publish_by_renaming(content_root, *target));
  return *stats;
}

}  // namespace vanta
