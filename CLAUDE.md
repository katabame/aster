# CLAUDE.md

Aster は Zenzai（zenz GPT-2 モデルを llama.cpp で実行）を使う日本語 IME です。Linux（Fcitx5 アドオン）と Windows（TSF テキストサービス）に対応しています。使い方は README.md と `docs/` を参照してください。README.md は入口（できること、インストール、基本の使い方）だけにし、くわしい説明は `docs/` に書きます（`keys`: キー、`input`: 入力方式、`conversion`: 変換と候補、`dictionary`: 辞書と学習、`settings`: すべての設定、`development`: ビルドと仕組み、`licenses`: データの出典）。どちらもパッケージとインストーラに入ります（`docs/` に足した `.md` は自動で入る。画像などを足すときは、`packaging/arch/PKGBUILD` が `*.md` だけを入れるので直す）。文書は見出しへのリンク（`settings.md#gpu` など）で互いにつながっているので、見出しを変えたら、それを指すリンクも直します。

## ビルドとテスト（Linux）

```sh
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure   # aster-test（単体）と aster-fcitx-test（結合、モデルが必要）
./build/aster-cli -r kyouhaiitenkidesune      # 変換を手で試す
sudo cmake --install build && fcitx5 -rd      # 手元の Fcitx5 で使う（prefix は /usr）
```

- モデルと辞書などのデータは `scripts/download-model.sh`（インストール後は `aster-download-model`）で `~/.local/share/aster/` に取得します。モデルは `$ASTER_MODEL` でも指定できます。
- `aster-fcitx-test` の環境ではユーザーの設定ファイルを読まないので、設定を変えて試すときは `setConfig`（`RawConfig`）で渡します（`src/fcitxtest.cpp`）。
- `aster-fcitx-test` の変換結果は、モデルと、それまでの手順で確定した文字列（左文脈と学習）で変わります。手順やモデルを変えたら、`ASTER_MODEL` で v3.1 と v3.2 の両方を試します。モデルの順位を確かめるのでない手順では、期待値を表示中の候補から取ります。
- `aster-fcitx-test` は Wayland のフロントエンドを通らないので、`FcitxHost::onWayland()` が真のときの処理（Chrome での削除など）は確かめられません。変えたときは、実際の Chrome で、入力欄の前後に文字がある状態でも試します（削除の範囲の誤りは、後ろに文字がないと見えない。選択に働く機能は、選択の前後にも文字を置く）。ユーザーの環境に触れないよう、headless の Wayland コンポジタ（sway など）を専用の `HOME`・`XDG_*`・D-Bus で動かし、`FCITX_ADDON_DIRS=<リポジトリ>/build/addon-lib:/usr/lib64/fcitx5` でビルドしたアドオンを読ませます（付け忘れると、インストール済みのものを試すことになる。`/proc/<pid>/maps` で確かめる）。sway では、同じウィンドウの 2 つ目の欄に移ると `surrounding_text` が届かなくなる（sway の側の問題）ので、欄ごとに動かし直すか、別のコンポジタで試します。
- Session の設定は組み合わせで壊れやすいので、状態やキーの処理を変えたら、別の設定（ライブ変換、かな入力、親指シフト、`AutoCloseBrackets`、`PredictNext`、`CheckHomophones`、`SpaceAroundAlnum`、`AlnumWidth`）と、取り消し・再変換の後でも確かめます。0.17.1 では、設定とキーをランダムに選び、カーソルの前後の文字を持つ偽の `SessionHost` で「表示どおりに確定する」「取り消すと元に戻る」などを調べて 9 件見つけました（リポジトリには入れていない）。`Session` は `SessionConfig` を参照で持つので、テストでは設定を Session より長く残します。
- メモリとスレッドの検査は `scripts/sanitize.sh <llama.cpp のソース>`（`libasan`、`libubsan`、`libtsan` が必要。llama.cpp はヘッダーだけを使い、リンクしない）。CI の Sanitizers ジョブでも毎回実行します。対象は `aster-test` だけで、`src/engine.cpp` は含みません。
- Fcitx5 のアドオンは `build/addon-lib/aster.so` にできます（`build/aster.so` があれば、以前のビルドの残りです）。
- `aster-cli` の主なオプション: `-l N`（先頭 N 文字だけの部分変換）、`-M`（Mozc 方式の変換だけ。区切りとコストを表示）、`-L`（Mozc 方式を使わない）、`-X`（単漢字の読みでの照合をしない）、`-T`（打ち間違いの補正とコスト）、`--gpu`（GPU で動かす）、`-R`（文字列の読み）、`--check-update`。変換の変更は `-L` などで前後を比べて確かめます。
- `aster-cli --segments <TSV>` は、評価文の正解を文節に分けて表示します（`--notation 表記` を付けると、書き換えた文も）。`src/segments.*` や `data/notation.tsv` を変えたら、`mozc.tsv` と `wikipedia.tsv` で前後を比べます。
- 変換の精度は `scripts/build-eval.py <出力先>` で評価データを作り、`aster-cli -U --eval <TSV>` で測ります。順位付けの重み（`Ranking`、`src/worker.h`）は `--rank 名前=値` で試せます。調整には `mozc.tsv` と `wikipedia.tsv` を使い、`ajimee.tsv`（AJIMEE-Bench）は最後の確認だけに使います。2026-12-17 の値（zenz-v3.2-small）は、AJIMEE 174/200、Mozc 471/538、Wikipedia 850/1218 です。
- 精度を測るときの注意: 時間を比べるなら `-DCMAKE_BUILD_TYPE=Release` でビルドし（手元の `build/` は最適化なし）、1 つずつ実行します（並列に走らせるとスレッドを取り合い、数倍遅くなる）。`wikipedia.tsv` は正解の表記が 1 つだけで、読みも自動で付けたものなので、正解率の絶対値ではなく前後の差を見ます。試して効果がなかったもの: ビーム幅を 12 に広げる（BOS の修正前の測定）、探索の途中で単漢字の読みと照合する、Mozc 方式の上位をいつも zenz で採点する（時間だけ約 35% 増える）。変換の時間の 93% は `llama_decode` なので、ほかの部分を速くしても効きません。1 位より対数確率で 6 以上低いビームを打ち切ると時間は約 3 割減りますが、AJIMEE が 174 → 173 に下がったので見送りました（Mozc 471、Wikipedia 850 → 851、文の途中 1,051 → 1,052）。
- `-DASTER_BUNDLED_LLAMA=ON` を付けると、固定版の llama.cpp（b9840）を FetchContent で取得して静的に組み込みます。llama.cpp は C++17 でビルドします（C++20 だと u8"" リテラルが通りません）。

