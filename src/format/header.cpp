#include "vanta/format/header.hpp"

#include <algorithm>
#include <ranges>

#include "core/bytes.hpp"
#include "vanta/core/limits.hpp"

namespace vanta::format {

namespace {

template <std::size_t Size>
bool is_all_zero(const std::array<std::byte, Size>& bytes) {
  return std::ranges::all_of(bytes, [](std::byte value) { return value == std::byte{0}; });
}

// Criptografia é "tudo ou nada": a flag, a cifra e o KDF precisam concordar.
Result<void> validate_encryption_fields(const Header& header) {
  const bool flag_set = header.encrypted();
  const bool has_cipher = header.encryption == EncryptionAlgorithm::XChaCha20Poly1305;
  const bool has_kdf = header.kdf == KdfAlgorithm::Argon2id;
  if (flag_set != has_cipher || flag_set != has_kdf) {
    return make_error(ErrorCode::InvalidFormat, "inconsistent encryption fields");
  }
  if (flag_set) {
    return crypto::validate(header.kdf_params);
  }

  // Sem criptografia, os campos de criptografia precisam estar zerados.
  if (header.kdf_params.opslimit != 0 || header.kdf_params.memlimit_bytes != 0) {
    return make_error(ErrorCode::InvalidFormat, "kdf parameters set without encryption");
  }
  if (!is_all_zero(header.salt) || !is_all_zero(header.nonce_prefix)) {
    return make_error(ErrorCode::InvalidFormat, "salt or nonce set without encryption");
  }
  return {};
}

Result<void> validate(const Header& header) {
  if ((header.flags & ~kKnownFlags) != 0) {
    return make_error(ErrorCode::Unsupported, "unknown feature flags");
  }
  if (header.chunk_size < limits::kMinChunkSize || header.chunk_size > limits::kMaxChunkSize) {
    return make_error(ErrorCode::InvalidFormat, "chunk size out of range");
  }
  return validate_encryption_fields(header);
}

}  // namespace

Result<std::array<std::byte, kHeaderSize>> serialize(const Header& header) {
  VANTA_TRY(validate(header));

  detail::ByteWriter writer;
  writer.write_bytes(std::as_bytes(std::span(kMagic)));
  writer.write_u16(kFormatVersion);
  writer.write_u32(header.flags);
  writer.write_u8(static_cast<std::uint8_t>(header.compression));
  writer.write_u8(static_cast<std::uint8_t>(header.encryption));
  writer.write_u8(static_cast<std::uint8_t>(header.kdf));
  writer.write_u8(0);  // reservado para versões futuras
  writer.write_u32(header.kdf_params.opslimit);
  writer.write_u64(header.kdf_params.memlimit_bytes);
  writer.write_bytes(header.salt);
  writer.write_bytes(header.nonce_prefix);
  writer.write_u32(header.chunk_size);
  return writer.take_array<kHeaderSize>();
}

Result<Header> parse_header(std::span<const std::byte> bytes) {
  if (bytes.size() != kHeaderSize) {
    return make_error(ErrorCode::InvalidFormat, "invalid header size");
  }

  detail::ByteReader reader(bytes);
  if (!std::ranges::equal(reader.read_bytes(kMagic.size()), std::as_bytes(std::span(kMagic)))) {
    return make_error(ErrorCode::InvalidFormat, "not a vanta archive (bad magic)");
  }
  if (reader.read_u16() != kFormatVersion) {
    return make_error(ErrorCode::Unsupported, "unsupported format version");
  }

  Header header;
  header.flags = reader.read_u32();

  const auto compression = compression_from_id(reader.read_u8());
  VANTA_TRY(compression);
  header.compression = *compression;

  const std::uint8_t encryption_id = reader.read_u8();
  const std::uint8_t kdf_id = reader.read_u8();
  if (encryption_id > 1 || kdf_id > 1) {
    return make_error(ErrorCode::Unsupported, "unknown algorithm id");
  }
  header.encryption = static_cast<EncryptionAlgorithm>(encryption_id);
  header.kdf = static_cast<KdfAlgorithm>(kdf_id);

  if (reader.read_u8() != 0) {
    return make_error(ErrorCode::InvalidFormat, "reserved byte is not zero");
  }

  header.kdf_params.opslimit = reader.read_u32();
  header.kdf_params.memlimit_bytes = reader.read_u64();
  reader.read_into(header.salt);
  reader.read_into(header.nonce_prefix);
  header.chunk_size = reader.read_u32();

  VANTA_TRY(validate(header));
  return header;
}

crypto::Digest header_digest(std::span<const std::byte, kHeaderSize> header_bytes) noexcept {
  return crypto::blake3(header_bytes);
}

}  // namespace vanta::format
