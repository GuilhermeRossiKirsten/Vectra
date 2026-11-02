#include "archive/archive_ciphers.hpp"

#include <utility>

namespace vanta::detail {

Result<ArchiveCiphers> ArchiveCiphers::create(
    const format::Header& header, std::span<const std::byte, format::kHeaderSize> header_bytes,
    std::string_view password) {
  ArchiveCiphers ciphers;
  if (!header.encrypted()) {
    return ciphers;
  }

  auto master_key = crypto::derive_master_key(password, header.salt, header.kdf_params);
  VANTA_TRY(master_key);

  const crypto::Digest digest = format::header_digest(header_bytes);
  const auto make_cipher = [&](crypto::KeyPurpose purpose) -> Result<crypto::AeadCipher> {
    auto subkey = crypto::derive_subkey(*master_key, purpose);
    VANTA_TRY(subkey);
    return crypto::AeadCipher(std::move(*subkey), header.nonce_prefix, digest);
  };

  auto manifest = make_cipher(crypto::KeyPurpose::Manifest);
  VANTA_TRY(manifest);
  auto chunks = make_cipher(crypto::KeyPurpose::Chunks);
  VANTA_TRY(chunks);
  auto footer = make_cipher(crypto::KeyPurpose::Footer);
  VANTA_TRY(footer);

  ciphers.manifest_ = std::move(*manifest);
  ciphers.chunks_ = std::move(*chunks);
  ciphers.footer_ = std::move(*footer);
  return ciphers;
}

}  // namespace vanta::detail
