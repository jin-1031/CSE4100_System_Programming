"""Compare both servers on loopback with a fresh inventory per run."""
import argparse
import csv
import itertools
import json
import os
from pathlib import Path
import signal
import socket
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parent
HOST = '127.0.0.1'


def run(task, clients, orders, delay, reads, seed, timeout):
    directory = ROOT / task
    with socket.socket() as probe:
        probe.bind((HOST, 0))
        port = probe.getsockname()[1]
    with tempfile.TemporaryDirectory() as tmp:
        stock = Path(tmp) / 'stock.txt'
        stock.write_text(''.join(f'{i} 1000 1000\n' for i in range(1, 11)))
        server = subprocess.Popen([directory / 'stockserver', str(port)], cwd=tmp,
                                  env=dict(os.environ, STOCK_QUIET='1'),
                                  stdout=subprocess.DEVNULL)
        try:
            for _ in range(200):
                if server.poll() is not None:
                    raise RuntimeError('server exited at startup')
                try:
                    socket.create_connection((HOST, port), timeout=1).close()
                    break
                except ConnectionRefusedError:
                    time.sleep(.01)
            else:
                raise TimeoutError('server not ready')
            args = [directory / 'multiclient', HOST, port, clients, orders, delay, reads, seed]
            client = subprocess.Popen(list(map(str, args)), stdout=subprocess.PIPE,
                                      start_new_session=True)
            try:
                output, _ = client.communicate(timeout=timeout)
            except BaseException:
                os.killpg(client.pid, signal.SIGKILL)
                client.wait()
                raise
            if client.returncode:
                raise RuntimeError(f'{args} failed with {client.returncode}')
            result = json.loads(output)
            with socket.create_connection((HOST, port), timeout=5) as conn:
                conn.sendall(b'show\n')
                with conn.makefile('rb') as stream:
                    data = stream.read(8192)
            rows = sorted(tuple(map(int, line.split()))
                          for line in data.split(b'\0')[0].splitlines())
            expected = [(i, 1000 + d, 1000) for i, d in enumerate(result.pop('delta'), 1)]
            if len(data) != 8192 or rows != expected or result['ok'] + result['rejected'] != clients * orders:
                raise ValueError(f'invalid response or inventory: {rows} vs {expected}')
            return result
        finally:
            server.terminate()
            server.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--clients', nargs='+', type=int, default=[1, 10, 50, 75])
    parser.add_argument('--orders', type=int, default=100)
    parser.add_argument('--delay-us', nargs='+', type=int, default=[0, 1000])
    parser.add_argument('--show-pct', nargs='+', type=int, default=[0, 33, 100])
    parser.add_argument('--repeat', type=int, default=5)
    parser.add_argument('--timeout', type=float, default=60)
    parser.add_argument('--output', type=Path, default=Path('results.csv'))
    args = parser.parse_args()
    if args.repeat < 1 or args.timeout <= 0:
        parser.error('repeat and timeout must be positive')
    with args.output.open('w', newline='') as out:
        writer = None
        for n, delay, pct in itertools.product(args.clients, args.delay_us, args.show_pct):
            samples = {'task_1': [], 'task_2': []}
            for i in range(args.repeat):
                for task in (reversed(samples) if i % 2 else samples):
                    metrics = run(task, n, args.orders, delay, pct, 42+i, args.timeout)
                    row = dict(task=task, clients=n, orders=args.orders, delay_us=delay,
                               show_pct=pct, seed=42+i, **metrics)
                    if writer is None:
                        writer = csv.DictWriter(out, fieldnames=list(row), lineterminator='\n')
                        writer.writeheader()
                    writer.writerow(row)
                    out.flush()
                    samples[task].append(metrics['tps'])
            print(n, delay, pct, *(round(statistics.median(v)) for v in samples.values()), flush=True)


if __name__ == '__main__':
    main()
