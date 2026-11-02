# Guia do código

Este guia mostra como o VANTA está organizado e por onde começar a ler.

## O que o VANTA faz

Ele junta arquivos e pastas em um único arquivo `.vanta`. Cada arquivo é dividido em pedaços de tamanho fixo, os **chunks**, e cada chunk é comprimido e, opcionalmente, cifrado.

Trabalhar por chunks é a ideia central do projeto. Como só um chunk fica na memória por vez, a memória necessária não cresce com o tamanho de cada arquivo.

## Mapa das pastas

As camadas de baixo não conhecem as de cima.

| Pasta | Responsabilidade | Depende de |
|---|---|---|
| `apps/vanta-cli/` | Programa `vanta`: a interface interativa | API pública |
| `src/archive/` | Operações completas: pack, extract, verify, list | todas abaixo |
| `src/format/` | Layout binário do `.vanta` | crypto, compression, core |
| `src/crypto/` | Chaves, cifra e hash | core |
| `src/compression/` | Zstandard e LZ4 | core |
| `src/io/` | Leitura e escrita de arquivos | core |
| `src/core/` | Erros, log, limites e bytes | nada |

Fora de `src/`, ficam os testes em `tests/`, os alvos de fuzzing em `fuzz/` e a medição de memória em `benchmarks/memory/`. O que gera os pacotes está em `scripts/`, `packaging/`, `cmake/triplets/` e `.github/workflows/`.

Os headers em `include/vanta/` formam a **API pública** e explicam o que cada módulo faz. Os arquivos em `src/` são a implementação. Os headers que ficam dentro de `src/`, como `archive_reader.hpp`, são internos.

## Ordem de leitura sugerida

1. `include/vanta/core/error.hpp`: como os erros funcionam. Todo o resto usa isso.
2. `include/vanta/archive/archive.hpp`: o que a biblioteca oferece a quem a usa.
3. `src/archive/pack.cpp`: comece por `Archive::pack`, no final do arquivo. Ela resume as etapas.
4. `src/archive/chunk_codec.cpp`: o caminho de um único chunk.
5. `include/vanta/crypto/aead.hpp` e `include/vanta/crypto/kdf.hpp`: os conceitos de criptografia.
6. `include/vanta/format/footer.hpp`: como as partes do arquivo se conectam.
7. `src/archive/archive_reader.cpp`: como um arquivo é aberto e validado.
8. `src/archive/extract.cpp`: comece por `Archive::extract`, no final do arquivo.
9. `tests/integration/archive_test.cpp`: os testes mostram o comportamento esperado, inclusive os ataques.

## Como o arquivo é organizado

```text
+--------+-------------------------+-----------+--------+------+
| Header | Chunk 0 | Chunk 1 | ... | Manifesto | Footer | Tail |
+--------+-------------------------+-----------+--------+------+
```

| Parte | Conteúdo | Cifrado? |
|---|---|---|
| Header | Algoritmos, salt e custo do Argon2id | Não: é preciso lê-lo para abrir o arquivo |
| Chunks | Os dados dos arquivos | Sim |
| Manifesto | Nomes, tamanhos e hashes dos arquivos | Sim |
| Footer | Posição e hash do manifesto, total de chunks | Sim |
| Tail | Tamanho do footer e a marca `VEND` | Não: serve para localizar o footer |

O manifesto vem depois dos chunks porque os tamanhos comprimidos só são conhecidos depois que os dados foram processados. O layout byte a byte está em [vanta-format-v1.md](format/vanta-format-v1.md).

## O caminho do `pack`

```text
Archive::pack                        src/archive/pack.cpp
 |
 |-- check_pack_request              a senha existe? a saída já existe?
 |-- build_header                    gera o salt e o prefixo de nonce
 |-- discover_sources                lista arquivos e pastas
 |-- ArchiveCiphers::create          senha -> Argon2id -> chave mestra -> 3 subchaves
 |
 |-- ArchiveWriter::add              para cada item encontrado:
 |     |-- read_next_chunk           lê um pedaço do arquivo
 |     |-- ChunkCodec::encode        comprime e cifra
 |     `-- write_chunk               grava no arquivo temporário
 |
 |-- ArchiveWriter::finish           grava manifesto, footer e tail
 `-- fs::rename                      o .vanta aparece completo, de uma só vez
```