## 構成

- `src/session.*`: 入力の状態遷移（キー処理、変換、予測、学習）。プラットフォームに依存しません。プラットフォーム側は `SessionHost`、変換は `Backend`（`src/request.h`）を通して呼びます。ライブ変換（設定 `LiveConversion`）は、入力が変わるたびに読み全体の変換を求め（`requestLive`）、届いてから予測を求めます（`Backend` は最新の要求だけを処理するため）。Enter は変換が届くまで待ってから確定します（`waitForLive`）。
- `src/engine.*`: Fcitx5 アダプタ（薄い層）。`src/localbackend.*` は同じプロセス内で変換する `Backend` です（`ConversionWorker` + `UserHistory`）。
- `src/composer.*`・`src/romaji.*`・`src/kana.*`: 入力中の文字列（かなと未確定のローマ字）、ローマ字 → かな、かなの変換と候補が読みに合うかの照合（`alignsWithReading`）。`src/extras.*`: `mozc-extras.tsv` の記号・顔文字・単漢字・異体字・誤読の候補。
- `src/zenz.*`: llama.cpp による変換（制約付きビームサーチ、予測、辞書語のスコア計算）。出力の終わりは EOS だけでなく EOG のトークンすべてで数えます（zenz-v3 はトークン 3 で終える。EOS だけだと辞書語のスコアが大きく下がる）。プロンプトに BOS を付けてはいけません（zenz は BOS なしで学習していて、BOS の番号は `[PAD]`。付けると精度が大きく下がる）。モデルのファイル名は `kModelFileNames`（v3.2 がなければ、0.12 以前の v3.1 を使う）。`src/dictionary.*`: Mozc 辞書の TSV（`読み<TAB>語<TAB>コスト<TAB>左品詞ID<TAB>右品詞ID`。読み、コストの順にバイト順でソート済み。4 列目以降は `Entry::extra`）をメモリマップして二分探索します。同じ形式・並びの TSV（`meanings.tsv`、`mozc-extras.tsv` など）にも使います。
- `src/worker.*`: `ConversionWorker`。別スレッドで変換し、最新の要求だけを処理します。変換は zenz の候補、Mozc 方式の候補、読みが一致する辞書語を zenz の確率（と Mozc のコスト）で並べます。Mozc のコストは上位 300 経路から引き（`latticePaths`）、zenz で採点するのは、zenz が Mozc 方式の 1 位を出さなかったときの上位 4 経路だけです（`scoredPaths`。部分変換では、zenz が出していないものをいつも採点する）。部分変換は読み全体を変換してから区切ります。
- `src/lattice.*`: Mozc 方式の変換（辞書の語のラティスと、品詞の接続コスト `mozc-connection.txt` による N-best）。`dictionary.tsv` の 4・5 列目（左右の品詞 ID）を使い、`mozc-connection.txt` と `mozc-pos.txt`（Mozc の `id.def`）は辞書と同じディレクトリから読みます。`ConversionWorker` が zenz の候補の順位付けに Mozc のコストを加え、部分変換の候補とモデルがないときの変換にも使います。
- `src/kanjireadings.*`: 単漢字の読み（`mozc-extras.tsv` の kanji）で、候補が読みを 1 字ずつ説明できるかを調べます（連濁・促音化・々、熟字訓は辞書の語で許す）。説明できない候補は順位を下げ、文節の区切りでは使いません（返還可 → へんかん を防ぐ）。
- `src/kanjiparts.*`: 部品の名前で漢字を探す（設定 `EnableKanjiParts`。データ `data/kanji-parts.tsv`）。読み全体が部品の名前に分かれ、部首の名前を 1 つ以上含むときだけ働きます。部首の名前を足すときは、`mozc.tsv` と `wikipedia.tsv` の読みで誤って働かないことを確かめます（しんにゅう、しょうへん などは普通の語と重なるので外した）。
- 英訳の候補（設定 `EnableTranslations`）: `data/translations.tsv` を、読みではなく上位の候補で引きます（`Session::translationsOf`）。
- ローマ字の候補（設定 `EnableRomaji`）: `src/hepburn.*`。長音を省く形は旅券の規則（b・m・p の前は m）、長音符号の形は 2025 年の内閣告示「ローマ字のつづり方」です。`verbatim_` と `computed_` に入れるので、幅の設定を受けず、学習しません。
- ふりがな（`KeyAction::Furigana`、設定 `FuriganaStyle`）: `src/furigana.*`。Session が `RequestKind::Segments` で文節の読みを求め、かなの部分を読みと照らして漢字の部分に割り当てます。学習するのは元の候補です。
- 確定した後の候補と指摘（設定 `PredictNext`、`CheckHomophones`。既定で無効）: Session の側は `src/aftercommit.cpp`、同音語の照合は `src/homophones.*`、変換の側は `ConversionWorker::next`・`review`（`RequestKind::Next`・`Review`）。出している間だけ `wantsKey` が Tab と `FixCommit` を受け取り、ほかのキーは消すだけでアプリに渡します。Tab で選んだ後に矢印などを押すと、確定してからそのキーをアプリに渡します。カーソルの移動は、Windows では `ITfTextEditSink`、Fcitx5 では `InputContextSurroundingTextUpdated` で知ります。どちらも `UseContext` が必要です。結果は遅れて届くので、出す前に、カーソルの左が確定した文字列のままかを調べます（`stillAfterCommit`。指摘は、つなげて見た語の全体を照合する）。Fcitx5 は、アプリが最後に教えた文字列をキーのたびに渡し直します。Chrome は確定しただけでは教えないので、`FcitxHost::expect` が、ほかの内容が届くまで、確定や削除の結果を覚えておきます。Chrome 159 は、最後に教えたときに変換中だった文字列の長さを削除の範囲に足すので、Wayland では 1 文字を表示・確定してから消します（`askToTell`）。選択も一緒に消すので、Wayland の再変換では選択を消さず、変換中の文字列に置き換えさせます（`deleteSelection`）。新しく選んだ入力欄では何も教えないことがあり、そこでは直すキーを案内しません（`SessionHost::canReplace`）。しきい値（続きの予測は全体の確率 0.2 以上、指摘は差 0.5）は評価で決めました。指摘の誤りは、正しい文の 3,485 か所で 0.49% でした。変えるときは測り直し、1% 未満に保ちます。
- 文字を選択しているときのキー: `Session::selectedWord`（`AddWord`。日本語だけ、40 文字まで）、`reconvertible`（`Reconvert`。ローマ字だけの選択は、全体がかなになるときだけ `convertAgain` で変換する）、`selectedText`（`FixCommit`）。`wantsKey` は、働くときだけキーを受け取ります。Windows の `selectedText` は 1,000 文字まで読みます。
- 文章の見直し（`FixCommit`）: Session の側は `src/proofread.cpp`（状態は `proof_`）、変換の側は `ConversionWorker::proofread`（`RequestKind::Proofread`。`kana` は書かれた文そのもの、答えは `candidates` に直す語、`learned` に位置と長さ）。1 文ずつ尋ね、最後に選択を 1 回の `commit` で置き換えます。出している間は選択が残っているので、文字のキーをアプリに渡すと選択した文章が消えます。そのため文字のキーは何もせずに受け取ります（同時押しと親指シフトの処理も通さない）。候補は `homophonesOf`（`src/homophones.*`）で、両方がよく使う語（コスト 7000 未満）のものだけに絞り、対数確率の差が 2 以上なら出します。この値での誤りは、調べた箇所あたり Wikipedia 0.50%、Mozc 0.96%、AJIMEE 0.64%（文あたり 3.1%、1.3%、2.5%）で、同音語に替えた文の 75〜84% で見つけます。変えるときは測り直し、1% 未満に保ちます。モデルのほかに、`dictionary.tsv` の品詞 ID と `mozc-connection.txt` が必要です。
- 辞書登録の提案（設定 `SuggestWords`、既定で無効）: `src/wordsuggest.*`（`compoundOf` が名詞の組かを調べ、`WordCounts` が数える）。`RequestKind::Suggest` は確定のたびに送り、ほかの要求を取り消しません（`ConversionWorker` に別の列がある）。回数の `word-counts.tsv` は `history.tsv` と同じ場所にあり、共有とバックアップには入れず、学習の全消去で消します。
- 数字と英字の書き方（設定 `AlnumWidth`、`SpaceAroundAlnum`）: `Session::styled` と `shown` で表示も確定も同じ形にし、`candidates_` と学習は元のままにします。確定済みの文字との間の空白は `afterCaret` が確定のときだけ付けます（Windows では変換中の文字列が `textBeforeCaret` に入るので、`surroundingText` で調べる）。ユーザー辞書の語かどうかは Session には分からないので、その語にも効きます。
- かっこの自動補完（設定 `AutoCloseBrackets`）: `Session::closeBracket`。中の言葉と続けて打った閉じかっこ（`きょう」`）は、`commitText` が `closedBrackets` で数え、確定せずに飛び越えます。取り消しと再変換の後は、入力中の文字列が自分の閉じかっこを持つので飛び越えません（`ownBracket_`）。カーソルの移動は `SessionHost::commitAround` と `moveRight`（Fcitx5 は `commitStringWithCursor`、対応しないアプリでは ← キーを転送。Windows は選択範囲を置く）。`(` で始まる式は、`=` を打ったときに `Session::takeBackBrackets` が `()` をアプリから消して（`SessionHost::deleteAround`）入力中の文字列に戻します。前後の文字を教えないアプリでは、答えだけを候補に出します。
- 登録した語の編集: `KeyAction::AddWord` を続けて 2 回押すと `SessionHost::editWord`。Linux は `aster-settings --edit-word` に標準入力で（引数はほかのユーザーから見えるため）、Windows は `aster-settings.exe --edit-word` に 16 進の引数で渡します。
- `linux/settings/`: Linux の設定画面 `aster-settings`（Qt 6 Widgets。`-DASTER_BUILD_SETTINGS=ON`。0.18.0 までは別のパッケージ `fcitx5-aster-settings` だったので、今のパッケージがそれを置き換える）。`fcitx5-configtool` にあるものは足しません。`history.tsv` は書かずに `HistoryChanges::leave` を使い、`Notation` は `aster.conf` の 1 行だけを書き換えて（`conf.*`）D-Bus の `ReloadAddonConfig` で読み直させます。テストは `aster-settings-test`（`QT_QPA_PLATFORM=offscreen`。引数のディレクトリに画像を保存する）。Qt がない環境では、Fedora のコンテナに `qt6-qtbase-devel` を入れ、`-DASTER_TIP_ONLY=ON -DASTER_BUILD_FCITX=OFF -DASTER_BUILD_SETTINGS=ON` で設定画面だけをビルドできます。
- 設定画面の「データ」: `linux/settings/datapage.*` が `aster-download-model` を別のプロセスグループで動かします（止めるときはグループごと）。一覧と版は `--versions` の出力（名前、版、ファイル）と `data-version.txt` を比べます。スクリプトは作業用のディレクトリに取得してから置き換えます。Fcitx5 側は、ファイルの更新日時とサイズから作る `ZenzOptions::stamp` が変わると読み直します。
- GPU（設定 `UseGpu`）: `Zenz::loadOnGpu` が GPU で読み込み、「にほんご」が「日本語」になることを確かめ、だめなら CPU で読み込み直します。Windows の Vulkan は CMake の `ASTER_VULKAN`（既定で無効。CI とインストーラの 64bit のビルドでは有効）で組み込みます。必要なヘッダーと `glslc` は、Vulkan SDK を使わず、`packaging/windows/get-vulkan.sh` が版と SHA-256 を固定して `.cache/vulkan` に取得します（シェーダーは `glslc-cached.cpp` が結果を `.cache/vulkan-shaders` に残して再利用する。`glslc` は MSYS2 のパッケージのもの。古い版が配布元から消えて取得できなくなったら、版を上げる）。`vulkan-1.lib` は `build.ps1` が `vulkan-1.def` から作ります。この一覧は llama.cpp が直接リンクする関数だけなので、llama.cpp の版を上げてリンクに失敗したら足します。`UseGpu` が無効なら `GGML_DISABLE_VULKAN` を設定するので、Vulkan もドライバーも読み込みません。使うかどうかはプロセスで一度しか決められないので、設定が変わると `aster-server` は終了し、DLL が起動し直します。`src/gpustate.*` の小さなファイル（`%LOCALAPPDATA%\Aster\gpu-state.txt`）に「試行中」「GPU」「CPU と理由」を残し、試行中のまま残っているか、GPU を使っている間に落ちた記録があれば、次は CPU で動かします（`UseGpu` を無効にすると消す）。設定画面はこのファイルを表示します。
- `src/meanings.*`: 候補の意味（`meanings.tsv`: 語、意味、番号のタブ区切り。EJDict-hand と日本語 WordNet から作る）。日本語の語は `data/wiktionary-meanings.tsv`（同じ形式。ウィクショナリー日本語版のダンプから `scripts/build-wiktionary.py` で作ってリポジトリに入れる。CC BY-SA 4.0）を優先します。`SessionView::description` に入れ、Fcitx5 は auxDown、Windows は候補ウィンドウの下に出します。
- ローマ字表: `RomajiTable`（`src/romaji.*`）。標準の表はコードに、AZIK は `data/romaji-azik.tsv`（`scripts/build-azik.py` で作る。CC0 の表が元）にあります。ファイルは Mozc のローマ字テーブルと同じ形式で、母音が 5 つそろっていれば単独の表、そうでなければ標準の表への追加です（単独の表では、子音の重ね打ち → っ などの暗黙の規則を使わない）。`SessionConfig::romajiTable` が空でないときは、同時押しとキーのずれの補正を使いません。
- `src/kanalayout.*`: JIS かな入力（設定 `KanaInput`）。`Key::code`（evdev の番号。Fcitx5 は XKB のコード − 8、Windows はスキャンコードから作る）でかなを決めます。番号が 0（不明）のときだけ文字から推測します。Fcitx5 の `keyEvent.key()` は、文字を出すキー（`#` や `E`）から Shift を落とすので、Shift は `rawKey()` で調べます。テンキーは範囲外の番号にして、数字の入力と候補の選択に使います。
- `src/shortcodes.*`: 絵文字コード（`:+1:`）。データ `data/emoji-shortcodes.tsv` は `scripts/build-shortcodes.py` で、Mozc の記号・顔文字・単漢字・異体字・誤読の `data/mozc-extras.tsv`（キー、文字列、順位、種類、注釈）は `scripts/build-mozc-extras.py` で作ってリポジトリに入れ、パッケージとインストーラに含めます。Session の補完（英単語・絵文字コード）は `completions_` にまとめています。
- `src/keyshift.*`: キーのずれの補正（手が 1 キー横にずれた入力 `lupijs` → きょうは）。Session が打ったキーを `typed_` に記録し、変換を始めるときに、入力どおりの読みがローマ字にならず、左右の一方だけが読みになるなら置き換えます。
- `src/latin.*`: 英単語のつづりと読みの大まかな照合（子音の並びを比べる。大文字の語はアルファベットの名前でも読む）。モデルが文脈から写した語（へんこう → Linux）を `alignsWithReading`（`src/kana.cpp`）で除きます。数字は数の読みのときだけ使えます（`isNumberReading`）。
- `src/chord.*`: 同時押し入力（設定 `ChordInput`）。Session は押したローマ字のキーを `Chord` に集め、そのどれかが離されたら、集めたキーを子音・母音の順のつづり（`chordRomaji`）にして通常のキーとして流します。キーを離したイベントは Fcitx5 が `keyEvent` の release、Windows が `OnKeyUp` から `Session::releaseKey` に渡します。
- `src/inflection.*`: ユーザー辞書の動詞と形容詞の活用形（品詞の名前は Mozc と同じ）。`UserDictionary::inSentence` が Mozc の `id.def` の品詞を付けて返し、`LatticeConverter` などが使います。
- `src/dictionaries.*`: 用途別の辞書（ユーザー辞書と同じ場所の `dictionaries/`。設定 `AppDictionaries`）。ユーザー辞書の次に足した 1 つの `UserDictionary` をアプリの組み合わせごとに作ります。アプリは `ConversionRequest::program`（Session が `SessionHost::program` から入れる。パイプには流さず、Windows のサーバーはパイプの相手のプロセスから求める）で決めます。辞書への登録と共有は、ユーザー辞書だけが対象です。
- `src/userdictionary.*`: ユーザー辞書（`user-dictionary.tsv`。Mozc の書き出しと同じ形式、UTF-16 も可）。`LocalBackend` が更新日時を見て読み直し、読みが一致する語を `ConversionResult::candidates` の先頭に入れます（`learned` は学習した候補だけ。Ctrl+Delete で消せるものと区別するため）。文の途中の語は `LatticeConverter` に低いコストで加え、最良の経路に入れば `preferUserWord` で先頭にします。
- `src/computed.*`: 計算して出す候補（日付・時刻、`=` で終わる式、数字の書き方、郵便番号の読み取り、相対の日付、和暦と西暦、単位の換算）。時刻は `SessionHost::now` から渡します。`Session::insertComputed` が、読み全体の変換のときだけ、きょう などの日付は 4 番目、ほか（相対の日付を含む）は 2 番目から入れます（きょう のように候補の多い読みでは、後ろに足すと見つからないため）。`computed_` に入れた候補は学習しません。
- 確定の取り消し（`Session::undoCommit`）: 確定のたびに、文字列・読み・候補を `undo_` に残します（パスワード欄を除く）。次のキーとフォーカスの移動で忘れ、カーソルの左が確定した文字列と一致するときだけ（`SessionHost::textBeforeCaret`）キーを受け取ります。分けて確定したときは `committed_` にためて、全体を変換し直します。変換中の状態（`corrected_`、`templates_` など）を Session に足したら、`Undo` にも足します（取り消した後と、確定の直後の辞書登録で使うため）。
- 文節ごとの変換: `src/segments.*` が、変換結果と読みを辞書の語でそろえ（`alignWords`）、Mozc の品詞で文節にまとめます（`findSegments`）。Session は ←/→ で `RequestKind::Segments`（`kana` は 読み + U+EE01 + 文字列。結果は `candidates` に文字列、`learned` に読み）を求め、0.15 より前のサーバーの答え（`kind` が違う）なら入力に戻ります。文節の候補は通常の `Conversion` で、前の文節を左文脈、後ろを右文脈にして求めます。変換の対象は `kana.substr(0, convLength_)` ではなく `converted()` で取ります（文節の途中から始まることがあるため）。文節ごとの状態は `Converting` に保存し、`Undo::state` にも入れます。文全体と選び直した文節を続けて学習するので、`RecentRequests`（`src/localbackend.h`。サーバーも `Client` ごとに持つ）が最新の 16 件の要求から左文脈を探します。
- `src/notation.*`: 表記の好み（設定 `Notation`。選べる組は `data/notation.tsv`）。`ConversionWorker::applyNotation` が、候補を並べた後に `alignWords` の語の単位で書き換え、元の表記を次に残します。品詞が組と合い、書き換えた語が辞書にあるときだけ変えます（出来事 を でき事 にしないため）。ユーザー辞書の語は変えず、学習した候補は後から先頭に入るので優先します。
- 再変換（`Session::requestReading`）: 選択した文字列の読みを `RequestKind::Reading` で求め（`src/reading.*`: 辞書全体を 1 回走査し、接続コストで最良の区切りを選ぶ。学習履歴にあればその読み。予測を選ぶと打ったところまでの読み（きょ → 今日）で学習するので、`UserHistory::readingOf` が途中までの読みを除く）、選択を消して通常の変換を始めます。0.10.0 より前のサーバーは `Reading` を知らず変換の結果を返すので、`kind` が違う結果は捨てます。読みは `aster-cli -R 文字列` で試せます。
- `src/history.*`: 学習履歴。`history.tsv` の列は、読み、語、時刻、回数、文脈（直前の文字列。10 文字まで、3 件まで）。0.11 以前の 2 列のファイルも読みます（0.11 以前は新しい形式を読めません）。文脈は、確定した読みと先頭が合う最新の要求の `leftContext` から取ります（サーバーは `Client` ごとに最新の要求を覚える）。`UseContext` が無効なら保存しません（`setKeepContexts`。文節の変換は、無効でも前の文節を左文脈として渡すため、保存する側で止める）。
- 動いている Fcitx5 やサーバーは学習をメモリに持ち、`history.tsv` の全体を書くので、ほかのプログラム（`aster-cli --forget`、設定画面、バックアップ）は `history.tsv` を書き換えず、`HistoryChanges::leave` で変更を `history-changes-*.tsv` に残します。`LocalBackend::takeHistoryChanges` が次の要求か `Preload` で取り込んで消し、共有中の端末にも伝えます。
- `src/backup.*`: バックアップ（`aster-cli --backup`・`--restore`、設定画面の「その他」）。長さと検査値の付いた 1 つのテキストファイル。戻すときは、全体を読めてから書き始めます。パソコンごとに違う設定（`isLocal`）は入れず、今の値を残します。そのような設定を足したら `isLocal` にも足します。
- 文脈が合わない学習（弱い候補）は、先頭にせずモデルの順位のままにします。`Result` の形を変えずに伝えるため、**弱い候補は `candidates` に 2 回入れます**（`learned` にも入る）。Session は 2 回あるものを先頭に動かしません。古い DLL は今までどおり先頭に出します。
- `src/typo.*`: 打ち間違いの補正（設定 `CorrectTypos`）。`RequestKind::Correction` で打ったキーを送り、1 か所だけ直した読みのうち Mozc 方式のコストが 6000 以上安いものを 1 つ選びます。Session は変換結果が届いた後に要求します。古いサーバーは変換として答えるので、`Reading` と同じく `kind` が違う結果は捨てます。`aster-cli -T` で試せます。しきい値は、正しい入力での誤検出が 1% 未満になるように決めました。変えるときは測り直します。
- `src/thumbshift.*`: 親指シフト（NICOLA。設定 `ThumbShift`）。タイマーは使わず、文字キーはすぐ単独のかなを入れ、時間内に親指キーが来たら打ち直します（`Session::retypeLast`）。`Key::time` は Fcitx5 が `KeyEvent::time()`、Windows が `GetMessageTime()`。親指キーの元の働きは、離したときに行います。離したキーは修飾キーを無視して照合し（`isHeldThumb`。押している間に Shift が押されることがある）、フォーカスの移動で忘れます（`forgetCommit`）。
- `src/sync.*`: 学習とユーザー辞書の共有（設定 `SyncFolder`）。`LocalBackend` の専用スレッドが、端末ごとのファイル（全状態を持つ）を書き、すべてのファイルを読んで、（読み、語）ごとに新しい時刻を採ります。候補に出さない語は `blocked` と `unblocked` の行で伝えます（0.15 より前の版は読み飛ばす）。併合の順序で結果が変わってはいけません。削除の印と前回の辞書の控えは、履歴と同じディレクトリの `sync-state.tsv` にあります。辞書に書けなかった語を控えに入れると、次に「削除された」と誤解するので、書いた後に読み直したものだけを控えにします。共有フォルダは作りません（マウントされていないだけかもしれないため）。処理中は `LocalBackend` の `mutex_` を持ち、変換の要求を待たせるので、変わったものだけを処理します（10 万語の辞書の読み書きは約 250 ms）。書かれて 5 秒以内のファイルは、更新日時とサイズが同じでも読み直します。ファイルの置き換えは `replaceFile`（`src/utf8.h`）で行います（Windows では、ほかのプログラムが読んでいる間は失敗するので、少しの間やり直す）。学習の全消去は、`history.tsv` を空にすると伝わり、ファイルを削除しただけでは伝わりません。
- 辞書登録（`KeyAction::AddWord`）: `Backend::addWord` → Windows では `protocol::Type::AddWord`。定型文の印（`{date}` など）は `computed.*` の `expandTemplate` で展開し、学習・削除・登録には元の語に戻したもの（`Session::asStored`、`templates_`）を使います。予測の候補（`predicted_`）は、打った読みが途中までなので、`RequestKind::Reading` で全体の読みを求めてから登録します（`onWordReading`）。「もしかして」の候補は、打った読みではなく `correctedReading_` で学習・登録します。
- `src/apps.*`: アプリ名の照合（設定 `OffApps`、`NoLearningApps`、`AppProfiles`）。Fcitx5 は `InputContext::program()`、Windows は exe のパスを渡します。空白を含む名前があるので、カンマで区切った全体と、空白で区切った語の両方と比べます。
- 学習の一時停止は `SessionHost::learningPaused`。Fcitx5 はエンジンの状態（ステータス領域の `learningAction_`）、Windows は全アプリ共通の TSF のグローバル compartment（`kCompartmentLearningPaused`）です。
- `src/keymap.*`: キーの割り当て（操作 `KeyAction` ごとのキー、既定値、キー名の解析）。操作を足すときは、`KeyAction` と `kActions` を同じ順に並べ、`src/engine.*`、設定画面の `keyLabel`、`docs/keys.md` にも足します。F9 と F10 は、打ったキー（`typed_`）を全角・半角の英数字で出します（分からないときは読みの中の英数字だけ）。BackSpace の後は、残った読みになるところまで `typed_` を縮めます（`trimTyped`。そのときは `typedEdited_` を立て、打ち間違いとキーのずれの補正は行わない）。←/→ は、ほかの操作にも割り当てられていれば、そちらが文節の選択より先に働きます（`Keymap::lookup`）。Session は入力中・変換中のキーをこれで引きます。Fcitx5 は設定の `Keys` 節（`KeyListOption`）、Windows は `config.ini` の `Key<操作名>` から作ります。Windows のオン/オフのキー（`KeyToggle` など）は `windows/common.*` の `Hotkey` です。
- `src/blocklist.*`: 候補に出さない語（`blocked.tsv`。`KeyAction::Block`）。絵文字・記号・計算結果は Session が足すので、サーバーではなく Session が除きます（`SessionHost::blockList`。Fcitx5 はエンジン、Windows は DLL がファイルを読み、更新日時を見て読み直す）。プロトコルは変えていません。Windows は設定画面の「ユーザー辞書」、Linux は「Aster の設定」の「候補に出さない語」で戻せます。
- `src/wordlist.*`: 英単語の補完（`english.txt`: 小文字の単語を頻度順に 1 行 1 語）。
- `src/evaluation.*`: `aster-cli --eval` の評価データの読み込みと採点。
- `src/update.*`: 更新の確認（GitHub の releases/latest を Linux は curl コマンド、Windows は WinHTTP で取得。通知済みの版を記録して 1 版 1 回だけ通知）。Fcitx5 はエンジンのスレッド、Windows は `aster-server` が 1 時間ごとに確認します。
- `src/discord.*`: Discord への表示（設定 `DiscordPresence`、既定で無効）。`Session` が確定のたびに `Backend::noteUsage`（文字数と変換回数だけ。パスワード欄は数えない）を呼び、`Presence` が別スレッドで Discord の IPC（Linux はソケット、Windows は名前付きパイプ）に送ります。使っていないときは接続を切って表示を消します（設定 `DiscordAlways` では消さずに「待機中」）。Fcitx5 はエンジン、Windows は `aster-server` が `Presence` を持ち、DLL は `protocol::Type::Usage` で送ります（0.7.0 より前のサーバーは知らないメッセージで接続を切るので、設定が有効なときだけ送る）。Discord のアプリケーション「Aster」の ID は `kDefaultClientId`、表示の画像はその Art Assets の `aster` と、OS のロゴ `arch`・`fedora`・`ubuntu`・`windows`（`currentSystem`。`os-release` の `ID` で選ぶ。別の OS のロゴを出さないよう `ID_LIKE` は見ないので、派生版はロゴなし。足すときは画像の登録と `systemFromOsRelease` の両方が必要）。Discord は画像の一覧をしばらくキャッシュするので、登録した直後は応答の `assets` に画像の ID が入らず、表示されません。Aster は表示の内容が変わったときだけ送り直します。テストは偽の Discord（ソケットと名前付きパイプ）を立てて確かめます。
- `src/protocol.*`: Windows のパイプで使う、長さ付きフレームのメッセージ形式。
- `windows/`: Windows 版。
  - `tip/`: TSF の DLL（`aster.dll`、64bit と 32bit）。アプリごとにロードされ、モデルは持ちません。
  - `server.cpp`: `aster-server.exe`。ユーザーセッションごとに 1 つ動き、モデルと学習履歴を持ちます。
  - `settings/`: 設定画面 `aster-settings.exe`（Win32。項目は `main.cpp` の `kFields`、左の一覧のページは `Page` と `kPageNames`）。検索（`search.h` の `findsSetting`）は、項目の名前・キー・選択肢を見ます。設定を足すときは、ここにも足します。`config.ini` は `Settings::save` で、コメントと知らない項目を残して書き換えます。DLL はフォーカスを得たときに更新日時を見て読み直し（`refreshConfig`）、サーバーは `Preload` で読み直します。学習の消去は `protocol::Type::ClearHistory` でサーバーに頼みます。テストは `aster-settings-test.exe`（画面が必要。引数のディレクトリに画面の画像を保存する。CI で実行し、画像を成果物に残す）。
  - `arm64x.cmake`: ARM 版の Windows の DLL。ARM と x64 のアプリの両方が 1 つの登録から読むので、ARM64X 形式にします。`build.ps1 -Arch arm64` が、clang-cl（llama.cpp は ARM で MSVC を受け付けない）で全体を、Visual Studio のジェネレータで DLL を ARM64 と ARM64EC の 2 回ビルドし、x64 の `aster-tip-test` も作ります。
  - `colors.*`: 候補ウィンドウの色と文字（設定 `ColorScheme`、`Color*`、`CandidateFontSize`、`CandidateFont`）。DLL と設定画面の見本が同じ `currentColors` を使います。Windows のダークモードとハイコントラストは、候補ウィンドウが現れるたびに調べます。描画は `aster-candidate-test` で確かめます（引数のディレクトリに画像を保存する）。
  - `pipebackend.*`: DLL 側の `Backend`。サーバーがなければ起動します。
  - パイプの DACL は本人・SYSTEM・AppContainer だけに開き、クライアント側はパイプの所有者を確認します。
