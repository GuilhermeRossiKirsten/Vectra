# Como contribuir

Este é um projeto didático: quem lê o código deve entender o que ele faz e por quê.

## Legibilidade

- Comentários em português e identificadores em inglês.
- Cada arquivo começa explicando sua responsabilidade.
- Comentários explicam o motivo e os conceitos. Evite repetir o que o código já diz.
- Nomes por extenso: `chunk_header`, não `ch`. Só contadores de laço simples podem ser curtos.
- Funções curtas, com uma tarefa cada. Uma função longa deve virar etapas com nome.
- Em cada arquivo com um fluxo principal, a função de entrada deve poder ser lida como um resumo das etapas.
- Prefira código simples a código mais curto ou mais esperto.

## Engenharia

- C++23, RAII e `std::span` para buffers.
- Erros são devolvidos com `Result<T>`, e `VANTA_TRY` os propaga.
- Escreva o teste primeiro. `make check` precisa passar antes de integrar.
- Nunca implemente primitivas criptográficas: use a libsodium.
- Nunca registre segredos em log.
- Trate todo dado lido de um arquivo `.vanta` como hostil.
- Código específico de um sistema fica em `apps/vanta-cli/terminal/console_*.cpp` ou atrás de um `#ifdef` curto e explicado.
- Não converta caminhos com `path.string()`, que depende da página de código no Windows. Use `to_utf8` e `path_to_text`.
- Registre decisões de arquitetura em `docs/adr/`.
- Rode `make format` antes de integrar.
