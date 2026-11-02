// Operações de consulta, que leem o arquivo .vanta sem gravar nada no disco.
#include <utility>

#include "archive/archive_reader.hpp"
#include "vanta/archive/archive.hpp"

namespace vanta {

namespace fs = std::filesystem;

namespace {

// Visitor que descarta os dados: serve para percorrer e verificar tudo sem gravar nada.
class DiscardingVisitor final : public detail::ContentVisitor {
 public:
  Result<void> begin_entry(const format::ManifestEntry&) override { return {}; }
  Result<void> write_data(std::span<const std::byte>) override { return {}; }
  Result<void> end_entry(const format::ManifestEntry&) override { return {}; }
};

ArchiveInfo describe_header(const format::Header& header, std::uint64_t file_size) {
  ArchiveInfo info;
  info.version = format::kFormatVersion;
  info.encrypted = header.encrypted();
  info.compression = header.compression;
  info.chunk_size = header.chunk_size;
  info.kdf_params = header.kdf_params;
  info.file_size = file_size;
  return info;
}

}  // namespace

Result<ExtractStats> Archive::verify(const fs::path& archive_path, const ReadOptions& options) {
  auto archive = detail::open_archive(archive_path, options);
  VANTA_TRY(archive);
  DiscardingVisitor visitor;
  return detail::stream_contents(*archive, visitor, options.on_progress);
}

Result<ArchiveInfo> Archive::list(const fs::path& archive_path, const ReadOptions& options) {
  auto archive = detail::open_archive(archive_path, options);
  VANTA_TRY(archive);

  ArchiveInfo info = describe_header(archive->header, archive->file_size);
  info.details =
      ArchiveInfo::Details{archive->footer.chunk_count, archive->footer.total_original_size,
                           std::move(archive->manifest.entries)};
  return info;
}

Result<ArchiveInfo> Archive::inspect(const fs::path& archive_path, const ReadOptions& options) {
  const auto public_header = detail::read_public_header(archive_path);
  VANTA_TRY(public_header);

  // Sem a senha, só o header público pode ser mostrado: o manifesto continua cifrado.
  if (public_header->header.encrypted() && options.password.empty()) {
    return describe_header(public_header->header, public_header->file_size);
  }
  return list(archive_path, options);
}

}  // namespace vanta
