#!/usr/bin/env python3
"""Builds the files aster-cli --eval measures the conversion with.

    scripts/build-eval.py <outdir> [<aster-cli>]

The data is downloaded at pinned revisions and is not kept in the repository.

  mozc.tsv       Mozc's regression tests of its open-source dictionary (BSD).
                 Most are known to work in Mozc, so they favor the lattice.
  wikipedia.tsv  clauses of Japanese Wikipedia articles (CC BY-SA 4.0), read by
                 `aster-cli -R`: the readings have some mistakes, the same for
                 everything compared. Needs aster-cli (default: build/aster-cli).
  wikipedia-middle.tsv
                 clauses from the middle of sentences of the same articles, with
                 the text on either side (left<U+EE07>right in the context
                 column): for the right context (compare with
                 --no-right-context).
  ajimee.tsv     AJIMEE-Bench (CC BY-SA 3.0), from Wikipedia as well, checked by
                 hand. For the final check only: tune on the other two.
"""

import html
import json
import pathlib
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

MOZC = "777d74052f210f307ebab08d7ae052cdba36da19"  # as in download-model.sh
MOZC_URL = f"https://raw.githubusercontent.com/google/mozc/{MOZC}/src/data/dictionary_oss/evaluation.tsv"
AJIMEE = "401666cd56d1a570c2021798b64b6da4396bfd45"
AJIMEE_URL = f"https://raw.githubusercontent.com/azooKey/AJIMEE-Bench/{AJIMEE}/JWTD_v2/v1/evaluation_items.json"
WIKIPEDIA_URL = "https://ja.wikipedia.org/w/api.php"
REVISIONS = [
    112115101,  # プログラミング言語
    112021593,  # 音楽
    111816717,  # 哲学
    111539626,  # 映画
    111867950,  # 医学
    111968360,  # 地震
    108462219,  # 化学
    111201912,  # 経済学
    111697861,  # 写真
    112169371,  # 野球
    111943960,  # 将棋
    111944501,  # 新聞
    111894487,  # 旅行
    111845697,  # 海
    111990821,  # 料理
    111934373,  # 図書館
    112046810,  # 睡眠
    111596558,  # 労働
    111396018,  # 自動車
    111933078,  # 江戸時代
    112165931,  # 農業
    111111767,  # 法律
    112163911,  # 登山
    112055648,  # 銀行
    111717533,  # 政治
    111978025,  # 小説
    111561627,  # 植物
    111307020,  # 心理学
    110940892,  # 租税
    110508302,  # 温泉
    110884800,  # 時計
    111921511,  # 火山
    111579505,  # 会社
    112108086,  # 演劇
    110709376,  # 教育
    110412074,  # 橋
    110592772,  # 気象
    111211335,  # 建築
    111537276,  # 病院
    111223850,  # 結婚
    111705452,  # 船
    112067830,  # 茶道
    111763694,  # 電気
    111427464,  # 日本の鉄道史
    111423288,  # 祭
    111112501,  # 裁判
    111843337,  # イヌ
    112023812,  # 漫画
    111687979,  # サッカー
    110646803,  # 郵便
]
PER_ARTICLE = 25


def fetch(url: str) -> str:
    request = urllib.request.Request(url, headers={"User-Agent": "build-eval/1.0"})
    for attempt in range(6):
        try:
            with urllib.request.urlopen(request) as response:
                return response.read().decode("utf-8")
        except urllib.error.HTTPError as error:
            if error.code != 429 or attempt == 5:
                raise
            wait = error.headers.get("Retry-After", "")
            time.sleep(int(wait) if wait.isdigit() else 5 * 2**attempt)
    raise AssertionError


def hiragana(text: str) -> str:
    return "".join(chr(ord(c) - 0x60) if "ァ" <= c <= "ヶ" else c for c in text)


def write(path: pathlib.Path, rows: list[list[str]]) -> None:
    with open(path, "w", encoding="utf-8", newline="\n") as out:
        for row in rows:
            out.write("\t".join(row) + "\n")
    print(f"{path}: {len(rows)} items", file=sys.stderr)


def mozc() -> list[list[str]]:
    rows = []
    for line in fetch(MOZC_URL).splitlines():
        if line.startswith("#"):
            continue
        _, reading, _, command, argument, *_ = line.split("\t")
        if command == "Conversion Match":
            kind = "match"
        elif command == "Conversion Not Match":
            kind = "not-match"
        elif command == "Conversion Expected":
            kind = "expect"
        elif (m := re.fullmatch(r"Conversion Expected (\d+)", command)) and int(m[1]) < 10:
            kind = f"expect:{int(m[1]) + 1}"  # Mozc's counts from 0
        else:
            continue
        rows.append([kind, "", reading, argument])
    return rows


