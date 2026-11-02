// As três cifras de um arquivo .vanta, uma para cada finalidade, com subchaves independentes.
#pragma once

#include <optional>
#include <span>
#include <string_view>

#include "vanta/crypto/aead.hpp"
#include "vanta/format/header.hpp"

namespace vanta::detail {

class ArchiveCiphers {
 public:
  // Deriva as chaves da senha (etapa lenta, pelo Argon2id). Em arquivos sem criptografia, não faz
  // nada e os métodos abaixo devolvem nullptr. A chave mestra é apagada ao final desta função.
  [[nodiscard]] static Result<ArchiveCiphers> create(
      const format::Header& header, std::span<const std::byte, format::kHeaderSize> header_bytes,
      std::string_view password);

  [[nodiscard]] const crypto::AeadCipher* manifest() const { return pointer_to(manifest_); }
  [[nodiscard]] const crypto::AeadCipher* chunks() const { return pointer_to(chunks_); }
  [[nodiscard]] const crypto::AeadCipher* footer() const { return pointer_to(footer_); }

 private:
  using OptionalCipher = std::optional<crypto::AeadCipher>;

  static const crypto::AeadCipher* pointer_to(const OptionalCipher& cipher) {
    return cipher.has_value() ? &*cipher : nullptr;
  }

  OptionalCipher manifest_;
  OptionalCipher chunks_;
  OptionalCipher footer_;
};

}  // namespace vanta::detail
