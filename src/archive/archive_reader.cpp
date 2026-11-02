#include "archive/archive_reader.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#include "archive/chunk_codec.hpp"
#include "archive/progress.hpp"
#include "vanta/crypto/secure.hpp"
#include "vanta/format/chunk.hpp"

namespace vanta::detail {

namespace {

using Bytes = std::vector<std::byte>;

// ---- Fase 1: metadados ------------------------------------------------------------------------

struct StoredHeader {
  format::Header fields;
  std::array<std::byte, format::kHeaderSize> bytes;
};

Result<StoredHeader> read_header(io::File& file, std::uint64_t file_size) {
  if (file_size < format::kHeaderSize + format::kTailSize) {
    return make_error(ErrorCode::InvalidFormat, "file too small to be a vanta archive");
  }
  StoredHeader header;
  VANTA_TRY(file.read_exact(header.bytes));
  auto fields = format::parse_header(header.bytes);
  VANTA_TRY(fields);
  header.fields = *fields;
  return header;
}

// Devolve o tamanho do footer, informado pelo tail nos últimos bytes do arquivo.
Result<std::uint32_t> read_tail(io::File& file, const format::Header& header,
                                std::uint64_t file_size) {
  std::array<std::byte, format::kTailSize> tail;
  VANTA_TRY(file.seek(file_size - tail.size()));
  VANTA_TRY(file.read_exact(tail));

  const auto footer_size = format::decode_tail(tail, header);
  VANTA_TRY(footer_size);
  if (file_size < format::kHeaderSize + *footer_size + format::kTailSize) {
    return make_error(ErrorCode::InvalidFormat, "archive too small for its footer");
  }
  return footer_size;
}

Result<format::Footer> read_footer(io::File& file, std::uint64_t offset, std::uint32_t size,
                                   const crypto::AeadCipher* cipher) {
  Bytes footer_blob(size);
  VANTA_TRY(file.seek(offset));
  VANTA_TRY(file.read_exact(footer_blob));

  auto footer = format::decode_footer(footer_blob, cipher);
  if (!footer && footer.error().code == ErrorCode::AuthenticationFailed) {
    // O footer é o primeiro dado autenticado a ser lido, então é aqui que uma senha errada aparece.
    // A criptografia não distingue senha errada de arquivo alterado.
    return make_error(ErrorCode::AuthenticationFailed,
                      "authentication failed: wrong password, or the archive was modified");
  }
  return footer;
}

Result<format::Manifest> read_manifest(io::File& file, const format::Header& header,
                                       const format::Footer& footer,
                                       const crypto::AeadCipher* cipher) {
  if (footer.manifest_size > limits::kMaxManifestSize + crypto::kTagSize) {
    return make_error(ErrorCode::LimitExceeded, "manifest too large");
  }
  Bytes manifest_blob(static_cast<std::size_t>(footer.manifest_size));
  VANTA_TRY(file.seek(footer.manifest_offset));
  VANTA_TRY(file.read_exact(manifest_blob));

  if (!crypto::ct_equal(crypto::blake3(manifest_blob), footer.manifest_hash)) {
    const ErrorCode code =
        header.encrypted() ? ErrorCode::AuthenticationFailed : ErrorCode::InvalidFormat;
    return make_error(code, "manifest hash mismatch");
  }

  const auto manifest_bytes = format::open_manifest(manifest_blob, cipher);
  VANTA_TRY(manifest_bytes);
  return format::parse_manifest(*manifest_bytes, header.chunk_size);
}

// ---- Fase 2: conteúdo -------------------------------------------------------------------------

struct DecodedChunk {
  Bytes data;
  std::uint32_t stored_size = 0;
};

// Lê os chunks na ordem em que estão gravados, sempre sabendo qual deve ser o próximo.
class ChunkStream {
 public:
  ChunkStream(OpenArchive& archive, std::unique_ptr<Compressor> compressor)
      : archive_(archive), codec_(std::move(compressor), archive.ciphers.chunks()) {}

  Result<void> rewind() {
    next_sequence_ = 0;
    position_ = format::kHeaderSize;
    return archive_.file.seek(position_);
  }

  // `expected_size` é o tamanho que o manifesto determina para este chunk.
  Result<DecodedChunk> read_next(std::uint64_t expected_size) {
    std::array<std::byte, format::kChunkHeaderSize> header_bytes;
    VANTA_TRY(archive_.file.read_exact(header_bytes));
    const auto chunk_header =
        format::parse_chunk_header(header_bytes, archive_.header, next_sequence_);
    VANTA_TRY(chunk_header);

    if (chunk_header->original_size != expected_size) {
      return make_error(ErrorCode::InvalidFormat, "chunk size inconsistent with manifest");
    }
    const std::uint64_t next_position =
        position_ + format::kChunkHeaderSize + chunk_header->stored_size;
    if (next_position > archive_.footer.manifest_offset) {
      return make_error(ErrorCode::InvalidFormat, "chunk extends past the chunk region");
    }

    payload_.resize(chunk_header->stored_size);  // limitado por parse_chunk_header
    VANTA_TRY(archive_.file.read_exact(payload_));
    auto data = codec_.decode(*chunk_header, payload_);
    VANTA_TRY(data);

    ++next_sequence_;
    position_ = next_position;
    return DecodedChunk{std::move(*data), chunk_header->stored_size};
  }

  // Ao final, todos os chunks devem ter sido lidos, e a leitura deve parar no início do manifesto.
  [[nodiscard]] bool reached_manifest() const {
    return next_sequence_ == archive_.footer.chunk_count &&
           position_ == archive_.footer.manifest_offset;
  }

