#!/usr/bin/env python3
"""Builds data/postal-codes.tsv from Japan Post's postal code data.

    scripts/build-postal.py [<outdir>] [--csv utf_ken_all.csv]   (default: data)

Lines are "code<TAB>address<TAB>rank", sorted bytewise by code and then by
rank, like dictionary.tsv. Notes to the reader in the data (以下に掲載がない場合,
the parts of a town in parentheses) are left out. Japan Post updates the data
every month; run this again to take in new codes.
"""

import argparse
import csv
import io
import pathlib
import re
import sys
import urllib.request
import zipfile

URL = "https://www.post.japanpost.jp/service/search/zipcode/download/utf/zip/utf_ken_all.zip"


def download() -> bytes:
    print(f"downloading {URL}", file=sys.stderr)
    with urllib.request.urlopen(URL) as response:
        archive = zipfile.ZipFile(io.BytesIO(response.read()))
    return archive.read("utf_ken_all.csv")


def towns(town: str) -> list[str]:
    """The names of places in a town column ("": the city alone)."""
    floor = re.search("（([０-９]+階)）$", town)  # a code for each floor of a building
    town = re.sub("（.*）", "", town)
    if town == "以下に掲載がない場合" or re.search("の次に.*番地.*場合$", town):
        return [""]
    if len(town) > 2 and town.endswith("一円"):  # all of a village (but 一円 is a town too)
        return [""]
    names = []
    for name in re.split("、", town):
        name = re.sub("第?[０-９]+地割.*$", "", name)
        if name not in names:
            names.append(name)
    return [name + (floor[1] if floor else "") for name in names]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("outdir", nargs="?", default="data")
    parser.add_argument("--csv", help="the data, downloaded before")
    args = parser.parse_args()
    data = pathlib.Path(args.csv).read_bytes() if args.csv else download()

    addresses: dict[str, list[str]] = {}
    for row in csv.reader(io.StringIO(data.decode("utf-8"))):
        code, prefecture, city, town = row[2], row[6], row[7], row[8]
        if not re.fullmatch("[0-9]{7}", code):
            sys.exit(f"not a postal code: {row}")
        listed = addresses.setdefault(code, [])
        for name in towns(town):
            address = prefecture + city + name
            if address not in listed:
                listed.append(address)
    if len(addresses) < 100000:
        sys.exit(f"only {len(addresses)} codes: has the format changed?")

    out = pathlib.Path(args.outdir)
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "postal-codes.tsv", "w", encoding="utf-8", newline="\n") as f:
        for code in sorted(addresses):
            for rank, address in enumerate(addresses[code]):
                f.write(f"{code}\t{address}\t{rank}\n")
    (out / "postal-codes-LICENSE.txt").write_text(
        "postal-codes.tsv is built from the postal code data (utf_ken_all.csv) of\n"
        "Japan Post Co., Ltd.:\n"
        "https://www.post.japanpost.jp/service/search/zipcode/download/utf-zip.html\n\n"
        "Japan Post claims no copyright in the postal code data and lets anyone\n"
        "distribute it (郵便番号データに限っては日本郵便株式会社は著作権を主張しません。\n"
        "自由に配布していただいて結構です。).\n",
        encoding="utf-8",
        newline="\n",
    )
    print(f"postal-codes.tsv: {len(addresses)} codes", file=sys.stderr)


if __name__ == "__main__":
    main()