## O caminho do `extract`

```text
Archive::extract                     src/archive/extract.cpp
 |
 |-- choose_publish_mode             o destino pode receber os arquivos?
 |
 |-- open_archive                    src/archive/archive_reader.cpp
 |     |-- read_header               valida o header
 |     |-- read_tail                 confere o final, antes do Argon2id, que é caro
 |     |-- ArchiveCiphers::create    deriva as chaves
 |     |-- read_footer               aqui uma senha errada é detectada
 |     |-- read_manifest             lê a lista de arquivos e valida cada caminho
 |     `-- validate_layout           confere se todas as partes concordam
 |
 |-- stream_contents                 para cada entrada do manifesto:
 |     |-- ChunkStream::read_next
 |     |     `-- ChunkCodec::decode  autentica, decifra e só então descomprime
 |     |-- StagingWriter             grava na área temporária
 |     `-- confere o hash do arquivo inteiro
 |
 `-- publish_by_renaming             publica depois que tudo foi verificado
```

## A interface interativa

O programa `vanta` é uma aplicação separada, que usa só a API pública da biblioteca. Para abrir, rode `make run`.

| Pasta ou arquivo | Responsabilidade |
|---|---|
| `terminal/terminal.cpp` | Teclas e senha, iguais em todos os sistemas |
| `terminal/console.hpp` | O que muda entre sistemas, implementado em `console_posix.cpp` e `console_windows.cpp` |
| `terminal/screen.cpp` | Desenha uma tela completa a partir de um `Frame` |
| `terminal/widgets.cpp` | Menu, campo de texto, senha, lista e barra de progresso |
| `terminal/secret_buffer.cpp` | Guarda a senha em memória protegida |
| `terminal/text.cpp`, `line_editor.cpp`, `path_completion.cpp` | Lógica pura, testada sem terminal |
| `commands/` | Uma tela para cada operação e o menu principal |

Para entender como ela funciona, leia nesta ordem:

1. `apps/vanta-cli/terminal/terminal.hpp`: o que é o modo cru e como as teclas chegam.
2. `apps/vanta-cli/terminal/console_posix.cpp`: como o modo cru é ligado no Unix. Depois compare com `console_windows.cpp`, que resolve o mesmo problema a partir de eventos.
3. `ask_choice`, em `apps/vanta-cli/terminal/widgets.cpp`: o ciclo de desenhar, esperar uma tecla e atualizar o estado.
4. `run_verify_screen`, em `apps/vanta-cli/commands/extract_screens.cpp`: a tela mais curta, com o roteiro completo de uma operação.

As decisões, como a de não usar uma biblioteca de interface, estão em [docs/adr/0005-interface-interativa.md](adr/0005-interface-interativa.md).

## Como os pacotes são gerados

A cada commit, o `ci.yml` compila, testa e empacota o programa em seis combinações de sistema e arquitetura. Uma tag como `v1.0.0` aciona o `release.yml`, que repete o processo e publica o resultado.

```text
.github/workflows/build-packages.yml     uma execução para cada sistema
 |
 `-- scripts/build_package.py
       |-- prepare_vcpkg                 baixa o vcpkg no commit de vcpkg.json
       |-- build_and_test                compila e roda os testes; uma falha para tudo
       |-- build_package                 monta o .tar.gz ou .zip e calcula o SHA-256
       `-- verify_package                extrai em uma pasta limpa e executa o programa
```

No Linux, a compilação roda em um contêiner Alpine, para gerar um executável que funciona em qualquer distribuição. Para gerar o pacote Linux na sua máquina, rode `make package`. As decisões estão em [docs/adr/0006-distribuicao.md](adr/0006-distribuicao.md).

## Convenções do código

### `Result<T>` e `VANTA_TRY`

Uma função que pode falhar devolve `Result<T>`, que contém um valor ou um erro:

```cpp
auto compressor = make_compressor(algorithm, level);
VANTA_TRY(compressor);           // se deu erro, devolve o erro a quem chamou
(*compressor)->compress(data);   // aqui já é seguro usar o valor
```

`VANTA_TRY` é o que evita um `if` depois de cada chamada. Sem ele, a primeira verificação seria:

