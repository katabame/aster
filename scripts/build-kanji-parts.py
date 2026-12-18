#!/usr/bin/env python3
"""Builds data/kanji-parts.tsv: what kanji are made of, to find them by parts.

    build-kanji-parts.py <out.tsv> [kradfile.gz kanjidic.gz]

From KRADFILE (the parts of the 6,355 kanji of JIS X 0208) and KANJIDIC
(strokes, frequency and readings) of the EDRDG, CC BY-SA 4.0. Their licence
asks to keep the data up to date: run this again for each release of Aster.
The files are downloaded unless they are given. (KRADFILE2 has another
copyright and is not used; nor are the codes in KANJIDIC that others hold the
rights to.)

Writes lines in the format of Aster's dictionaries, sorted bytewise:

    kanji<TAB>parts<TAB>frequency<TAB>strokes<TAB>readings
    name of a radical<TAB>part<TAB>0<TAB>strokes
    reading of a kanji<TAB>kanji<TAB>1<TAB>strokes

A part is written as in KRADFILE, with a kanji that has it if it is not a
character of JIS X 0208 itself (汁 for the water at the left).
"""

import gzip
import re
import sys
import urllib.request

URL = "http://ftp.edrdg.org/pub/Nihongo/"
RARE = 9999  # the frequency of kanji that have none

# The names of the parts as radicals: KRADFILE's part, strokes as written
# there, names. Written for Aster. (Not しんにゅう, しょうへん and the like, with
# which common words begin: 侵入者.)
RADICALS = """
化 2 にんべん
个 2 ひとやね ひとがしら
彳 3 ぎょうにんべん
汁 3 さんずい
冫 2 にすい
忙 3 りっしんべん
心 4 したごころ
扎 3 てへん
犯 3 けものへん
阡 3 こざとへん
邦 3 おおざと
礼 4 しめすへん
初 5 ころもへん
艾 3 くさかんむり
竹 6 たけかんむり たけがんむり
宀 3 うかんむり
冖 2 わかんむり
穴 5 あなかんむり
雨 8 あめかんむり あまかんむり
老 4 おいかんむり おいがしら
癶 5 はつがしら
亠 2 なべぶた けいさんかんむり
爪 4 つめかんむり つめがしら
尚 3 しょうがしら
買 5 あみがしら よんがしら
虍 6 とらがしら とらかんむり
髟 10 かみがしら かみかんむり
込 3 しんにょう
廴 3 えんにょう
走 7 そうにょう
儿 2 にんにょう ひとあし
鬼 10 きにょう
麦 7 ばくにょう
广 3 まだれ
厂 2 がんだれ
疔 5 やまいだれ
戸 4 とだれ
尸 3 しかばね
囗 3 くにがまえ
門 8 もんがまえ
冂 2 けいがまえ どうがまえ まきがまえ
勹 2 つつみがまえ
匚 2 はこがまえ
行 6 ぎょうがまえ ゆきがまえ
气 4 きがまえ
弋 3 しきがまえ
刈 2 りっとう
隹 8 ふるとり
頁 9 おおがい
攵 4 ぼくづくり ぼくにょう
欠 4 あくびづくり
殳 4 るまた ほこづくり
戈 4 ほこがまえ かのほこ
斤 4 おのづくり
彡 3 さんづくり
卩 2 ふしづくり
寸 3 すんづくり
力 2 ちからづくり
見 7 みるづくり
鳥 11 とりづくり
杰 4 れっか
廾 3 にじゅうあし こまぬき
皿 5 さらあし
木 4 きへん
口 3 くちへん
日 4 ひへん にちへん
火 4 ひへん
金 8 かねへん
糸 6 いとへん
言 7 ごんべん
禾 5 のぎへん
米 6 こめへん
石 5 いしへん
目 5 めへん
耳 6 みみへん
月 4 にくづき つきへん
弓 3 ゆみへん
女 3 おんなへん
子 3 こどもへん
土 3 つちへん
山 3 やまへん
食 8 しょくへん
馬 10 うまへん
魚 11 うおへん さかなへん
酉 7 とりへん さけのとり ひよみのとり
虫 6 むしへん
貝 7 かいへん
車 7 くるまへん
足 7 あしへん
革 9 かわへん つくりがわ
骨 10 ほねへん
歯 12 はへん
歹 4 いちたへん がつへん かばねへん
片 4 かたへん
牛 4 うしへん
王 4 おうへん たまへん
田 5 たへん
釆 7 のごめへん
豸 7 むじなへん
白 5 しろへん
矢 5 やへん
耒 6 すきへん らいすき
舟 6 ふねへん
豕 7 いのこへん
角 7 つのへん
立 5 たつへん
方 4 ほうへん
工 3 たくみへん
巾 3 はばへん
里 7 さとへん
"""


def read(name: str, path: str | None) -> list[str]:
    if path:
        with open(path, "rb") as file:
            data = file.read()
    else:
        with urllib.request.urlopen(URL + name) as response:
            data = response.read()
    return gzip.decompress(data).decode("euc_jp", errors="replace").splitlines()


def hiragana(text: str) -> str:
    return "".join(chr(ord(c) - 0x60) if "ァ" <= c <= "ヶ" else c for c in text)


def main() -> None:
    files = sys.argv[2:4] if len(sys.argv) > 3 else [None, None]
    parts = {}
    for line in read("kradfile.gz", files[0]):
        kanji, colon, rest = line.partition(" : ")
        if colon and not line.startswith("#"):
            parts[kanji] = "".join(dict.fromkeys(rest.split()))
    strokes, frequency, readings = {}, {}, {}
    for line in read("kanjidic.gz", files[1]):
        kanji = line.split(" ", 1)[0]
        if kanji not in parts:
            continue
        fields = re.sub(r"\{.*", "", line).split(" T1 ")[0].split()[1:]
        strokes[kanji] = next(int(f[1:]) for f in fields if re.fullmatch(r"S\d+", f))
        frequency[kanji] = next((int(f[1:]) for f in fields if re.fullmatch(r"F\d+", f)), RARE)
        readings[kanji] = [f for f in fields if re.fullmatch(r"[ァ-ヶー.ぁ-ゖ-]+", f)
                           and not f.startswith("-") and not f.endswith("-")]
    used = {part for text in parts.values() for part in text}
    lines = set()
    for line in RADICALS.split("\n"):
        if line:
            part, count, *names = line.split()
            if part not in used:
                sys.exit(f"{part} is not a part in KRADFILE")
            lines.update(f"{name}\t{part}\t0\t{count}" for name in names)
    sets = {kanji: frozenset(text) for kanji, text in parts.items()}
    for kanji, text in parts.items():
        shown = "、".join(r.replace(".", "") for r in readings.get(kanji, [])[:3])
        lines.add(f"{kanji}\t{text}\t{frequency.get(kanji, RARE)}\t{strokes.get(kanji, 0)}\t{shown}")
        # Only what other kanji are made of, and common enough to be thought of.
        if strokes.get(kanji, 99) > 14 or not any(sets[kanji] < other for other in sets.values()):
            continue
        for reading in readings.get(kanji, []):
            lines.add(f"{hiragana(reading).replace('.', '')}\t{kanji}\t1\t{strokes[kanji]}")
    with open(sys.argv[1], "wb") as out:
        for line in sorted(line.encode() for line in lines):
            out.write(line + b"\n")
    print(f"{len(parts)} kanji, {len(lines)} lines")


if __name__ == "__main__":
    main()
