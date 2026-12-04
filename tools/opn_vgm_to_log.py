#!/usr/bin/env python3
"""Convert a single-chip YM2203/YM2608 VGM or VGZ to opn_log_render CSV."""

import argparse
import gzip
from pathlib import Path
import struct

DATA_START = 0x34
ADPCM_RAM_BYTES = 256 * 1024


def adpcm_writes(block):
    if len(block) < 8:
        raise ValueError("truncated YM2608 ADPCM block header")
    memory_size, start = struct.unpack_from("<II", block)
    data = block[8:]
    stop = start + len(data)
    if not data or start % 4 or stop % 4 or stop > min(memory_size, ADPCM_RAM_BYTES):
        raise ValueError("YM2608 ADPCM block cannot be loaded as whole DRAM x1 words")

    # Preload through the same registers used by Sound Board II software.
    start_word = start // 4
    stop_word = stop // 4 - 1
    yield 0x00, 0x01
    yield 0x01, 0x00
    yield 0x02, start_word & 0xFF
    yield 0x03, start_word >> 8
    yield 0x04, stop_word & 0xFF
    yield 0x05, stop_word >> 8
    yield 0x0C, 0xFF
    yield 0x0D, 0xFF
    yield 0x00, 0x60
    for value in data:
        yield 0x08, value
    yield 0x00, 0x01
    for reg in (0x00, 0x02, 0x03, 0x04, 0x05, 0x08):
        yield reg, 0x00


def convert(data, part):
    if len(data) < 0x40 or data[:4] != b"Vgm ":
        raise ValueError("missing VGM header")
    version = struct.unpack_from("<I", data, 0x08)[0]
    offset = struct.unpack_from("<I", data, DATA_START)[0] if version >= 0x150 else 0
    pos = DATA_START + offset if offset else 0x40
    if not 0x40 <= pos < len(data):
        raise ValueError("invalid VGM data offset")
    # Extended header fields are present only before the command stream.
    opn = struct.unpack_from("<I", data, 0x44)[0] if pos >= 0x48 else 0
    opna = struct.unpack_from("<I", data, 0x48)[0] if pos >= 0x4C else 0
    if (opn, opna) not in ((4_000_000, 0), (0, 8_000_000)):
        raise ValueError("expected one YM2203 at 4 MHz or one YM2608 at 8 MHz")
    write_commands = (0x56, 0x57) if opna else (0x55,)

    preload = []
    events = []
    frame = 0
    while pos < len(data):
        command = data[pos]
        pos += 1
        if command in write_commands:
            reg, value = struct.unpack_from("BB", data, pos)
            pos += 2
            upper = command == 0x57
            if part == "fm" and reg < (0x30 if upper else 0x20):
                continue
            if part == "ssg" and (upper or (reg >= 0x10 and not 0x2D <= reg <= 0x2F)):
                continue
            events.append((frame, "E" if upper else "D", reg, value))
        elif command == 0x61:
            frame += struct.unpack_from("<H", data, pos)[0]
            pos += 2
        elif command in (0x62, 0x63):
            frame += 735 if command == 0x62 else 882
        elif 0x70 <= command <= 0x7F:
            frame += (command & 0x0F) + 1
        elif command == 0x67:
            marker, kind, size = struct.unpack_from("<BBI", data, pos)
            pos += 6
            if marker != 0x66 or pos + size > len(data):
                raise ValueError("invalid VGM data block")
            if kind != 0x81 or not opna or frame != 0:
                raise ValueError("only initial YM2608 ADPCM blocks are supported")
            if part == "all":
                preload.extend((0, "E", reg, value)
                               for reg, value in adpcm_writes(data[pos:pos + size]))
            pos += size
        elif command == 0x66:
            events.append((frame, "W", 0, 0))
            return opn, preload + events
        else:
            raise ValueError(f"unsupported VGM command 0x{command:02X} at 0x{pos - 1:X}")
    raise ValueError("missing VGM end command")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vgm", type=Path)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--part", choices=("all", "fm", "ssg"), default="all")
    args = parser.parse_args()

    try:
        data = args.vgm.read_bytes()
        if data.startswith(b"\x1f\x8b"):
            data = gzip.decompress(data)
        opn, events = convert(data, args.part)
        with args.csv.open("w", encoding="ascii") as output:
            output.write("# sample_rate=44100\n")
            output.writelines(f"{frame},{event},{reg:02X},{value:02X}\n"
                              for frame, event, reg, value in events)
    except (OSError, EOFError, ValueError, struct.error) as error:
        parser.exit(1, f"{args.vgm}: {error}\n")
    if opn:
        print("Use opn_log_render --opn for this YM2203 log.")


if __name__ == "__main__":
    main()