def ajimee() -> list[list[str]]:
    return [["expect", item["context_text"], hiragana(item["input"]), *item["expected_output"]]
            for item in json.loads(fetch(AJIMEE_URL))]


def paragraphs(revision: int) -> list[str]:
    query = urllib.parse.urlencode({"action": "parse", "oldid": revision, "prop": "text",
                                    "format": "json", "formatversion": 2})
    page = json.loads(fetch(f"{WIKIPEDIA_URL}?{query}"))["parse"]["text"]
    page = re.sub(r"<(style|script|sup|table|math)\b.*?</\1>", "", page, flags=re.S)
    found = re.findall(r"<p\b[^>]*>(.*?)</p>", page, flags=re.S)
    texts = [html.unescape(re.sub(r"<[^>]+>", "", p)).strip() for p in found]
    return [re.sub(r"（[^（）]*）", "", t) for t in texts if len(t) >= 60]


def wikipedia(cli: str) -> list[list[str]]:
    # Clauses in kana and kanji only: how digits, letters and rare symbols
    # were typed cannot be told.
    plain = re.compile(r"[ぁ-ゖァ-ヶー一-鿿々、・「」]+")
    clauses = []
    for revision in REVISIONS:
        time.sleep(1)  # the server limits how often it answers
        of_article = []
        for text in paragraphs(revision):
            position = 0
            for sentence in re.findall(r"[^。\n]+。?", text):
                body = sentence.rstrip("。")
                # Odd ones from the middle of the sentence, after their context.
                cut = body.find("、") + 1 if len(of_article) % 2 else 0
                clause = body[cut:]
                if 8 <= len(clause) <= 45 and plain.fullmatch(clause) and re.search("[一-鿿]", clause):
                    context = text[:position + cut][-40:].replace("\n", "").replace("\t", "")
                    of_article.append((context, clause))
                position += len(sentence)
        clauses += of_article[:PER_ARTICLE]
    read = subprocess.run([cli, "-U", "-R"], input="".join(c + "\n" for _, c in clauses),
                          capture_output=True, text=True, check=True).stdout.splitlines()
    rows = []
    for (context, clause), line in zip(clauses, read, strict=True):
        text, reading, _ = line.split("\t")
        assert text == clause
        if reading != "?" and not re.search("[一-鿿々]", reading):
            rows.append(["expect", context, hiragana(reading), clause])
    return rows


def read_aloud(cli: str, clauses: list[str]) -> list[str]:
    read = subprocess.run([cli, "-U", "-R"], input="".join(c + "\n" for c in clauses),
                          capture_output=True, text=True, check=True).stdout.splitlines()
    readings = []
    for clause, line in zip(clauses, read, strict=True):
        text, reading, _ = line.split("\t")
        assert text == clause
        readings.append(reading)
    return readings


def wikipedia_middle(cli: str) -> list[list[str]]:
    # The first clause of a sentence that has more after it, as wikipedia().
    plain = re.compile(r"[ぁ-ゖァ-ヶー一-鿿々・「」]+")
    found = []
    for revision in REVISIONS:
        time.sleep(1)
        of_article = []
        for text in paragraphs(revision):
            for sentence in re.finditer(r"[^。\n]+。?", text):
                for piece in list(re.finditer(r"[^、。]+", sentence.group(0)))[:-1]:
                    clause = piece.group(0)
                    if 6 <= len(clause) <= 30 and plain.fullmatch(clause) and re.search("[一-鿿]", clause):
                        start, end = sentence.start() + piece.start(), sentence.start() + piece.end()
                        clean = lambda s: s.replace("\n", "").replace("\t", "")
                        of_article.append((clean(text[:start])[-40:], clause, clean(text[end:])[:40]))
                        break
        found += of_article[:PER_ARTICLE]
    rows = []
    for (left, clause, right), reading in zip(found, read_aloud(cli, [c for _, c, _ in found])):
        if reading != "?" and not re.search("[一-鿿々]", reading):
            rows.append(["expect", left + "\uee07" + right, hiragana(reading), clause])
    return rows


def main() -> None:
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    outdir = pathlib.Path(sys.argv[1])
    outdir.mkdir(parents=True, exist_ok=True)
    write(outdir / "mozc.tsv", mozc())
    write(outdir / "ajimee.tsv", ajimee())
    cli = sys.argv[2] if len(sys.argv) > 2 else "build/aster-cli"
    write(outdir / "wikipedia.tsv", wikipedia(cli))
    write(outdir / "wikipedia-middle.tsv", wikipedia_middle(cli))


if __name__ == "__main__":
    main()
