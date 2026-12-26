"""Checks tools/record.py and tools/evaluate.c without a board, using simulated sessions.

    python test/test_tools.py ./evaluate
"""
import array
import math
import pathlib
import random
import struct
import subprocess
import sys
import tempfile
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
import record


def block(index, xyz):
    body = record.MAGIC + bytes([len(xyz) // 6, 0]) + struct.pack("<I", index) + xyz
    return body + struct.pack("<I", zlib.crc32(body))


def test_parser():
    a, b, c = (bytes(range(k, k + 12)) for k in (0, 50, 100))
    damaged = bytearray(block(2, b))
    damaged[9] ^= 1
    stream = b"I (1) monitor: win=1\r\n" + block(0, a) + damaged + b"text \xa5\x5a" + block(4, c)
    buf, got = bytearray(), []
    for i in range(0, len(stream), 7):  # serial data arrives in arbitrary pieces
        buf += stream[i:i + 7]
        got += record.take_blocks(buf)
    # The false start in the text can hold back what follows until enough bytes arrive.
    buf += bytes(2000)
    got += record.take_blocks(buf)
    assert got == [(0, a), (4, c)], got


def simulate(rng, first, second, seconds=60):
    """A 25 Hz machine: tone, second harmonic, 6 mg of noise, slightly different every session."""
    mount = rng.uniform(0.98, 1.02)
    out = array.array("h")
    for i in range(seconds * record.RATE):
        p = 2 * math.pi * 25 * i / record.RATE
        x = mount * (first * math.sin(p) + second * math.sin(2 * p))
        y = mount * first * math.cos(p)
        out.extend(round(4096 * v) for v in (x + rng.gauss(0, .006), y + rng.gauss(0, .006), 1 + rng.gauss(0, .006)))
    return out.tobytes()


def evaluate(program, rng, plan):
    with tempfile.TemporaryDirectory() as tmp:
        files = []
        for name, sessions in plan.items():
            for i, s in enumerate(sessions, 1):
                files.append(pathlib.Path(tmp, name, f"{i:02}.wav"))
                record.save(files[-1], simulate(rng, *s))
        return subprocess.run([program, *files], capture_output=True, text=True)


def test_evaluate(program):
    rng = random.Random(1)
    # "shifted" moves energy into the second harmonic but keeps the overall level the
    # same, so a level alarm must miss it and the model must not.
    first, second = 0.050, 0.010
    level = 2 * first ** 2 + second ** 2
    healthy, imbalance = (first, second), (1.5 * first, second)
    shifted = (math.sqrt((level - 0.030 ** 2) / 2), 0.030)
    r = evaluate(program, rng, {"normal": [healthy] * 3, "imbalance": [imbalance] * 2, "shifted": [shifted] * 2})
    assert r.returncode == 0, r.stderr
    print(r.stdout)
    model, level_only = r.stdout.split("Comparison:")

    def row(table, name):
        cells = next(line for line in table.splitlines() if line.startswith(f"| {name} ")).split("|")
        return int(cells[2]), int(cells[3].split()[0])  # test runs, runs with an alarm

    assert row(model, "normal") == (6, 0)  # 3 training choices, each tested on the other 2
    assert row(model, "imbalance") == (6, 6)
    assert row(model, "shifted") == (6, 6)
    assert row(level_only, "imbalance") == (6, 6)
    assert row(level_only, "shifted") == (6, 0)

    # One "normal" session is really a fault, so it causes 3 false alarms as test data and
    # 3 as training data. With each recording counted once that is 2 in 4 * 233 windows,
    # and the 95 % Poisson limit for 2 events is 6.296.
    r = evaluate(program, rng, {"normal": [healthy] * 3 + [imbalance]})
    model = r.stdout.split("Comparison:")[0]
    assert "False alarms: 6 in" in model and "below 95.0 per hour" in model, r.stdout + r.stderr

    one = evaluate(program, rng, {"normal": [healthy]})
    assert one.returncode and "two normal sessions" in one.stderr


test_parser()
test_evaluate(sys.argv[1])
print("tool tests passed")
