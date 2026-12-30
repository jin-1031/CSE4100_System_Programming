"""Generate independent allocation workloads for mdriver -f in a new directory."""
from pathlib import Path
import argparse
import random


def generate(index, seed=1250):
    rng = random.Random(seed + index)
    bounds = [(64, 128), (64, 4096), (4096, 8192)][index % 3]

    def size():
        return rng.randint(1, rng.choice(bounds))

    ops = []
    for _ in range(4):
        ids = list(range(256))
        ops.extend(f'a {i} {size()}' for i in ids)
        for _ in range(512):
            i = rng.randrange(256)
            if rng.random() < .4:
                ops.append(f'r {i} {size()}')
            else:
                ops.extend([f'f {i}', f'a {i} {size()}'])
        rng.shuffle(ids)
        ops.extend(f'f {i}' for i in ids)
    # mdriver compares plain char against id & 0xff. Keep the low byte below 128.
    for j, line in enumerate(ops):
        fields = line.split()
        if int(fields[1]) >= 128:
            fields[1] = str(int(fields[1]) + 128)
        ops[j] = " ".join(fields)
    return f"0\n384\n{len(ops)}\n1\n" + "\n".join(ops) + "\n"


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    parser.add_argument("--seed", type=int, default=1250)
    args = parser.parse_args()
    directory = args.destination
    directory.mkdir()
    for i in range(12):
        (directory / f'rng{i}.rep').write_text(generate(i, args.seed), encoding='ascii')
