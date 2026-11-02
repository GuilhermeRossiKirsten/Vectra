#!/usr/bin/env python3
"""Testa o programa `vanta` de verdade, como uma pessoa usaria.

Um pseudoterminal faz o programa acreditar que está em um terminal real. O teste envia teclas e lê a
tela, inclusive em situações que testes de unidade não alcançam: modo cru, sinais, senha sem eco e
restauração do terminal ao sair.

Uso: test_cli.py caminho/do/programa/vanta
"""

import codecs
import fcntl
import filecmp
import os
import pathlib
import pty
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time
import unittest

ARROW_UP = "\x1b[A"
ARROW_DOWN = "\x1b[B"
ENTER = "\r"
ESCAPE = "\x1b"
TAB = "\t"
CTRL_C = "\x03"

PASSWORD = "senha-Secreta-123"

# Posição de cada opção no menu principal.
MENU_PACK, MENU_EXTRACT, MENU_VERIFY, MENU_LIST, MENU_INSPECT, MENU_QUIT = range(6)
MENU_SIZE = 6

ANSI_SEQUENCE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")


class Session:
    """Um processo `vanta` rodando dentro de um pseudoterminal."""

    def __init__(self, binary, working_directory, rows=30, columns=100):
        self.pid, self.terminal = pty.fork()
        if self.pid == 0:
            os.chdir(working_directory)
            os.execv(binary, [binary])
        fcntl.ioctl(self.terminal, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))
        self.unread = ""   # saída ainda não conferida
        self.everything = ""  # toda a saída, com os códigos ANSI
        self.exit_status = None
        self.menu_position = 0  # o menu lembra a última opção escolhida

        # Um caractere UTF-8 pode chegar dividido entre duas leituras.
        self.decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")

    def _read_available(self, timeout):
        ready, _, _ = select.select([self.terminal], [], [], timeout)
        if not ready:
            return
        try:
            data = os.read(self.terminal, 65536)
        except OSError:  # o Linux devolve EIO quando o programa termina
            data = b""
        if not data:
            raise EOFError
        text = self.decoder.decode(data)
        self.everything += text
        self.unread += text

    def expect(self, text, timeout=30):
        """Espera `text` aparecer na tela e consome a saída até esse ponto."""
        deadline = time.monotonic() + timeout
        while True:
            visible = ANSI_SEQUENCE.sub("", self.unread)
            position = visible.find(text)
            if position >= 0:
                self.unread = visible[position + len(text):]
                return
            if time.monotonic() > deadline:
                raise AssertionError(f"não apareceu: {text!r}\nna tela: {visible[-1500:]!r}")
            try:
                self._read_available(0.05)
            except EOFError:
                raise AssertionError(f"o programa terminou antes de mostrar: {text!r}") from None

    def send(self, keys):
        os.write(self.terminal, keys.encode("utf-8"))

    def choose(self, position):
        """Leva a seleção do menu principal até `position` e confirma."""
        self.send(ARROW_DOWN * ((position - self.menu_position) % MENU_SIZE) + ENTER)
        self.menu_position = position

    def wait_for_exit(self, timeout=10):
        deadline = time.monotonic() + timeout
        while True:
            try:
                self._read_available(0.05)
            except EOFError:
                pass
            finished, status = os.waitpid(self.pid, os.WNOHANG)
            if finished:
                self.exit_status = os.waitstatus_to_exitcode(status)
                return self.exit_status
            if time.monotonic() > deadline:
                os.kill(self.pid, signal.SIGKILL)
                os.waitpid(self.pid, 0)
                raise AssertionError("o programa não terminou")

    def close(self):
        if self.exit_status is None:
            try:
                os.kill(self.pid, signal.SIGKILL)
                os.waitpid(self.pid, 0)
            except (ProcessLookupError, ChildProcessError):
                pass
        os.close(self.terminal)


