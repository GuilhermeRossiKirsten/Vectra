# ADR-0006: Build e distribuição multiplataforma

Status: aceito. Linux x86_64 testado de ponta a ponta. Windows testado com mingw e Wine. MSVC, macOS e arm64 aguardam a primeira execução no GitHub Actions.

## Contexto

Quem baixa o VANTA deve poder extrair o pacote e executar o programa, sem compilar nem instalar nada, em Linux, macOS e Windows. Isso envolve duas perguntas diferentes: como gerar os pacotes e como fazer o programa rodar em cada sistema.

## Decisões sobre os workflows

### Três arquivos

| Arquivo | Quando roda | O que faz |
|---|---|---|
| `ci.yml` | A cada commit e pull request | Testes com sanitizers e geração dos pacotes como artefatos |
| `release.yml` | Em tags como `v1.0.0` | Gera os pacotes e publica no GitHub Releases |
| `build-packages.yml` | Chamado pelos outros dois | Compila, testa e empacota em cada sistema |

O terceiro é um workflow reutilizável. Sem ele, a matriz de sistemas existiria em dois lugares, e os dois acabariam ficando diferentes.

### A lógica fica em `scripts/build_package.py`

O YAML só escolhe o ambiente e chama o script. Assim, o processo pode ser testado com `make package`, sem depender do CI, e o mesmo código roda nos três sistemas, sem duplicar Bash e PowerShell.

### A tag precisa bater com a versão

O `release.yml` recusa publicar se a tag for diferente da versão em `CMakeLists.txt`. Sem essa regra, a tag `v1.0.0` poderia publicar um programa cujo `--version` responde `0.1.0`. Tags como `v1.0.0-rc.1` são aceitas e publicadas como pré-lançamento.

## Decisões sobre dependências

### vcpkg em todos os sistemas

A libsodium não tem um build em CMake, e cada sistema compila de um jeito. O vcpkg resolve isso e fixa as versões: o commit em `builtin-baseline`, no `vcpkg.json`, determina a versão de cada biblioteca, e o vcpkg confere o SHA-512 de todo código baixado.

O desenvolvimento do dia a dia continua usando as bibliotecas instaladas na máquina. O CMake escolhe o caminho conforme o vcpkg esteja ou não em uso.

## Decisões por sistema

### Linux: executável estático com musl

Um executável compilado em uma distribuição recente pede uma glibc igualmente recente, e por isso falharia em sistemas mais antigos. Com a musl, tudo fica dentro do executável.

| Opção | Roda em qualquer distribuição? | Observação |
|---|---|---|
| Dinâmico com glibc | Não | Exige glibc igual ou mais nova que a do build |
| Estático com glibc | Sim | A LGPL traz obrigações extras para link estático |
| **Estático com musl** | Sim | Licença MIT, e a musl foi feita para esse uso |

O build roda em um contêiner Alpine, fixado por digest em `packaging/linux/Dockerfile`. O link usa `-static-pie`, que mantém o ASLR: o endereço do programa na memória continua sendo sorteado, o que dificulta explorar uma falha. Isso importa porque o VANTA lê arquivos não confiáveis.

### Windows: camada própria de console

O terminal Unix entrega bytes, e o console do Windows entrega eventos. `console_windows.cpp` converte esses eventos em UTF-8 e em sequências ANSI, para que todo o resto da interface seja igual nos dois sistemas. A escolha foi traduzir os códigos de tecla, em vez de pedir sequências prontas ao console, porque isso funciona em mais versões do Windows.

O runtime do MSVC fica dentro do `.exe`, e não em DLLs que podem faltar na máquina de quem baixou.

### macOS: versão mínima fixa

As dependências são estáticas, e a biblioteca C++ vem com o sistema. A versão mínima é a 13.3, a primeira com `std::format` completo. Ela precisa estar nos triplets de `cmake/triplets/`: sem isso, o programa só abriria na versão do macOS usada no build.

Depois do `strip`, o executável recebe uma assinatura local, sem identidade de desenvolvedor. Macs com chip Apple se recusam a rodar um executável sem nenhuma assinatura.

