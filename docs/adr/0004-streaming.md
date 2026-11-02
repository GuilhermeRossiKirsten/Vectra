# ADR-0004: Streaming por chunks e orçamento de memória

Status: aceito no M6.

## Contexto

O VANTA precisa processar arquivos maiores que a memória disponível. Há duas formas comuns de fazer isso:

1. Usar a API de streaming das bibliotecas de compressão, que mantém um único fluxo comprimido do início ao fim do arquivo.
2. Dividir o arquivo em chunks e comprimir cada um de forma independente.

## Decisão

O streaming acontece no nível do chunk, com a API de bloco do Zstandard e do LZ4 (opção 2).

- O arquivo é lido em blocos de `chunk_size` bytes.
- Cada chunk é comprimido, cifrado e gravado antes de o próximo ser lido.
- Nenhum dado de um chunk é mantido depois que ele é gravado.

## Por quê

- **Autenticação:** cada chunk é uma unidade autenticada. Na extração, os dados são confirmados antes de chegar ao descompressor. Com um fluxo único, o descompressor consumiria dados ainda não autenticados.
- **Paralelismo:** chunks independentes podem ser processados em threads diferentes, o que o M7 vai usar.
- **Simplicidade:** o mesmo código atende a arquivos de qualquer tamanho.

O custo é uma taxa de compressão um pouco pior, porque cada chunk começa sem conhecer os anteriores.

## Orçamento de memória

Em cada etapa, um chunk existe em até três formas ao mesmo tempo: original, comprimido e cifrado. O pico de uma operação tem estas parcelas:

| Parcela | Tamanho | Depende de |
|---|---|---|
| Buffers de chunk | até `3 × chunk_size` | opção `chunk_size` |
| Contexto do compressor | cerca de 50 MiB no nível 19 com chunks de 4 MiB; o nível 22 não foi medido | nível de compressão |
| Argon2id | `memlimit_bytes` (256 MiB por padrão) | custo do KDF |
| Lista de arquivos | proporcional ao número de arquivos e pastas | conteúdo do arquivo |
| Programa e bibliotecas | alguns MiB | |

Nenhuma parcela depende do tamanho dos arquivos. O Argon2id termina antes de os chunks começarem, então essa memória não se soma aos buffers.

O teste `Memory.PeakStaysWithinBudget` exige que o pico fique em `3 × chunk_size + 16 MiB` com um arquivo várias vezes maior que esse valor. Os valores medidos estão em [docs/benchmarks/memory.md](../benchmarks/memory.md).

## Limitações

- A lista de arquivos fica inteira na memória, tanto no `pack` quanto na leitura. Os limites de `limits.hpp` (10 milhões de entradas e 1 GiB de manifesto) mantêm esse consumo finito, mas ele não é pequeno nos valores máximos.
- Nem o `pack` nem a leitura aceitam pipes. O `pack` grava em um arquivo temporário e o renomeia, e o leitor precisa buscar o footer no final do arquivo.
- Cada chunk aloca seus buffers de novo. Isso mantém o código simples, e só vale a pena reaproveitá-los se os benchmarks do M10 mostrarem ganho real.
