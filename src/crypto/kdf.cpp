#include "vanta/crypto/kdf.hpp"

#include <sodium.h>

namespace vanta::crypto {

namespace {

// Separa as subchaves do VANTA das de qualquer outro programa que use a mesma chave mestra.
constexpr char kKdfContext[crypto_kdf_CONTEXTBYTES + 1] = "VANTA001";

static_assert(crypto_kdf_KEYBYTES == kKeySize);
static_assert(crypto_pwhash_SALTBYTES == kSaltSize);

unsigned char* as_output(SecureBytes& key) {
  return reinterpret_cast<unsigned char*>(key.span().data());
}

}  // namespace

Result<void> validate(const KdfParams& params) {
  if (params.opslimit < kMinOps || params.memlimit_bytes < kMinMem) {
    return make_error(ErrorCode::InvalidFormat, "argon2id parameters below minimum");
  }
  if (params.opslimit > kMaxOps || params.memlimit_bytes > kMaxMem) {
    return make_error(ErrorCode::LimitExceeded, "argon2id parameters above maximum");
  }
  return {};
}

Result<SecureBytes> derive_master_key(std::string_view password,
                                      std::span<const std::byte, kSaltSize> salt,
                                      const KdfParams& params) {
  VANTA_TRY(validate(params));
  if (password.empty()) {
    return make_error(ErrorCode::InvalidArgument, "empty password");
  }
  init();

  SecureBytes master_key(kKeySize);
  const int status =
      crypto_pwhash(as_output(master_key), kKeySize, password.data(), password.size(),
                    reinterpret_cast<const unsigned char*>(salt.data()), params.opslimit,
                    static_cast<std::size_t>(params.memlimit_bytes), crypto_pwhash_ALG_ARGON2ID13);
  if (status != 0) {
    return make_error(ErrorCode::Internal, "argon2id failed (out of memory?)");
  }
  return master_key;
}

Result<SecureBytes> derive_subkey(const SecureBytes& master_key, KeyPurpose purpose) {
  if (master_key.size() != kKeySize) {
    return make_error(ErrorCode::InvalidArgument, "invalid master key size");
  }
  init();

  SecureBytes subkey(kKeySize);
  const int status = crypto_kdf_derive_from_key(
      as_output(subkey), kKeySize, static_cast<std::uint64_t>(purpose), kKdfContext,
      reinterpret_cast<const unsigned char*>(master_key.span().data()));
  if (status != 0) {
    return make_error(ErrorCode::Internal, "subkey derivation failed");
  }
  return subkey;
}

}  // namespace vanta::crypto
