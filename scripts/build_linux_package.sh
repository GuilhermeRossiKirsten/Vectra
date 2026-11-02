#!/bin/sh
# Gera o pacote Linux dentro do contêiner descrito em packaging/linux/Dockerfile.
#
# O contêiner garante o ambiente da musl, necessário para um executável que roda em qualquer
# distribuição. Os argumentos são repassados para build_package.py:
#
#   scripts/build_linux_package.sh --triplet x64-linux-release --platform linux-x86_64
set -eu

cd "$(dirname "$0")/.."

docker build --quiet --tag vanta-builder packaging/linux

# --user mantém os arquivos gerados com o dono certo. Também faz os testes rodarem sem ser root, que
# ignora permissões e faria alguns testes de segurança serem pulados.
docker run --rm \
  --user "$(id -u):$(id -g)" \
  --env HOME=/tmp \
  --env GITHUB_ACTIONS \
  --env "SOURCE_DATE_EPOCH=$(git log -1 --format=%ct)" \
  --volume "$PWD:/src" \
  --workdir /src \
  vanta-builder \
  python3 scripts/build_package.py "$@"