## Como cada pacote é conferido

Compilar não prova que funciona na máquina de quem baixou. Por isso, `--verify` extrai o pacote em uma pasta limpa e faz o que o usuário faria:

| Conferência | Linux | macOS | Windows |
|---|---|---|---|
| SHA-256 | sim | sim | sim |
| Sem dependências externas | `readelf` | `otool -L` | `dumpbin` |
| `--version` responde a versão certa | sim | sim | sim |
| 20 cenários no pseudoterminal | sim | sim | não existe pty |

No Linux, a conferência roda fora do contêiner, em um sistema com outra biblioteca C. No Windows, o papel do teste interativo cabe a `windows_console_test.cpp`, que injeta eventos na fila do console.

## Reprodutibilidade

O objetivo é que o mesmo commit gere os mesmos bytes, para que qualquer pessoa possa conferir que um pacote veio mesmo daquele código. No Linux x86_64, isso foi medido: dois builds do zero, em pastas diferentes e recompilando todas as dependências, geraram pacotes idênticos.

- Actions, vcpkg, imagem do Alpine, CMake e Ninja estão fixados.
- Os arquivos do pacote usam a data do commit, dono zero e ordem fixa.
- No MSVC, `/Brepro` troca a data gravada no executável por um hash do conteúdo.

## Segurança do pipeline

- Toda action é fixada pelo hash do commit. Uma tag pode ser movida por quem invadir o projeto dela; um hash, não.
- O token tem só `contents: read`. As permissões de escrita existem apenas no job `publish`, que não executa código do repositório.
- `persist-credentials: false` impede que o token fique no disco durante o build.
- **Releases não usam cache.** Um cache envenenado por uma execução anterior chegaria ao pacote publicado. O custo é um release mais lento.
- O `release.yml` gera uma prova de origem assinada. Com `gh attestation verify`, dá para confirmar que o pacote saiu deste repositório, deste workflow e deste commit. Em contas comuns, esse recurso só existe em repositórios públicos.
- O Dependabot propõe atualizações, com espera de 7 dias, tempo em que versões maliciosas costumam ser descobertas.

## Limitações

- **Sem assinatura de desenvolvedor.** O macOS e o Windows avisam na primeira execução. Resolver isso exige certificados pagos, da Apple e de uma autoridade certificadora. O `LEIA-ME.txt` explica como prosseguir.
- **MSVC e Apple Clang nunca compilaram o projeto.** O código foi conferido com mingw, Wine e libc++, mas só o CI vai mostrar o resultado nesses compiladores.
- **A interface no Windows real não foi usada por uma pessoa.** Com mingw e Wine, os testes de unidade passam e 17 dos 20 cenários interativos também, em uma cópia do teste que aceita a barra invertida e ignora as quebras de linha que o console do Wine insere. Os três restantes não se aplicam: dois enviam SIGTERM, que não existe no Windows, e o console do Wine não informa quando a janela muda de tamanho.
- **O build de arm64 no Linux nunca rodou.** Em arm64 com musl, o vcpkg compila a própria ferramenta a partir do código-fonte, o que deixa esse job alguns minutos mais lento. Esse caminho foi testado em x86_64.
- **A reprodutibilidade tem limites.** O `apk add` instala a versão atual do ramo do Alpine, e o compilador dos runners de macOS e Windows muda quando a imagem é atualizada. Commits iguais só geram bytes iguais enquanto o ambiente for o mesmo.
- **Intel no macOS tem data para acabar.** O GitHub mantém o runner `macos-15-intel` até agosto de 2027.
- **Caminhos longos no Windows.** Caminhos acima de 260 caracteres dependem de uma configuração do sistema.
- **Área temporária no Windows.** Ela herda as permissões da pasta pai, em vez de ficar restrita ao dono como no Unix (ADR-0003).
- **Threads na musl.** A pilha padrão de uma thread tem 128 KiB, bem menos que na glibc. O M7 precisa definir esse tamanho explicitamente.
