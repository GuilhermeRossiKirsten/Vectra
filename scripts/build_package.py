#!/usr/bin/env python3
"""Gera e confere o pacote portátil do VANTA para o sistema atual.

O mesmo script roda no GitHub Actions e na máquina de quem desenvolve. Toda a lógica fica aqui, e
não nos workflows, para poder ser testada sem depender do CI.

Uso:
  build_package.py --triplet x64-linux-release --platform linux-x86_64 [--label 1.0.0]
  build_package.py --verify dist/vanta-1.0.0-linux-x86_64.tar.gz
  build_package.py --print-version

A geração segue estas etapas. Qualquer falha interrompe tudo, então nenhum pacote sai de um código
com testes quebrados:
  1. prepara o vcpkg no commit fixado em vcpkg.json
  2. compila em Release, com todas as dependências dentro do executável
  3. roda os testes
  4. monta o pacote de forma reprodutível e calcula o SHA-256

`--verify` confere um pacote pronto, como quem o baixou faria: extrai em uma pasta limpa, confirma
que o executável não depende de nada instalado e o executa.

No Linux, a geração precisa rodar no contêiner: veja build_linux_package.sh.
"""

import argparse
import contextlib
import gzip
import hashlib
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD_DIRECTORY = ROOT / "build" / "dist"
OUTPUT_DIRECTORY = ROOT / "dist"
VCPKG_DIRECTORY = ROOT / ".cache" / "vcpkg"
VCPKG_ARCHIVES = ROOT / ".cache" / "vcpkg-archives"  # dependências compiladas, reaproveitadas

VCPKG_URL = "https://github.com/microsoft/vcpkg.git"

# Bibliotecas que vão dentro do executável. Suas licenças exigem acompanhar a distribuição.
BUNDLED_LIBRARIES = ("blake3", "libsodium", "lz4", "zstd")

IS_WINDOWS = sys.platform == "win32"
EXECUTABLE_NAME = "vanta.exe" if IS_WINDOWS else "vanta"

# O formato ZIP não representa datas anteriores a 1980.
ZIP_FIRST_DATE = 315532800


class PackageError(Exception):
    """Um problema no pacote. Vira uma mensagem clara, sem um traceback."""


def run(*command, cwd=ROOT, capture=False):
    """Executa um comando e interrompe tudo se ele falhar."""
    printable = " ".join(str(part) for part in command)
    print(f"$ {printable}", flush=True)
    result = subprocess.run(
        [str(part) for part in command],
        cwd=cwd,
        check=True,
        text=True,
        stdout=subprocess.PIPE if capture else None,
    )
    return result.stdout if capture else None


@contextlib.contextmanager
def section(title):
    """Separa as etapas na saída. No GitHub, cada uma vira um grupo que abre e fecha no log."""
    on_github = "GITHUB_ACTIONS" in os.environ
    print(f"::group::{title}" if on_github else f"\n==> {title}", flush=True)
    yield
    if on_github:
        print("::endgroup::", flush=True)


def project_version():
    """A versão fica em um lugar só: a linha `project` do CMakeLists.txt."""
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"^project\(vanta VERSION (\S+)", text, re.MULTILINE)
    if match is None:
        raise PackageError("não encontrei a versão no CMakeLists.txt")
    return match.group(1)


def package_timestamp():
    """A data gravada nos arquivos do pacote.

    Usar a data do commit, e não a de agora, faz o mesmo commit gerar sempre os mesmos bytes.
    """
    value = os.environ.get("SOURCE_DATE_EPOCH")
    if value:
        return int(value)
    return int(run("git", "log", "-1", "--format=%ct", capture=True))


# ---- Etapa 1: dependências -----------------------------------------------------------------------


def vcpkg_commit():
    manifest = json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))
    return manifest["builtin-baseline"]