class InteractiveTest(unittest.TestCase):
    binary = ""

    def setUp(self):
        self.directory = pathlib.Path(tempfile.mkdtemp(prefix="vanta_cli_e2e_"))
        self.addCleanup(shutil.rmtree, self.directory, ignore_errors=True)
        self.source = self.directory / "documentos"
        (self.source / "sub").mkdir(parents=True)
        (self.source / "ação.txt").write_text("conteúdo com acentos\n", encoding="utf-8")
        (self.source / "sub" / "dados.bin").write_bytes(os.urandom(300_000))
        (self.source / "vazio.txt").write_bytes(b"")

    def open_session(self, **options):
        session = Session(self.binary, self.directory, **options)
        self.addCleanup(session.close)
        session.expect("O que você quer fazer?")
        return session

    def pack(self, session, password=None):
        """Percorre a tela Compactar. A sessão precisa estar no menu principal."""
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("documentos" + ENTER)
        session.expect("Onde salvar o arquivo .vanta?")
        session.send(ENTER)  # aceita o nome sugerido
        session.expect("Como comprimir?")
        session.send(ENTER)  # Zstandard
        session.expect("Qual perfil de compressão?")
        session.send(ENTER)  # Equilibrado
        session.expect("Proteger com senha?")
        if password is None:
            session.send(ARROW_DOWN + ENTER)  # Não
        else:
            session.send(ENTER)  # Sim
            session.expect("Escolha uma senha")
            session.send(password + ENTER)
            session.expect("Digite a senha novamente")
            session.send(password + ENTER)
        session.expect("Começar")
        session.send(ENTER)
        session.expect("Arquivo criado")
        session.send(ENTER)
        session.expect("O que você quer fazer?")

    def assert_trees_equal(self, first, second):
        comparison = filecmp.dircmp(first, second)
        self.assertEqual(comparison.left_only, [])
        self.assertEqual(comparison.right_only, [])
        self.assertEqual(comparison.diff_files, [])
        _, mismatch, errors = filecmp.cmpfiles(first, second, comparison.common_files, shallow=False)
        self.assertEqual(mismatch, [])
        self.assertEqual(errors, [])
        for name in comparison.common_dirs:
            self.assert_trees_equal(first / name, second / name)

    def test_refuses_to_run_without_a_terminal(self):
        result = subprocess.run([self.binary], stdin=subprocess.DEVNULL, capture_output=True,
                                text=True, check=False)
        self.assertEqual(result.returncode, 2)
        self.assertIn("terminal interativo", result.stderr)

    def test_help_and_version(self):
        result = subprocess.run([self.binary, "--version"], capture_output=True, text=True,
                                check=True)
        self.assertRegex(result.stdout, r"^vanta \d+\.\d+\.\d+")
        result = subprocess.run([self.binary, "--help"], capture_output=True, text=True, check=True)
        self.assertIn("Uso:", result.stdout)
        result = subprocess.run([self.binary, "--nada"], capture_output=True, text=True,
                                check=False)
        self.assertEqual(result.returncode, 2)

    def test_quitting_restores_the_terminal(self):
        session = self.open_session()
        session.send(ARROW_UP + ENTER)  # a seleção dá a volta até "Sair"
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertIn("\x1b[?1049h", session.everything)  # entrou na tela alternativa
        self.assertIn("\x1b[?1049l", session.everything)  # voltou para a tela original
        self.assertIn("\x1b[?25h", session.everything)    # o cursor voltou a aparecer

    def test_encrypted_round_trip_never_shows_the_password(self):
        session = self.open_session()
        self.pack(session, PASSWORD)
        archive = self.directory / "documentos.vanta"
        self.assertTrue(archive.is_file())

        # Listar mostra o conteúdo, inclusive nomes com acentos.
        session.choose(MENU_LIST)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send(PASSWORD + ENTER)
        session.expect("ação.txt")
        session.send(ESCAPE)
        session.expect("O que você quer fazer?")

        # Verificar confere tudo sem gravar nada.
        session.choose(MENU_VERIFY)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send(PASSWORD + ENTER)
        session.expect("Arquivo íntegro")
        session.send(ENTER)
        session.expect("O que você quer fazer?")

        # Extrair restaura exatamente o original.
        session.choose(MENU_EXTRACT)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send(PASSWORD + ENTER)
        session.expect("Em qual pasta extrair?")
        session.send(ENTER)  # aceita a sugestão: o nome do arquivo, sem a extensão
        session.expect("A pasta já tem conteúdo")  # "documentos" é a pasta de origem
        session.send(ESCAPE)
        session.expect("O que você quer fazer?")

        session.choose(MENU_EXTRACT)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send(PASSWORD + ENTER)
        session.expect("Em qual pasta extrair?")
        session.send("\x7f" * 20 + "restaurado" + ENTER)
        session.expect("Conteúdo extraído")
        session.send(ENTER)
        session.expect("O que você quer fazer?")
        self.assert_trees_equal(self.source, self.directory / "restaurado")

        session.choose(MENU_QUIT)
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertNotIn(PASSWORD, session.everything)
        self.assertNotIn(PASSWORD[:6], session.everything)

    def test_pack_without_password(self):
        session = self.open_session()
        self.pack(session)
        self.assertNotEqual(list(self.directory.glob("*.vanta")), [])

        session.choose(MENU_INSPECT)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Criptografia:       nenhuma")
        session.expect("Entradas:           4")

    def test_inspect_hides_file_list_without_password(self):
        session = self.open_session()
        self.pack(session, PASSWORD)
        session.choose(MENU_INSPECT)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("XChaCha20-Poly1305")
        session.expect("A lista de arquivos está cifrada")

    def test_wrong_password_is_reported_and_extracts_nothing(self):
        session = self.open_session()
        self.pack(session, PASSWORD)
        session.choose(MENU_EXTRACT)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send("senha errada" + ENTER)
        session.expect("Em qual pasta extrair?")
        session.send("\x7f" * 20 + "saida" + ENTER)
        session.expect("Senha incorreta ou arquivo alterado")
        self.assertFalse((self.directory / "saida").exists())

    def test_corrupted_archive_is_reported(self):
        session = self.open_session()
        self.pack(session, PASSWORD)
        archive = self.directory / "documentos.vanta"
        data = bytearray(archive.read_bytes())
        data[200] ^= 0xff  # um byte no meio de um chunk
        archive.write_bytes(data)

        session.choose(MENU_VERIFY)
        session.expect("Qual arquivo .vanta?")
        session.send("documentos.vanta" + ENTER)
        session.expect("Digite a senha")
        session.send(PASSWORD + ENTER)
        session.expect("Senha incorreta ou arquivo alterado")

    def test_mismatched_passwords_are_asked_again(self):
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("documentos" + ENTER)
        session.expect("Onde salvar")
        session.send(ENTER)
        session.expect("Como comprimir?")
        session.send(ARROW_DOWN * 2 + ENTER)  # sem compressão: não pergunta o perfil
        session.expect("Proteger com senha?")
        session.send(ENTER)
        session.expect("Escolha uma senha")
        session.send("primeira" + ENTER)
        session.expect("Digite a senha novamente")
        session.send("segunda" + ENTER)
        session.expect("As senhas não coincidem")
        session.send(ESCAPE)
        session.expect("O que você quer fazer?")
        self.assertEqual(list(self.directory.glob("*.vanta")), [])

    def test_invalid_path_is_refused_inline(self):
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("nao-existe" + ENTER)
        session.expect("Caminho não encontrado")
        session.send(ESCAPE)
        session.expect("O que você quer fazer?")

    def test_escape_goes_back_from_every_step(self):
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("documentos" + ENTER)
        session.expect("Onde salvar")
        session.send(ENTER)
        session.expect("Como comprimir?")
        session.send(ENTER)
        session.expect("Qual perfil")
        session.send(ESCAPE)
        session.expect("O que você quer fazer?")
        self.assertEqual(list(self.directory.glob("*.vanta")), [])

    def test_tab_completes_paths(self):
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("doc" + TAB)
        session.expect("documentos/")
        session.send(ENTER)
        session.expect("Onde salvar")
        session.expect("documentos.vanta")  # a barra final não atrapalha a sugestão

    def test_replacing_an_archive_needs_confirmation(self):
        session = self.open_session()
        self.pack(session)
        archive = self.directory / "documentos.vanta"
        original = archive.read_bytes()

        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("documentos" + ENTER)
        session.expect("Onde salvar")
        session.send(ENTER)
        session.expect("Esse arquivo já existe")
        session.send(ENTER)  # a opção inicial é Cancelar
        session.expect("O que você quer fazer?")
        self.assertEqual(archive.read_bytes(), original)

    def start_large_pack(self):
        """Inicia um pack demorado e devolve a sessão quando a barra de progresso aparece."""
        with open(self.source / "grande.bin", "wb") as large_file:
            large_file.truncate(64 * 1024 * 1024 * 1024)
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send("documentos" + ENTER)
        session.expect("Onde salvar")
        session.send(ENTER)
        session.expect("Como comprimir?")
        session.send(ARROW_DOWN + ENTER)  # LZ4, para os dados serem processados rapidamente
        session.expect("Qual perfil")
        session.send(ENTER)
        session.expect("Proteger com senha?")
        session.send(ARROW_DOWN + ENTER)
        session.expect("Começar")
        session.send(ENTER)
        session.expect("%")
        return session

    def test_ctrl_c_during_pack_cancels_and_cleans_up(self):
        session = self.start_large_pack()
        session.send(CTRL_C)
        session.expect("Operação cancelada")
        self.assertEqual(sorted(path.name for path in self.directory.iterdir()), ["documentos"])

        # O programa continua funcionando depois do cancelamento.
        session.send(ENTER)
        session.expect("O que você quer fazer?")

    def test_sigterm_during_pack_cleans_up_and_exits(self):
        session = self.start_large_pack()
        os.kill(session.pid, signal.SIGTERM)
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertEqual(sorted(path.name for path in self.directory.iterdir()), ["documentos"])
        self.assertIn("\x1b[?1049l", session.everything)

    def test_ctrl_c_in_a_form_exits(self):
        session = self.open_session()
        session.choose(MENU_PACK)
        session.expect("O que você quer compactar?")
        session.send(CTRL_C)
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertIn("\x1b[?1049l", session.everything)

    def test_sigterm_during_menu_exits_cleanly(self):
        session = self.open_session()
        os.kill(session.pid, signal.SIGTERM)
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertIn("\x1b[?1049l", session.everything)

    def test_no_color_disables_colors(self):
        os.environ["NO_COLOR"] = "1"
        self.addCleanup(os.environ.pop, "NO_COLOR")
        session = self.open_session()
        session.send(ARROW_UP + ENTER)
        self.assertEqual(session.wait_for_exit(), 0)
        self.assertNotIn("\x1b[36m", session.everything)

    def test_small_terminal_scrolls_to_the_selected_option(self):
        session = Session(self.binary, self.directory, rows=12, columns=60)
        self.addCleanup(session.close)
        session.expect("Compactar")
        session.send(ARROW_UP)  # a seleção dá a volta até a última opção
        session.expect("Sair")
        session.send(ENTER)
        self.assertEqual(session.wait_for_exit(), 0)

    def test_resizing_redraws_the_screen(self):
        session = self.open_session()
        session.unread = ""
        fcntl.ioctl(session.terminal, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 0, 0))
        os.kill(session.pid, signal.SIGWINCH)
        session.expect("Compactar")


if __name__ == "__main__":
    InteractiveTest.binary = os.path.abspath(sys.argv.pop(1))
    unittest.main(verbosity=2)
