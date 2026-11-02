# ADR-0003: Extração segura e tratamento de arquivos de entrada

Status: aceito no M5.

Um arquivo `.vanta` é uma entrada não confiável, inclusive quando está cifrado: quem conhece a senha também pode criá-lo.

## Área temporária em dois níveis

A extração grava em `<pai do destino>/.vanta-extract-<aleatório>/content/`.

- A pasta externa tem permissão `0700`, então outros usuários não leem dados ainda não verificados.
- A pasta interna `content` tem as permissões padrão e é ela que vira o destino. Se a pasta `0700` fosse renomeada, o destino final herdaria a permissão restrita.
- As duas ficam ao lado do destino porque `rename` só é atômico dentro do mesmo sistema de arquivos.

## Publicação

- **Destino inexistente ou vazio:** um único `rename` publica tudo de uma vez. Se a extração falhar, nada aparece.
- **Destino com conteúdo:** exige `force` e mescla um arquivo por vez. Antes da primeira alteração, todos os conflitos são conferidos: links simbólicos e troca de arquivo por pasta são recusados. Depois dessa conferência a mescla não é atômica, e uma falha de disco no meio dela pode deixar parte dos arquivos publicada. Arquivos que não estão no `.vanta` nunca são apagados. As pastas que já existem mantêm as permissões atuais.

## Links simbólicos

O formato v1 não representa links. O `pack` os ignora e conta em `PackStats::skipped`, e nunca os segue, porque um link poderia incluir no arquivo dados de fora da pasta escolhida. Como consequência, um link não é restaurado na extração.

## Falhas ao ler a entrada

Qualquer item que não possa ser lido faz o `pack` falhar. Um backup silenciosamente incompleto é pior que um erro.

## Nomes recusados

A mesma política de caminhos vale no `pack` e na extração, para que um arquivo criado em um sistema possa ser extraído em outro. O custo é que um nome válido no Linux, como `a:b`, faz o `pack` falhar.

## Limitações conhecidas

- No Windows, a pasta temporária herda as permissões da pasta pai. Esse caminho ainda não foi testado.
- A verificação de links simbólicos na mescla e a escrita não formam uma operação única. Um processo do mesmo usuário poderia trocar um arquivo por um link entre os dois passos.
- Os arquivos extraídos não recebem `fsync`. A publicação é atômica, mas uma queda de energia logo depois dela pode perder dados recentes.
- A data de modificação é restaurada com precisão de um segundo, e uma falha ao restaurá-la é ignorada.
