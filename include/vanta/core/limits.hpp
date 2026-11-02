// Limites rígidos do formato.
//
// Um arquivo .vanta pode ter sido criado por um atacante, então nenhum tamanho lido dele é
// confiável. Estes limites são conferidos ANTES de alocar memória, impedindo que um arquivo pequeno
// declare tamanhos gigantes para esgotar a RAM da vítima.
#pragma once

#include <cstddef>
#include <cstdint>

namespace vanta::limits {

// Tamanho dos pedaços (chunks) em que cada arquivo é dividido.
inline constexpr std::uint32_t kMinChunkSize = 4 * 1024;
inline constexpr std::uint32_t kDefaultChunkSize = 4 * 1024 * 1024;
inline constexpr std::uint32_t kMaxChunkSize = 64 * 1024 * 1024;

// Manifesto: a lista de arquivos e pastas guardada dentro do .vanta.
inline constexpr std::uint64_t kMaxFileCount = 10'000'000;
inline constexpr std::uint64_t kMaxManifestSize = 1ull << 30;  // 1 GiB

// Caminhos dentro do arquivo .vanta, em bytes UTF-8.
inline constexpr std::size_t kMaxPathSize = 4096;
inline constexpr std::size_t kMaxPathComponentSize = 255;

// Data de modificação, em segundos desde 1970 (cerca de 1906 a 2445). Fora dessa faixa, a conversão
// para o relógio do sistema de arquivos estouraria um inteiro de 64 bits em nanossegundos.
inline constexpr std::int64_t kMinModificationTime = -2'000'000'000;
inline constexpr std::int64_t kMaxModificationTime = 15'000'000'000;

}  // namespace vanta::limits
