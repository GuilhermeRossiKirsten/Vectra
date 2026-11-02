// Mede quanta memória o VANTA usa de verdade.
//
// O processamento por chunks promete que a memória não cresce com o tamanho do arquivo. Em vez de
// confiar nisso, este programa cria arquivos grandes, executa pack, verify e extract e anota o pico
// de memória física de cada operação (RSS, "resident set size").
//
// Cada operação roda em um processo filho criado com fork(). O sistema operacional guarda o pico de
// cada processo separadamente, então o número medido pertence só àquela operação.
//
// Uso:
//   vanta_peak_memory                 tabela completa
//   vanta_peak_memory --check         tamanhos menores; falha se o orçamento for ultrapassado
//   vanta_peak_memory --size-mib N    mede um único arquivo de N MiB, sem compressão e com zstd
//
// Os arquivos temporários ficam em TMPDIR (por padrão, /tmp).
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "vanta/io/file.hpp"
#include "vanta/vanta.hpp"

namespace {

namespace fs = std::filesystem;
using vanta::Archive;
using vanta::ArchiveOptions;
using vanta::CompressionAlgorithm;
using vanta::EncryptionAlgorithm;
using vanta::ExtractOptions;
using vanta::ReadOptions;

constexpr std::uint64_t kMiB = 1024 * 1024;
constexpr std::string_view kPassword = "senha usada apenas nesta medição";

// Orçamento do --check, explicado em docs/adr/0004-streaming.md: até três cópias de um chunk (dados
// originais, comprimidos e cifrados) mais uma folga para o programa, as bibliotecas e o contexto do
// Zstandard. Testes de arquivos muito maiores que este valor provam que os dados não ficam
// acumulados.
constexpr std::uint64_t kCopiesOfChunkInMemory = 3;
constexpr std::uint64_t kFixedAllowance = 16 * kMiB;

struct Scenario {
  std::string name;
  CompressionAlgorithm compression = CompressionAlgorithm::None;
  int level = 1;
  bool encrypted = false;
  std::uint32_t chunk_size = 4 * 1024 * 1024;
  std::uint64_t kdf_memory = vanta::crypto::kMinMem;  // o mínimo, para isolar o custo do streaming
};

struct ProcessResult {
  bool succeeded = false;
  std::uint64_t peak_memory = 0;
  double seconds = 0;
};

struct Measurement {
  ProcessResult pack;
  ProcessResult verify;
  ProcessResult extract;
  bool same_content = false;
};

std::uint64_t memory_budget(const Scenario& scenario) {
  return kCopiesOfChunkInMemory * scenario.chunk_size + kFixedAllowance;
}

// ---- Processo filho --------------------------------------------------------------------------

std::uint64_t peak_memory_bytes(const rusage& usage) {
  const auto peak = static_cast<std::uint64_t>(usage.ru_maxrss);
#ifdef __APPLE__
  return peak;  // o macOS informa em bytes
#else
  return peak * 1024;  // o Linux informa em KiB
#endif
}

// Executa `operation` em um processo filho e devolve o pico de memória desse processo.
template <class Operation>
ProcessResult run_in_child(Operation operation) {
  const auto start = std::chrono::steady_clock::now();
  const pid_t child = fork();
  if (child < 0) {
    std::cerr << "fork falhou\n";
    return {};
  }
  if (child == 0) {
    const bool succeeded = operation();
    _exit(succeeded ? EXIT_SUCCESS : EXIT_FAILURE);  // _exit: o filho não deve rodar os destrutores
  }

  int status = 0;
  rusage usage{};
  if (wait4(child, &status, 0, &usage) != child) {
    std::cerr << "wait4 falhou\n";
    return {};
  }
  const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;

  ProcessResult result;
  result.succeeded = WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS;
  result.peak_memory = peak_memory_bytes(usage);
  result.seconds = elapsed.count();
  return result;
}

template <class T>
bool succeeded(const vanta::Result<T>& result) {
  if (!result) {
    std::cerr << "erro: " << result.error().message << "\n";
  }
  return result.has_value();
}

// ---- Dados de teste --------------------------------------------------------------------------

// Grava dados pseudoaleatórios. Esse é o pior caso para a memória: como não comprimem, os buffers
// de saída ficam tão grandes quanto os de entrada. A semente fixa torna a medição reproduzível.
bool write_random_file(const fs::path& path, std::uint64_t size) {
  auto file = vanta::io::File::open(path, vanta::io::OpenMode::WriteTruncate);
  if (!file) {
    std::cerr << "erro: " << file.error().message << "\n";
    return false;
  }

  std::mt19937_64 generator(20261101);
  std::vector<std::uint64_t> block(kMiB / sizeof(std::uint64_t));
  for (std::uint64_t written = 0; written < size;) {
    for (std::uint64_t& value : block) {
      value = generator();
    }
    const auto bytes =
        std::as_bytes(std::span(block))
            .first(static_cast<std::size_t>(std::min<std::uint64_t>(size - written, kMiB)));
    if (!file->write(bytes)) {
      std::cerr << "erro ao gravar os dados de teste\n";
      return false;
    }
    written += bytes.size();
  }
  return file->flush().has_value();
}

bool write_small_files(const fs::path& directory, std::uint64_t count) {
  constexpr std::array<std::byte, 16> kContent{};
  for (std::uint64_t index = 0; index < count; ++index) {
    // Distribui os arquivos em subpastas, como em um projeto real.
    const fs::path folder = directory / std::format("pasta{:03}", index % 100);
    std::error_code error;
    fs::create_directories(folder, error);
    auto file = vanta::io::File::open(folder / std::format("arquivo{:07}.txt", index),
                                      vanta::io::OpenMode::WriteTruncate);
    if (error || !file || !file->write(kContent)) {
      std::cerr << "erro ao criar os arquivos pequenos\n";
      return false;
    }
  }
  return true;
}

// Compara dois arquivos em blocos, sem depender do código que está sendo medido.
bool files_are_equal(const fs::path& first, const fs::path& second) {
  auto first_file = vanta::io::File::open(first, vanta::io::OpenMode::Read);
  auto second_file = vanta::io::File::open(second, vanta::io::OpenMode::Read);
  if (!first_file || !second_file) {
    return false;
  }

  std::vector<std::byte> first_block(kMiB);
  std::vector<std::byte> second_block(kMiB);
  while (true) {
    const auto first_read = first_file->read(first_block);
    const auto second_read = second_file->read(second_block);
    if (!first_read || !second_read || *first_read != *second_read) {
      return false;
    }
    if (*first_read == 0) {
      return true;
    }
    if (!std::ranges::equal(std::span(first_block).first(*first_read),
                            std::span(second_block).first(*second_read))) {
      return false;
    }
  }
}

// ---- Medição ---------------------------------------------------------------------------------

ArchiveOptions archive_options(const Scenario& scenario) {
  ArchiveOptions options;
  options.compression = scenario.compression;
  options.compression_level = scenario.level;
  options.chunk_size = scenario.chunk_size;
  if (scenario.encrypted) {
    options.encryption = EncryptionAlgorithm::XChaCha20Poly1305;
    options.password = kPassword;
    options.kdf_params = {vanta::crypto::kMinOps, scenario.kdf_memory};
  }
  return options;
}

ReadOptions read_options(const Scenario& scenario) {
  ReadOptions options;
  if (scenario.encrypted) {
    options.password = kPassword;
  }
  return options;
}

// Executa pack, verify e extract de `source` em processos separados.
Measurement measure(const Scenario& scenario, const fs::path& source, const fs::path& workspace) {
  const fs::path archive_path = workspace / "medicao.vanta";
  const fs::path restored = workspace / "restaurado";
  fs::remove(archive_path);
  fs::remove_all(restored);

  Measurement measurement;
  measurement.pack = run_in_child(
      [&] { return succeeded(Archive(archive_options(scenario)).pack(source, archive_path)); });
  measurement.verify = run_in_child(
      [&] { return succeeded(Archive::verify(archive_path, read_options(scenario))); });
  measurement.extract = run_in_child([&] {
    ExtractOptions options;
    static_cast<ReadOptions&>(options) = read_options(scenario);
    return succeeded(Archive::extract(archive_path, restored, options));
  });

  // Um arquivo isolado é comparado byte a byte. Uma pasta é só verificada pelo próprio VANTA.
  measurement.same_content =
      !fs::is_regular_file(source) || files_are_equal(source, restored / source.filename());

  fs::remove(archive_path);
  fs::remove_all(restored);
  return measurement;
}

std::string megabytes(std::uint64_t bytes) {
  return std::format("{:.1f}", static_cast<double>(bytes) / static_cast<double>(kMiB));
}

void print_table_header() {
  std::cout << std::format("{:<26} {:>10} {:>9} {:>9} {:>9} {:>9} {:>9}\n", "cenário", "dados",
                           "chunk", "pack", "verify", "extract", "orçamento");
  std::cout << std::format("{:<26} {:>10} {:>9} {:>9} {:>9} {:>9} {:>9}\n", "", "(MiB)", "(MiB)",
                           "(MiB)", "(MiB)", "(MiB)", "(MiB)");
}

void print_row(const Scenario& scenario, const std::string& data_label,
               const Measurement& measurement) {
  std::cout << std::format(
      "{:<26} {:>10} {:>9} {:>9} {:>9} {:>9} {:>9}\n", scenario.name, data_label,
      megabytes(scenario.chunk_size), megabytes(measurement.pack.peak_memory),
      megabytes(measurement.verify.peak_memory), megabytes(measurement.extract.peak_memory),
      megabytes(memory_budget(scenario)));
}

bool all_operations_succeeded(const Measurement& measurement) {
  return measurement.pack.succeeded && measurement.verify.succeeded &&
         measurement.extract.succeeded && measurement.same_content;
}

bool within_budget(const Scenario& scenario, const Measurement& measurement) {
  const std::uint64_t budget = memory_budget(scenario);
  return measurement.pack.peak_memory <= budget && measurement.verify.peak_memory <= budget &&
         measurement.extract.peak_memory <= budget;
}

// Mede cada cenário com cada tamanho. Devolve false se algo falhar ou passar do orçamento.
bool run_size_table(const std::vector<Scenario>& scenarios, std::span<const std::uint64_t> sizes,
                    const fs::path& workspace, bool enforce_budget) {
  bool all_good = true;
  const fs::path source = workspace / "dados.bin";
  print_table_header();
  for (const std::uint64_t size : sizes) {
    if (!write_random_file(source, size)) {
      return false;
    }
    for (const Scenario& scenario : scenarios) {
      const Measurement measurement = measure(scenario, source, workspace);
      print_row(scenario, std::to_string(size / kMiB), measurement);
      if (!all_operations_succeeded(measurement)) {
        std::cout << "  FALHOU: alguma operação terminou com erro ou o conteúdo mudou\n";
        all_good = false;
      }
      if (enforce_budget && !within_budget(scenario, measurement)) {
        std::cout << "  FALHOU: pico de memória acima do orçamento\n";
        all_good = false;
      }
    }
  }
  fs::remove(source);
  return all_good;
}

bool run_many_files_table(const fs::path& workspace) {
  const Scenario scenario{
      .name = "zstd-3", .compression = CompressionAlgorithm::Zstandard, .level = 3};
  bool all_good = true;
  std::cout
      << "\nMuitos arquivos pequenos: aqui a memória cresce, porque a lista de arquivos fica\n"
         "inteira na memória.\n\n";
  print_table_header();
  for (const std::uint64_t count : {1'000, 10'000, 100'000}) {
    const fs::path source = workspace / "pequenos";
    if (!write_small_files(source, count)) {
      return false;
    }
    const Measurement measurement = measure(scenario, source, workspace);
    print_row(scenario, std::format("{} arq.", count), measurement);
    all_good = all_good && all_operations_succeeded(measurement);
    fs::remove_all(source);
  }
  return all_good;
}

std::vector<Scenario> standard_scenarios() {
  const auto zstd = CompressionAlgorithm::Zstandard;
  const auto lz4 = CompressionAlgorithm::LZ4;
  const auto none = CompressionAlgorithm::None;
  return {
      {.name = "sem compressão", .compression = none},
      {.name = "lz4", .compression = lz4},
      {.name = "zstd-3", .compression = zstd, .level = 3},
      {.name = "zstd-3 + cifra", .compression = zstd, .level = 3, .encrypted = true},
      {.name = "zstd-19", .compression = zstd, .level = 19},
      {.name = "zstd-3, chunk 64 MiB",
       .compression = zstd,
       .level = 3,
       .chunk_size = 64 * 1024 * 1024},
      {.name = "zstd-3 + Argon2 padrão",
       .compression = zstd,
       .level = 3,
       .encrypted = true,
       .kdf_memory = 256 * kMiB},
  };
}

// Versão rápida usada pelo ctest: chunks de 1 MiB e arquivos dezenas de vezes maiores que o
// orçamento.
bool run_check(const fs::path& workspace) {
  constexpr std::uint32_t kChunkSize = 1024 * 1024;
  const auto zstd = CompressionAlgorithm::Zstandard;
  const std::vector<Scenario> scenarios{
      {.name = "sem compressão", .chunk_size = kChunkSize},
      {.name = "zstd-1", .compression = zstd, .chunk_size = kChunkSize},
      {.name = "zstd-1 + cifra", .compression = zstd, .encrypted = true, .chunk_size = kChunkSize},
  };
  constexpr std::array<std::uint64_t, 1> kSizes{128 * kMiB};
  return run_size_table(scenarios, kSizes, workspace, true);
}

bool run_single_size(std::uint64_t size_mib, const fs::path& workspace) {
  const auto zstd = CompressionAlgorithm::Zstandard;
  const std::vector<Scenario> scenarios{
      {.name = "sem compressão + cifra", .encrypted = true},
      {.name = "zstd-3", .compression = zstd, .level = 3},
  };
  const std::array<std::uint64_t, 1> sizes{size_mib * kMiB};
  return run_size_table(scenarios, sizes, workspace, true);
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string_view> arguments(argv + 1, argv + argc);

  const fs::path workspace = fs::temp_directory_path() / std::format("vanta_memory_{}", getpid());
  fs::create_directories(workspace);

  bool succeeded_overall = false;
  if (arguments.size() == 1 && arguments[0] == "--check") {
    succeeded_overall = run_check(workspace);
  } else if (arguments.size() == 2 && arguments[0] == "--size-mib") {
    succeeded_overall = run_single_size(std::stoull(std::string(arguments[1])), workspace);
  } else if (arguments.empty()) {
    constexpr std::array<std::uint64_t, 3> kSizes{64 * kMiB, 256 * kMiB, 1024 * kMiB};
    succeeded_overall = run_size_table(standard_scenarios(), kSizes, workspace, false);
    succeeded_overall = run_many_files_table(workspace) && succeeded_overall;
  } else {
    std::cerr << "uso: vanta_peak_memory [--check | --size-mib N]\n";
  }

  fs::remove_all(workspace);
  return succeeded_overall ? EXIT_SUCCESS : EXIT_FAILURE;
}
