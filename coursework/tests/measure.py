"""Синхронные серии stats через стандартные потоки реальных клиентов."""
import csv
import statistics
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

from sessions import Client, rejected


def series(build, n, output):
    with tempfile.TemporaryDirectory() as root, tempfile.TemporaryFile() as log:
        server = sp.Popen([build / "server", root], stdout=log)
        clients = []
        try:
            start = time.monotonic()
            while not log.tell():
                if server.poll() is not None or time.monotonic() - start > 5:
                    raise RuntimeError("Не удалось запустить сервер")
                time.sleep(0.01)
            for i in range(n):
                client = Client(build / "client", f"p{i}", root)
                clients.append(client)
                assert "Вход выполнен" in client.read_until()
            if n == 32:
                rejected([build / "client", "extra", root], "Сервер заполнен")
            times = []
            for step in range(-20, 500):
                t0 = time.perf_counter_ns()
                for client in clients:
                    client.send("stats")
                replies = [client.read_until() for client in clients]
                elapsed = time.perf_counter_ns() - t0
                for i, reply in enumerate(replies):
                    if reply.strip() != f"p{i} | побед 0 | поражений 0":
                        raise RuntimeError(reply)
                if step >= 0:
                    times.append(elapsed)
                    output.writerow([n, step + 1, elapsed])
            median = statistics.median(times) / 1000
            p95 = sorted(times)[474] / 1000
            rate = n * 500 * 1e9 / sum(times)
            print(f"{n:>7} {500 * n:>9} {median:>11.1f} {p95:>9.1f} {rate:>12.0f}")
            for client in clients:
                client.quit()
        finally:
            for client in clients:
                if client.p.poll() is None:
                    client.p.kill()
                client.p.wait(timeout=3)
            server.terminate()
            if server.wait(timeout=4):
                raise RuntimeError("Ошибка сервера")


if __name__ == "__main__":
    print("clients  requests   median_us    p95_us   requests/s")
    with open(sys.argv[2], "w", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(["clients", "batch", "elapsed_ns"])
        for size in [1, 4, 16, 32]:
            series(Path(sys.argv[1]).resolve(), size, writer)