def checkout_vcpkg(commit):
    """Baixa só o commit fixado, sem o histórico, que é enorme."""
    if not (VCPKG_DIRECTORY / ".git").exists():
        VCPKG_DIRECTORY.mkdir(parents=True, exist_ok=True)
        run("git", "init", "--quiet", cwd=VCPKG_DIRECTORY)
        run("git", "remote", "add", "origin", VCPKG_URL, cwd=VCPKG_DIRECTORY)
    run("git", "fetch", "--quiet", "--depth", "1", "origin", commit, cwd=VCPKG_DIRECTORY)
    run("git", "checkout", "--quiet", "--force", "FETCH_HEAD", cwd=VCPKG_DIRECTORY)


def prepare_vcpkg():
    tool = VCPKG_DIRECTORY / ("vcpkg.exe" if IS_WINDOWS else "vcpkg")
    head_file = VCPKG_DIRECTORY / ".git" / "HEAD"
    commit = vcpkg_commit()
    is_current = head_file.exists() and head_file.read_text(encoding="utf-8").strip() == commit

    if not is_current:
        checkout_vcpkg(commit)
        tool.unlink(missing_ok=True)
    if not tool.exists():
        script = "bootstrap-vcpkg.bat" if IS_WINDOWS else "bootstrap-vcpkg.sh"
        run(VCPKG_DIRECTORY / script, "-disableMetrics", cwd=VCPKG_DIRECTORY)

    VCPKG_ARCHIVES.mkdir(parents=True, exist_ok=True)
    os.environ["VCPKG_ROOT"] = str(VCPKG_DIRECTORY)
    os.environ["VCPKG_DISABLE_METRICS"] = "1"
    os.environ["VCPKG_BINARY_SOURCES"] = f"clear;files,{VCPKG_ARCHIVES},readwrite"


def enter_msvc_environment():
    """Carrega as variáveis do compilador da Microsoft.

    O Ninja chama o `cl` diretamente, e ele só funciona com as variáveis que o `vcvarsall.bat`
    define. O `vswhere` é a forma oficial de descobrir onde o Visual Studio está instalado.
    """
    if shutil.which("cl"):
        return
    installer = pathlib.Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer"
    installation = run(
        installer / "vswhere.exe", "-latest", "-products", "*", "-property", "installationPath",
        capture=True,
    ).strip()
    vcvarsall = pathlib.Path(installation) / "VC/Auxiliary/Build/vcvarsall.bat"
    architecture = "arm64" if platform.machine().upper() == "ARM64" else "x64"

    # `set` lista as variáveis depois do vcvarsall, e elas passam para este processo.
    environment = subprocess.run(
        f'"{vcvarsall}" {architecture} >nul && set',
        shell=True,
        check=True,
        text=True,
        errors="replace",
        stdout=subprocess.PIPE,
    ).stdout
    for line in environment.splitlines():
        name, separator, value = line.partition("=")
        if separator:
            os.environ[name] = value


# ---- Etapas 2 e 3: compilação e testes -----------------------------------------------------------


def build_and_test(triplet):
    with section("Compilação"):
        run("cmake", "--preset", "dist", f"-DVCPKG_TARGET_TRIPLET={triplet}")
        run("cmake", "--build", "--preset", "dist")
    with section("Testes"):
        run("ctest", "--preset", "dist", "--parallel", os.cpu_count() or 1)


# ---- Etapa 4: pacote -----------------------------------------------------------------------------


def copy_licenses(stage, triplet):
    licenses = stage / "licenses"
    licenses.mkdir()
    installed = BUILD_DIRECTORY / "vcpkg_installed" / triplet / "share"
    for library in BUNDLED_LIBRARIES:
        shutil.copy(installed / library / "copyright", licenses / f"{library}.txt")
    if sys.platform == "linux":
        # A musl vai dentro do executável no Linux. No Windows e no macOS, a biblioteca C é do sistema.
        shutil.copy(ROOT / "packaging" / "licenses" / "musl.txt", licenses)


def stage_files(stage, triplet):
    """Monta a pasta que será compactada."""
    shutil.rmtree(stage, ignore_errors=True)
    run("cmake", "--install", BUILD_DIRECTORY, "--prefix", stage, "--strip")
    if sys.platform == "darwin":
        # O `strip` invalida a assinatura que o linker faz, e um Mac com chip Apple recusa rodar um
        # executável sem assinatura. O "-" é uma assinatura local, sem identidade de desenvolvedor.
        run("codesign", "--force", "--sign", "-", stage / EXECUTABLE_NAME)
    shutil.copy(ROOT / "LICENSE", stage)
    shutil.copy(ROOT / "packaging" / "LEIA-ME.txt", stage)
    copy_licenses(stage, triplet)


