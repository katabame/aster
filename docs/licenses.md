# データの出典とライセンス

[← README に戻る](../README.md)

Aster のソースコードは [MIT License](../LICENSE) です。モデルとデータには、それぞれのライセンスがあります。

## 取得するデータ

Linux のパッケージには同梱せず、`aster-download-model` で取得します。Windows のインストーラには入っています（言語モデルと翻訳のモデルだけは、どちらでも使う人が取得します）。

| データ | 出典 | ライセンス |
|---|---|---|
| モデル | Miwa-Keita/zenz-v3.2-small-gguf（無改変） | CC-BY-SA-4.0 |
| 単語辞書（`dictionary.tsv`） | Mozc のオープンソース辞書（IPAdic ベース。手動追加語の `dictionary_manual` を含む） | `dictionary-LICENSE.txt` |
| 品詞の接続コスト（`mozc-connection.txt`）と一覧（`mozc-pos.txt`） | Mozc の `connection_single_column.txt` と `id.def`（無改変） | 同上 |
| 英単語（`english.txt`） | [wikipedia-word-frequency](https://github.com/IlyaSemenov/wikipedia-word-frequency)（英語版 Wikipedia の単語頻度） | MIT（`english-LICENSE.txt`） |
| 意味（`meanings.tsv`）: 英単語 | [EJDict-hand](https://github.com/kujirahand/EJDict) | パブリックドメイン（`ejdict-LICENSE.txt`） |
| 意味: 日本語 | 下の `wiktionary-meanings.tsv` | CC BY-SA 4.0 |
| 意味: ウィクショナリーにない語 | [日本語 WordNet](https://github.com/bond-lab/wnja) 1.1（NICT） | `wordnet-LICENSE.txt` |
| 固有名詞（`names.tsv`） | [Wikipedia 日本語版](https://ja.wikipedia.org/)の見出しと読み。[jawiki-kana-kanji-dict](https://github.com/tokuhirom/jawiki-kana-kanji-dict)（2027 年 1 月 1 日版）の SKK 辞書から | CC BY-SA 4.0（`names-LICENSE.txt`） |
| 言語モデル（`llm-jp-3-150m.gguf`。`--only language-model` のときだけ取得します） | 国立情報学研究所 大規模言語モデル研究開発センターの [llm-jp-3-150m](https://huggingface.co/llm-jp/llm-jp-3-150m)。Aster のために、日本語の候補に出る語彙だけを残し（99,574 → 56,805）、GGUF の Q8_0（埋め込みの表は Q4_K）に変換したもの（`scripts/build-language-model.py`） | Apache-2.0（`language-model-LICENSE.txt`） |
| 翻訳のモデル（`cat-translate-0.8b.gguf`。`--only translate` のときだけ取得します） | サイバーエージェントの [CAT-Translate-0.8b](https://huggingface.co/cyberagent/CAT-Translate-0.8b)（sarashina2.2-0.5b を元にしたもの）を、[mmnga-o](https://huggingface.co/mmnga-o/CAT-Translate-0.8b-gguf) が GGUF の Q4_K_M に変換したもの（無改変） | MIT（`cat-translate-LICENSE.txt`） |
| 翻訳のモデル（`plamo-3-translate-0.8b.gguf`、`plamo-3-translate-2b.gguf`。`--only plamo`、`--only plamo-2b` のときだけ、同意を尋ねてから取得します） | 株式会社 Preferred Networks の [PLaMo 3 Translate 0.8B](https://huggingface.co/pfnet/plamo-3-translate-0.8b-GGUF) と [2B](https://huggingface.co/pfnet/plamo-3-translate-2b-GGUF)（GGUF の Q4_K_M。無改変）。Built with PLaMo | [PLaMo コミュニティライセンス](https://plamo.preferredai.jp/info/plamo-community-license-ja)（`plamo-LICENSE.txt`）。個人の私的な利用と非商用の利用は無料。仕事で使うには[登録](https://forms.gle/mTL8tBLrMYXKNZD56)が必要 |

日本語 WordNet の説明は、英語版 WordNet の定義の翻訳なので、表現が硬いことがあります。

## リポジトリに含むデータ

`data/` にあり、パッケージとインストーラにも入っています。ライセンスは、それぞれの `-LICENSE.txt` にあります。作り直すためのスクリプトは `scripts/` にあります。

| ファイル | 出典 | ライセンス | スクリプト |
|---|---|---|---|
| `mozc-extras.tsv`（記号・顔文字・単漢字・異体字・誤読・絵文字） | Mozc | `mozc-extras-LICENSE.txt` | `build-mozc-extras.py` |
| `postal-codes.tsv`（郵便番号の住所）、`towns.tsv`（町名の読み） | [日本郵便の郵便番号データ](https://www.post.japanpost.jp/service/search/zipcode/download/utf-zip.html)（2026 年 12 月 28 日更新分） | 日本郵便は著作権を主張せず、自由に配布できるとしています | `build-postal.py` |
| `romaji-azik.tsv`（AZIK のローマ字表） | [toriwasa/azik-roman-table](https://github.com/toriwasa/azik-roman-table)（AZIK の公式の配布物ではありません） | CC0 1.0 | `build-azik.py` |
| `kanji-parts.tsv`（漢字の部品） | [EDRDG](https://www.edrdg.org/) の [KRADFILE](https://www.edrdg.org/krad/kradinf.html) と [KANJIDIC](https://www.edrdg.org/wiki/index.php/KANJIDIC_Project) | CC BY-SA 4.0 | `build-kanji-parts.py` |
| `strokes.tsv`（漢字の書き方。手書きで探すため） | [KanjiVG](https://kanjivg.tagaini.net/)（2026 年 7 月 14 日版。Ulrich Apel） | CC BY-SA 3.0 | `build-strokes.py` |
| `translations.tsv`（英訳） | EJDict-hand | パブリックドメイン | `build-translations.py` |
| `synonyms.tsv`（言い換え） | [日本語 WordNet](https://github.com/bond-lab/wnja) 1.1（NICT）。語の選び方と順序に、Mozc の辞書の品詞とコストを使っています | `synonyms-LICENSE.txt` | `build-synonyms.py` |
| `emoji-shortcodes.tsv`（絵文字コード） | [iamcal/emoji-data](https://github.com/iamcal/emoji-data)（Slack と同じコード）と、GitHub の [gemoji](https://github.com/github/gemoji) の別名、[emojibase-data](https://github.com/milesj/emojibase) の JoyPixels（Discord と同じコード）・emojibase・CLDR のコード。どれにもない絵文字は、Unicode の [emoji-test.txt](https://www.unicode.org/Public/18.0.0/emoji/emoji-test.txt) の英語名から | MIT、[Unicode License v3](https://www.unicode.org/license.txt) | `build-shortcodes.py` |
| `wiktionary-meanings.tsv`（日本語の意味） | [ウィクショナリー日本語版](https://ja.wiktionary.org/)（2026 年 12 月 1 日のダンプ） | CC BY-SA 4.0 | `build-wiktionary.py` |

`notation.tsv`（表記の組）、`latin-names.tsv`（英字で書く名前）、`english-names.tsv`（英語の名前）、`chords-standard.tsv`（同時押しの表）、`usage-notes.tsv`（使い分けの説明）、`corrections.tsv`（覚え間違い）は、Aster のために手で書いたものです。

## 組み込んだライブラリ

バックアップと共有の暗号化に、[Monocypher](https://monocypher.org/) 4.0.3（BSD 2-Clause と CC0 1.0 のどちらか。無改変）を使っています。ソースは `third_party/monocypher/` にあり、ライセンス表記は `/usr/share/aster/monocypher-LICENSE.txt` にも入ります。

Word などの文書（ZIP）を読むのに、[zlib](https://zlib.net/) 1.3.1 に付属の puff 2.3（zlib License。無改変）を使っています。ソースは `third_party/puff/` にあり、ライセンス表記は `/usr/share/aster/zlib-LICENSE.txt` にも入ります。

## ブラウザーで試すページ

[ページ](https://aster.kataba.me/try/)が読み込むのは、変換モデル（変更していません）、`mozc-extras.tsv`、`emoji-shortcodes.tsv` と、WebAssembly にした Aster・llama.cpp・Monocypher・Emscripten の実行時ライブラリ（どれも MIT、BSD 2-Clause など）です。ライセンス表記は、ページの「含まれるソフトウェアのライセンス」にあります。

## Linux のパッケージ

Aster 専用の llama.cpp（MIT）が入っています。ライセンス表記は `/usr/share/aster/llama.cpp-LICENSE.txt` にあります。

## Windows のインストーラ

上のデータのほかに、それぞれのライセンス表記と、静的に組み込んだ llama.cpp（MIT）と Monocypher、Vulkan と SPIR-V のヘッダーのライセンスは、`licenses\` に入っています。
