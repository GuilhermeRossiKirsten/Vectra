// Criação de um arquivo .vanta. O ponto de entrada, Archive::pack, fica no final deste arquivo e
// pode ser lido como um resumo das etapas.
#include <utility>
#include <vector>

#include "archive/archive_ciphers.hpp"
#include "archive/chunk_codec.hpp"
#include "archive/filesystem_utils.hpp"
#include "archive/progress.hpp"
#include "archive/source_discovery.hpp"
#include "vanta/archive/archive.hpp"
#include "vanta/crypto/secure.hpp"
#include "vanta/format/chunk.hpp"
#include "vanta/format/footer.hpp"
#include "vanta/format/header.hpp"
#include "vanta/io/file.hpp"

namespace vanta {

namespace fs = std::filesystem;
using detail::ArchiveCiphers;
using detail::ChunkCodec;
using detail::SourceItem;

namespace {

Result<void> check_pack_request(const ArchiveOptions& options, const fs::path& archive_path) {
  const bool encrypted = options.encryption != EncryptionAlgorithm::None;
  if (encrypted && options.password.empty()) {
    return make_error(ErrorCode::InvalidArgument, "encryption requires a password");
  }
  std::error_code ignored;  // se não der para saber se existe, a escrita informará o problema
  if (!options.force && fs::exists(archive_path, ignored)) {
    return make_error(ErrorCode::InvalidArgument, "output already exists (use force to replace): " +
                                                      detail::to_utf8(archive_path));
  }
  return {};
}

format::Header build_header(const ArchiveOptions& options) {
  format::Header header;
  header.compression = options.compression;
  header.chunk_size = options.chunk_size;
  if (options.encryption != EncryptionAlgorithm::None) {
    header.flags = format::kFlagEncrypted;
    header.encryption = options.encryption;
    header.kdf = format::KdfAlgorithm::Argon2id;
    header.kdf_params = options.kdf_params;
    // Valores novos a cada arquivo: mesmo com a mesma senha, as chaves e os nonces nunca se
    // repetem.
    crypto::random_bytes(header.salt);
    crypto::random_bytes(header.nonce_prefix);
  }
  return header;
}

std::unexpected<Error> with_path(const Error& error, const fs::path& path) {
  return make_error(error.code, error.message + ": " + path.string());
}

// Escreve as partes do arquivo .vanta na ordem em que elas aparecem no disco.
class ArchiveWriter {
 public:
  ArchiveWriter(io::File output, const format::Header& header, const ArchiveCiphers& ciphers,
                std::unique_ptr<Compressor> compressor, const ProgressCallback& on_progress,
                std::uint64_t total_bytes)
      : output_(std::move(output)),
        header_(header),
        ciphers_(ciphers),
        codec_(std::move(compressor), ciphers.chunks()),
        on_progress_(on_progress),
        total_bytes_(total_bytes),
        chunk_buffer_(header.chunk_size) {}

  Result<void> write_header(std::span<const std::byte, format::kHeaderSize> header_bytes) {
    return write(header_bytes);
  }

  Result<void> add(const SourceItem& item) {
    return item.is_directory ? add_directory(item) : add_file(item);
  }

  // Escreve o que só pode ser conhecido no final: o manifesto, o footer e o tail.
  Result<void> finish() {
    const auto manifest_bytes = format::serialize(manifest_, header_.chunk_size);
    VANTA_TRY(manifest_bytes);
    const auto manifest_blob = format::seal_manifest(*manifest_bytes, ciphers_.manifest());
    VANTA_TRY(manifest_blob);

    format::Footer footer;
    footer.chunk_count = stats_.chunks;
    footer.total_original_size = stats_.original_bytes;
    footer.manifest_offset = stats_.archive_bytes;
    footer.manifest_size = manifest_blob->size();
    footer.manifest_hash = crypto::blake3(*manifest_blob);
    const auto footer_blob = format::encode_footer(footer, ciphers_.footer());
    VANTA_TRY(footer_blob);

    VANTA_TRY(write(*manifest_blob));
    VANTA_TRY(write(*footer_blob));
    VANTA_TRY(write(format::encode_tail(static_cast<std::uint32_t>(footer_blob->size()))));
    VANTA_TRY(output_.sync());
    output_ = io::File{};  // fecha o arquivo: o Windows não renomeia um arquivo aberto
    return {};
  }

  [[nodiscard]] const PackStats& stats() const { return stats_; }

 private:
  Result<void> write(std::span<const std::byte> bytes) {
    VANTA_TRY(output_.write(bytes));
    stats_.archive_bytes += bytes.size();
    return {};
  }

  // Campos comuns a arquivos e pastas. `stats_.chunks` é a sequência do próximo chunk a ser
  // escrito.
  format::ManifestEntry make_entry(const SourceItem& item) const {
    format::ManifestEntry entry;
    entry.path = item.archive_path;
    entry.mode = item.mode;
    entry.mtime_unix = item.mtime_unix;
    entry.first_chunk = stats_.chunks;
    return entry;
  }

  Result<void> add_directory(const SourceItem& item) {
    format::ManifestEntry entry = make_entry(item);
    entry.type = format::EntryType::Directory;
    manifest_.entries.push_back(std::move(entry));
    ++stats_.directories;
    return {};
  }

