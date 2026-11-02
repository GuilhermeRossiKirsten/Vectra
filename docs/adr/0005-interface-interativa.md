# ADR-0005: Interface interativa no terminal

Status: aceito.

## Contexto

O projeto ganhou uma interface interativa antes dos comandos da spec (`vanta pack ...`), previstos para o M8. Ela roda no terminal, com menus, formulários e barra de progresso.

## Decisões

### Sem biblioteca de interface

A interface usa as chamadas de cada sistema e códigos ANSI, sem bibliotecas como FTXUI ou ncurses. A spec pede para evitar dependências sem justificativa, e, em um projeto didático, ver como um terminal funciona faz parte do aprendizado. O custo é manter algumas centenas de linhas e tratar diferenças entre terminais.

### Uma camada para o que muda entre sistemas

Tudo o que depende do sistema operacional fica atrás de `terminal/console.hpp`, com uma implementação para Unix e outra para Windows. As duas entregam a entrada no mesmo formato, UTF-8 e sequências ANSI. Assim, `terminal.cpp` e `decode_key` são iguais em todos os sistemas e continuam testados sem um terminal real.

### Redesenho completo

Cada componente descreve a tela inteira em um `Frame`, e `draw` a redesenha a cada mudança. Assim, nenhum componente precisa lembrar o que já está na tela, e mudar o tamanho da janela é só mais um redesenho.

### Lógica separada do terminal

Decodificação de teclas, edição de texto, completar caminhos e formatação são funções puras, testadas sem terminal. No Unix, o programa completo é testado em um pseudoterminal por `tests/interactive/test_cli.py`. No Windows, `tests/unit/windows_console_test.cpp` injeta eventos na fila do console.

### Senha

- A senha fica em um `SecretBuffer`, com memória protegida da libsodium e tamanho fixo. Assim ela nunca é realocada, e é apagada ao final.
- Ela é lida diretamente para esse buffer, sem passar por `std::string`.
- `ArchiveOptions::password` e `ReadOptions::password` passaram a ser `std::string_view`, para a biblioteca não fazer cópias.
- Nada aparece enquanto se digita, nem asteriscos, porque eles revelariam o tamanho da senha.
- Ao criar um arquivo cifrado, a senha é pedida duas vezes.

### Cancelamento

O callback `on_progress` pode devolver `false` para cancelar. Os tratadores de sinal só marcam uma variável, e o callback a confere ao final de cada chunk. Assim, a operação termina pelo caminho normal de erro, e os guardiões removem os arquivos temporários. Sem isso, um Ctrl+C durante a extração deixaria dados decifrados na área temporária.

| Situação | Ctrl+C | SIGTERM ou janela fechada |
|---|---|---|
| Durante uma operação | Cancela e volta ao menu | Cancela e encerra |
| Em menus e formulários | Encerra | Encerra |

Em todos esses casos o terminal é restaurado.

No Windows, o Ctrl+C e o fechamento da janela chegam por `SetConsoleCtrlHandler`, em outra thread. O sistema não tem SIGTERM.

### Texto vindo do arquivo

Nomes de arquivo de um `.vanta` podem ser maliciosos. Antes de ir para a tela, eles passam por `printable`, que neutraliza caracteres de controle. O manifesto já recusa os caracteres de controle ASCII, mas não os controles C1, que alguns terminais interpretam como comandos.

### Log desligado

As mensagens do log iriam para a mesma tela da interface. Por isso elas ficam desligadas, e as informações úteis aparecem no resumo de cada operação.

## Limitações

- O macOS e o Windows real ainda não foram testados: veja o [ADR-0006](0006-distribuicao.md).
- O Argon2id não pode ser interrompido. Um Ctrl+C durante essa etapa só tem efeito quando ela termina.
- O tamanho do chunk e os parâmetros do Argon2id não podem ser escolhidos na interface.
- Caracteres largos, como os de japonês e os emojis, ocupam duas colunas, mas contam como uma. Em nomes muito longos, a posição do cursor pode ficar imprecisa.
- O terminal precisa estar em UTF-8.
- A senha ainda passa pelo buffer do terminal no sistema operacional e por uma variável local de um byte durante a leitura. No Windows, também passa pelo evento de tecla, em UTF-16.
