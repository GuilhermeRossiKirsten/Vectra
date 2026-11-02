#include "vanta/crypto/aead.hpp"

#include <sodium.h>

#include <utility>

#include "core/bytes.hpp"

namespace vanta::crypto {

namespace {

static_assert(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES == kNonceSize);
static_assert(crypto_aead_xchacha20poly1305_ietf_ABYTES == kTagSize);
static_assert(crypto_aead_xchacha20poly1305_ietf_KEYBYTES == kKeySize);

using Bytes = std::vector<std::byte>;
using Nonce = std::array<std::byte, kNonceSize>;

const unsigned char* as_input(std::span<const std::byte> bytes) {
  return reinterpret_cast<const unsigned char*>(bytes.data());
}
unsigned char* as_output(Bytes& bytes) {
  return reinterpret_cast<unsigned char*>(bytes.data());
}

Nonce make_nonce(const std::array<std::byte, kNoncePrefixSize>& prefix, std::uint64_t counter) {
  detail::ByteWriter nonce;
  nonce.write_bytes(prefix);
  nonce.write_u64(counter);
  return nonce.take_array<kNonceSize>();
}

Bytes join_associated_data(const Digest& header_digest, std::span<const std::byte> extra) {
  detail::ByteWriter associated_data;
  associated_data.write_bytes(header_digest);
  associated_data.write_bytes(extra);
  return associated_data.take();
}

Result<void> check_counter(std::uint64_t counter) {
  if (counter >= kMaxCounter) {
    return make_error(ErrorCode::LimitExceeded, "nonce counter exhausted");
  }
  return {};
}

}  // namespace

AeadCipher::AeadCipher(SecureBytes key, std::array<std::byte, kNoncePrefixSize> nonce_prefix,
                       const Digest& header_digest)
    : key_(std::move(key)), nonce_prefix_(nonce_prefix), header_digest_(header_digest) {
  init();
}

Result<Bytes> AeadCipher::seal(std::uint64_t counter, std::span<const std::byte> associated_data,
                               std::span<const std::byte> plaintext) const {
  VANTA_TRY(check_counter(counter));
  const Nonce nonce = make_nonce(nonce_prefix_, counter);
  const Bytes full_associated_data = join_associated_data(header_digest_, associated_data);

  Bytes ciphertext(plaintext.size() + kTagSize);
  unsigned long long ciphertext_size = 0;
  const int status = crypto_aead_xchacha20poly1305_ietf_encrypt(
      as_output(ciphertext), &ciphertext_size, as_input(plaintext), plaintext.size(),
      as_input(full_associated_data), full_associated_data.size(), nullptr, as_input(nonce),
      as_input(key_.span()));
  if (status != 0) {
    return make_error(ErrorCode::Internal, "encryption failed");
  }
  ciphertext.resize(ciphertext_size);
  return ciphertext;
}

Result<Bytes> AeadCipher::open(std::uint64_t counter, std::span<const std::byte> associated_data,
                               std::span<const std::byte> ciphertext) const {
  VANTA_TRY(check_counter(counter));
  if (ciphertext.size() < kTagSize) {
    return make_error(ErrorCode::AuthenticationFailed, "ciphertext too short");
  }
  const Nonce nonce = make_nonce(nonce_prefix_, counter);
  const Bytes full_associated_data = join_associated_data(header_digest_, associated_data);

  Bytes plaintext(ciphertext.size() - kTagSize);
  unsigned long long plaintext_size = 0;
  const int status = crypto_aead_xchacha20poly1305_ietf_decrypt(
      as_output(plaintext), &plaintext_size, nullptr, as_input(ciphertext), ciphertext.size(),
      as_input(full_associated_data), full_associated_data.size(), as_input(nonce),
      as_input(key_.span()));
  if (status != 0) {
    return make_error(ErrorCode::AuthenticationFailed, "authentication failed");
  }
  plaintext.resize(plaintext_size);
  return plaintext;
}

std::array<std::byte, 12> chunk_associated_data(std::uint64_t sequence,
                                                std::uint32_t original_size) {
  detail::ByteWriter associated_data;
  associated_data.write_u64(sequence);
  associated_data.write_u32(original_size);
  return associated_data.take_array<12>();
}

}  // namespace vanta::crypto