```cpp
if (!compressor) {
  return std::unexpected(compressor.error());
}
```

### RAII

Recursos são liberados automaticamente quando o objeto sai de escopo. Por isso há poucos `close` ou `free` no código, mesmo nos caminhos de erro. Exemplos: `io::File` fecha o arquivo, `SecureBytes` apaga a chave e `ScopedPathRemover` remove arquivos temporários.

### `std::span`

Um `std::span<const std::byte>` é uma visão de bytes que estão em outro lugar. Ele guarda só um ponteiro e um tamanho, então passar dados por `span` não copia nada.

### Caminhos e texto

Um caminho nunca vira texto com `path.string()`, e um texto nunca vira caminho direto. No Windows, essas conversões usam a página de código do sistema, que não representa todos os nomes de arquivo. Use `to_utf8` e `from_utf8` na biblioteca, e `path_to_text` e `text_to_path` na interface.

### Namespaces

- `vanta`: API pública.
- `vanta::crypto`, `vanta::format`, `vanta::io`, `vanta::log`: módulos.
- `vanta::detail`: detalhes internos, que não fazem parte da API.

## Glossário

| Termo | Significado |
|---|---|
| **Chunk** | Pedaço de tamanho fixo de um arquivo, 4 MiB por padrão |
| **Payload** | Bytes de um chunk como estão em disco, depois de comprimir e cifrar |
| **Manifesto** | Lista de arquivos e pastas guardados |
| **Staging** | Área temporária onde a extração grava antes de publicar |
| **Publicar** | Tornar os arquivos extraídos visíveis no destino final |
| **Modo cru** | Modo do terminal em que cada tecla chega na hora, sem eco |
| **Código ANSI** | Sequência de bytes que dá comandos ao terminal, como mudar a cor ou mover o cursor |
| **Pseudoterminal** | Terminal simulado por software, usado para testar a interface |
| **Console** | O terminal do Windows, que entrega eventos em vez de bytes |
| **Página de código** | Tabela do Windows que traduz bytes em caracteres e varia conforme o idioma do sistema |
| **Sinal** | Aviso do sistema a um processo, como o SIGINT gerado por Ctrl+C |
| **KDF** | Função que deriva chaves a partir de outro segredo |
| **Argon2id** | KDF lenta de propósito, usada para proteger a senha |
| **Salt** | Valor aleatório misturado à senha, para que a mesma senha gere chaves diferentes em cada arquivo |
| **Chave mestra** | Chave que o Argon2id produz; dela saem as subchaves |
| **AEAD** | Cifra que garante sigilo e também detecta alterações |
| **Tag** | Os 16 bytes que provam que os dados não foram alterados |
| **Nonce** | Número que nunca pode se repetir com a mesma chave |
| **Dados associados** | Dados que não são cifrados, mas que a tag protege |
| **Hash** | Impressão digital de tamanho fixo de qualquer conteúdo |
| **Path traversal** | Ataque que usa caminhos como `../../x` para escrever fora do destino |
| **Bomba de descompressão** | Arquivo pequeno que se expande para um tamanho enorme |
| **Link estático** | Copiar as bibliotecas para dentro do executável, que deixa de depender delas |
| **musl** | Biblioteca C pequena, usada no lugar da glibc para gerar um executável totalmente estático |
| **vcpkg** | Gerenciador de bibliotecas C e C++ que fixa as versões de todas as dependências |
| **Triplet** | Nome do vcpkg para um alvo de compilação, como `x64-windows-static-release` |
| **Build reproduzível** | Compilação em que o mesmo código sempre gera exatamente os mesmos bytes |

## Como experimentar

Para ver uma regra na prática, rode um teste específico:

```bash
make test
./build/debug/vanta_unit_tests --gtest_filter='Security.*'
```

Uma boa forma de aprender é mudar uma linha e observar qual teste falha. Em `ChunkCodec::decode`, por exemplo, tente trocar os dados associados, ou remova a verificação de erro depois de `iterator.increment` em `source_discovery.cpp`.

Para ver quanta memória cada operação usa, rode `make memory`. A explicação está em [docs/adr/0004-streaming.md](adr/0004-streaming.md).

Para mais detalhes, leia os registros de decisão em [docs/adr/](adr/).
