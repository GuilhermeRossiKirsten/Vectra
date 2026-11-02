// Leitura de um arquivo .vanta, usada por extract, verify, list e inspect.
//
// Acontece em duas fases:
//   1. open_archive lê e valida os metadados: header, tail, footer e manifesto.
//   2. stream_contents percorre os chunks em ordem e entrega os dados já verificados a um
//      ContentVisitor. O visitor decide o que fazer com eles: o extract grava, o verify descarta.
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

#include "archive/archive_ciphers.hpp"
#include "vanta/archive/archive.hpp"
#include "vanta/format/footer.hpp"
#include "vanta/format/header.hpp"
#include "vanta/io/file.hpp"

namespace vanta::detail {

struct OpenArchive {
  io::File file;
  format::Header header;
  format::Footer footer;
  format::Manifest manifest;
  std::uint64_t file_size = 0;
  ArchiveCiphers ciphers;
};

// Depois de ter sucesso, todos os metadados são válidos e coerentes entre si. O conteúdo dos chunks
// ainda não foi verificado.
[[nodiscard]] Result<OpenArchive> open_archive(const std::filesystem::path& path,
                                               const ReadOptions& options);

struct PublicHeader {
  format::Header header;
  std::uint64_t file_size = 0;
};

// Lê só o header, que não exige senha.
[[nodiscard]] Result<PublicHeader> read_public_header(const std::filesystem::path& path);

// Recebe o conteúdo do arquivo .vanta, entrada por entrada. Para cada entrada, a ordem das chamadas
// é begin_entry, zero ou mais write_data e end_entry.
class ContentVisitor {
 public:
  virtual ~ContentVisitor() = default;
  virtual Result<void> begin_entry(const format::ManifestEntry& entry) = 0;
  virtual Result<void> write_data(std::span<const std::byte> data) = 0;
  virtual Result<void> end_entry(const format::ManifestEntry& entry) = 0;
};

// Lê cada chunk uma única vez e confere tudo: autenticação, tamanhos, sequência e o hash do
// conteúdo de cada arquivo. Mantém um chunk por vez na memória, seja qual for o tamanho do arquivo.
//
// Atenção: `write_data` recebe os dados de um arquivo antes da conferência do hash final dele. Por
// isso o extract grava em uma área temporária e só publica depois que esta função terminar com
// sucesso.
[[nodiscard]] Result<ExtractStats> stream_contents(OpenArchive& archive, ContentVisitor& visitor,
                                                   const ProgressCallback& on_progress);

}  // namespace vanta::detail
