// API pública do VANTA: criar, extrair, verificar e listar arquivos .vanta.
//
//   vanta::ArchiveOptions options;
//   options.compression = vanta::CompressionAlgorithm::Zstandard;
//
//   auto result = vanta::Archive(options).pack("./documentos", "backup.vanta");
//   if (!result) {
//     std::cerr << "falhou: " << result.error().message << "\n";
//   }
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "vanta/compression/compressor.hpp"
#include "vanta/core/error.hpp"
#include "vanta/core/limits.hpp"
#include "vanta/crypto/aead.hpp"
#include "vanta/crypto/kdf.hpp"
#include "vanta/format/manifest.hpp"

namespace vanta {

enum class ProgressStage {
  DerivingKeys,  // executando o Argon2id, que pode levar alguns segundos e não pode ser
                 // interrompido
  Processing,    // lendo e escrevendo os chunks
};

struct Progress {
  ProgressStage stage = ProgressStage::Processing;
  std::uint64_t done_bytes = 0;   // dados originais já processados
  std::uint64_t total_bytes = 0;  // total de dados originais
  std::string_view current_path;  // válido apenas durante a chamada do callback
};

// Chamado na mesma thread da operação, ao final de cada chunk. Devolva false para cancelar: a
// operação termina com ErrorCode::Cancelled e não deixa arquivos temporários para trás.
using ProgressCallback = std::function<bool(const Progress&)>;

struct ArchiveOptions {
  CompressionAlgorithm compression = CompressionAlgorithm::Zstandard;
  int compression_level = 3;
  std::uint32_t chunk_size = limits::kDefaultChunkSize;

  EncryptionAlgorithm encryption = EncryptionAlgorithm::None;
  // Obrigatória quando há criptografia. A biblioteca só lê a senha e nunca faz cópias dela, então
  // quem chama pode guardá-la em memória protegida e apagá-la depois. Ela precisa continuar válida
  // durante a operação.
  std::string_view password;
  crypto::KdfParams kdf_params{};

  bool force = false;  // permite substituir um arquivo .vanta que já exista

  ProgressCallback on_progress{};  // opcional
};

struct ReadOptions {
  std::string_view password;  // obrigatória para abrir arquivos cifrados; veja ArchiveOptions

  // Recusa arquivos que declarem mais que este total de dados originais. Zero significa sem limite.
  std::uint64_t max_output_bytes = 0;

  ProgressCallback on_progress{};  // opcional
};

struct ExtractOptions : ReadOptions {
  // Sem `force`, o destino não pode ter conteúdo, e a publicação é um único rename atômico.
  // Com `force`, o conteúdo é mesclado ao destino, substituindo arquivos de mesmo caminho. Essa
  // mescla ocorre arquivo por arquivo e por isso não é atômica. Nada além disso é apagado.
  bool force = false;
};

struct PackStats {
  std::uint64_t files = 0;
  std::uint64_t directories = 0;
  std::uint64_t skipped = 0;  // links simbólicos e arquivos especiais ignorados
  std::uint64_t chunks = 0;
  std::uint64_t original_bytes = 0;
  std::uint64_t archive_bytes = 0;
};

struct ExtractStats {
  std::uint64_t files = 0;
  std::uint64_t directories = 0;
  std::uint64_t bytes = 0;
};

struct ArchiveInfo {
  std::uint16_t version = 0;
  bool encrypted = false;
  CompressionAlgorithm compression = CompressionAlgorithm::None;
  std::uint32_t chunk_size = 0;
  crypto::KdfParams kdf_params{0, 0};
  std::uint64_t file_size = 0;

  // Só existe quando o manifesto pôde ser lido: arquivo sem criptografia ou senha fornecida.
  struct Details {
    std::uint64_t chunk_count = 0;
    std::uint64_t total_original_size = 0;
    std::vector<format::ManifestEntry> entries;
  };
  std::optional<Details> details;
};

class Archive {
 public:
  explicit Archive(ArchiveOptions options = {}) : options_(std::move(options)) {}

  // Cria um .vanta a partir de um arquivo ou do conteúdo de uma pasta. Links simbólicos e arquivos
  // especiais são ignorados e contados em PackStats::skipped. Um nome que a política de caminhos
  // recuse faz o pack falhar.
  [[nodiscard]] Result<PackStats> pack(const std::filesystem::path& source,
                                       const std::filesystem::path& archive_path) const;

  // Extrai tudo para uma área temporária ao lado do destino, valida e só então publica. Em caso de
  // falha, nada aparece no destino.
  [[nodiscard]] static Result<ExtractStats> extract(const std::filesystem::path& archive_path,
                                                    const std::filesystem::path& destination,
                                                    const ExtractOptions& options);

  // Lê e autentica todo o conteúdo sem gravar nada.
  [[nodiscard]] static Result<ExtractStats> verify(const std::filesystem::path& archive_path,
                                                   const ReadOptions& options);

  // Devolve os metadados do arquivo e a lista de entradas. Exige que o manifesto seja legível.
  [[nodiscard]] static Result<ArchiveInfo> list(const std::filesystem::path& archive_path,
                                                const ReadOptions& options);

  // Como `list`, mas funciona sem senha: nesse caso devolve apenas o que está no header público.
  [[nodiscard]] static Result<ArchiveInfo> inspect(const std::filesystem::path& archive_path,
                                                   const ReadOptions& options);

 private:
  ArchiveOptions options_;
};

}  // namespace vanta
