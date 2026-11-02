# Ambiente que compila o pacote Linux.
#
# O Alpine usa a musl em vez da glibc. Um programa linkado estaticamente com a musl não depende de
# nenhuma biblioteca do sistema, então o mesmo executável roda em qualquer distribuição, antiga ou
# nova. Com a glibc, o executável só rodaria em sistemas com uma glibc igual ou mais nova que a usada
# aqui.
#
# O digest fixa a imagem exata. Ele aponta para a lista de arquiteturas, então vale para x86_64 e
# arm64. O Dependabot propõe as atualizações.
FROM alpine:3.24@sha256:be2656061b536c1883c4034790e21d0a09c5aaaf51968b89368a3c0371ea2c9a

# autoconf, autoconf-archive, automake e libtool: exigidos pela port da libsodium no vcpkg.
RUN apk add --no-cache \
    autoconf \
    autoconf-archive \
    automake \
    bash \
    build-base \
    cmake \
    curl \
    git \
    libtool \
    linux-headers \
    ninja-is-really-ninja \
    perl \
    pkgconf \
    python3 \
    unzip \
    zip

# O vcpkg só tem versões prontas das ferramentas para a glibc. Na musl, usa as instaladas acima.
ENV VCPKG_FORCE_SYSTEM_BINARIES=1