- CMake のターゲット: `aster-input`（llama.cpp に依存しない部分）、`aster-core`（llama.cpp を使う部分）。`ASTER_TIP_ONLY=ON` にすると DLL だけをビルドします（32bit 用）。
- zenz-v3 の条件のうち、使うのはプロファイルと左文脈、右文脈（v3.2 の U+EE07。カーソルの右の文章の先頭 40 文字。`SessionHost::textAfterCaret`）です。プロンプトは azooKey と同じく プロフィール → 左文脈 → 右文脈 → 入力 の順。v3.1 などは右文脈を知らないので、`Zenz` がモデルのファイル名を見て付けません。右文脈の効果は、文の途中の語の評価データ（`build-eval.py` が作る `wikipedia-middle.tsv`。左右の文章を `左<U+EE07>右` として文脈の列に入れる。`--no-right-context` で比べる）で測りました（正解 1,032 → 1,051）。topic と style は、zenz-v3.1-small で変換を壊したので（慎重に検討する → 慎院医療。BOS を誤って付けていたときの結果）、設定にしていません。
- zenz-v3.2 は、左文脈がひらがなだけだと、ひらがなのままの候補を出しやすくなります（きょうはいいてんき の後の しようを確認）。
- モデルを替えるときに変えるところ: `kModelFileNames`（`src/zenz.h`）、`src/fcitxtest.cpp`、`scripts/download-model.sh`、`packaging/windows/`（`build-installer.sh` の URL と SHA-256、`MODEL-LICENSE.txt`、`aster.iss` の `[InstallDelete]`）、`.github/workflows/`（URL とキャッシュのキー）、README と `docs/`。先に `--eval` で比べます。
- 設定を足すときに変えるところ: `SessionConfig`（`src/session.h`）、`AsterConfig` と `applyConfig`（`src/engine.*`）、`TextService::loadConfig`（`windows/tip/textservice.cpp`）、`kFields`（`windows/settings/main.cpp`）、`docs/settings.md`（既定で無効なら「既定で無効の機能」の表にも）。Windows の表示だけの設定（`Color*`、`CandidateFont*` など）は `SessionConfig` と `src/engine.*` には足しません。項目が入りきらないときは `Page` にページを足し、CI の画像で収まりを確かめます。

