#!/usr/bin/env python3
"""Builds data/synonyms.tsv: Japanese words and others to say it with.

    build-synonyms.py <directory with dictionary.tsv and mozc-pos.txt> <out.tsv> [wnjpn-ok.tab.gz]

Takes the words that Japanese WordNet 1.1 has for the same meaning. Mozc's
dictionary (the directory is where aster-download-model puts it) tells how
they are read, how common they are, and what they are: only what can stand in
the same place is there. A verb also goes with nouns and する (使う, 使用する),
an adjective with those that take な (難しい, 困難な). Writes
"word<TAB>another<TAB>place" lines, sorted bytewise by word and then by place,
at most ten a word, as Aster's dictionary lookup expects. WordNet is
downloaded unless there is a file with it.
"""

import collections
import gzip
import math
import re
import sys
import urllib.request
from pathlib import Path

URL = "https://github.com/bond-lab/wnja/releases/download/v1.1/wnjpn-ok.tab.gz"
WORDS = 10           # kept of a word (as many as can be chosen by a digit)
MAX_CHARS = 12       # of a word
MAX_COST = 7500      # Mozc's: words rarer than this are not offered,
MAX_KEY_COST = 9000  # and what is as rare as this is not looked up
MIN_SCORE = -300     # what shares only a meaning with many others is left out
CROSS = 150          # taken off for another kind of word (難しい, 困難な)
GUESSED = 0.4        # how much a word counts that nobody checked

JAPANESE = re.compile(r"[ぁ-ゖァ-ヺー一-鿿々〆ヶ・]+")
# Kinds of words, by what they may stand for each other as.
NOUN, SURU, NA, PRONOUN, VERB, ADJECTIVE, ADVERB = range(7)
NOUNS = {"一般": NOUN, "接尾可能": NOUN, "副詞可能": NOUN, "ナイ形容詞語幹": NOUN,
         "サ変接続": SURU, "形容動詞語幹": NA, "代名詞": PRONOUN}
# Those in the parts of WordNet: nouns, verbs, adjectives, adverbs.
PARTS = {"n": (NOUN, SURU, NA, PRONOUN), "v": (VERB, SURU), "a": (ADJECTIVE, NA), "r": (ADVERB,)}
# Insults, what is taken for one, and what nobody wants to be offered for 寝る:
# not there in the place of other words.
LEFT_OUT = set("""
気違い 気狂い 狂人 狂女 白痴 痴呆 精薄 盲 盲人 盲目 聾 唖 聾唖 跛 片輪 片端 不具 不具者 奇形 低能 馬鹿 ばか バカ 阿呆 あほ アホ
間抜け とんま のろま 愚図 田舎者 醜女 ブス でぶ デブ ちび チビ 禿 はげ ハゲ 婆 ばばあ 爺 じじい 小娘 餓鬼 ガキ 屑 くず クズ かす カス 糞
畜生 奴 下女 下男 下僕 女中 妾 情婦 情夫 間男 後家 売れ残り 私生児 庶子 乞食 物乞い 浮浪者 ルンペン 土方 人夫 土工 人足 坑夫 百姓
部落 穢多 非人 土人 原住民 黒んぼ 黒ん坊 ニグロ ネグロ ニガー カラード ジプシー エスキモー インディアン 外人 唐人 異人 夷狄 毛唐
エイリアン ジャップ 支那 支那人 朝鮮人 売女 淫売 淫婦 淫乱 娼婦 売春婦 遊女 女郎 娼妓 パンパン 阿婆擦れ ホモ レズ おかま オカマ 変態 尼
雌 牝 めす メス 雄 牡 おす オス 処女 童貞 セックス 性交 性行為 交接 交合 交尾 情交 共寝 同衾 房事 強姦 レイプ 首切り
""".split())


def kind_of(word: str, left: list[str], right: list[str]) -> int | None:
    """What a word is, by its parts of speech at both ends (None: of no use)."""
    if left[0] == "名詞" and right[0] == "名詞":
        if right[1] == "接尾" and left[1] in NOUNS:  # 講談師, 画期的
            return NA if word.endswith("的") else NOUN
        return NOUNS.get(left[1]) if left == right else NOUNS.get(right[1])
    if left != right:
        return None
    if left[0] in ("動詞", "形容詞") and left[1] == "自立" and "基本形" in left:
        return VERB if left[0] == "動詞" else ADJECTIVE
    return ADVERB if left[0] == "副詞" else None


