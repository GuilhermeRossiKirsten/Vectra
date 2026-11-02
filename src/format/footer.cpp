#include "vanta/format/footer.hpp"

#include <algorithm>
#include <string_view>

#include "core/bytes.hpp"
#include "vanta/crypto/secure.hpp"
#include "vanta/format/chunk.hpp"

namespace vanta::format {

namespace {

constexpr std::string_view kFooterLabel = "FOOTER";
constexpr std::string_view kTailMarker = "VEND";

std::span<const std::byte> footer_label() {
  return std::as_bytes(std::span(kFooterLabel));
}
std::span<const std::byte> tail_marker() {
  return std::as_bytes(std::span(kTailMarker));
}

std::unexpected<Error> invalid_layout(const char* reason) {
  return make_error(ErrorCode::InvalidFormat, reason);
}

std::vector<std::byte> serialize_body(const Footer& footer) {
  detail::ByteWriter writer;
  writer.write_u64(footer.chunk_count);
  writer.write_u64(footer.total_original_size);
  writer.write_u64(footer.manifest_offset);
  writer.write_u64(footer.manifest_size);
  writer.write_bytes(footer.manifest_hash);
  return writer.take();
}

Result<Footer> parse_body(std::span<const std::byte> body) {
  detail::ByteReader reader(body);
  Footer footer;
  footer.chunk_count = reader.read_u64();
  footer.total_original_size = reader.read_u64();
  footer.manifest_offset = reader.read_u64();
  footer.manifest_size = reader.read_u64();
  reader.read_into(footer.manifest_hash);
  if (!reader.at_end()) {
    return make_error(ErrorCode::InvalidFormat, "invalid footer body");
  }
  return footer;
}

Result<std::vector<std::byte>> open_encrypted_body(std::span<const std::byte> blob,
                                                   const crypto::AeadCipher& cipher) {
  if (blob.size() != kFooterBlobEncrypted) {
    return make_error(ErrorCode::InvalidFormat, "invalid footer size");
  }
  return cipher.open(0, footer_label(), blob);
}

Result<std::vector<std::byte>> open_plain_body(std::span<const std::byte> blob) {
  if (blob.size() != kFooterBlobPlain) {
    return make_error(ErrorCode::InvalidFormat, "invalid footer size");
  }
  const auto body = blob.first(kFooterBodySize);
  const auto stored_checksum = blob.subspan(kFooterBodySize);
  if (!crypto::ct_equal(crypto::blake3(body), stored_checksum)) {
    return make_error(ErrorCode::InvalidFormat, "footer checksum mismatch");
  }
  return std::vector<std::byte>(body.begin(), body.end());
}

}  // namespace

std::size_t footer_blob_size(const Header& header) noexcept {
  return header.encrypted() ? kFooterBlobEncrypted : kFooterBlobPlain;
}

Result<std::vector<std::byte>> encode_footer(const Footer& footer,
                                             const crypto::AeadCipher* cipher) {
  std::vector<std::byte> body = serialize_body(footer);
  if (cipher != nullptr) {
    return cipher->seal(0, footer_label(), body);
  }
  const crypto::Digest checksum = crypto::blake3(body);
  body.insert(body.end(), checksum.begin(), checksum.end());
  return body;
}

Result<Footer> decode_footer(std::span<const std::byte> footer_blob,
                             const crypto::AeadCipher* cipher) {
  const auto body =
      cipher != nullptr ? open_encrypted_body(footer_blob, *cipher) : open_plain_body(footer_blob);
  VANTA_TRY(body);
  return parse_body(*body);
}

std::array<std::byte, kTailSize> encode_tail(std::uint32_t footer_size) {
  detail::ByteWriter writer;
  writer.write_u32(footer_size);
  writer.write_text(kTailMarker);
  return writer.take_array<kTailSize>();
}

Result<std::uint32_t> decode_tail(std::span<const std::byte> tail, const Header& header) {
  if (tail.size() != kTailSize) {
    return make_error(ErrorCode::InvalidFormat, "invalid tail size");
  }
  detail::ByteReader reader(tail);
  const std::uint32_t footer_size = reader.read_u32();
  if (!std::ranges::equal(reader.read_bytes(kTailMarker.size()), tail_marker())) {
    return make_error(ErrorCode::InvalidFormat, "missing end marker (truncated archive?)");
  }
  if (footer_size != footer_blob_size(header)) {
    return make_error(ErrorCode::InvalidFormat, "unexpected footer size");
  }
  return footer_size;
}

Result<void> validate_manifest_location(const Footer& footer, std::uint64_t footer_offset) {
  const bool starts_inside_file =
      footer.manifest_offset >= kHeaderSize && footer.manifest_offset <= footer_offset;
  if (!starts_inside_file || footer.manifest_size != footer_offset - footer.manifest_offset) {
    return invalid_layout("manifest is not adjacent to footer");
  }
  return {};
}

Result<void> validate_layout(const Header& header, const Footer& footer, const Manifest& manifest,
                             std::uint64_t file_size) {
  const std::uint64_t trailer_size = footer_blob_size(header) + kTailSize;
  if (file_size < kHeaderSize + trailer_size) {
    return invalid_layout("archive too small");
  }
  VANTA_TRY(validate_manifest_location(footer, file_size - trailer_size));

  // O número de chunks declarado precisa caber fisicamente na região de chunks. Esta verificação
  // também garante que a multiplicação mais abaixo não estoura.
  const std::uint64_t chunk_region_size = footer.manifest_offset - kHeaderSize;
  const std::uint64_t smallest_chunk_record = kChunkHeaderSize + crypto::kTagSize;
  if (footer.chunk_count > chunk_region_size / smallest_chunk_record) {
    return invalid_layout("chunk count exceeds chunk region");
  }

  std::uint64_t chunk_total = 0;
  std::uint64_t original_total = 0;
  std::uint64_t stored_total = 0;
  for (const ManifestEntry& entry : manifest.entries) {
    if (entry.first_chunk != chunk_total) {
      return invalid_layout("chunk ranges are not contiguous");
    }
    if (entry.original_size > UINT64_MAX - original_total ||
        entry.stored_size > UINT64_MAX - stored_total) {
      return invalid_layout("size overflow");
    }
    chunk_total += entry.chunk_count;
    original_total += entry.original_size;
    stored_total += entry.stored_size;
  }

  if (chunk_total != footer.chunk_count) {
    return invalid_layout("footer chunk count mismatch");
  }
  if (original_total != footer.total_original_size) {
    return invalid_layout("footer total size mismatch");
  }
  const std::uint64_t chunk_headers_total = chunk_total * kChunkHeaderSize;
  if (stored_total > UINT64_MAX - chunk_headers_total ||
      stored_total + chunk_headers_total != chunk_region_size) {
    return invalid_layout("chunk region size mismatch");
  }
  return {};
}

}  // namespace vanta::format
