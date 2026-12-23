#!/usr/bin/env python3
"""Builds data/synonyms.tsv: Japanese words and others to say it with.

    build-synonyms.py <directory with dictionary.tsv and mozc-pos.txt> <out.tsv> [wnjpn-ok.tab.gz]

Takes the words that Japanese WordNet 1.1 has for the same meaning. Mozc's
dictionary (the directory is where aster-download-model puts it) tells how
they are read, how common they are, and what they are: only what can stand in
the same place is there. A verb also goes with nouns and する (使う, 使用する),
an adjective with those that take な (難しい, 困難な). Writes
"word<TAB>another<TAB>place" lines, sorted bytewise by word and then by place,
at most ten a word, as Aster's dictionary lookup expects. Of verbs a fourth
column has two letters, how the word and the other are conjugated: those of
verb_type() below and of src/conjugation.h, "-" for one that is only taken, or
offered, in its dictionary form. WordNet is downloaded unless there is a file
with it.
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

GODAN = dict(zip("くぐすつぬぶむるう", "kgstnbmrw"))
# Where the dictionary has another verb that is written so (勝る, すぐる), or is
# mistaken; "-": hardly conjugated today (compared with JMdict's verbs).
TYPES = {"問う": "u", "請う": "u", "恋う": "u", "乞う": "u", "訪う": "u", "いる": "1", "身につける": "1",
         "勝る": "r", "優る": "r", "混じる": "r", "獲る": "r", "ゆする": "r", "仰る": "l", "仰有る": "l",
         "仰っしゃる": "l", "行く": "q", "往く": "q", "逝く": "q", "ついて行く": "q"}
TYPES |= dict.fromkeys("扱ぐ 祝ぐ 持ち合う 為る 在す 候う 頗る 過ぎゆく 過ぎ行く 流れ行く 成り行く 求め行く 落つ 求む 仕掛る 簸る 落る 寐る 鑄る がめる ちゅうする".split(), "-")
# Nouns of one character with する, conjugated as those of more are (恋しない,
# but 愛さない).
OWN_NOUNS = "恋涙位心唾汗罪糊仇得屯蔑"
# Verbs that have no potential: what looks like it is another verb. 叶えた is of
# 叶える, which WordNet does not have.
NO_POTENTIAL = set("""
叶う かなう 適う 従う 構う 番う 擦りむく 擦り剥く 組み付く 組付く 懐く 挫く 点く 切り抜く 妬く 焼く 弾く 振り向く そぐ 削ぐ 殺ぐ つなぐ 拉ぐ
揺るがす 終わらす 思い巡らす 紛らす 紛らわす 膨らます 脹らます おっ立つ かがむ かすむ しぼむ やむ 撓む 病む 竦む 貶む 引っ込む 揉む
引きちぎる しゃくる 捻くる はぐる あぶる 売り切る 反る 摺る 捩る 捲る 捻る 縒る 縊る 抉る 照る 売る 知る 被る
""".split())
# The same is so where WordNet has that other verb (届く, 届ける), but these are
# said: 切れない, 入れない.
POTENTIAL = set("思う 聞く 引く 抜く 砕く 裂く 解く 取り除く 塞ぐ 繋ぐ 脱ぐ 読み取る 切る 割る 取る 折る 振る 破る 入る".split())
# How they end before ます, in the past, and before ない, ば and う.
ENDINGS = {"1": "/た//れ/よ", "k": "き/いた/か/け/こ", "q": "き/った/か/け/こ", "g": "ぎ/いだ/が/げ/ご",
           "s": "し/した/さ/せ/そ", "t": "ち/った/た/て/と", "n": "に/んだ/な/ね/の",
           "b": "び/んだ/ば/べ/ぼ", "m": "み/んだ/ま/め/も", "r": "り/った/ら/れ/ろ",
           "w": "い/った/わ/え/お", "u": "い/うた/わ/え/お", "l": "い/った/ら/れ/ろ",
           "C": "き/きた/こ/くれ/こよ", "a": "し/した/さ/すれ/そ", "Z": "じ/じた/じ/じれ/じよ"}
ENDINGS |= dict.fromkeys("Sde", "し/した/し/すれ/しよ")
# How potentials end, and the letters of the verbs that have none.
POTENTIALS = {"k": "けK", "g": "げG", "s": "せX", "t": "てT", "b": "べB", "m": "めM", "r": "れR", "w": "えW"}
MUCH = 1000  # the cost of a word that is much rarer than another is higher by this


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


def verb_type(word: str, reading: str, name: str) -> str:
    """How a verb is conjugated, by its part of speech: a letter of
    src/conjugation.h."""
    if name.startswith("一段") or name == "カ変・来ル" and word.endswith("来る"):
        return "1"  # (来る is written as if it were one)
    if name.startswith("カ変"):
        return "C"
    if word.endswith("ずる") and name == "サ変":
        return "Z"  # 信ずる
    if word.endswith("する") and name.startswith("サ変"):
        if len(word) != 3 or word[0] in OWN_NOUNS:
            return "S"
        before = reading[:-2]
        if before.endswith("っ"):
            return "d"  # 達する: 達しない, 達せられる
        # 反する, 有する, 制する: 反しない; 愛する: 愛さない
        long = re.search("[うくすつぬふむゆるぐずぶゅおこそとのほもよろごぞどぼょ]う$|[えけせてねへめれげぜでべ]い$", before)
        return "e" if before.endswith("ん") or long else "a"
    if name == "五段・ラ行特殊":
        return "l"  # いらっしゃる: いらっしゃいます
    if name == "五段・ワ行ウ音便":
        return "u"  # 問う: 問うた
    return GODAN.get(word[-1], "-") if name.startswith("五段") else "-"


def forms(verb: str, letter: str) -> list[tuple[int, str]]:
    stem = verb[: -2 if letter in "CSadeZ" else -1]
    return [(place, stem + end) for place, end in enumerate(ENDINGS.get(letter, "").split("/")) if letter != "-"]


def conjugations(verbs: dict[tuple[str, str, str], int], words) -> dict[str, tuple[str, bool]]:
    """verb -> how it is conjugated, and whether it is known by its forms.

    `verbs` has (verb, reading, letter) -> cost, of the whole dictionary. 行った
    may be 行う or 行く, but 勝った is not 勝る: that is 勝つ, which is much more
    common. What is written in hiragana may be any verb that is read so (かって:
    買って), and must be much more common than all of them.
    """
    of: dict[str, list[tuple[int, str, str]]] = collections.defaultdict(list)
    for (verb, reading, letter), cost in verbs.items():
        if letter == "a" and (verb[:-2] + "す", reading[:-2] + "す", "s") not in verbs:
            letter = "e"  # 除する: 除しない (there is no 除す)
        of[verb].append((cost, letter, reading))
    written = collections.defaultdict(list)
    read = collections.defaultdict(list)
    best = {(noun + "する"): (cost, "S") for (noun, kind), (cost, _) in words.items() if kind == SURU}
    for verb, entries in of.items():
        if wanted := TYPES.get(verb):
            entries = ([entry for entry in entries if entry[1] == wanted]
                       or [(cost, wanted, reading) for cost, _, reading in entries])
        best[verb] = min(entries)[:2]
        for cost, letter, reading in entries:
            for form in forms(verb, letter):
                written[form].append((cost, verb))
            for form in forms(reading, letter):
                read[form].append((cost, reading))
    out = {}
    for verb, (cost, letter) in best.items():
        kana = re.fullmatch("[ぁ-ゖー]+", verb)
        alike, margin = (read, -MUCH) if kana else (written, MUCH)
        out[verb] = letter, letter != "-" and not any(
            other != verb and other_cost + margin < cost
            for form in forms(verb, letter) for other_cost, other in alike.get(form, ()))
    return out


def read_dictionary(directory: Path):
    """(word, kind) -> (cost, reading), of the most common; and how verbs are
    conjugated."""
    names = {}
    for line in (directory / "mozc-pos.txt").read_text(encoding="utf-8").splitlines():
        number, _, name = line.partition(" ")
        names[number] = name.split(",")
    words: dict[tuple[str, int], tuple[int, str]] = {}
    verbs: dict[tuple[str, str, str], int] = {}
    with open(directory / "dictionary.tsv", encoding="utf-8") as lines:
        for line in lines:
            reading, word, cost, left, right = line.rstrip("\n").split("\t")
            kind = kind_of(word, names[left], names[right])
            if kind is None or len(word) > MAX_CHARS or not JAPANESE.fullmatch(word):
                continue
            entry = (int(cost), reading)
            if (word, kind) not in words or words[word, kind] > entry:
                words[word, kind] = entry
            if kind == VERB:
                verb = (word, reading, verb_type(word, reading, names[left][4]))
                verbs[verb] = min(verbs.get(verb, entry[0]), entry[0])
    # 非常に, すぐに
    for (word, kind), (cost, reading) in list(words.items()):
        if kind in (NA, ADVERB):
            words.setdefault((word + "に", ADVERB), (cost + 300, reading + "に"))
    return words, conjugations(verbs, words)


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
    words, conjugated = read_dictionary(Path(sys.argv[1]))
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
    verbs = set()  # (word, what it may be said as)
    for (one, other, part), weight in shared.items():
        cost, reading = words[other]
        if words[one][0] > MAX_KEY_COST or cost > MAX_COST or other[0] in LEFT_OUT:
            continue
        score = 1000 * weight / total[other, part] ** 0.25 - cost / 10
        for word, said, less in pairs(*one, part, *other):
            if part == "v":
                verbs.add((word, said))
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

    def letter(verb: str) -> str:
        kind = conjugated[verb][0]
        potential, without = POTENTIALS.get(kind, "  ")
        other = verb[:-1] + potential + "る"
        none = verb in NO_POTENTIAL or verb.endswith(("合わす", "合す", "あわす")) or other in found
        return without if none and verb not in POTENTIAL else kind

    with open(sys.argv[2], "wb") as out:
        for word, place, said in lines:
            out.write(word + f"\t{said}\t{place}".encode())
            verb = word.decode()
            if (verb, said) in verbs and verb in conjugated and said in conjugated:
                out.write(f"\t{letter(verb) if conjugated[verb][1] else '-'}{letter(said)}".encode())
            out.write(b"\n")
    print(f"{len(lines)} lines, {len({word for word, _, _ in lines})} words")


if __name__ == "__main__":
    main()
