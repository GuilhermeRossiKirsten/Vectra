# VANTA

Compress. Encrypt. Preserve.

Engine de compressão, criptografia e arquivamento em C++23, com formato próprio (`.vanta`). É um projeto didático: o código prioriza a clareza.

**Situação:** os milestones M1 a M6 estão prontos, e já existe uma interface interativa no terminal. Faltam o processamento paralelo (M7) e os comandos sem interação, como `vanta pack` (M8).

## Download

Baixe o pacote do seu sistema na [página de releases](https://github.com/GuilhermeRossiKirsten/Vectra/releases), extraia e execute. Não é preciso instalar nada. Ainda não há uma versão publicada: enquanto isso, cada commit gera pacotes de teste nos artefatos da [página do CI](https://github.com/GuilhermeRossiKirsten/Vectra/actions/workflows/ci.yml).

| Sistema | Arquiteturas | Pacote |
|---|---|---|
| Linux, em qualquer distribuição | x86_64, arm64 | `vanta-<versão>-linux-<arquitetura>.tar.gz` |
| macOS 13.3 ou mais recente | arm64 (Apple Silicon), x86_64 (Intel) | `vanta-<versão>-macos-<arquitetura>.tar.gz` |
| Windows 10 versão 1809 ou mais recente | x86_64, arm64 | `vanta-<versão>-windows-<arquitetura>.zip` |

Para conferir o arquivo baixado, use a lista de checksums da versão e a prova de origem:

```bash
sha256sum --check --ignore-missing SHA256SUMS.txt
gh attestation verify vanta-<versão>-linux-x86_64.tar.gz --repo GuilhermeRossiKirsten/Vectra
```

## Como usar

No pacote, abra o programa `vanta`. A partir do código-fonte, use:

```bash
make run
```

Use as setas e o Enter para navegar, Tab para completar caminhos e Esc para voltar. O executável ainda não tem assinatura de desenvolvedor, então o macOS e o Windows mostram um aviso na primeira execução. O `LEIA-ME.txt` do pacote explica como prosseguir.

## Comece por aqui

Leia o [guia do código](docs/guia-do-codigo.md). Ele traz o mapa das pastas, a ordem de leitura e o caminho que os dados percorrem.

## Como compilar

São necessários GCC 13 ou superior, CMake 3.25 ou superior, Ninja, libsodium, zstd, lz4 e GoogleTest.

```bash
make help    # lista todos os comandos
make run     # abre a interface interativa
make test    # compila e roda os testes
make check   # roda os testes em debug e com sanitizers
make memory  # mede o pico de memória de cada operação
make package # gera e confere o pacote Linux em dist/ (exige Docker)
```

Fuzzing e clang-tidy (`make fuzz-run`, `make tidy`) também exigem Clang 18 com libc++.

## Como publicar uma versão

1. Atualize a versão na linha `project` do `CMakeLists.txt` e faça o commit.
2. Crie e envie a tag, que precisa ser igual a essa versão:

```bash
git tag v1.0.0
git push origin v1.0.0
```

O GitHub Actions compila e testa em todos os sistemas e só publica se tudo passar. Como funciona: [ADR-0006](docs/adr/0006-distribuicao.md).

## Exemplo de uso da biblioteca

```cpp
#include <iostream>

#include <vanta/vanta.hpp>

int main() {
  vanta::ArchiveOptions options;
  options.compression = vanta::CompressionAlgorithm::Zstandard;
  options.encryption = vanta::EncryptionAlgorithm::XChaCha20Poly1305;
  options.password = "use uma senha forte";  // a biblioteca não copia a senha

  const auto packed = vanta::Archive(options).pack("./documentos", "backup.vanta");
  if (!packed) {
    std::cerr << "falhou: " << packed.error().message << "\n";
    return 1;
  }
  std::cout << packed->files << " arquivos guardados\n";
}
```

## Documentação

- [Guia do código](docs/guia-do-codigo.md)
- [Formato do arquivo](docs/format/vanta-format-v1.md)
- [Protocolo criptográfico](docs/adr/0002-crypto-protocol.md)
- [Extração segura](docs/adr/0003-extracao-segura.md)
- [Streaming e memória](docs/adr/0004-streaming.md)
- [Medições de memória](docs/benchmarks/memory.md)
- [Interface interativa](docs/adr/0005-interface-interativa.md)
- [Build e distribuição](docs/adr/0006-distribuicao.md)
- [Plano de implementação](docs/architecture/implementation-plan.md)
