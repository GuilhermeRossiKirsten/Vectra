#include "archive/chunk_codec.hpp"

#include <utility>

#include "vanta/crypto/secure.hpp"

namespace vanta::detail {

using Bytes = std::vector<std::byte>;

ChunkCodec::ChunkCodec(std::unique_ptr<Compressor> compressor, const crypto::AeadCipher* cipher)
    : compressor_(std::move(compressor)), cipher_(cipher) {}

Result<Bytes> ChunkCodec::encode(std::uint64_t sequence,
                                 std::span<const std::byte> original_data) const {
  auto compressed = compressor_->compress(original_data);
  VANTA_TRY(compressed);

  if (cipher_ != nullptr) {
    const auto original_size = static_cast<std::uint32_t>(original_data.size());
    const auto associated_data = crypto::chunk_associated_data(sequence, original_size);
    return cipher_->seal(sequence, associated_data, *compressed);
  }

  const crypto::Digest checksum = crypto::blake3(*compressed);
  compressed->insert(compressed->end(), checksum.begin(), checksum.end());
  return compressed;
}

Result<Bytes> ChunkCodec::decode(const format::ChunkHeader& chunk_header,
                                 std::span<const std::byte> payload) const {
  if (cipher_ != nullptr) {
    const auto associated_data =
        crypto::chunk_associated_data(chunk_header.sequence, chunk_header.original_size);
    const auto compressed = cipher_->open(chunk_header.sequence, associated_data, payload);
    VANTA_TRY(compressed);
    return compressor_->decompress(*compressed, chunk_header.original_size);
  }

  if (payload.size() < format::kPlainChunkChecksumSize) {
    return make_error(ErrorCode::InvalidFormat, "chunk too short");
  }
  const auto compressed = payload.first(payload.size() - format::kPlainChunkChecksumSize);
  const auto stored_checksum = payload.subspan(compressed.size());
  if (!crypto::ct_equal(crypto::blake3(compressed), stored_checksum)) {
    return make_error(ErrorCode::InvalidFormat, "chunk checksum mismatch (corrupted data)");
  }
  return compressor_->decompress(compressed, chunk_header.original_size);
}

}  // namespace vanta::detail
