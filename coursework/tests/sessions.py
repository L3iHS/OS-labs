"""Проверка двух исполняемых файлов через их штатный консольный интерфейс."""
import os
from pathlib import Path
import re
import select
import signal
import subprocess as sp
import sys
import tempfile
import time


class Client:
    def __init__(self, binary, name, root):
        self.p = sp.Popen([binary, name, root], stdin=sp.PIPE, stdout=sp.PIPE, bufsize=0)
        self.pending = b""

    def send(self, text):
        self.p.stdin.write((text + "\n").encode())

    def read_until(self, marker=b"\n.\n"):
        deadline = time.monotonic() + 5
        while marker not in self.pending:
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([self.p.stdout], [], [], left)[0]:
                raise TimeoutError((self.p.pid, self.pending.decode()))
            chunk = os.read(self.p.stdout.fileno(), 16384)
            if not chunk:
                raise RuntimeError((self.p.pid, self.pending.decode(), self.p.poll()))
            self.pending += chunk
        result, _, self.pending = self.pending.partition(marker)
        return result.decode()

    def command(self, text, expected):
        self.send(text)
        answer = self.read_until()
        assert expected in answer, (text, expected, answer)
        return answer

    def quit(self):
        self.command("quit", "До встречи")
        assert self.p.wait(timeout=3) == 0


class Session:
    def __init__(self, build, root, log=None):
        self.bin = Path(build).resolve()
        self.root = Path(root)
        self.clients = []
        self.log = log
        self.server = None

    def start(self):
        self.server = sp.Popen([self.bin / "server", self.root], stdout=sp.PIPE)
        line = self.server.stdout.readline()
        assert line.startswith(b"READY"), line
        if self.log:
            self.log.write(line.decode())

    def client(self, name, error=False):
        c = Client(self.bin / "client", name, self.root)
        self.clients.append(c)
        response = c.read_until()
        assert ("Логин занят" if error else "Вход выполнен") in response, response
        if error:
            assert c.p.wait(timeout=3) == 1
        return c

    def stop(self, crash=False):
        if self.server is None:
            return
        if crash:
            self.server.kill()
        else:
            self.server.terminate()
        tail, _ = self.server.communicate(timeout=4)
        if self.log:
            self.log.write(tail.decode())
        assert self.server.returncode == (-9 if crash else 0), self.server.returncode
        self.server = None
        if not crash:
            assert not (self.root / "exchange.bin").exists()

    def close(self):
        for c in self.clients:
            if c.p.poll() is None:
                c.p.kill()
            c.p.wait(timeout=3)
            c.p.stdin.close()
            c.p.stdout.close()
        self.stop()


def layout(reply):
    # Оба клиента видят только собственные корабли. Для сценария читаем оба экрана.
    rows = [s.split() for s in reply.splitlines() if re.match(r"^ ?\d+ ", s)][-10:]
    assert len(rows) == 10, reply
    ships, water = [], []
    for row in rows:
        assert len(row) == 22 and row[12:] == ["."] * 10, row
        for x, symbol in enumerate(row[1:11]):
            (ships if symbol == "#" else water).append(chr(65 + x) + row[0])
    assert len(ships) == 20 and len(water) == 80
    return ships, water


def rejected(args, expected):
    result = sp.run(args, capture_output=True, text=True, timeout=3)
    assert result.returncode == 1 and expected in result.stderr, result