def files_in_order(stage):
    """Lista (caminho, nome no pacote, modo), sempre na mesma ordem."""
    entries = []
    for path in sorted(stage.rglob("*")):
        if path.is_file():
            mode = 0o755 if path.name == EXECUTABLE_NAME else 0o644
            entries.append((path, f"{stage.name}/{path.relative_to(stage).as_posix()}", mode))
    return entries


def write_tar_gz(archive, stage, timestamp):
    # O tar e o gzip gravam data, dono e nome da pasta. Fixar esses campos torna o pacote reprodutível.
    with archive.open("wb") as output:
        with gzip.GzipFile(filename="", mode="wb", fileobj=output, mtime=timestamp) as compressed:
            with tarfile.open(fileobj=compressed, mode="w", format=tarfile.GNU_FORMAT) as tar:
                for path, name, mode in files_in_order(stage):
                    entry = tarfile.TarInfo(name)
                    entry.size = path.stat().st_size
                    entry.mtime = timestamp
                    entry.mode = mode
                    with path.open("rb") as content:
                        tar.addfile(entry, content)


def write_zip(archive, stage, timestamp):
    date = time.gmtime(max(timestamp, ZIP_FIRST_DATE))[:6]
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as output:
        for path, name, mode in files_in_order(stage):
            entry = zipfile.ZipInfo(name, date)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.create_system = 3  # registra o modo no padrão Unix, em qualquer sistema
            entry.external_attr = mode << 16
            output.writestr(entry, path.read_bytes())


def sha256_of(path):
    with path.open("rb") as content:
        return hashlib.file_digest(content, "sha256").hexdigest()


def write_checksum(archive):
    """Grava no formato de `sha256sum`, para quem baixou conferir com `sha256sum -c`."""
    line = f"{sha256_of(archive)}  {archive.name}\n"
    checksum = archive.with_name(f"{archive.name}.sha256")
    checksum.write_text(line, encoding="utf-8", newline="\n")
    print(line, end="", flush=True)


def build_package(triplet, platform_name, label):
    OUTPUT_DIRECTORY.mkdir(exist_ok=True)
    package_name = f"vanta-{label}-{platform_name}"
    with section("Pacote"):
        stage = BUILD_DIRECTORY / "stage" / package_name
        stage_files(stage, triplet)
        timestamp = package_timestamp()
        if IS_WINDOWS:
            archive = OUTPUT_DIRECTORY / f"{package_name}.zip"
            write_zip(archive, stage, timestamp)
        else:
            archive = OUTPUT_DIRECTORY / f"{package_name}.tar.gz"
            write_tar_gz(archive, stage, timestamp)
        write_checksum(archive)


# ---- Conferência de um pacote pronto -------------------------------------------------------------


def check_checksum(archive):
    checksum = archive.with_name(f"{archive.name}.sha256")
    expected = checksum.read_text(encoding="utf-8").split()[0]
    if sha256_of(archive) != expected:
        raise PackageError(f"o SHA-256 de {archive.name} não confere")


def check_linux_dependencies(binary):
    """Um executável estático não pede biblioteca nenhuma nem o carregador do sistema."""
    dynamic_section = run("readelf", "--dynamic", binary, capture=True)
    program_headers = run("readelf", "--program-headers", binary, capture=True)
    if "(NEEDED)" in dynamic_section or "INTERP" in program_headers:
        raise PackageError(f"o executável depende de bibliotecas do sistema:\n{dynamic_section}")


def check_macos_dependencies(binary):
    """As bibliotecas em /usr/lib e /System fazem parte do macOS. O resto não existiria no usuário."""
    lines = run("otool", "-L", binary, capture=True).splitlines()[1:]
    libraries = [line.split()[0] for line in lines]
    foreign = [item for item in libraries if not item.startswith(("/usr/lib/", "/System/"))]
    if foreign:
        raise PackageError(f"o executável depende de bibliotecas de fora do sistema: {foreign}")


