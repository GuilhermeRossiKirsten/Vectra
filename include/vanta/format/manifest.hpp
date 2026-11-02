// Manifesto: a lista de arquivos e pastas guardados no .vanta.
//
// Fica cifrado para não expor nomes e tamanhos a quem não tem a senha. Como ele é escrito só depois
// dos chunks, só então seu conteúdo está completo (ADR-0001).
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "vanta/core/error.hpp"
#include "vanta/crypto/aead.hpp"
#include "vanta/crypto/hash.hpp"
#include "vanta/format/header.hpp"

namespace vanta::format {

enum class EntryType : std::uint8_t { File = 0, Directory = 1 };

struct ManifestEntry {
  EntryType type = EntryType::File;
  std::string path;                 // relativo, separado por '/', em UTF-8
  std::uint64_t original_size = 0;  // tamanho do arquivo original
  std::uint64_t stored_size = 0;    // soma dos payloads de seus chunks
  std::uint64_t first_chunk = 0;    // `sequence` do primeiro chunk
  std::uint64_t chunk_count = 0;    // arquivos vazios têm 0 chunks
  std::uint32_t mode = 0;           // permissões POSIX (no máximo 0777)
  std::int64_t mtime_unix = 0;      // data de modificação, em segundos desde 1970
  crypto::Digest content_hash{};    // BLAKE3 do conteúdo original inteiro
};

struct Manifest {
  std::vector<ManifestEntry> entries;
};

// Aplica a política de caminhos, a mesma no pack e no extract. Protege contra "path traversal", em
// que um arquivo malicioso declara algo como "../../.bashrc" para escrever fora do destino.
// Também recusa nomes que o Windows trata de forma especial, para o arquivo funcionar em todo
// sistema.
[[nodiscard]] Result<void> validate_entry_path(std::string_view path);

[[nodiscard]] Result<std::vector<std::byte>> serialize(const Manifest& manifest,
                                                       std::uint32_t chunk_size);

// Valida cada entrada e recusa caminhos duplicados, inclusive os que só diferem em maiúsculas (eles
// seriam o mesmo arquivo no Windows e no macOS). Os chunks das entradas devem formar uma sequência
// contínua a partir de zero.
[[nodiscard]] Result<Manifest> parse_manifest(std::span<const std::byte> bytes,
                                              std::uint32_t chunk_size);

// Convertem o manifesto entre a forma legível e a gravada em disco (o "blob"). Com `cipher` nulo
// (arquivo sem criptografia), os bytes ficam como estão.
[[nodiscard]] Result<std::vector<std::byte>> seal_manifest(
    std::span<const std::byte> manifest_bytes, const crypto::AeadCipher* cipher);
[[nodiscard]] Result<std::vector<std::byte>> open_manifest(std::span<const std::byte> manifest_blob,
                                                           const crypto::AeadCipher* cipher);

}  // namespace vanta::format
