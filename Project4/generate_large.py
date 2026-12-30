"""Generate independent large-block churn workloads for mdriver."""
from pathlib import Path
import random
import sys

def write_trace(path, seed):
    rng = random.Random(seed)
    free_ids = [i + 128 * (i // 128) for i in range(384)]
    active = []
    ops = []
    maximum = (16384, 24576, 32768, 49152)[seed % 4]
    for _ in range(3000):
        if active and (not free_ids or rng.random() < 0.46):
            i = active.pop(rng.randrange(len(active)))
            ops.append(f'f {i}')
            free_ids.append(i)
        else:
            i = free_ids.pop()
            active.append(i)
            ops.append(f'a {i} {rng.randint(1, maximum)}')
    rng.shuffle(active)
    ops.extend(f'f {i}' for i in active)
    path.write_text(f'0\n640\n{len(ops)}\n1\n' + '\n'.join(ops) + '\n', encoding='ascii')


if __name__ == '__main__':
    out = Path(sys.argv[1])
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 77200
    out.mkdir()
    for i in range(16):
        write_trace(out / f'large{i:02}.rep', seed + i)
