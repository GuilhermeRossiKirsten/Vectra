cmake_minimum_required(VERSION 3.25)
# C é necessário porque a biblioteca BLAKE3 é escrita em C.
project(vanta VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # usado pelo clang-tidy

option(VANTA_BUILD_TESTS "Compila os testes" ON)
option(VANTA_BUILD_FUZZ "Compila os alvos de fuzzing (exige Clang)" OFF)
option(VANTA_PORTABLE "Gera um executável que roda sem nada instalado, para distribuição" OFF)
set(VANTA_SANITIZE "none" CACHE STRING "Sanitizers: none, address ou thread")

# ---- Executável portátil -------------------------------------------------------------------------
# Quem baixa o programa não deve precisar instalar nada. Cada sistema exige algo diferente:
#   Linux:   tudo é linkado no executável, inclusive a musl. -static-pie mantém a proteção de ASLR,
#            que sorteia o endereço do programa na memória.
#   Windows: o runtime do MSVC fica dentro do .exe. /Brepro troca a data de compilação gravada no
#            executável por um hash do conteúdo, para o mesmo código gerar os mesmos bytes.
#   macOS:   nada a fazer aqui. As bibliotecas do vcpkg já são estáticas, e a libc++ vem com o sistema.
if(VANTA_PORTABLE)
  if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
    add_compile_options(/Brepro)
    add_link_options(/Brepro)
  elseif(MINGW)
    add_link_options(-static)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    add_link_options(-static-pie)
  endif()
endif()

# ---- Avisos do compilador ------------------------------------------------------------------------
add_library(vanta_warnings INTERFACE)
if(MSVC)
  # Sem /utf-8, o MSVC leria os acentos do código-fonte na página de código do sistema.
  add_compile_options(/utf-8)
  target_compile_options(vanta_warnings INTERFACE /W4 /permissive-)
  target_compile_definitions(vanta_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(vanta_warnings INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

# ---- Sanitizers: detectam erros de memória e comportamento indefinido durante a execução ---------
# -fno-sanitize-recover faz o UBSan encerrar o programa. Sem essa opção ele só imprime um aviso, e o
# teste continua aparecendo como aprovado.
if(VANTA_SANITIZE STREQUAL "address")
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined
                      -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined)
elseif(VANTA_SANITIZE STREQUAL "thread")
  add_compile_options(-fsanitize=thread)
  add_link_options(-fsanitize=thread)
endif()

# ---- Dependências --------------------------------------------------------------------------------
# Há dois caminhos. Com o vcpkg, usado nos pacotes, as versões ficam fixadas em vcpkg.json e são as
# mesmas em todos os sistemas. Sem ele, no desenvolvimento do dia a dia, valem as bibliotecas instaladas
# na máquina.
add_library(vanta_third_party INTERFACE)
if(VCPKG_TOOLCHAIN)
  find_package(zstd CONFIG REQUIRED)
  find_package(lz4 CONFIG REQUIRED)
  find_package(unofficial-sodium CONFIG REQUIRED)
  find_package(blake3 CONFIG REQUIRED)
  target_link_libraries(vanta_third_party INTERFACE
    zstd::libzstd lz4::lz4 unofficial-sodium::sodium BLAKE3::blake3)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
  pkg_check_modules(LZ4 REQUIRED IMPORTED_TARGET liblz4)
  pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)

  include(FetchContent)
  FetchContent_Declare(blake3
    GIT_REPOSITORY https://github.com/BLAKE3-team/BLAKE3.git
    GIT_TAG f3149ec5bb5449af877ba20377a11008ff499fa2  # versão 1.8.7
    SOURCE_SUBDIR c)
  FetchContent_MakeAvailable(blake3)
  target_link_libraries(vanta_third_party INTERFACE
    PkgConfig::ZSTD PkgConfig::LZ4 PkgConfig::SODIUM BLAKE3::blake3)
endif()

# ---- Biblioteca principal ------------------------------------------------------------------------
add_library(vanta_core
  src/core/error.cpp
  src/core/log.cpp
  src/io/file.cpp
  src/compression/compressor.cpp
  src/crypto/secure.cpp
  src/crypto/hash.cpp
  src/crypto/kdf.cpp
  src/crypto/aead.cpp
  src/format/header.cpp
  src/format/chunk.cpp
  src/format/manifest.cpp
  src/format/footer.cpp
  src/archive/filesystem_utils.cpp
  src/archive/source_discovery.cpp
  src/archive/archive_ciphers.cpp
  src/archive/chunk_codec.cpp
  src/archive/archive_reader.cpp
  src/archive/pack.cpp
  src/archive/extract.cpp
  src/archive/inspect.cpp)
target_include_directories(vanta_core
  PUBLIC include  # API pública
  PRIVATE src)    # headers internos
target_link_libraries(vanta_core PRIVATE vanta_warnings vanta_third_party)

# ---- Interface interativa ------------------------------------------------------------------------
# A lógica fica em uma biblioteca separada para os testes poderem usá-la. No preset fuzz, ela é compilada
# para conferir a compatibilidade com a libc++, mas o executável não: a biblioteca principal está
# instrumentada para o fuzzer.
add_library(vanta_cli STATIC
  apps/vanta-cli/terminal/terminal.cpp
  apps/vanta-cli/terminal/secret_buffer.cpp
  apps/vanta-cli/terminal/text.cpp
  apps/vanta-cli/terminal/style.cpp
  apps/vanta-cli/terminal/line_editor.cpp
  apps/vanta-cli/terminal/path_completion.cpp
  apps/vanta-cli/terminal/screen.cpp
  apps/vanta-cli/terminal/widgets.cpp
  apps/vanta-cli/commands/application.cpp
  apps/vanta-cli/commands/common.cpp
  apps/vanta-cli/commands/pack_screen.cpp
  apps/vanta-cli/commands/extract_screens.cpp
  apps/vanta-cli/commands/info_screens.cpp)
if(WIN32)
  target_sources(vanta_cli PRIVATE apps/vanta-cli/terminal/console_windows.cpp)
else()
  target_sources(vanta_cli PRIVATE apps/vanta-cli/terminal/console_posix.cpp)
endif()
target_include_directories(vanta_cli PUBLIC apps/vanta-cli)
target_link_libraries(vanta_cli PUBLIC vanta_core PRIVATE vanta_warnings)

if(NOT VANTA_BUILD_FUZZ)
  add_executable(vanta apps/vanta-cli/main.cpp)
  target_link_libraries(vanta PRIVATE vanta_cli vanta_warnings)
  target_compile_definitions(vanta PRIVATE VANTA_VERSION="${PROJECT_VERSION}")
  install(TARGETS vanta RUNTIME DESTINATION .)
endif()

# ---- Testes --------------------------------------------------------------------------------------
if(VANTA_BUILD_TESTS)
  enable_testing()
  find_package(GTest REQUIRED)
  add_executable(vanta_unit_tests
    tests/unit/error_test.cpp
    tests/unit/file_test.cpp
    tests/unit/log_test.cpp
    tests/unit/compression_test.cpp
    tests/unit/crypto_test.cpp
    tests/unit/format_test.cpp
    tests/unit/cli_test.cpp
    tests/integration/archive_test.cpp)
  target_link_libraries(vanta_unit_tests PRIVATE vanta_core vanta_cli vanta_warnings GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(vanta_unit_tests)

  # No Unix, o programa de verdade é testado dentro de um pseudoterminal. O módulo pty do Python não
  # funciona no Windows, onde o teste equivalente injeta eventos na fila do console.
  if(WIN32)
    target_sources(vanta_unit_tests PRIVATE tests/unit/windows_console_test.cpp)
  endif()
  if(UNIX)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
      add_test(NAME Cli.Interactive
               COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/interactive/test_cli.py
                       $<TARGET_FILE:vanta>)
      set_tests_properties(Cli.Interactive PROPERTIES TIMEOUT 180)
    endif()
  endif()
endif()

# ---- Medição de memória --------------------------------------------------------------------------
# Usa fork(), então não é compilada no Windows. Só roda como teste no Linux, onde o orçamento foi
# calibrado, e sem sanitizers, que alteram bastante o consumo de memória.
if(VANTA_BUILD_TESTS AND UNIX)
  add_executable(vanta_peak_memory benchmarks/memory/peak_memory.cpp)
  target_link_libraries(vanta_peak_memory PRIVATE vanta_core vanta_warnings)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND VANTA_SANITIZE STREQUAL "none")
    add_test(NAME Memory.PeakStaysWithinBudget COMMAND vanta_peak_memory --check)
    set_tests_properties(Memory.PeakStaysWithinBudget PROPERTIES TIMEOUT 300)
  endif()
endif()

# ---- Fuzzing -------------------------------------------------------------------------------------
if(VANTA_BUILD_FUZZ)
  # O runtime do libFuzzer usa libstdc++, enquanto nosso código usa libc++ (o Clang 18 não tem
  # std::expected com a libstdc++ 13). As duas vivem em namespaces diferentes, então linkamos ambas,
  # com a libstdc++ depois do runtime.
  execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libclang_rt.fuzzer-x86_64.a
                  OUTPUT_VARIABLE VANTA_FUZZER_RUNTIME OUTPUT_STRIP_TRAILING_WHITESPACE)
  find_library(VANTA_STDCXX NAMES libstdc++.so.6 stdc++ REQUIRED)

  target_compile_options(vanta_core PRIVATE -fsanitize=fuzzer-no-link,address,undefined)
  foreach(target header manifest footer chunk)
    add_executable(fuzz_${target} fuzz/fuzz_${target}.cpp)
    target_link_libraries(fuzz_${target} PRIVATE vanta_core ${VANTA_FUZZER_RUNTIME} ${VANTA_STDCXX})
    target_compile_options(fuzz_${target} PRIVATE
      -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
    target_link_options(fuzz_${target} PRIVATE -fsanitize=address,undefined)
  endforeach()
endif()
