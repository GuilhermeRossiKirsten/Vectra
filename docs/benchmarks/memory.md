# Pico de memória

Mede quanta memória física (RSS) cada operação usa. A explicação do modelo está no [ADR-0004](../adr/0004-streaming.md).

## Como reproduzir

```bash
make memory                               # tabela completa
make memory MEMORY_ARGS="--size-mib 9000" # um arquivo de 9000 MiB
```

Cada operação roda em um processo próprio. Os dados são pseudoaleatórios, o pior caso para a memória, porque não comprimem. Depois da extração, o conteúdo é comparado byte a byte com o original.

## Ambiente da medição

| Item | Valor |
|---|---|
| Data | 2026-11-01 |
| CPU | AMD EPYC 7763, 2 núcleos |
| RAM | 7,9 GB |
| Sistema | Ubuntu 24.04, Linux 6.8 |
| Compilador | GCC 13.3, preset `release` |
| Parâmetros do Argon2id | mínimos (8 MiB), exceto na linha indicada |

## A memória não cresce com o tamanho do arquivo

Pico em MiB, com chunks de 4 MiB, exceto na linha indicada. Cada célula mostra `pack / verify / extract`.

| Cenário | 64 MiB de dados | 256 MiB | 1024 MiB |
|---|---|---|---|
| Sem compressão | 14,9 / 9,8 / 11,1 | 15,7 / 10,8 / 11,9 | 15,7 / 10,8 / 11,9 |
| LZ4 | 15,0 / 10,4 / 11,1 | 14,9 / 10,4 / 11,2 | 14,9 / 10,4 / 11,2 |
| Zstandard 3 | 12,1 / 10,2 / 11,4 | 12,0 / 10,2 / 11,4 | 12,0 / 10,2 / 11,4 |
| Zstandard 3 com cifra | 15,4 / 14,4 / 15,5 | 15,4 / 14,5 / 15,6 | 15,3 / 14,5 / 15,7 |
| Zstandard 19 | 60,1 / 10,1 / 11,4 | 59,9 / 10,1 / 11,4 | 60,0 / 10,2 / 11,4 |
| Zstandard 3, chunks de 64 MiB | 132,2 / 130,2 / 131,4 | 132,2 / 130,2 / 131,4 | 132,2 / 130,3 / 131,5 |
| Zstandard 3 com Argon2id padrão (256 MiB) | 258,9 / 258,1 / 259,2 | 258,9 / 258,2 / 259,1 | 258,9 / 258,2 / 259,2 |

Multiplicar os dados por 16 não muda o pico. As diferenças vêm de outros fatores:

- **Nível de compressão:** o Zstandard 19 usa um contexto maior ao comprimir. Na leitura, o custo não muda.
- **Tamanho do chunk:** chunks de 64 MiB elevam o pico para cerca de 2 vezes esse tamanho.
- **Argon2id:** o custo padrão de 256 MiB domina o pico de um arquivo cifrado. Essa memória é liberada antes de os chunks começarem, então ela não se soma aos buffers.

## Arquivo maior que a memória da máquina

Arquivo de 9000 MiB, maior que os 7,9 GB de RAM. O conteúdo extraído foi idêntico ao original nos dois casos.

| Cenário | pack | verify | extract |
|---|---|---|---|
| Sem compressão, com cifra (arquivo `.vanta` acima de 4 GiB) | 15,0 MiB | 14,0 MiB | 15,6 MiB |
| Zstandard 3 | 12,1 MiB | 10,0 MiB | 11,4 MiB |

## Muitos arquivos pequenos

Aqui a memória cresce, porque a lista de arquivos fica inteira na memória.

| Arquivos | pack | verify | extract |
|---|---|---|---|
| 1 000 | 8,3 MiB | 2,7 MiB | 3,9 MiB |
| 10 000 | 17,3 MiB | 6,7 MiB | 7,7 MiB |
| 100 000 | 106,9 MiB | 50,3 MiB | 51,3 MiB |

Entre 10 000 e 100 000 arquivos, cada entrada custa cerca de 1 KiB no `pack` e 0,5 KiB na leitura. Extrapolando para o limite de 10 milhões de entradas, seriam cerca de 10 GiB e 5 GiB. Esse valor não foi medido, e reduzi-lo exigiria um manifesto que não fique inteiro na memória.

## Teste automático

O teste `Memory.PeakStaysWithinBudget` roda em todo `make test`. Ele processa 128 MiB com chunks de 1 MiB e falha se o pico passar de 19 MiB (`3 × chunk_size + 16 MiB`).

Para confirmar que ele detecta o problema, o `pack` e a leitura foram alterados de propósito para acumular os dados na memória. O pico subiu para cerca de 134 MiB, e o teste falhou nos dois casos.

As medições desta página são anteriores às mudanças de progresso e cancelamento feitas para a interface interativa. O teste automático continua cobrindo o código atual.