  Result<void> add_file(const SourceItem& item) {
    auto input = io::File::open(item.path, io::OpenMode::Read);
    if (!input) {
      return with_path(input.error(), item.path);
    }

    format::ManifestEntry entry = make_entry(item);
    crypto::Blake3Hasher content_hasher;
    while (true) {
      const auto chunk = read_next_chunk(*input);
      if (!chunk) {
        return with_path(chunk.error(), item.path);
      }
      if (chunk->empty()) {
        break;
      }

      content_hasher.update(*chunk);
      const auto stored_size = write_chunk(*chunk);
      VANTA_TRY(stored_size);
      entry.original_size += chunk->size();
      entry.stored_size += *stored_size;
      ++entry.chunk_count;

      stats_.original_bytes += chunk->size();
      VANTA_TRY(detail::report_progress(
          on_progress_,
          {ProgressStage::Processing, stats_.original_bytes, total_bytes_, item.archive_path}));

      // Só o último chunk de um arquivo pode ser parcial. Parar aqui mantém essa regra mesmo que
      // outro programa esteja aumentando o arquivo durante a leitura.
      if (chunk->size() < chunk_buffer_.size()) {
        break;
      }
    }

    entry.content_hash = content_hasher.finalize();
    ++stats_.files;
    manifest_.entries.push_back(std::move(entry));
    return {};
  }

  // Enche o buffer o máximo possível, para que os chunks tenham todos o mesmo tamanho. Uma faixa
  // vazia significa que o arquivo acabou.
  Result<std::span<const std::byte>> read_next_chunk(io::File& input) {
    std::size_t filled = 0;
    while (filled < chunk_buffer_.size()) {
      const auto bytes_read = input.read(std::span(chunk_buffer_).subspan(filled));
      VANTA_TRY(bytes_read);
      if (*bytes_read == 0) {
        break;
      }
      filled += *bytes_read;
    }
    return std::span<const std::byte>(chunk_buffer_).first(filled);
  }

  // Devolve o tamanho do payload escrito.
  Result<std::uint32_t> write_chunk(std::span<const std::byte> original_data) {
    const auto payload = codec_.encode(stats_.chunks, original_data);
    VANTA_TRY(payload);

    const format::ChunkHeader chunk_header{stats_.chunks,
                                           static_cast<std::uint32_t>(original_data.size()),
                                           static_cast<std::uint32_t>(payload->size())};
    VANTA_TRY(write(format::serialize(chunk_header)));
    VANTA_TRY(write(*payload));
    ++stats_.chunks;
    return chunk_header.stored_size;
  }

  io::File output_;
  const format::Header& header_;
  const ArchiveCiphers& ciphers_;
  ChunkCodec codec_;
  const ProgressCallback& on_progress_;
  std::uint64_t total_bytes_;
  std::vector<std::byte> chunk_buffer_;  // reaproveitado: a memória não cresce com o arquivo
  format::Manifest manifest_;
  PackStats stats_;
};

}  // namespace

Result<PackStats> Archive::pack(const fs::path& source, const fs::path& archive_path) const {
  VANTA_TRY(check_pack_request(options_, archive_path));

  // 1. Preparação: nada é gravado até que as opções e os arquivos de entrada estejam validados.
  auto compressor = make_compressor(options_.compression, options_.compression_level);
  VANTA_TRY(compressor);
  const format::Header header = build_header(options_);
  const auto header_bytes = format::serialize(header);
  VANTA_TRY(header_bytes);
  const auto sources = detail::discover_sources(source, archive_path);
  VANTA_TRY(sources);
  if (header.encrypted()) {
    VANTA_TRY(detail::report_progress(options_.on_progress,
                                      {ProgressStage::DerivingKeys, 0, sources->total_bytes, {}}));
  }
  const auto ciphers = ArchiveCiphers::create(header, *header_bytes, options_.password);
  VANTA_TRY(ciphers);

  // 2. Escrita em um arquivo temporário, para que uma falha no meio não deixe um .vanta incompleto.
  fs::path temporary_name = archive_path.filename();
  temporary_name += ".vanta-tmp-" + detail::random_hex_suffix();
  const fs::path temporary_path = archive_path.parent_path() / temporary_name;
  detail::ScopedPathRemover remove_temporary_file(temporary_path);

  auto output = io::File::open(temporary_path, io::OpenMode::WriteTruncate);
  VANTA_TRY(output);
  ArchiveWriter writer(std::move(*output), header, *ciphers, std::move(*compressor),
                       options_.on_progress, sources->total_bytes);

  VANTA_TRY(writer.write_header(*header_bytes));
  for (const SourceItem& item : sources->items) {
    VANTA_TRY(writer.add(item));
  }
  VANTA_TRY(writer.finish());

  // 3. Publicação: o rename é atômico, então o arquivo final surge completo de uma só vez.
  std::error_code error;
  fs::rename(temporary_path, archive_path, error);
  if (error) {
    return detail::filesystem_error("cannot create", archive_path, error);
  }
  remove_temporary_file.release();

  PackStats stats = writer.stats();
  stats.skipped = sources->skipped;
  return stats;
}

}  // namespace vanta
