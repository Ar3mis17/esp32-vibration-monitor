#!/usr/bin/env python3
"""Record labelled vibration sessions from the monitor over USB.

    python tools/record.py normal
    python tools/record.py imbalance --seconds 60 --note "tape on one blade"

Each run is one session. It is saved as data/<condition>/<number>.wav with three
channels (x, y, z) at 1 kHz and 4096 counts per g, and listed in data/sessions.csv.
Needs pyserial, which the ESP-IDF terminal already has.
"""
import argparse
import csv
import datetime
import pathlib
import re
import sys
import time
import wave
import zlib

RATE = 1000
MAGIC = b"\xa5\x5a"
DATA = pathlib.Path(__file__).resolve().parents[1] / "data"


def take_blocks(buf):
    """Remove complete blocks from buf and return [(first sample number, xyz bytes)].

    Log text between blocks and damaged blocks are skipped. Format: main/record.c.
    """
    out = []
    while (i := buf.find(MAGIC)) >= 0 and len(buf) > i + 2:
        end = i + 8 + 6 * buf[i + 2] + 4
        if len(buf) < end:
            break
        body = bytes(buf[i:end - 4])
        if zlib.crc32(body) == int.from_bytes(buf[end - 4:end], "little"):
            out.append((int.from_bytes(body[4:8], "little"), body[8:]))
            del buf[:end]
        else:
            del buf[:i + 2]
    return out


def capture(port, seconds):
    import serial
    from serial.tools import list_ports

    if not port:
        port = next((p.device for p in list_ports.comports() if p.vid in (0x10C4, 0x1A86, 0x0403)), None)
    if not port:
        sys.exit("No ESP32 found. Check the USB cable or name the port with -p.")
    link = serial.Serial()
    link.port, link.baudrate, link.timeout = port, 115200, 0.1
    link.dtr = link.rts = False  # opening the port must not reset the board
    try:
        link.open()
    except serial.SerialException as e:
        sys.exit(f"{e}\nClose other serial programs. If there are none, unplug the board and plug it in again.")
    with link:
        buf, data, expected = bytearray(), bytearray(), None
        asked = 0
        heard = time.monotonic()
        while len(data) < seconds * RATE * 6:
            now = time.monotonic()
            if now - asked > 0.5:
                link.write(b"r")
                asked = now
            buf += link.read(4096)
            for first, xyz in take_blocks(buf):
                if expected not in (None, first):
                    sys.exit("\nSamples were lost, so nothing was saved. Check the sensor wires and record again.")
                expected = first + len(xyz) // 6
                data += xyz
                heard = now
            if now - heard > 3:
                sys.exit("\nNo samples from the board. Is the sensor connected and the firmware up to date?")
            print(f"\r{len(data) // (RATE * 6)} of {seconds} s", end="", flush=True)
    print()
    return bytes(data[:seconds * RATE * 6])


def save(path, xyz):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(3)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(xyz)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("condition", help='"normal", or a short name for the fault')
    a.add_argument("--seconds", type=int, default=120)
    a.add_argument("--note", default="", help="what was different about this session")
    a.add_argument("-p", "--port")
    args = a.parse_args()
    if not re.fullmatch(r"[a-z0-9-]+", args.condition):
        a.error("condition may contain only a-z, 0-9 and -")
    if args.seconds < 1:
        a.error("--seconds must be positive")

    xyz = capture(args.port, args.seconds)
    folder = DATA / args.condition
    number = 1 + max((int(f.stem) for f in folder.glob("*.wav") if f.stem.isdigit()), default=0)
    path = folder / f"{number:02}.wav"
    save(path, xyz)
    index = DATA / "sessions.csv"
    new = not index.exists()
    with index.open("a", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        if new:
            w.writerow(["file", "condition", "recorded_at", "seconds", "note"])
        w.writerow([path.relative_to(DATA).as_posix(), args.condition,
                    datetime.datetime.now().isoformat(" ", "minutes"), args.seconds, args.note])
    print(f"Saved {path}")


if __name__ == "__main__":
    main()
