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


def test_evaluate(program):
    rng = random.Random(1)
    # "shifted" moves energy into the second harmonic but keeps the overall level the
    # same, so a level alarm must miss it and the model must not.
    first, second = 0.050, 0.010
    level = 2 * first ** 2 + second ** 2
    shifted = math.sqrt((level - 0.030 ** 2) / 2)
    plan = {"normal": [(first, second)] * 3, "imbalance": [(1.5 * first, second)] * 2, "shifted": [(shifted, 0.030)] * 2}
    with tempfile.TemporaryDirectory() as tmp:
        files = []
        for name, sessions in plan.items():
            for i, s in enumerate(sessions, 1):
                files.append(pathlib.Path(tmp, name, f"{i:02}.wav"))
                record.save(files[-1], simulate(rng, *s))
        text = subprocess.run([program, *files], check=True, capture_output=True, text=True).stdout
        one = subprocess.run([program, files[0]], capture_output=True, text=True)
    print(text)
    model, level_only = text.split("Comparison:")

    def row(table, name):
        cells = next(line for line in table.splitlines() if line.startswith(f"| {name} ")).split("|")
        return int(cells[2]), int(cells[3].split()[0])  # test runs, runs with an alarm

    assert row(model, "normal") == (6, 0)  # 3 training choices, each tested on the other 2
    assert row(model, "imbalance") == (6, 6)
    assert row(model, "shifted") == (6, 6)
    assert row(level_only, "imbalance") == (6, 6)
    assert row(level_only, "shifted") == (6, 0)
    assert one.returncode and "two normal sessions" in one.stderr


test_parser()
test_evaluate(sys.argv[1])
print("tool tests passed")
