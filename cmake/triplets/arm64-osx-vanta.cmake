# Igual ao triplet arm64-osx-release do vcpkg, mais a versão mínima do macOS.
#
# Sem esta linha, as dependências seriam compiladas para a versão do macOS do runner, e o programa
# recusaria abrir em sistemas mais antigos. A versão 13.3 é a primeira com suporte completo a
# std::format. O valor se repete em x64-osx-vanta.cmake e no preset `dist`.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)
set(VCPKG_OSX_DEPLOYMENT_TARGET 13.3)
set(VCPKG_BUILD_TYPE release)