## データ

- 取得するもの（Linux は `aster-download-model` が `~/.local/share/aster/` に、Windows は `packaging/windows/build-data.py` がインストーラの `data\` に作る）: `dictionary.tsv`、`mozc-connection.txt`、`mozc-pos.txt`、`english.txt`、`meanings.tsv`、モデル。2 つのスクリプトは同じファイルを作ります。片方を変えたらもう片方も変え、両方を実行して出力が一致することを確かめてください（Mozc などの取得元はリビジョンを固定しています）。
- リポジトリに入れるもの（`data/`。パッケージとインストーラに含める）: `emoji-shortcodes.tsv`、`mozc-extras.tsv`、`romaji-azik.tsv`、`translations.tsv`、`kanji-parts.tsv`（EDRDG のライセンスが定期的な更新を求めるので、リリースごとに `scripts/build-kanji-parts.py` で作り直す）、`notation.tsv`（Aster のために手で書いたもので、ライセンスのファイルはない）、`postal-codes.tsv`（日本郵便のデータ。毎月更新されるので、ときどき `scripts/build-postal.py` で作り直す）、`wiktionary-meanings.tsv` と、それぞれの `-LICENSE.txt`。`scripts/build-*.py` で作り直します。
- Fcitx5 はデータを `$XDG_DATA_HOME/aster` → `/usr/local/share/aster` → `/usr/share/aster` の順に探します（`resolveDataFile`）。`mozc-connection.txt` と `mozc-pos.txt` は辞書と同じディレクトリから読みます。
- ユーザーのファイル（ユーザー辞書、学習履歴）は、一時ファイルに書いてから置き換えます。シンボリックリンクを壊さないよう、書き込み先は `linkTarget`（`src/utf8.h`）で決めます。
- データの形式を変えるときは、古いデータでも動くようにします（例: 3 列の古い `dictionary.tsv` では Mozc 方式を使わない）。
- リポジトリに入れるデータを足すときは、`CMakeLists.txt` の install と `packaging/windows/build-installer.sh` の一覧にも足します。出典とライセンスは `docs/licenses.md` に書きます。

## Windows

- MinGW でのクロスビルドと Wine でのテストができます。ただし Wine では TSF の登録が動かないので、TSF は GitHub Actions の Windows ジョブ（`aster-tip-test`）で確かめます。
- MinGW のビルド（Fedora の `mingw64-*`・`mingw32-*` パッケージ）: 64bit は `cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=/usr/share/mingw/toolchain-mingw64.cmake -DASTER_BUNDLED_LLAMA=ON -DCMAKE_BUILD_TYPE=Release`、32bit の DLL は `toolchain-mingw32.cmake` と `-DASTER_TIP_ONLY=ON` を使います。
- MinGW に足りない TSF の宣言は `windows/tsfcompat.h` で補っています。
- RichEdit は、確定で改行を入れても、その位置の文字を TSF には変換中に表示していた `⏎` のまま返します。カーソルの前の文字列を確定した文字列と比べるときは `⏎` も改行として扱います（`Session::canUndo`、`TextService::eraseBeforeCaret`）。TSF から見える文字列は `aster-tip-test` の `tellLeftOfCaret` で出力できます。
- Windows のヘッダーは `small` などをマクロとして定義しているので、識別子に使わないでください。
- インストーラは `packaging/windows/build-installer.sh <version> <outdir>` で作ります（Git Bash、Inno Setup）。辞書データは `packaging/windows/build-data.py` が作ります。
- GUID（CLSID とプロファイル）は `windows/common.h` にあります。インストール済みの環境と合わなくなるので、変えないでください。
- 使用中の DLL は上書きできないので、インストーラは古いファイルを `<名前>.<番号>.old` に変えてから新しいものを置き、再起動を不要にしています（`aster.iss` の `MoveAside`。`data\` のファイルも、DLL がメモリマップするので同じ）。使用中だった `.old` は次の更新で消えます（起動時の削除を予約すると、再起動するまで次の更新をインストーラが拒否するので、予約しない）。`release.yml` の「Test an update」（`packaging/windows/test-update.ps1`）で、使用中のまま更新して確かめます。
- DLL は接続するたびにまず `protocol::Type::Hello` を送り、サーバーが Hello を返すまで何も送りません（0.14.0 より前のサーバーは知らないメッセージで接続を切るので、そのプロセスを覚えて、次からは尋ねない）。Hello を返したサーバーにだけ、`Submit` の末尾に右文脈を付けます。サーバーは末尾に右文脈のない `Submit` も読みます。
- 更新のとき、インストーラは古い `aster-server` を止めて新しいものを起動しますが、開いているアプリには古い DLL が残ります。そのため DLL とサーバーの版は一致するとは限りません。サーバーは知らないメッセージを受け取ると接続を切るので、`protocol::Type` を足すときは、古い相手に送らない工夫（例: `Usage` は設定が有効なときだけ送る）をします。逆に、古い DLL は新しいサーバーの `Result` を読むので、既存のメッセージに項目を足してはいけません（`protocol-result-bytes` のテストで確かめます）。
- Wine では `aster-win-test.exe` をサーバーの引数なしで実行します。サーバーのテストも行うには、引数に `aster-server.exe` を渡し、`ASTER_MODEL` と `ASTER_DICTIONARY` でモデルと辞書を指定します（例: `Z:\m\dictionary.tsv`）。テストでは、`ASTER_CONFIG` で別の `config.ini` を読ませることができます。
- 画面が必要なテスト（`aster-candidate-test`、`aster-settings-test`）は、手元の画面に窓を出さずに Wine で実行できます: `dbus-run-session mutter --headless --wayland --virtual-monitor 1280x1024 -- bash <スクリプト>`（`WINEPREFIX` と `XDG_RUNTIME_DIR` は専用のディレクトリにする）。Wine では絵文字がカラーにならず `*-emoji-in-color` が必ず失敗し、設定画面の日本語は □ になるので、この 2 つは CI の結果と成果物の画像（`candidate-window`、`settings-window`）で確かめます。
- Wine で `aster-test.exe` を実行するときは、ビルドしたときと同じパスにソースを置きます（`ASTER_SOURCE_DIR` から `data/` を読むため。ないと `postal-data` と `azik-load` が失敗します）。
- `aster-tip-test` の注意: CI の Windows には単語の辞書（`dictionary.tsv`）がないので、辞書の語が必要なテストは、テスト用のユーザー辞書（`ASTER_USER_DICTIONARY`）に語を入れて使います。`data/` のファイルが必要なテストを足すときは、`ci.yml` で `build\data` にコピーします。キーボードは US 配列なので、かな入力のようにキーの位置で決まるものは `keyAt`（スキャンコード）で押します。

## リポジトリ

- SHA-256 オブジェクト形式のリポジトリなので、`actions/checkout` は使えません。CI では手動で `git init --object-format=sha256` してから fetch します（`.github/workflows/*.yml`）。
- CI（`ci.yml`）: Fedora 45 のコンテナ、windows-latest、windows-11-arm（`aster-tip-test` を ARM と x64 のアプリとして実行する）。リリース（`release.yml`）: Fedora、Ubuntu 26.04 と 26.10（どれも x86_64 と ARM）、Arch のパッケージと、Windows のインストーラ（x64 と ARM）。ジョブを増やしたら、`find-packages.sh` の成果物の数と、`release.yml` の「Check the packages」の一覧も直します。
  - ARM では Vulkan を使わず、同梱の llama.cpp は `armv8.2-a+dotprod` でビルドします。対応しない CPU では `Zenz::load` がモデルを読まず、Mozc 方式で変換します（`ASTER_NEEDS_DOTPROD`）。
  - CI は同梱の llama.cpp（`-DASTER_BUNDLED_LLAMA=ON`）を ccache を通してビルドし、コンパイル結果を `actions/cache` で引き継ぎます。Fedora の `llama-cpp` は ROCm を引き込む（2 GiB）ためです。Fedora の `llama-cpp-devel` でのビルドはリリースのパッケージ作りで確かめます。Windows は ccache を使うために Ninja と Visual Studio の開発者シェルでビルドするので、出力は `build/Release/` ではなく `build/` に出ます。`packaging/windows/build.ps1` を CI とインストーラ作りの両方が使い、Release は CI が保存した ccache を読みます（読むだけ）。ビルド先（`build/`、`build32/`）やオプションを片方だけ変えると、キャッシュが当たらなくなります。
  - Sanitizers ジョブは、ThreadSanitizer が ASLR を切れるように、コンテナの seccomp を外しています。
  - Windows ジョブの「Check for updates」は参考用（`continue-on-error`）です。GitHub の API の回数制限で失敗することがあり、そのときの「exit code 1」の注記は無視してかまいません。
  - `.md` だけを変えた push では CI は動きません。`actions/cache` は `..` を含むパスを保存しないので、キャッシュは作業ディレクトリの `.cache/` に置きます。
- モデル（`*.gguf`）と `build*/` はコミットしないでください。モデルは CC-BY-SA-4.0、辞書は Mozc（IPAdic）由来です。Windows のインストーラだけが両方を同梱します。
- コミットメッセージは英語で書きます。ユーザーとのやり取りは日本語です。

## リリース

1. 既定のバージョンを上げる（`CMakeLists.txt` の `ASTER_SOURCE_VERSION`、`packaging/arch/PKGBUILD`、`packaging/fedora/fcitx5-aster.spec`、`docs/development.md` の例）。`data/kanji-parts.tsv` も `scripts/build-kanji-parts.py` で作り直す。更新の確認はこの値（パッケージは `-DASTER_VERSION` で渡す値）と最新リリースを比べます。
2. push して、CI と Release の両方が通るのを待つ。`packaging/` が変わる push（版を上げると必ず変わる）では、`release.yml` がパッケージとインストーラを作り、成果物として残す（リリースには触れない）。ほかのコミットで試すときは `gh workflow run release.yml -f version=X.Y.Z`。
3. 注釈付きタグを作って push し、`gh release create vX.Y.Z --verify-tag --notes-file …` で公開する（SHA-256 のリポジトリなので `--target` は使えません）。リリースノートは日本語で、データの取り直し（`aster-download-model`）が必要なときはそれも書きます。
4. 公開すると、`release.yml` が 2 で作った同じコミットの成果物を添付します（`packaging/find-packages.sh` が探す。作っている途中なら待つ）。なければ、その場で作って添付します。そのため、タグは 2 で作ったコミットに付けます。