 private:
  OpenArchive& archive_;
  ChunkCodec codec_;
  Bytes payload_;  // reaproveitado entre chunks para evitar alocações repetidas
  std::uint64_t next_sequence_ = 0;
  std::uint64_t position_ = 0;
};

// Total de dados entregues até agora e como avisar quem chamou.
struct ProgressTracker {
  const ProgressCallback& on_progress;
  std::uint64_t total_bytes = 0;
  std::uint64_t done_bytes = 0;
};

Result<void> stream_file(const format::ManifestEntry& entry, std::uint32_t chunk_size,
                         ChunkStream& chunks, ContentVisitor& visitor, ProgressTracker& progress) {
  crypto::Blake3Hasher content_hasher;
  std::uint64_t remaining_bytes = entry.original_size;
  std::uint64_t stored_bytes = 0;

  for (std::uint64_t index = 0; index < entry.chunk_count; ++index) {
    // Todo chunk é cheio, exceto possivelmente o último do arquivo.
    const std::uint64_t expected_size = std::min<std::uint64_t>(remaining_bytes, chunk_size);
    const auto chunk = chunks.read_next(expected_size);
    VANTA_TRY(chunk);

    content_hasher.update(chunk->data);
    VANTA_TRY(visitor.write_data(chunk->data));
    remaining_bytes -= expected_size;
    stored_bytes += chunk->stored_size;

    progress.done_bytes += expected_size;
    VANTA_TRY(report_progress(progress.on_progress, {ProgressStage::Processing, progress.done_bytes,
                                                     progress.total_bytes, entry.path}));
  }

  if (remaining_bytes != 0 || stored_bytes != entry.stored_size) {
    return make_error(ErrorCode::InvalidFormat, "file chunks inconsistent with manifest");
  }
  if (!crypto::ct_equal(content_hasher.finalize(), entry.content_hash)) {
    return make_error(ErrorCode::InvalidFormat, "content hash mismatch: " + entry.path);
  }
  return {};
}

}  // namespace

Result<PublicHeader> read_public_header(const std::filesystem::path& path) {
  auto file = io::File::open(path, io::OpenMode::Read);
  VANTA_TRY(file);
  const auto file_size = file->size();
  VANTA_TRY(file_size);
  const auto header = read_header(*file, *file_size);
  VANTA_TRY(header);
  return PublicHeader{header->fields, *file_size};
}

Result<OpenArchive> open_archive(const std::filesystem::path& path, const ReadOptions& options) {
  auto file = io::File::open(path, io::OpenMode::Read);
  VANTA_TRY(file);
  const auto file_size = file->size();
  VANTA_TRY(file_size);

  const auto stored_header = read_header(*file, *file_size);
  VANTA_TRY(stored_header);
  const format::Header& header = stored_header->fields;
  if (header.encrypted() && options.password.empty()) {
    return make_error(ErrorCode::InvalidArgument, "archive is encrypted: a password is required");
  }

  // O tail é conferido antes do Argon2id: não vale gastar segundos e centenas de MiB derivando
  // chaves para um arquivo truncado.
  const auto footer_size = read_tail(*file, header, *file_size);
  VANTA_TRY(footer_size);

  if (header.encrypted()) {
    VANTA_TRY(report_progress(options.on_progress, {ProgressStage::DerivingKeys, 0, 0, {}}));
  }
  auto ciphers = ArchiveCiphers::create(header, stored_header->bytes, options.password);
  VANTA_TRY(ciphers);

  const std::uint64_t footer_offset = *file_size - format::kTailSize - *footer_size;
  const auto footer = read_footer(*file, footer_offset, *footer_size, ciphers->footer());
  VANTA_TRY(footer);

  VANTA_TRY(format::validate_manifest_location(*footer, footer_offset));
  auto manifest = read_manifest(*file, header, *footer, ciphers->manifest());
  VANTA_TRY(manifest);

  VANTA_TRY(format::validate_layout(header, *footer, *manifest, *file_size));
  if (options.max_output_bytes != 0 && footer->total_original_size > options.max_output_bytes) {
    return make_error(ErrorCode::LimitExceeded, "archive content exceeds the output limit");
  }

  return OpenArchive{std::move(*file),     header,     *footer,
                     std::move(*manifest), *file_size, std::move(*ciphers)};
}

Result<ExtractStats> stream_contents(OpenArchive& archive, ContentVisitor& visitor,
                                     const ProgressCallback& on_progress) {
  constexpr int kLevelUnusedForDecompression = 1;
  auto compressor = make_compressor(archive.header.compression, kLevelUnusedForDecompression);
  VANTA_TRY(compressor);

  ChunkStream chunks(archive, std::move(*compressor));
  VANTA_TRY(chunks.rewind());

  ExtractStats stats;
  ProgressTracker progress{on_progress, archive.footer.total_original_size};
  for (const format::ManifestEntry& entry : archive.manifest.entries) {
    VANTA_TRY(visitor.begin_entry(entry));
    if (entry.type == format::EntryType::File) {
      VANTA_TRY(stream_file(entry, archive.header.chunk_size, chunks, visitor, progress));
      ++stats.files;
      stats.bytes += entry.original_size;
    } else {
      ++stats.directories;
    }
    VANTA_TRY(visitor.end_entry(entry));
  }

  if (!chunks.reached_manifest()) {
    return make_error(ErrorCode::InvalidFormat, "chunk region does not match footer");
  }
  return stats;
}

}  // namespace vanta::detail