def check_windows_dependencies(binary):
    """DLLs do próprio Windows são aceitas; as do runtime do Visual C++ não vêm em toda máquina."""
    enter_msvc_environment()
    output = run("dumpbin", "/dependents", binary, capture=True)
    libraries = re.findall(r"^\s+(\S+\.dll)\s*$", output, re.MULTILINE | re.IGNORECASE)
    if not libraries:
        raise PackageError(f"não entendi a saída do dumpbin:\n{output}")

    system_directory = pathlib.Path(os.environ["SystemRoot"]) / "System32"
    runtime_prefixes = ("vcruntime", "msvcp", "ucrtbase", "api-ms-win-crt", "concrt")
    foreign = [
        library
        for library in libraries
        if library.lower().startswith(runtime_prefixes)
        or not (system_directory / library).exists()
    ]
    if foreign:
        raise PackageError(f"o executável depende de DLLs que podem não existir: {foreign}")


def check_self_contained(binary):
    if sys.platform == "linux":
        check_linux_dependencies(binary)
    elif sys.platform == "darwin":
        check_macos_dependencies(binary)
    elif IS_WINDOWS:
        check_windows_dependencies(binary)
    else:
        raise PackageError(f"sistema desconhecido: {sys.platform}")


def extract_package(archive, destination):
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as package:
            package.extractall(destination)
    else:
        with tarfile.open(archive) as package:
            package.extractall(destination, filter="data")


def verify_package(archive):
    with section(f"Conferência de {archive.name}"), tempfile.TemporaryDirectory() as directory:
        check_checksum(archive)
        extract_package(archive, directory)
        binaries = list(pathlib.Path(directory).glob(f"*/{EXECUTABLE_NAME}"))
        if len(binaries) != 1:
            raise PackageError(f"{archive.name} não contém {EXECUTABLE_NAME}")
        binary = binaries[0]

        check_self_contained(binary)

        version = run(binary, "--version", capture=True).strip()
        if version != f"vanta {project_version()}":
            raise PackageError(f"versão inesperada: {version!r}")

        # O teste completo usa um pseudoterminal, que não existe no Windows. Lá, o equivalente roda
        # junto com os testes de unidade, em tests/unit/windows_console_test.cpp.
        if not IS_WINDOWS:
            run(sys.executable, ROOT / "tests" / "interactive" / "test_cli.py", binary)
    print(f"{archive.name}: conferido", flush=True)


def parse_arguments():
    parser = argparse.ArgumentParser(description="Gera e confere o pacote portátil do VANTA.")
    parser.add_argument("--triplet", help="alvo do vcpkg, como x64-linux-release")
    parser.add_argument("--platform", help="sistema e arquitetura, como linux-x86_64")
    parser.add_argument("--label", help="versão no nome do pacote (padrão: a do CMakeLists.txt)")
    parser.add_argument("--verify", nargs="+", type=pathlib.Path, help="confere pacotes prontos")
    parser.add_argument("--print-version", action="store_true", help="mostra a versão do projeto")
    arguments = parser.parse_args()

    is_building = not arguments.verify and not arguments.print_version
    if is_building and not (arguments.triplet and arguments.platform):
        parser.error("informe --triplet e --platform, ou --verify, ou --print-version")
    return arguments


def main():
    arguments = parse_arguments()
    if arguments.print_version:
        print(project_version())
    elif arguments.verify:
        for archive in arguments.verify:
            verify_package(archive)
    else:
        with section("Dependências"):
            prepare_vcpkg()
            if IS_WINDOWS:
                enter_msvc_environment()
        build_and_test(arguments.triplet)
        build_package(arguments.triplet, arguments.platform, arguments.label or project_version())


if __name__ == "__main__":
    try:
        main()
    except PackageError as error:
        sys.exit(f"erro: {error}")
    except subprocess.CalledProcessError as error:
        sys.exit(f"erro: o comando terminou com código {error.returncode}")
    except FileNotFoundError as error:
        sys.exit(f"erro: não encontrei {error.filename}")
