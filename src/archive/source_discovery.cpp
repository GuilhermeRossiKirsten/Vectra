#include "archive/source_discovery.hpp"

#include <algorithm>
#include <system_error>

#include "archive/filesystem_utils.hpp"
#include "vanta/core/limits.hpp"
#include "vanta/core/log.hpp"
#include "vanta/format/manifest.hpp"

namespace vanta::detail {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kPermissionBits = 0777;

bool is_same_file(const fs::path& first, const fs::path& second) {
  std::error_code ignored;  // se um deles não existe, simplesmente não são o mesmo arquivo
  return fs::equivalent(first, second, ignored);
}

Result<SourceItem> make_item(const fs::path& path, const fs::path& relative_path,
                             const fs::file_status& status) {
  SourceItem item;
  item.path = path;
  item.archive_path = to_utf8(relative_path);
  item.is_directory = fs::is_directory(status);
  item.mode = static_cast<std::uint32_t>(status.permissions()) & kPermissionBits;

  const auto path_check = format::validate_entry_path(item.archive_path);
  if (!path_check) {
    return make_error(path_check.error().code, path_check.error().message + ": " + to_utf8(path));
  }

  std::error_code error;
  const fs::file_time_type modified = fs::last_write_time(path, error);
  if (error) {
    return filesystem_error("cannot read modification time of", path, error);
  }
  item.mtime_unix = std::clamp(to_unix_seconds(modified), limits::kMinModificationTime,
                               limits::kMaxModificationTime);

  if (!item.is_directory) {
    item.size = fs::file_size(path, error);
    if (error) {
      return filesystem_error("cannot read size of", path, error);
    }
  }
  return item;
}

void add_item(SourceItem item, DiscoveredSources& sources) {
  sources.total_bytes += item.size;
  sources.items.push_back(std::move(item));
}

Result<void> walk_directory(const fs::path& root, const fs::path& archive_path,
                            DiscoveredSources& sources) {
  std::error_code error;
  fs::recursive_directory_iterator iterator(root, error);
  if (error) {
    return filesystem_error("cannot read directory", root, error);
  }

  const fs::recursive_directory_iterator end;
  while (iterator != end) {
    const fs::path path = iterator->path();
    const fs::file_status status = iterator->symlink_status(error);
    if (error) {
      return filesystem_error("cannot read metadata of", path, error);
    }

    if (!fs::is_regular_file(status) && !fs::is_directory(status)) {
      log::write(log::Level::Warn, "skipping link or special file: " + to_utf8(path));
      ++sources.skipped;
    } else if (!is_same_file(path, archive_path)) {
      auto item = make_item(path, path.lexically_relative(root), status);
      VANTA_TRY(item);
      add_item(std::move(*item), sources);
    }

    // O erro precisa ser conferido aqui. Ao falhar, o iterador vira `end` e o laço acabaria
    // normalmente: uma pasta sem permissão de leitura faria arquivos sumirem sem nenhum aviso.
    iterator.increment(error);
    if (error) {
      return filesystem_error("cannot read directory", path, error);
    }
  }
  return {};
}

}  // namespace

Result<DiscoveredSources> discover_sources(const fs::path& source, const fs::path& archive_path) {
  std::error_code error;
  const fs::file_status status = fs::symlink_status(source, error);
  if (error) {
    return filesystem_error("cannot access", source, error);
  }

  DiscoveredSources sources;
  if (fs::is_regular_file(status)) {
    auto item = make_item(source, source.filename(), status);
    VANTA_TRY(item);
    add_item(std::move(*item), sources);
    return sources;
  }
  if (!fs::is_directory(status)) {
    return make_error(ErrorCode::InvalidArgument, "source must be a regular file or directory");
  }

  VANTA_TRY(walk_directory(source, archive_path, sources));
  std::ranges::sort(sources.items, {}, &SourceItem::archive_path);
  return sources;
}

}  // namespace vanta::detail
