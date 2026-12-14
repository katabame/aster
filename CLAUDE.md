# CLAUDE.md

Aster は Zenzai（zenz GPT-2 モデルを llama.cpp で実行）を使う日本語 IME です。Linux（Fcitx5 アドオン）と Windows（TSF テキストサービス）に対応しています。使い方は README.md を参照してください。

## ビルドとテスト（Linux）

```sh
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure   # aster-test（単体）と aster-fcitx-test（結合、モデルが必要）
./build/aster-cli -r kyouhaiitenkidesune      # 変換を手で試す
```

- モデルは `$ASTER_MODEL` で指定するか、`scripts/download-model.sh` で `~/.local/share/aster/` に取得します。
- `-DASTER_BUNDLED_LLAMA=ON` を付けると、固定版の llama.cpp（b9840）を FetchContent で取得して静的に組み込みます。llama.cpp は C++17 でビルドします（C++20 だと u8"" リテラルが通りません）。

## 構成

- `src/session.*`: 入力の状態遷移（キー処理、変換、予測、学習）。プラットフォームに依存しません。プラットフォーム側は `SessionHost`、変換は `Backend`（`src/request.h`）を通して呼びます。
- `src/engine.*`: Fcitx5 アダプタ（薄い層）。`src/localbackend.*` は同じプロセス内で変換する `Backend` です（`ConversionWorker` + `UserHistory`）。
- `src/zenz.*`: llama.cpp による変換（制約付きビームサーチ、予測、辞書語のスコア計算）。`src/dictionary.*`: Mozc 辞書の TSV（読み→語→コストの順にバイト順でソート済み）をメモリマップして二分探索します。
- `src/lattice.*`: Mozc 方式の変換（辞書の語のラティスと、品詞の接続コスト `mozc-connection.txt` による N-best）。`dictionary.tsv` の 4・5 列目（左右の品詞 ID）を使い、`mozc-connection.txt` と `mozc-pos.txt`（Mozc の `id.def`）は辞書と同じディレクトリから読みます。`ConversionWorker` が zenz の候補の順位付けに Mozc のコストを加え、部分変換の候補とモデルがないときの変換にも使います。
- `src/kanjireadings.*`: 単漢字の読み（`mozc-extras.tsv` の kanji）で、候補が読みを 1 字ずつ説明できるかを調べます（連濁・促音化・々、熟字訓は辞書の語で許す）。説明できない候補は順位を下げ、文節の区切りでは使いません（返還可 → へんかん を防ぐ）。
- `src/meanings.*`: 候補の意味（`meanings.tsv`: 語、意味、番号のタブ区切り。EJDict-hand と日本語 WordNet から作る）。日本語の語は `data/wiktionary-meanings.tsv`（同じ形式。ウィクショナリー日本語版のダンプから `scripts/build-wiktionary.py` で作ってリポジトリに入れる。CC BY-SA 4.0）を優先します。`SessionView::description` に入れ、Fcitx5 は auxDown、Windows は候補ウィンドウの下に出します。
- `src/shortcodes.*`: 絵文字コード（`:+1:`）。データ `data/emoji-shortcodes.tsv` は `scripts/build-shortcodes.py` で、Mozc の記号・顔文字・単漢字・異体字・誤読の `data/mozc-extras.tsv`（キー、文字列、順位、種類、注釈）は `scripts/build-mozc-extras.py` で作ってリポジトリに入れ、パッケージとインストーラに含めます。Session の補完（英単語・絵文字コード）は `completions_` にまとめています。
- `src/wordlist.*`: 英単語の補完（`english.txt`: 小文字の単語を頻度順に 1 行 1 語）。`scripts/download-model.sh` と `packaging/windows/build-data.py` が同じファイルを作ります（`meanings.tsv` も同様。片方を変えたらもう片方も変え、出力が一致することを確かめる）。
- `src/update.*`: 更新の確認（GitHub の releases/latest を Linux は curl コマンド、Windows は WinHTTP で取得。通知済みの版を記録して 1 版 1 回だけ通知）。Fcitx5 はエンジンのスレッド、Windows は `aster-server` が 1 時間ごとに確認します。
- `src/protocol.*`: Windows のパイプで使う、長さ付きフレームのメッセージ形式。
- `windows/`: Windows 版。
  - `tip/`: TSF の DLL（`aster.dll`、64bit と 32bit）。アプリごとにロードされ、モデルは持ちません。
  - `server.cpp`: `aster-server.exe`。ユーザーセッションごとに 1 つ動き、モデルと学習履歴を持ちます。
  - `pipebackend.*`: DLL 側の `Backend`。サーバーがなければ起動します。
  - パイプの DACL は本人・SYSTEM・AppContainer だけに開き、クライアント側はパイプの所有者を確認します。
- CMake のターゲット: `aster-input`（llama.cpp に依存しない部分）、`aster-core`（llama.cpp を使う部分）。`ASTER_TIP_ONLY=ON` にすると DLL だけをビルドします（32bit 用）。

## Windows

- MinGW でのクロスビルドと Wine でのテストができます。ただし Wine では TSF の登録が動かないので、TSF は GitHub Actions の Windows ジョブ（`aster-tip-test`）で確かめます。
- MinGW に足りない TSF の宣言は `windows/tsfcompat.h` で補っています。
- Windows のヘッダーは `small` などをマクロとして定義しているので、識別子に使わないでください。
- インストーラは `packaging/windows/build-installer.sh <version> <outdir>` で作ります（Git Bash、Inno Setup）。辞書データは `packaging/windows/build-data.py` が作ります。
- GUID（CLSID とプロファイル）は `windows/common.h` にあります。インストール済みの環境と合わなくなるので、変えないでください。

## リポジトリ

- SHA-256 オブジェクト形式のリポジトリなので、`actions/checkout` は使えません。CI では手動で `git init --object-format=sha256` してから fetch します（`.github/workflows/*.yml`）。
- CI（`ci.yml`）: Fedora 45 のコンテナと windows-latest。リリース（`release.yml`）: Fedora、Ubuntu、Arch のパッケージと、Windows のインストーラ。
- モデル（`*.gguf`）と `build*/` はコミットしないでください。モデルは CC-BY-SA-4.0、辞書は Mozc（IPAdic）由来です。Windows のインストーラだけが両方を同梱します。
- コミットメッセージは英語で書きます。ユーザーとのやり取りは日本語です。