def read_dictionary(directory: Path) -> dict[tuple[str, int], tuple[int, str]]:
    """(word, kind) -> (cost, reading), of the most common."""
    names = {}
    for line in (directory / "mozc-pos.txt").read_text(encoding="utf-8").splitlines():
        number, _, name = line.partition(" ")
        names[number] = name.split(",")
    words: dict[tuple[str, int], tuple[int, str]] = {}
    with open(directory / "dictionary.tsv", encoding="utf-8") as lines:
        for line in lines:
            reading, word, cost, left, right = line.rstrip("\n").split("\t")
            kind = kind_of(word, names[left], names[right])
            if kind is None or len(word) > MAX_CHARS or not JAPANESE.fullmatch(word):
                continue
            entry = (int(cost), reading)
            if (word, kind) not in words or words[word, kind] > entry:
                words[word, kind] = entry
    # 非常に, すぐに
    for (word, kind), (cost, reading) in list(words.items()):
        if kind in (NA, ADVERB):
            words.setdefault((word + "に", ADVERB), (cost + 300, reading + "に"))
    return words


def sound(reading: str) -> str:
    return reading.rstrip("ー")  # (コンピュータ, コンピューター)


def pairs(one: str, kind: int, part: str, other: str, other_kind: int):
    """(word, what it may be said as, taken off) for two words of a meaning."""
    if part == "v":
        yield one + "する" * (kind == SURU), other + "する" * (other_kind == SURU), 0
        if kind == other_kind == SURU:
            yield one, other, 0
        return
    if kind == other_kind or part == "n" and PRONOUN not in (kind, other_kind):
        yield one, other, 0
    if kind == other_kind == NA:
        yield one + "な", other + "な", 0
    elif (kind, other_kind) == (ADJECTIVE, NA):
        yield one, other + "な", CROSS
    elif (kind, other_kind) == (NA, ADJECTIVE):
        yield one + "な", other, CROSS


def main() -> None:
    words = read_dictionary(Path(sys.argv[1]))
    if len(sys.argv) > 3:
        packed = Path(sys.argv[3]).read_bytes()
    else:
        with urllib.request.urlopen(URL) as response:
            packed = response.read()

    # The words of each meaning, and how sure it is that they have it.
    meanings: dict[str, dict[tuple[str, int], float]] = collections.defaultdict(dict)
    for line in gzip.decompress(packed).decode("utf-8").splitlines():
        meaning, word, source = line.split("\t")[:3]
        sure = 1 if source in ("hand", "mono") else GUESSED
        for kind in PARTS.get(meaning[-1], ()):
            if (word, kind) in words:
                known = meanings[meaning].get((word, kind), 0)
                meanings[meaning][word, kind] = max(sure, known)

    # What two words share counts for less if many have that meaning, or if the
    # other has many meanings (取る, 上がる).
    shared: dict[tuple, float] = collections.defaultdict(float)
    total: dict[tuple, float] = collections.defaultdict(float)
    for meaning, members in meanings.items():
        part = meaning[-1]
        weight = 1 / math.sqrt(len({sound(words[member][1]) for member in members}))
        for one, sure in members.items():
            total[one, part] += weight
            for other, other_sure in members.items():
                if sound(words[one][1]) != sound(words[other][1]):
                    shared[one, other, part] += weight * sure * other_sure

    # word -> reading of another -> (score, its cost, the other), of adverbs and of the rest
    adverbs: dict[str, dict[str, tuple[float, int, str]]] = collections.defaultdict(dict)
    found: dict[str, dict[str, tuple[float, int, str]]] = collections.defaultdict(dict)
    for (one, other, part), weight in shared.items():
        cost, reading = words[other]
        if words[one][0] > MAX_KEY_COST or cost > MAX_COST or other[0] in LEFT_OUT:
            continue
        score = 1000 * weight / total[other, part] ** 0.25 - cost / 10
        for word, said, less in pairs(*one, part, *other):
            if score - less >= MIN_SCORE:
                # One spelling of each reading: the most common.
                readings = (adverbs if part == "r" else found)[word]
                best = readings.get(sound(reading), (score - less, cost, said))
                readings[sound(reading)] = (max(best[0], score - less), *min(best[1:], (cost, said)))
    # As what it is more common, if it is an adverb and something else (近く).
    for word, others in adverbs.items():
        costs = [words[word, kind][0] for kind in range(ADVERB) if (word, kind) in words]
        if word not in found or words[word, ADVERB][0] < min(costs, default=0):
            found[word] = others

    lines = []
    for word, others in found.items():
        best_first = sorted(others.values(), key=lambda other: (-other[0], other[2]))
        # (一目 is a word that reads ひとめ, and another that reads いちもく.)
        once = list(dict.fromkeys(said for _, _, said in best_first if said != word))
        lines += [(word.encode(), place, said) for place, said in enumerate(once[:WORDS])]
    lines.sort()
    with open(sys.argv[2], "wb") as out:
        for word, place, said in lines:
            out.write(word + f"\t{said}\t{place}\n".encode())
    print(f"{len(lines)} lines, {len({word for word, _, _ in lines})} words")


if __name__ == "__main__":
    main()