def scenarios(s):
    rejected([s.bin / "server", ""], "Путь к каталогу")
    rejected([s.bin / "client", "solo", s.root], "Сначала запустите сервер")
    s.start()
    rejected([s.bin / "server", s.root], "занят")
    a = s.client("Ilya")
    a.command("help", "create")
    a.command("stats".ljust(96) + "\r", "Ilya | побед 0")
    a.command("stats".ljust(96) + "\rлишнее", "ERR Неверная команда")
    a.command("x" * 2048, "ERR Неверная команда")
    a.command("stats", "Ilya | побед 0")
    print("PASS command length / CRLF / next command")
    s.client("Ilya", error=True)
    b = s.client("Boris")
    c = s.client("Mira")
    d = s.client("Lev")
    a.command("join missing", "ERR")
    a.command("create ../bad", "ERR")
    _, water_a = layout(a.command("create North", "Создана"))
    a.command("fire A1", "ERR Ожидание")
    c.command("create North", "ERR")
    b.command("games", "Открыты North")
    ships_b, water_b = layout(b.command("join North", "Игра North"))
    a.read_until("вошёл в North".encode())
    c.command("join North", "ERR Комната заполнена")
    c.command("create South", "Создана")
    d.command("join South", "Игра South")
    b.command("fire B2", "ERR Сейчас ход соперника")
    a.command("fire K1", "ERR Нужна координата")
    a.command("fire " + water_b[0], "мимо")
    b.command("fire " + water_a[0], "мимо")
    a.command("fire " + water_b[0], "ERR Эта клетка уже открыта")
    for pos in ships_b[:-1]:
        a.command("fire " + pos, "Ваш ход")
    a.command("fire " + ships_b[-1], "Победа")
    b.read_until("Поражение".encode())
    b.command("stats", "Boris | побед 0 | поражений 1")
    a.command("stats", "Ilya | побед 1 | поражений 0")
    a.command("board", "ERR Вы вне игры")
    print("PASS login / lobby / turns / hidden fleet / two rooms / victory")
    c.command("board", "Ваш ход")
    d.p.kill()
    d.p.wait(timeout=3)
    c.read_until("Победа".encode())
    c.command("stats", "Mira | побед 1 | поражений 0")
    d = s.client("Lev")
    d.command("stats", "Lev | побед 0 | поражений 1")
    c.command("create South", "Создана")
    c.command("leave", "Комната закрыта")
    c.command("stats", "Mira | побед 1 | поражений 0")
    c.command("create South", "Создана")
    d.command("join South", "Игра South")
    c.command("leave", "Поражение")
    d.command("stats", "Lev | побед 1 | поражений 1")
    # Сервер увидит оба завершения за один проход, независимо от планировщика.
    c.command("create South", "Создана")
    d.command("join South", "Игра South")
    os.kill(s.server.pid, signal.SIGSTOP)
    try:
        os.waitpid(s.server.pid, os.WUNTRACED)
        for client in (c, d):
            client.p.kill()
            client.p.wait(timeout=3)
    finally:
        os.kill(s.server.pid, signal.SIGCONT)
    a.command("stats", "Ilya | побед 1 | поражений 0")
    c = s.client("Mira")
    d = s.client("Lev")
    c.command("stats", "Mira | побед 1 | поражений 1")
    d.command("stats", "Lev | побед 1 | поражений 1")
    c.command("create South", "Создана")
    c.command("leave", "Комната закрыта")
    print("PASS simultaneous disconnect / no points / room reuse")
    for client in (a, b, c, d):
        client.quit()
    s.stop()
    print("PASS abrupt client exit / forfeit / reconnect / waiting room cancellation")
    s.start()
    a = s.client("Ilya")
    a.command("stats", "Ilya | побед 1 | поражений 0")
    s.stop(crash=True)
    assert a.p.wait(timeout=3) == 1
    s.start()
    a = s.client("Ilya")
    a.command("stats", "Ilya | побед 1 | поражений 0")
    a.quit()
    s.stop()
    saved = s.root / "scores.tsv"
    assert len(saved.read_text().splitlines()) == 4
    saved.write_text("Bad -1 0\n")
    rejected([s.bin / "server", s.root], "scores.tsv")
    assert saved.read_text() == "Bad -1 0\n"
    print("PASS persistence / server crash / stale exchange / corrupted scores")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as root:
        session = Session(sys.argv[1], root, sys.stdout)
        try:
            scenarios(session)
        finally:
            session.close()
