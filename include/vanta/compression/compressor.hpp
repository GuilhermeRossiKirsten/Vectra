// Compressão de chunks.
//
// Cada chunk é comprimido de forma independente dos demais. Isso custa um pouco de taxa de
// compressão, mas traz duas vantagens: a memória usada não depende do tamanho do arquivo, e chunks
// diferentes podem ser processados em paralelo.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "vanta/core/error.hpp"

namespace vanta {

// Os valores numéricos são gravados no header do arquivo. Nunca os altere: isso tornaria ilegíveis
// os arquivos já criados.
enum class CompressionAlgorithm : std::uint8_t {
  None = 0,       // guarda os dados como estão
  Zstandard = 1,  // boa taxa de compressão
  LZ4 = 2,        // muito rápido, com taxa menor
};

// Converte o número lido do header no algoritmo correspondente, recusando valores desconhecidos.
[[nodiscard]] Result<CompressionAlgorithm> compression_from_id(std::uint8_t id);

// Interface comum aos algoritmos. Os objetos não guardam estado depois de criados, então um mesmo
// Compressor pode ser usado por várias threads ao mesmo tempo.
class Compressor {
 public:
  virtual ~Compressor() = default;

  [[nodiscard]] virtual Result<std::vector<std::byte>> compress(
      std::span<const std::byte> data) const = 0;

  // Reconstrói os dados originais, que precisam ter exatamente `original_size` bytes.
  // Esse tamanho é conferido contra limits::kMaxChunkSize antes de qualquer alocação, e deve vir de
  // metadados autenticados: nunca do próprio fluxo comprimido.
  [[nodiscard]] virtual Result<std::vector<std::byte>> decompress(
      std::span<const std::byte> compressed, std::uint64_t original_size) const = 0;
};

// Níveis maiores comprimem mais, porém mais devagar. Faixas válidas:
//   - Zstandard: 1 a 22.
//   - LZ4: 1 usa o modo rápido; 2 a 12 usam o modo de alta compressão (LZ4 HC).
//   - None: o nível é ignorado.
[[nodiscard]] Result<std::unique_ptr<Compressor>> make_compressor(CompressionAlgorithm algorithm,
                                                                  int level);

}  // namespace vanta
