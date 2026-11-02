#include "vanta/format/chunk.hpp"

#include "core/bytes.hpp"
#include "vanta/crypto/aead.hpp"

namespace vanta::format {

std::uint64_t max_stored_size(std::uint32_t chunk_size) noexcept {
  // Folga maior que a expansão máxima do Zstandard e do LZ4 para este tamanho de chunk.
  const std::uint64_t compression_overhead = chunk_size / 128 + 1024;
  const std::uint64_t integrity_overhead = crypto::kTagSize + kPlainChunkChecksumSize;
  return chunk_size + compression_overhead + integrity_overhead;
}

std::array<std::byte, kChunkHeaderSize> serialize(const ChunkHeader& chunk_header) {
  detail::ByteWriter writer;
  writer.write_u64(chunk_header.sequence);
  writer.write_u32(chunk_header.original_size);
  writer.write_u32(chunk_header.stored_size);
  return writer.take_array<kChunkHeaderSize>();
}

Result<ChunkHeader> parse_chunk_header(std::span<const std::byte> bytes, const Header& header,
                                       std::uint64_t expected_sequence) {
  if (bytes.size() != kChunkHeaderSize) {
    return make_error(ErrorCode::InvalidFormat, "invalid chunk header size");
  }

  detail::ByteReader reader(bytes);
  ChunkHeader chunk_header;
  chunk_header.sequence = reader.read_u64();
  chunk_header.original_size = reader.read_u32();
  chunk_header.stored_size = reader.read_u32();

  if (chunk_header.sequence != expected_sequence) {
    return make_error(ErrorCode::InvalidFormat,
                      "chunk out of sequence (missing, duplicated or reordered)");
  }
  // Arquivos vazios não têm chunks, portanto um chunk nunca tem tamanho zero.
  if (chunk_header.original_size == 0 || chunk_header.original_size > header.chunk_size) {
    return make_error(ErrorCode::InvalidFormat, "chunk original size out of range");
  }

  const std::uint64_t min_stored_size =
      header.encrypted() ? crypto::kTagSize : kPlainChunkChecksumSize;
  if (chunk_header.stored_size < min_stored_size ||
      chunk_header.stored_size > max_stored_size(header.chunk_size)) {
    return make_error(ErrorCode::LimitExceeded, "chunk stored size out of range");
  }
  return chunk_header;
}

}  // namespace vanta::format
