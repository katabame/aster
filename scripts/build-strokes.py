#!/usr/bin/env python3
"""Builds data/strokes.tsv from KanjiVG: how kanji are written, to find them by handwriting.

    scripts/build-strokes.py data/strokes.tsv

A line a kanji: the kanji, a tab, and its strokes in their order, with ; between them. A stroke is
eight points at equal distances along it, two characters each: x and y, from 0 to 63, as the
characters from "0" on. KanjiVG is by Ulrich Apel, CC BY-SA 3.0 (data/strokes-LICENSE.txt).
"""

import gzip
import hashlib
import math
import re
import sys
import urllib.request

URL = "https://github.com/KanjiVG/kanjivg/releases/download/r20260714/kanjivg-20260714.xml.gz"
SHA256 = "d4a8e5e11533fe6a5d81a158b2c153964322641d2982c90a919461f3c06dca6b"
SIZE = 109.0  # of the box that KanjiVG draws in
POINTS = 8


def curve(path):
    """The points of the path of a stroke (M, m, C, c, S, s, L, l), close to each other."""
    tokens = re.findall(r"[A-Za-z]|-?\d*\.?\d+(?:[eE]-?\d+)?", path)
    points, at, i, command, last = [], (0.0, 0.0), 0, "", None

    def take(count):
        nonlocal i
        values = [float(t) for t in tokens[i : i + count]]
        i += count
        return values

    while i < len(tokens):
        if tokens[i].isalpha():
            command = tokens[i]
            i += 1
        base = at if command.islower() else (0.0, 0.0)
        kind = command.upper()
        if kind in "ML":
            x, y = take(2)
            at = (base[0] + x, base[1] + y)
            points.append(at)
            last = None
            command = "l" if command == "m" else "L" if command == "M" else command
            continue
        if kind == "C":
            v = take(6)
            first = (base[0] + v[0], base[1] + v[1])
            v = v[2:]
        elif kind == "S":
            v = take(4)
            first = (2 * at[0] - last[0], 2 * at[1] - last[1]) if last else at
        else:
            raise ValueError(f"{command} in {path}")
        second = (base[0] + v[0], base[1] + v[1])
        end = (base[0] + v[2], base[1] + v[3])
        for step in range(1, 13):
            t = step / 12
            u = 1 - t
            points.append(
                tuple(
                    u**3 * at[k] + 3 * u * u * t * first[k] + 3 * u * t * t * second[k] + t**3 * end[k]
                    for k in (0, 1)
                )
            )
        at, last = end, second
    return points


def resampled(points):
    lengths = [math.dist(a, b) for a, b in zip(points, points[1:])]
    total = sum(lengths)
    if total == 0:
        return [points[0]] * POINTS
    out, passed, i = [], 0.0, 0
    for n in range(POINTS):
        wanted = total * n / (POINTS - 1)
        while i < len(lengths) - 1 and passed + lengths[i] < wanted:
            passed += lengths[i]
            i += 1
        t = min(1.0, (wanted - passed) / lengths[i]) if lengths[i] else 0.0
        a, b = points[i], points[i + 1]
        out.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))
    return out


def written(points):
    return "".join(
        chr(ord("0") + min(63, max(0, round(value * 63 / SIZE)))) for point in points for value in point
    )


def is_kanji(c):
    return c == "々" or "\u3400" <= c <= "\u4dbf" or "\u4e00" <= c <= "\u9fff" or "\uf900" <= c <= "\ufaff"


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with urllib.request.urlopen(URL) as response:
        packed = response.read()
    if hashlib.sha256(packed).hexdigest() != SHA256:
        sys.exit("the file is another one than expected: " + URL)
    text = gzip.decompress(packed).decode("utf-8")
    lines = {}
    for block in re.finditer(r'<kanji id="kvg:kanji_([0-9a-f]+)">(.*?)</kanji>', text, re.S):
        kanji = chr(int(block[1], 16))
        strokes = re.findall(r'<path [^>]*\bd="([^"]+)"', block[2])
        if is_kanji(kanji) and strokes:
            lines[kanji] = ";".join(written(resampled(curve(path))) for path in strokes)
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as out:
        for kanji in sorted(lines, key=lambda c: c.encode("utf-8")):
            out.write(f"{kanji}\t{lines[kanji]}\n")
    print(f"{len(lines)} kanji")


if __name__ == "__main__":
    main()
