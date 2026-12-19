# Aster

Linux（Fcitx5）と Windows（TSF）用の日本語入力メソッド（IME）です。かな漢字変換は [Zenzai](https://github.com/azooKey/AzooKeyKanaKanjiConverter/blob/main/Docs/zenzai.md)（zenz GPT-2 モデル）を llama.cpp で実行して行います。

## 特徴

- ローマ字かな入力（促音・撥音・拗音・記号）
- 入力中の予測変換（zenz-v3 の入力予測で読みの続きを推測して変換。例: ありがと → ありがとうございます）
- 変換の学習（選んだ候補を次回から先頭に。直前の文字列も覚えるので「川の」の後の橋と「お」の後の箸を使い分けられる。入力途中の予測にも出る。パスワード欄では学習しない）
- 打ち間違いの補正: 1 か所の打ち間違いを直した候補を 2 番目に出す（arigatuo → もしかして: ありがとう）
- 日付・時刻（きょう → 2026/12/16、みっかご → 12月19日）、計算（`12*3=` → 36）、単位の換算、郵便番号（1000001 → 東京都千代田区千代田）の候補
- 定型文（ユーザー辞書の語に今日の日付や改行を入れられる）
- 同音異義語の使い分け（候補の横に短い意味を並べる）
- 文節ごとの変換（変換中に ←/→ で文節を選び、そこだけ候補や区切りを変えられる）
- 好きな表記を先に出す設定（下さい → ください、子供 → 子ども など）
- 確定の取り消し（Ctrl+BackSpace）と、選択した文字列の再変換（変換キー）
- いらない候補を出さない（変換中に Ctrl+Shift+Delete。絵文字や記号にも使えます）
- アプリごとに、オフで始める・学習しない・プロフィールの設定
- 親指シフト（NICOLA）と JIS かな入力
- 用途別の辞書（アプリごとに使い分けられる）と、設定・辞書・学習のバックアップ
- 学習とユーザー辞書をほかの端末と共有（Syncthing などで同期しているフォルダーを使う。Aster は通信しない）
- ユーザー辞書（変換中や確定の直後に Ctrl+Shift+D で登録。もう一度押すと読みや品詞を直せる。登録した語を候補の先頭に。文の途中でも使われ、Mozc・Google 日本語入力・MS-IME から書き出した辞書も取り込めます）
- 絵文字変換（例: ねこ → 🐱、すし → 🍣。Linux では Zenzai の変換候補をキーに Fcitx5 の emoji アドオン（Unicode CLDR）を、Windows では Mozc の絵文字データを読みで引く）
- Mozc のデータによる追加の候補（説明つき）
  - 記号: ひだり → ←、ほし → ☆、やじるし → → ← ↑ ↓
  - 顔文字: にこにこ → (^^)、＼(^o^)／
  - 誤読の訂正: ふいんき → 雰囲気（もしかして: ふんいき）
  - 旧字体: 学校 → 學校
  - 単漢字（候補の最後）: あい → 藍、曖、娃 …
- 漢字を部品の名前で探す（さんずいあお → 清、にんべんてら → 侍。画数も足せる）
- 英訳の候補（りんご → apple）
- 数字と英字の幅をそろえる、日本語と英数字の間に空白を入れる、かっこを閉じる（どれも設定で有効にします）
- Slack / Discord 風の絵文字コード入力（`:+1:` → 👍、`:thu` まで打つと 👍 👎 … を候補に表示）
- Shift+英字で英単語入力（変換後も綴りをそのまま保持）。英単語は 2 文字目から補完候補を表示（例: Bea → Beautiful。英語版 Wikipedia の頻出 5 万語から頻度順）
- zenz-v3.2 によるニューラルかな漢字変換（ビームサーチで複数候補）
- 読みとの整合性で枝刈りする制約付きデコード（文脈の丸写しなど、読みと合わない出力を除外）
- 左文脈の利用（アプリの surrounding text、なければ直前の確定履歴）と、プロファイル指定（zenz-v3 条件タグ）。文の途中に書き足すときは、カーソルの右の文章も使います（zenz-v3.2 の右文脈。Wikipedia の文の途中の語 1,250 件で、正解が 1,032 件から 1,051 件に増えました）
- 変換はバックグラウンドで実行（変換中も入力を受け付け、先打ちしたキーは結果到着後に処理）
- 変換範囲の伸縮（Shift+←/→）。後続の読みも含めて変換してから区切るため、文脈を考慮した部分変換になります
- 英単語の補正: 入力をオンにしたまま英単語を打っても（hello → へっぉ）、変換すれば打ったつづりが先頭の候補に出ます
- キーのずれの補正: 手が 1 キー横にずれたまま打ってローマ字にならなかった入力を、変換するときに正しい読みに直します（例: 右にずれた lupijs → きょうは）。入力全体が左右どちらかに 1 キーずれている場合が対象で、左にずれて A・Q・Z が入力されなかった場合は直せません。入力どおりの英字も候補に残ります
- ライブ変換（設定で有効にします）: 入力中から変換した結果を表示し、Enter でそのまま確定します（Space を押さなくても「きょうはいいてんき」が「今日はいい天気」と表示されます）。ひらがなで確定したいときは F6 を押してから Enter、ほかの候補を選ぶときはこれまでどおり Space です。カーソルを途中に戻して編集している間はかなで表示します
- 同時押し入力（設定で有効にします）: 1 つの音のローマ字のキーを同時に押し、どれか 1 つを離すと入力されます（例: K と O で「こ」、K・Y・O で「きょ」、S・H・A で「しゃ」、N だけで「ん」）。押した順は問わず、子音・母音の順につづりを組み立てます。速く打ってキーが重なっても、前の音のキーを離した時点で区切られます。大文字で始めた英単語と絵文字コードは、これまでどおり 1 キーずつ入力されます
- 選択中の候補の意味を日本語で表示（例: 嘔吐 → 食べた物を吐くこと、beautiful → 《形》美しい,きれいな。英単語は EJDict-hand、日本語はウィクショナリー日本語版から。ウィクショナリーにない語は日本語 WordNet から）
- 単語辞書（Mozc のオープンソース辞書）の語も候補に加え、zenz で文脈上の確率を評価して並べる（モデルが知らない語の補完。例: おうと → 嘔吐）
- Mozc と同じ方式の変換（辞書の語で読みを覆うラティスを作り、単語と品詞の接続のコストが最小の経路を取る）を zenz と組み合わせる。Mozc のコストで zenz の候補の順位を調整し（例: しゅくだいをわすれた → 宿代を… より 宿題を…）、zenz が Mozc の最良の結果を出さなかったときはそれを候補に加えます。部分変換では、区切りをまたぐ語のない Mozc の経路も候補にします。モデルがないときは Mozc 方式だけで変換します

## パッケージからインストール

[Releases](https://github.com/katabame/aster/releases) から環境に合うパッケージを入れます（x86_64）。

| ディストリビューション | ファイル | インストール |
|---|---|---|
| Fedora 45 | `fcitx5-aster-*.fc45.x86_64.rpm`、`fcitx5-aster-settings-*.rpm` | `sudo dnf install ./fcitx5-aster-*.rpm` |
| Ubuntu 26.04 | `fcitx5-aster_*_ubuntu26.04_amd64.deb`、`fcitx5-aster-settings_*.deb` | `sudo apt install ./fcitx5-aster*.deb` |
| Arch Linux | `fcitx5-aster-*-x86_64.pkg.tar.zst`、`fcitx5-aster-settings-*.pkg.tar.zst` | `sudo pacman -U fcitx5-aster-*.pkg.tar.zst` |

`fcitx5-aster-settings` は設定画面（下の「設定」を参照。Qt 6 を使います）です。入れなくても日本語入力は使えます。

インストール後に `aster-download-model` でモデルと辞書を取得し、`fcitx5 -rd` で Fcitx5 を再起動して、`fcitx5-configtool` で「Aster」を追加します。モデルと辞書は、設定画面の「データ」でも取得できます（下の「モデルと辞書の取得」を参照）。

Ubuntu と Arch のパッケージは llama.cpp（b9840）を静的に組み込んでおり、AVX2 対応の CPU（Intel Haswell / AMD Excavator 以降）が必要です。Fedora のパッケージはシステムの llama-cpp を使います。

### Windows

[Releases](https://github.com/katabame/aster/releases) の `aster-*-windows-x64-setup.exe` を実行します（Windows 10 / 11 の x64、AVX2 対応 CPU）。モデルと辞書もインストーラに含まれています。インストールすると、そのユーザーのキーボード一覧（設定 → 時刻と言語 → 言語と地域 → 日本語 → キーボード）に「Aster」が追加されるので、Win+Space で切り替えて使います。

更新するときも、新しいインストーラをそのまま実行します。Windows の再起動は不要です。開いたままのアプリは古い版の Aster を使い続け、開き直すと新しい版になります（エクスプローラーなどは、サインインし直したとき）。

- 半角/全角キー（US キーボードでは Alt+`）でオン/オフ。タスクバーの「あ / A」でも切り替えられます
- 64bit と 32bit の両方のアプリで使えます
- 変換は常駐する `aster-server.exe` が行います（モデルを 1 回だけ読み込み、各アプリの IME から名前付きパイプで依頼を受けます）。ログオン時に起動し、止まっていれば IME が起動し直します

設定は `%APPDATA%\Aster\config.ini` に書きます（UTF-8。項目は下の「設定」と同じ名前で、次にアプリへフォーカスしたときに反映）。学習履歴は `%APPDATA%\Aster\history.tsv`、ログは `%LOCALAPPDATA%\Aster\` にあります。

```ini
[Aster]
Profile=山田/エンジニア
NumCandidates=8
EnableEmoji=false
```

## ソースからビルド

### 必要なもの

```sh
sudo dnf install cmake gcc-c++ extra-cmake-modules fcitx5-devel llama-cpp-devel
```

### ビルドとインストール

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j
ctest --test-dir build          # 単体テスト + Fcitx5 結合テスト（モデル必須）
sudo cmake --install build
./scripts/download-model.sh     # ~/.local/share/aster/ にモデルと辞書を取得
fcitx5 -rd                      # Fcitx5 を再起動
```

アイコンが出ない場合は `sudo gtk-update-icon-cache -f /usr/share/icons/hicolor` を実行してください。

その後 `fcitx5-configtool` で入力メソッド「Aster」を追加します。

`-DASTER_BUNDLED_LLAMA=ON` を付けると、システムの llama.cpp の代わりに固定版の llama.cpp をソースからビルドして静的に組み込みます。`-DASTER_BUILD_SETTINGS=ON` を付けると、設定画面 `aster-settings` も作ります（`qt6-qtbase-devel` が必要）。

### Windows

Visual Studio 2022 以降、CMake、Python、Inno Setup を用意して Git Bash で実行します。

```sh
bash packaging/windows/build-installer.sh 0.17.1 dist   # ビルド、テスト、インストーラ作成
```

開発中は `cmake -S . -B build -A x64 -DASTER_BUNDLED_LLAMA=ON` でビルドし、管理者権限で `regsvr32 build\Release\aster.dll` を実行して登録します。`aster-tip-test.exe` は登録した IME で RichEdit に実際に入力して確認するテストです。

## リリース

GitHub で Release を公開すると、`.github/workflows/release.yml` が各ディストリのコンテナでパッケージを、Windows ランナーでインストーラをビルドし、Release に添付します。バージョンはタグから取ります（`v0.2.0` → `0.2.0`）。手動実行（workflow_dispatch）ではパッケージをワークフローの成果物としてだけ作ります。ローカルでは次のように作れます。

```sh
podman run --rm -v "$PWD":/src:z -w /src registry.fedoraproject.org/fedora:45 \
  sh packaging/build-package.sh fedora 0.17.1 dist   # ubuntu:26.04 / archlinux:latest も同様
```

## キー操作

| 状態 | キー | 動作 |
|---|---|---|
| 入力中 | Space / 変換 | Zenzai で変換 |
| 入力中 | Tab / ↓ | 予測候補を選ぶ（予測がまだ届いていなければ待つ） |
| 入力中 | Shift+英字 | 英単語モード開始（以降の英字はローマ字変換しない） |
| 英単語モード | Tab / ↓ | 補完候補を選ぶ（続けて Tab / ↓ / Space で次、Shift+Tab / ↑ で前、Enter か 1–9 で決定、Esc / BS で入力どおりに戻す、ほかのキーは決定してから入力） |
| 英単語モード | Space | 英単語モードを抜ける（ローマ字入力に戻る） |
| 入力の先頭・空白や記号の後 | `:` | 絵文字コード入力を開始（`:+1:` のように閉じると絵文字に置き換え。一致しなければ文字のまま。`12:30` のような英数字の直後では始まらない） |
| 絵文字コード入力 | Tab / ↓ | 候補の絵文字を選ぶ（操作は英単語の補完と同じ） |
| 英単語モード | Shift+Space | 空白を入れる（`New York` など） |
| 入力中 | Enter | ひらがなのまま確定 |
| 入力中 | ← → Home End BS Del | 編集（Ctrl+A/E/B/F/H も可） |
| 入力中 | Esc | 入力を破棄 |
| 入力中・変換中 | F6 / F7 / F8 | ひらがな / カタカナ / 半角カナ |
| 入力中・変換中 | F9 / F10 | 打ったキーを全角 / 半角の英数字で出す（きょう → ｋｙｏｕ / kyou）。続けて押すと、小文字 → 大文字 → 先頭だけ大文字。打ったキーが分からないとき（かな入力、親指シフト、文の途中を直した後など）は、読みの中の英数字だけを変える |
| 変換中 | Space / Tab / ↓, Shift+Tab / ↑ | 次 / 前の候補 |
| 変換中 | 1–9 | 候補を選んで確定 |
| 変換中 | → / ← | 最初 / 最後の文節を選ぶ（下の「文節ごとの変換」を参照。文節が 1 つだけなら入力に戻る） |
| 変換中 | Shift+← / Shift+→ | 変換範囲を縮める / 伸ばす |
| 変換中 | Ctrl+Delete | 選んでいる候補の学習を削除（学習した候補だけ） |
| 変換中 | Ctrl+Shift+Delete | 選んでいる候補を、この読みでは今後出さない（下の「候補に出さない語」を参照） |
| 変換中 | Enter | 確定（残りの読みがあれば続けて変換） |
| 変換中 | Esc / BS | 変換を取り消して入力に戻る |
| 変換中 | 文字キー | 確定してから入力を続ける |
| 確定の直後 | Ctrl+BackSpace | 確定を取り消して変換中に戻す |
| 変換中・確定の直後 | Ctrl+Shift+D | 選んでいる候補 / 確定した文字列をユーザー辞書に登録。続けてもう一度押すと、登録した語の読み・品詞・コメントを直す画面を開く |
| 変換中 | Ctrl+Shift+F | 選んでいる候補にふりがなを付ける。続けて押すと形が変わる（下の「ふりがな」を参照） |
| 確定の直後 | Tab | 続きの言葉を選ぶ（設定 `PredictNext` を有効にし、出ているときだけ） |
| 確定の直後 | Ctrl+Shift+H | 誤変換の指摘のとおりに直す（設定 `CheckHomophones` を有効にし、出ているときだけ） |
| 文字を選択中 | 変換 | 選択した文字列を再変換 |

キーの割り当ては下の「キーの割り当て」で変えられます（表は既定の割り当て）。

### 文節ごとの変換

変換中に → を押すと最初の文節、← を押すと最後の文節を選びます。選んでいる間は、次のように働きます。

- ← / →: 隣の文節へ移る
- Space、↑ / ↓: その文節の候補を選ぶ。数字で選ぶと次の文節へ移る
- Shift+← / Shift+→: その文節の区切りを変える（変えた文節と隣だけを変換し直す）
- F6〜F10: その文節だけに効く
- Enter: 全体を確定する
- Esc: 文全体の変換に戻る

選び直した文節は、文全体とは別に学習します。← と → を今までのように「入力に戻る」にするには、`PrevSegment` と `NextSegment` を `none` にします（Ctrl+B と Ctrl+F は、いつも入力に戻ります）。

### キーの割り当て

Linux では `fcitx5-configtool` の Aster の設定の「Keys」で、操作ごとにキーを設定します（`~/.config/fcitx5/conf/aster.conf` の `[Keys/Convert]` などの節にも書けます）。Aster のオン/オフは Fcitx5 本体の「グローバルオプション」→「ホットキー」で設定します。

Windows では `%APPDATA%\Aster\config.ini` に `Key` + 操作名で書きます。キーは空白で区切り、`none` でその操作のキーをなくします。書かない操作は既定のままです。

```ini
[Aster]
; Ctrl+J / Ctrl+K で候補を移動し、Ctrl+L でも確定する
KeyNextCandidate=space Henkan Tab Down Control+j
KeyPrevCandidate=Shift+space Shift+Henkan Shift+Tab Up Control+k
KeyCommit=Return Control+m Control+l
; オン/オフ（Windows だけ）。Ctrl+Space でも切り替える
KeyToggle=Zenkaku_Hankaku Alt+grave Control+space
```

キーは Fcitx5 と同じ名前で書きます（大文字と小文字は区別しません）。修飾キーは `Control+`（`Ctrl+`）、`Shift+`、`Alt+` です。キーの名前は次のとおりです。

- `space`、`Return`、`BackSpace`、`Delete`、`Tab`、`Escape`
- `Left`、`Right`、`Up`、`Down`、`Home`、`End`、`Page_Up`、`Page_Down`
- `Henkan`、`Muhenkan`、`F6`〜`F10`
- 英数字、記号（`comma`、`period`、`grave` などの名前でも書けます）

修飾キーのない文字キーを割り当てると、そのキーでは文字を入力できなくなります。

| 操作 | 既定のキー | 動作 |
|---|---|---|
| `Convert` | space Henkan | 入力中: 変換 |
| `Predict` | Tab Down | 入力中: 予測候補・補完候補を選ぶ |
| `Commit` | Return Control+m | 確定（入力中はひらがなのまま） |
| `Cancel` | Escape | 入力中: 入力を破棄、変換中: 入力に戻る |
| `Backspace` | BackSpace Control+h | 入力中: 1 文字削除、変換中: 入力に戻る |
| `Delete` | Delete | 入力中: カーソルの右を削除 |
| `Left` / `Right` | Left Control+b / Right Control+f | 入力中: カーソル移動、変換中: 入力に戻る（← と → は、下の `PrevSegment` と `NextSegment` が先に働く） |
| `Home` / `End` | Home Control+a / End Control+e | 入力中: 先頭 / 末尾へ |
| `NextCandidate` | space Henkan Tab Down | 変換中: 次の候補 |
| `PrevCandidate` | Shift+space Shift+Henkan Shift+Tab Up | 変換中: 前の候補 |
| `NextPage` / `PrevPage` | Page_Down / Page_Up | 変換中: 次 / 前のページ |
| `PrevSegment` / `NextSegment` | Left / Right | 変換中: 前 / 次の文節を選ぶ（最初に押したときは最後 / 最初の文節）。← と → を候補の移動などに割り当てていれば、そちらが先に働く |
| `Shrink` / `Expand` | Shift+Left / Shift+Right | 変換中: 変換範囲を縮める / 伸ばす |
| `Hiragana` / `Katakana` / `HalfKatakana` / `FullAlpha` / `HalfAlpha` | F6 / F7 / F8 / F9 / F10 | ひらがな / カタカナ / 半角カナ / 全角英数 / 半角英数 |
| `Forget` | Control+Delete | 変換中: 選んでいる候補の学習を削除 |
| `PauseLearning` | （なし） | いつでも: 学習を止める / 再開する |
| `UndoCommit` | Control+BackSpace | 確定の直後: 確定を取り消して、変換中の状態に戻す |
| `AddWord` | Control+Shift+d | 変換中: 選んでいる候補を、確定の直後: 確定した文字列を、ユーザー辞書に登録（続けて押すと、登録した語を直す） |
| `Reconvert` | Henkan | 文字を選択しているとき: 選択した文字列を再変換 |
| `Block` | Control+Shift+Delete | 変換中: 選んでいる候補を、この読みでは今後出さない |
| `Furigana` | Control+Shift+f | 変換中: 選んでいる候補にふりがなを付ける |
| `FixCommit` | Control+Shift+h | 誤変換の指摘が出ているとき: そのとおりに直す |
| `Toggle`（Windows） | Zenkaku_Hankaku Alt+grave | オン/オフ |
| `On` / `Off`（Windows） | Ime_On / Ime_Off | オン / オフ（IME オン・オフキー） |

Shift を付けたキーに何も割り当てていなければ、Shift なしのキーと同じ動作をします（Shift+Return でも確定）。補完候補を選んでいるときは、変換中と同じ `NextCandidate`、`PrevCandidate`、`Commit`、`Cancel` を使います。Windows のオン/オフのキーは、修飾キーを付けずに書くと修飾キーの状態にかかわらず反応します。ほかに `Hiragana_Katakana`、`Eisu_toggle`、`F1`〜`F24` も使えます。

## 設定

- Linux: `fcitx5-configtool`、または `~/.config/fcitx5/conf/aster.conf`。ユーザー辞書の編集と取り込み、学習した候補の検索と削除、候補に出さない語、表記の好み、モデルと辞書の取得、バックアップは、アプリの一覧の「Aster の設定」（`aster-settings`。パッケージ `fcitx5-aster-settings`）でできます
- Windows: 設定画面。スタートメニューの「Aster の設定」か、タスクバーの「あ」の右クリックメニューの「設定...」で開きます。ユーザー辞書の編集と取り込み、学習した候補の検索と削除、バックアップもここでできます。設定は `%APPDATA%\Aster\config.ini` に保存され、直接書き換えることもできます（設定画面は、コメントや知らない項目をそのまま残します）。変更は、入力欄に次に移ったときから使われます。

- `ModelPath`: モデルのパス。空なら `$ASTER_MODEL` → `~/.local/share/aster/` → `/usr/local/share/aster/` → `/usr/share/aster/` の順に探します
- `DictionaryPath`: 単語辞書のパス。空なら `$ASTER_DICTIONARY` → `~/.local/share/aster/dictionary.tsv` → `/usr/local/share/aster/` → `/usr/share/aster/` の順に探します。辞書がなくても動きます。Mozc 方式の変換に使う `mozc-connection.txt` と `mozc-pos.txt` は辞書と同じディレクトリから読みます（0.2.0 以前に取得した辞書には品詞がないので、`aster-download-model` で取得し直してください）
- `Profile`: zenz-v3 のプロファイル（例: `山田/エンジニア`）
- `AppProfiles`: アプリごとのプロファイル（例: `Code.exe, foot = 山田/エンジニア; thunderbird = 山田/営業`）。書いていないアプリでは `Profile` を使います
- `UseContext`: カーソルの前（と後ろ）の文章を変換に使うか
- `EnableLearning`: 選んだ候補を学習するか。学習履歴は `~/.local/share/aster/history.tsv`（読み、確定文字列、時刻、回数、直前の文字列のタブ区切り。新しい順、最大 2000 件）で、Fcitx5 を終了してから削除すると学習を消去できます（Windows では設定画面の「学習」で消去します。`SyncFolder` を使っているときの消し方は下の「ほかの端末との共有」を参照）
  選んだ候補の直前の文字列も、最大 10 文字（同じ文の中だけ）を 3 件まで、このファイルにそのまま保存します。`UseContext` を無効にすると保存しません
  候補を 1 つだけ忘れさせるには、変換中にその候補を選んで Ctrl+Delete を押します。学習した候補の一覧から探して消す方法は、下の「学習した候補の一覧」を参照。一時的に止める方法は下の「学習を止める」を参照
- `NoLearningApps`: 学習しないアプリの名前（カンマ区切り。例: `keepassxc, foot`）。学習した候補も表示しません
- `Notation`: 先に出す表記（例: `ください, できる, 子ども`）。下の「表記の好み」を参照
- `AppDictionaries`: 特定のアプリだけで使う辞書（例: `Code.exe = programming; WINWORD.EXE = 医療, 法律`）。下の「用途別の辞書」を参照
- `SyncFolder`: 学習とユーザー辞書をほかの端末と共有するフォルダー（既定は空で、共有しません）。下の「ほかの端末との共有」を参照
- `OffApps`: 最初はオフで始めるアプリの名前（カンマ区切り）。あとから手でオンにできます。詳しくは下の「アプリごとの設定」を参照
- `EnableEmoji`: 変換候補に絵文字を含めるか
- `EnableSymbols`: 変換候補に記号と顔文字（ひだり → ←、にこにこ → (^^) など）を含めるか
- `EnableSingleKanji`: 変換候補に単漢字と旧字体（あい → 藍、学校 → 學校）を含めるか
- `EnableKanjiParts`: 変換候補に、部品の名前で探した漢字（さんずいあお → 清）を含めるか（既定で有効）。下の「漢字を部品で探す」を参照
- `EnableTranslations`: 変換候補に英訳（りんご → apple）を含めるか（既定で有効）。読み全体を変換したとき、上位の候補の訳を最大 3 つ、後ろのほうに出します。短い訳語だけなので、意味がいくつもある語では合わないことがあります
- `EnableRomaji`: 変換候補にローマ字（とうきょう → Tokyo、TOKYO、Tōkyō）を含めるか（既定で有効）。読み全体を変換したとき、後ろのほうに出します。つづりはヘボン式です。長音を省く形は旅券の規則（しんばし → Shimbashi）、長音符号の付く形は n のまま（Shinbashi）です。読みだけで決めるので、おもう のような長音でない「おう」も縮めます
- `FuriganaStyle`: ふりがなを付けたとき、最初に出す形。`paren`（既定）、`html`、`aozora`。下の「ふりがな」を参照
- `PredictNext`: 確定した後に、続きの言葉を出すか（既定で無効）。下の「確定した後の候補と指摘」を参照
- `CheckHomophones`: 同音の誤変換らしい語を、確定した後に知らせるか（既定で無効）。下の「確定した後の候補と指摘」を参照
- `EnableDateTime`: 変換候補に日付と時刻（きょう → 2026/12/16、いま → 14:05、2026ねん → 令和8年 など）を含めるか
- `EnableCalculator`: 変換候補に計算結果（`12*3=` → 36）と数字の別の書き方（1234 → 1,234）、単位の換算を含めるか
- `EnablePostalCode`: 変換候補に郵便番号の住所（1000001 → 東京都千代田区千代田）を含めるか
- `EnableEmojiShortcodes`: `:+1:` のような絵文字コード入力を使うか
- `CorrectKeyShift`: 手が 1 キー横にずれたまま打った入力を、変換するときに補正するか（例: lupijs → きょうは）
- `CorrectEnglish`: 入力がオンのまま英単語を打ったとき（hello が「へっぉ」になる）、変換すると、打ったつづりを先頭の候補に出すか（既定で有効）。英単語リスト（`english.txt`）の上位 2 万語にあり、読みが日本語として不自然な（ローマ字にならない文字が残る、「てぇ」のような並び）ときだけです。同じ読みで前に選んだ候補（java と打って選んだ「ジャヴァ」など）があれば、その次に出します。この候補は学習しません
- `CorrectTypos`: 打ち間違いを直した候補（arigatuo → ありがとう）を出すか（既定で有効）。下の「打ち間違いの補正」を参照
- `LiveConversion`: ライブ変換を使うか（既定で無効。有効にすると入力のたびにモデルで変換するので、CPU をより多く使います）
- `RomajiTable`: ローマ字表。空なら標準、`azik` なら AZIK、ほかはファイルのパス。下の「ローマ字表とかな入力」を参照
- `KanaInput`: ローマ字の代わりに JIS 配列のかなで入力するか（既定で無効）
- `ThumbShift`: 親指シフト（NICOLA）で入力するか（既定で無効）、`ThumbLeftKey` / `ThumbRightKey`: 左と右の親指キー（既定は `Muhenkan` と `Henkan`）、`ThumbShiftTime`: 同時とみなす時間（ミリ秒。既定は 100）。下の「親指シフト」を参照
- `ChordInput`: 同時押し入力を使うか（既定で無効。有効にするとローマ字を 1 キーずつ打つ入力はできなくなり、キーのずれの補正も行いません）
- `DiscordPresence`: Discord のプロフィールに Aster を使っていることを表示するか（既定で無効）。下の「Discord への表示」を参照
- `CheckForUpdates`: 新しいリリースを確認して通知するか（既定で有効）。下の「更新の確認」を参照
- `ShowMeanings`: 選択中の候補の意味を表示するか。データは `meanings.tsv`（`$ASTER_MEANINGS` でも指定可）
- `ShowMeaningList`: 意味の分かる候補が 2 つ以上並んだとき、候補の横に短い意味を付けるか（`ShowMeanings` が有効なときだけ）
- `EnableEnglishCompletion`: 英単語モードで英単語を補完するか。単語リストは `english.txt`（データの置き場所はモデルと同じ。`$ASTER_ENGLISH` でも指定可）
- `EnablePrediction`: 入力中に予測候補を出すか、`NumPredictions`: 予測候補の数
- `NumCandidates`, `BeamWidth`, `PageSize`, `Threads`（0 で自動）, `FullWidthSpace`
- `UseGpu`: モデルを GPU で動かすか（既定で無効）。GPU に対応した llama.cpp を使っているときだけ効きます（Fedora のパッケージは Fedora の llama.cpp を使い、AMD の GPU（ROCm）に対応します。Windows のインストーラは Vulkan で GPU を使います。Arch と Ubuntu のパッケージは CPU だけです）。手元の Radeon 8060S では、変換 1 回の時間がおよそ 3 分の 1 になりました。GPU で読み込めないときや、正しく変換できないときは CPU で動きます
  Windows では、どちらで動いているかを設定画面の「補助」に表示します。GPU を使っている間に変換サーバーが落ちたときは、次から CPU で動かします。もう一度試すには、いったん無効にして適用し、有効に戻します
- `Punctuation`: 句読点。`、。`（既定）、`，．`、`，。`、`、．` のどれか。入力中の表示、候補、確定する文字列で使います（学習とユーザー辞書には 、。 で記録するので、切り替えても学習は分かれません。顔文字と記号の候補はそのまま）
- `HalfWidthSymbols`: ！？〜 を半角の ! ? ~ で入力するか（既定で無効）
- `AlnumWidth`: 変換した数字と英字の幅。`keep`（既定。変換結果のまま）、`half`（半角にそろえる）、`full`（全角にそろえる）。全角にそろえるときも、英単語モードで打ったつづりは半角のままです。F9 と F10、「1234」の別の書き方のように幅を選んだ候補、記号と顔文字は変えません。ユーザー辞書の語にも効きます
- `SpaceAroundAlnum`: 日本語と英数字の間に半角の空白を入れるか（既定で無効。第3回Linux入門 → 第 3 回 Linux 入門）。確定済みの文字との間には、アプリがカーソルの前の文字を教えるときだけ入れます
- `AutoCloseBrackets`: かっこを閉じるか（既定で無効）。何も入力していないときに 「 を打つと「」を確定し、カーソルを間に置きます（『』（）【】なども同じ）。すぐ右に同じ閉じかっこがあるときに閉じかっこを打つと、それを飛び越えます（中の言葉と続けて `きょう」` と打って確定しても、閉じかっこは 1 つです。アプリがカーソルの右の文字を教えるときだけ）。`(1+2)/4=` のような式は、`=` を打つと、確定した `()` を消して式全体を計算します（カーソルの前後の文字を教えないアプリでは、`()` の中に答えが入ります）

  この 3 つはパスワード欄では働きません。学習とユーザー辞書には変える前の形で記録するので、切り替えても学習は分かれません
- `ColorScheme`（Windows のみ）: 候補ウィンドウの配色。`system`（既定。Windows のアプリのモードに合わせる）、`light`、`dark`
- `ColorBackground`（背景）、`ColorText`（文字）、`ColorSelected`（選んでいる候補の背景）、`ColorSelectedText`（選んでいる候補の文字）、`ColorComment`（番号と注釈）、`ColorBorder`（枠）（Windows のみ）: 候補ウィンドウの色を 1 つずつ変えます。`#E4DAF6` のように書き、空なら配色の色を使います。設定画面の「表示」では、見本を見ながら選べます
  `ColorScheme` が `system` のときは、`ColorBackground` を変えると、残りの色はその背景の明るさに合わせて決まります。Windows のハイコントラストを使っている間は、Windows の色を使います
  Linux では、候補ウィンドウの色は Fcitx5 のテーマで変えます
- キーの割り当て: 上の「キーの割り当て」を参照

## ローマ字表とかな入力

### ローマ字表

`RomajiTable` に `azik` と書くと、[AZIK](https://note.com/actbemu/n/n74f1c04c9a2e)（拡張ローマ字入力）で入力できます。例: `kz` → かん、`kp` → こう、`;` → っ、`q` → ん、`sr` → する。

自分の表を使うには、ファイルのパスを書きます。形式は Mozc や Google 日本語入力のローマ字テーブルと同じで、書き出したファイルをそのまま使えます。1 行に「入力」「出力」「次の入力」（省けます）をタブで区切って書きます。文字コードは UTF-8 です。

```
kq	かい
tt	っ	t
```

- a、i、u、e、o がすべてある表は、それだけで使います（標準の表は使いません）。それ以外の表は、標準の表への追加と変更として扱います。
- ファイル名だけを書くと、Linux は `~/.local/share/aster/`、Windows は `%APPDATA%\Aster\` から探します。
- 標準以外の表では、同時押し入力とキーのずれの補正は使えません。AZIK では `sh`（すう）や `ch`（ちゅう）に別の意味があるので、`sha` や `chi` の代わりに `sya` や `ti` と打ちます。

### かな入力

`KanaInput` を有効にすると、JIS 配列のキーボードに印刷されたかなで入力します。キーの位置で決まるので、OS のキーボード配列の設定には左右されません。

- 濁点と半濁点は直前のかなに付きます（か、゛ → が）。小さいかなと「を」「、」「。」「・」「「」「」」は Shift を押しながら打ちます。
- 数字はテンキーで入力します（何か入力しているとき）。変換中に数字で候補を選ぶのも、テンキーで行います（上の段の数字キーはかなを入力します）。
- 英単語モードと絵文字コードは、始めるためのキーがかなになるので使えません。

### 親指シフト

`ThumbShift` を有効にすると、[NICOLA 配列](http://nicola.sunicom.co.jp/spec/kikaku.htm)で入力します。かなはキーの位置で決まります。

- 文字のキーと親指キーを同時に（`ThumbShiftTime` 以内に）押すと、もう 1 つのかなになります。どちらを先に押してもかまいません。親指キーを押したまま続けて打つこともできます。
- 親指キーは、左が無変換、右が変換です。親指キーだけを押して離すと、そのキーの元の働き（変換など）をします。無変換・変換キーのないキーボードでは、`ThumbRightKey=space` のように別のキーにします。
- かなはすぐに表示し、後から親指キーが押されたら置き換えます。
- 数字のキーは、単独では数字です（変換中は候補を選びます）。
- キーのずれと打ち間違いの補正、同時押し入力、絵文字コードは使えません。Shift+英字で始める英単語は使えます。

## 日付・計算・郵便番号

次の読みを変換すると、求めた結果が候補の上のほうに入ります。日付が変わると古くなるので、これらの候補は学習しません。

| 入力 | 候補の例 |
|---|---|
| きょう、あした、あさって、きのう、おととい など | 2026/12/16、2026-12-16、12月16日（水）、2026年12月16日、令和8年12月16日 |
| げつようび など | その曜日の、今日以降でいちばん近い日付 |
| こんげつ、らいげつ、せんげつ など | 2026年12月、2026/12、12月、令和8年12月 |
| ことし、らいねん、きょねん など | 2026年、令和8年 |
| みっかご、3にちまえ、2しゅうかんご、1かげつご など | 12月19日（土）、2026/12/19 など |
| らいしゅうのげつようび、こんしゅうの…、せんしゅうの… | その週（月曜始まり）の日付 |
| `2026ねん`、れいわ8ねん | 令和8年、2026年 |
| いま、じこく | 14:05、14時5分、午後2時5分 |
| `12*3=`、`(1+2)/4=`（`+` `-` `*` `/` とかっこ。最後に `=`） | 36、12*3=36 |
| `1234` | 1,234、千二百三十四、一二三四、１２３４ |
| `5km`、`10kg`、`30cm`、`100F` など | マイル、ポンド、インチ、℃ などに換算した値 |
| `1000001`、`100-0001` | 東京都千代田区千代田 |

## 漢字を部品で探す

読み方の分からない漢字は、部品の名前を続けて打って変換すると、2 番目からの候補に出ます。説明には読みが付きます。

| 入力 | 候補の例 |
|---|---|
| さんずいあお | 清 |
| にんべんてら | 侍 |
| さんずいあお11かく | 清（画数でしぼる） |

- 部首の名前（さんずい、くさかんむり、しんにょう など）を 1 つ以上含む、2 つ以上の部品を打ってください。ほかの部品は、その漢字の読みで書きます（青は「あお」、寺は「てら」）。
- 探せるのは JIS 第 1・第 2 水準の漢字（6,355 字）です。この候補は学習しません。

## ふりがな

変換中に Ctrl+Shift+F を押すと、選んでいる候補にふりがなを付けます。続けて押すと、次の形に順に変わり、最後に元の候補に戻ります。Enter で確定し、Esc で元の候補に戻ります。

| `FuriganaStyle` | 形 |
|---|---|
| `paren` | 学校（がっこう）に行（い）く |
| `html` | `<ruby>学校<rt>がっこう</rt></ruby>に<ruby>行<rt>い</rt></ruby>く` |
| `aozora` | ｜学校《がっこう》に｜行《い》く（青空文庫の形） |

ふりがなは漢字の部分だけに付け、送りがなには付けません。読みを分けられない語には、語全体に付けます。学習には、ふりがなのない元の候補を残します。

## 確定した後の候補と指摘

どちらも既定で無効です。`UseContext` が有効なときだけ働き、パスワード欄と、学習を止めているアプリでは働きません。

- `PredictNext`: 確定すると、続きの言葉を最大 3 つ出します（お世話になって → おります）。Tab で選ぶと、その後は普通の候補と同じです。ほかのキーを押すと消え、そのキーはいつもどおり働きます。自信がないときは出しません。文を途中で切った評価では、出したのは 14〜17% で、そのうち 3 つのどれかが続きと合ったのは 37〜50% でした
- `CheckHomophones`: 分けて確定した語が、後ろに続けた言葉に合わない同音の語らしいとき、`もしかして: 意外と簡単だった` のように知らせます（「以外」と「と簡単だった」を続けて確定したとき）。Ctrl+Shift+H を押すと直し、何もしなければ次のキーで消えます。自分で選び直した候補、学習した語、ユーザー辞書の語、数字や日付には言いません。すべての誤変換が見つかるわけではなく、直す案のほうが誤っていることもあります。正しい文に誤って言うのは、評価では 0.5% でした。カーソルの前の文字を教えないアプリや入力欄では直せないので、キーの案内を出しません（Wayland の Chrome は、クリックした入力欄では教えないことがあり、ほかのウィンドウに切り替えて戻ると教えます）

## モデルと辞書の取得

Linux では、モデルと辞書はパッケージに入っていません。設定画面の「データ」か、`aster-download-model` で取得します（すべてで約 180 MB）。

- 設定画面の「データ」には、モデル、単語辞書、英単語、意味のそれぞれについて、あるか、新しくできるかを表示します。途中で止めても、今あるデータは残ります。取得したものは、Fcitx5 を再起動しなくても使われます
- 一部だけ取得するには `aster-download-model --only model,dictionary`（ほかは `english`、`meanings`）。`--versions` は、取得できる版を表示します。取得した版は、データと同じディレクトリの `data-version.txt` に記録します
- モデルがないまま使い始めると、一度だけ通知で知らせます

## ユーザー辞書

よく使う名前や用語を登録すると、その読みを変換したときに先頭の候補になります（その読みで前に選んだ候補があれば、その次）。文の途中に出てきたときも使われます。

ファイルは 1 行に 1 語で、読み・語・品詞・コメントをタブで区切ります（品詞とコメントは省けます）。文字コードは UTF-8 か UTF-16 で、`#` か `!` で始まる行は無視します。変更は保存するとすぐに反映されます。

- Linux: `~/.local/share/aster/user-dictionary.tsv`
- Windows: `%APPDATA%\Aster\user-dictionary.tsv`

```
あすた	Aster	固有名詞
かたばみ	katabame	人名
めあど	me@example.com	短縮よみ
```

- 品詞は Mozc と同じ名前です。`固有名詞`、`人名`、`姓`、`名`、`組織`、`地名`、`名詞サ変`、`名詞形動`、`副詞`、`数` のほかは名詞として扱います。動詞と形容詞（`動詞ラ行五段`、`動詞一段`、`動詞サ変`、`形容詞` など）は、終止形で登録すると活用した形でも変換できます（`ぐぐる`、`ググる`、`動詞ラ行五段` → ググった、ググれば、ググらない）。Ctrl+Shift+D では名詞として登録します。`短縮よみ`、`記号`、`顔文字` は読み全体が一致したときだけ、`サジェストのみ` は予測にだけ使います。`抑制単語` は読み飛ばします。
- Mozc、Google 日本語入力、MS-IME から書き出したファイルはそのまま置けます。設定画面の「ユーザー辞書」で、今の辞書に取り込めます。Linux では `aster-cli` でも追加できます。

```sh
aster-cli --add-word あすた Aster
aster-cli --import-dictionary 書き出したファイル.txt
```

変換中に Ctrl+Shift+D を押すと、選んでいる候補をその読みで登録します。予測から選んだ語は、読みを最後まで調べて登録します（「きょ」で選んだ「今日」は「きょう」）。分からないときは、打ったところまでの読みになります。確定の直後に押すと、確定した文字列の全体を登録するので、分けて変換した名前も 1 語にできます。登録した直後に続けてもう一度押すと、その語の読み・語・品詞・コメントを直す画面が開きます（Linux では `fcitx5-aster-settings` が必要です。サンドボックスで動く一部の Windows のアプリでは開けませんが、登録は残ります）。パスワード欄では登録しません。

### 用途別の辞書

ユーザー辞書と同じ場所に `dictionaries` というフォルダーを作り、そこに辞書のファイルを置くと、ユーザー辞書の次に使います。1 つのファイルが 1 つの辞書で、名前は拡張子を除いたファイル名です。形式はユーザー辞書と同じです（Mozc、Google 日本語入力、MS-IME の書き出しも置けます）。辞書の中身は付いていません。

- Linux: `~/.local/share/aster/dictionaries/`
- Windows: `%APPDATA%\Aster\dictionaries\`

どちらも、設定画面の「ユーザー辞書」から開けます。

ふつうは、どのアプリでも使います。決まったアプリだけで使うには、設定の `AppDictionaries` に `アプリ = 辞書` の形で書きます。`;` で区切ると組を、`,` で区切るとアプリや辞書をいくつでも書けます。

```ini
AppDictionaries=Code.exe, foot = programming; WINWORD.EXE = 医療, 法律
```

アプリの名前の書き方は、下の「アプリごとの設定」と同じです。`dictionaries` のファイルは、ほかの端末との共有（`SyncFolder`）には含まれません。

### 定型文

語に次の印を書くと、変換するときに日付や時刻に置き換わります。

| 印 | 置き換わるもの |
|---|---|
| `{date}`、`{date:/}` | 2026/12/16 |
| `{date:-}` | 2026-12-16 |
| `{date:年}` | 2026年12月16日 |
| `{date:和}` | 令和8年12月16日 |
| `{year}`、`{month}`、`{day}`、`{weekday}` | 年、月、日、曜日 |
| `{time}` | 時刻 |
| `{br}` | 改行（変換中は ⏎ と表示します） |

```
にっぽう	{date:年}（{weekday}）の日報{br}お疲れさまです。	短縮よみ
```

`{br}` は本物の改行を入れます。端末ではその時点でコマンドが実行され、チャットでは送信されることがあるので注意してください。

## 表記の好み

設定の `Notation` に書いた表記を、文の途中でも先に出します。たとえば `ください, できる, 子ども` と書くと、「来て下さい」より「来てください」が先になります。元の表記は次の候補に残ります。自分で選んで学習した候補とユーザー辞書の語は、この設定より優先します。

選べる語は [`data/notation.tsv`](data/notation.tsv) にあります（ください / 下さい、できる / 出来る、いただく / 頂く、こと / 事、とき / 時、子ども / 子供 など）。設定画面の「表記」で一覧から選べます。「出来事」や「時間」のような別の語は変えません。

## 打ち間違いの補正

ローマ字を 1 か所だけ打ち間違えたと思われるとき（隣のキー、抜け、余分、順番の入れ替わり）、直した読みの候補を「もしかして」の説明を付けて 2 番目に出します。先頭の候補は変えません。出てほしくないときは `CorrectTypos` を無効にしてください。

4〜24 キーの入力が対象で、標準のローマ字表のときだけ働きます。入力した読みが辞書の語のときや、途中を編集したときは何もしません。すべての打ち間違いに気づくわけではなく、違う語を出すこともあります。

## ほかの端末との共有

`SyncFolder` にフォルダーを書くと、学習、ユーザー辞書、候補に出さない語を、同じフォルダーを使うほかの端末と共有します。Aster はそのフォルダーのファイルを読み書きするだけで、通信はしません。フォルダーの同期には Syncthing やクラウドストレージなどを使ってください（フォルダーは先に作っておきます）。Linux と Windows の間でも使えます。

- 端末ごとに `aster-（乱数）.tsv` を 1 つ書き、ほかの端末のファイルは読むだけです。変更の数秒後と、30 秒ごとに確認します。
- 同じ語を別々に変えたときは、新しいほうを使います。端末の時計を合わせておいてください。
- 削除も伝わります。初めて共有する端末の学習と辞書は、足すだけで、消しません。候補に出さない語の共有には、どの端末も 0.15.0 以降が必要です。
- **このファイルは暗号化しません。** 学習した語と、その直前の文字列（最大 10 文字）がそのまま入ります。消した語も、ほかの端末に伝えるため 1 年あまり残ります（学習をすべて消去すると、消した語の記録も消えます）。信頼できる場所だけで使ってください。
- 学習をすべて消去すると、共有しているほかの端末でも消えます。Windows では設定画面で消去します。Linux では Fcitx5 を終了し、`: > ~/.local/share/aster/history.tsv` で中身を空にしてから起動します（ファイルを削除しただけだと、ほかの端末の学習から元に戻ります）。
- 共有をやめるには、`SyncFolder` を空にします。フォルダーのファイルは残るので、要らなければ削除してください。

## 候補に出さない語

変換中に候補を選んで Ctrl+Shift+Delete を押すと、その読みでは今後その候補を出しません（予測にも出しません）。いらない絵文字や記号、変換するたびに出る誤った語を消すのに使います。学習していた候補なら、学習も消します。読みと同じひらがなの候補は消せません。

- 消した語は `blocked.tsv`（Linux は `~/.local/share/aster/`、Windows は `%APPDATA%\Aster\`）に、読みと語をタブで区切って 1 行ずつ入ります。すべてのアプリで共通で、ファイルを書き換えると次の変換から使われます。読みを空にした行（タブで始まる行）は、すべての読みでその語を出しません。
- 元に戻すには、Windows は設定画面の「ユーザー辞書」で選んで「出すようにする」を押し、Linux は「Aster の設定」の「候補に出さない語」で選んで「また候補に出す」を押します（ファイルからその行を消しても同じです）。
- `SyncFolder` を使っていれば、加えた語も元に戻した語も、ほかの端末に伝わります。

## 確定の取り消しと再変換

- **確定の取り消し**: 確定した直後に Ctrl+BackSpace を押すと、確定した文字列を消して変換中の状態に戻します。その確定で新しく覚えた学習も取り消します。ほかのキーを押したあとや、カーソルを動かしたあとでは取り消せません（キーはアプリにそのまま渡ります）。
- **再変換**: 確定済みの文字列を選択して変換キーを押すと、読みを調べて変換し直します。Esc で元の文字列に戻ります。40 文字までで、改行を含む選択と、読みが分からない文字列では何もしません。変換キーのないキーボードでは、キーの割り当ての `Reconvert` を設定してください。

どちらも、カーソルの周りの文字列を入力メソッドに伝えるアプリでだけ使えます。端末などの伝えないアプリでは何もせず、キーをアプリに渡します。

## アプリごとの設定

`OffApps` と `NoLearningApps`（と `AppProfiles` の `=` の左）には、アプリの名前をカンマか空白で区切って書きます。名前に空白を含むアプリは、カンマで区切ります（`Adobe Premiere Pro.exe, Code.exe`）。大文字と小文字、`.exe` の有無は区別しません。

- Linux: Fcitx5 が受け取るプログラム名です（`firefox`、`foot` など）。`org.mozilla.firefox` のような名前は、最後の部分だけでも指定できます。名前は、`fcitx5-diagnose` の出力の `program:` で確かめられます。名前を伝えないアプリには使えません。
- Windows: 実行ファイルの名前です（`Code.exe`、`WindowsTerminal` など）。

`OffApps` のアプリでは、入力欄に最初に移ったときだけオフになります。Linux では、Fcitx5 の入力メソッドの一覧で Aster より前にキーボードがあることが必要です。

## 使用状況

学習した候補の件数、選んだ回数の合計、この 1 週間に選んだ候補の数、ユーザー辞書と候補に出さない語の数、よく選ぶ候補は、設定画面の「学習」で見られます。Linux では `aster-cli --stats` でも見られます（どちらもファイルを読むだけで、どこにも送りません）。

### 学習した候補の一覧

学習した候補を、回数の多い順に全部見て、要らないものを消せます。

- Windows: 設定画面の「学習」。語か読みで探し、選んで（複数選べます）「選んだ候補の学習を削除」を押します。
- Linux: 「Aster の設定」の「学習」。`aster-cli --history`（`aster-cli --history きょう` のように、語か読みで絞り込めます）で見て、`aster-cli --forget きょう 京` で消します。Fcitx5 を動かしたまま使えます。

## バックアップ

設定、ユーザー辞書、用途別の辞書、学習した候補、候補に出さない語を 1 つのファイルに保存し、別のパソコンや入れ直した環境に戻せます。

- Windows: 設定画面の「その他」の「ファイルに保存...」と「ファイルから戻す...」
- Linux: 「Aster の設定」の「バックアップ」。`aster-cli --backup ファイル` と `aster-cli --restore ファイル` でもできます（コマンドで戻した設定は、Fcitx5 を `fcitx5 -rd` で再起動すると使われます）

戻すとき、辞書、学習した候補、候補に出さない語は、今あるものに加えるだけで、消しません。設定は置き換えて、直前のものを `aster.conf.bak`（Windows は `config.ini.bak`）に残します。設定を戻せるのは同じ OS の間だけですが、ほかのデータは Linux と Windows の間でも移せます。モデルや辞書のパス、`SyncFolder`、`Threads`、`UseGpu`、ローマ字表のファイルのパスはパソコンごとに違うので、保存しません。

**このファイルは暗号化しません。** 学習した語と、その直前の文字列がそのまま入ります。

## 学習を止める

画面の共有中など、入力した語を覚えさせたくないときは、学習を一時的に止められます。止めている間は、学習した候補も表示しません（ユーザー辞書は使います）。入力中は「学習停止中」と表示されます。

- Linux: Fcitx5 のトレイアイコンのメニューの「学習を止める」。Fcitx5 を再起動すると元に戻ります。
- Windows: タスクバーの「あ」を右クリックして「学習を止める」。すべてのアプリで止まり、サインアウトすると元に戻ります。
- キーで切り替えるには、キーの割り当ての `PauseLearning`（Windows は `KeyPauseLearning`）を設定します。

## Discord への表示

設定の `DiscordPresence` を有効にすると（Windows は `%APPDATA%\Aster\config.ini` に `DiscordPresence=true`）、Aster で入力している間、Discord のプロフィールに「日本語を入力中」と、その日に確定した文字数と変換の回数（例: 今日 1,234 文字・56 回変換）が表示されます。最後に入力してから 5 分たつと消えます。

- 入力した文字や読みは送りません。送るのは文字数と変換の回数だけです。パスワード欄での入力は数えません。
- 数はその日のもので、日付が変わると 0 に戻ります。Fcitx5 や `aster-server` を再起動したときも 0 に戻ります。
- 同じパソコンで動いている Discord のデスクトップアプリとだけやり取りします（Linux は `$XDG_RUNTIME_DIR/discord-ipc-0` など、Windows は `\\.\pipe\discord-ipc-0`）。Flatpak と Snap の Discord にも対応しています。
- Aster の画像の右下に、使っている OS のロゴ（Windows、Arch、Fedora、Ubuntu）が小さく付きます。ほかのディストリビューション（派生版を含む）では付きません。送るのは OS の名前だけで、バージョンは送りません。
- 表示には、このリポジトリを開く「GitHub」ボタンが付きます（Discord の仕様で、ボタンはほかの人からだけ見えます）。
- 入力していないときも表示し続けるには、`DiscordAlways` も有効にします。5 分以上入力していない間は「待機中」と表示し、経過時間は表示を始めてからの時間になります。Windows では `aster-server` が動いている間（Aster を使ったアプリがある間）表示します。
- 自分で作った Discord のアプリケーションを使う場合は、`DiscordClientId` にその Application ID を設定します。

## 更新の確認

Aster は 1 時間に 1 回、GitHub の API（`https://api.github.com/repos/katabame/aster/releases/latest`）に最新のリリースを問い合わせ、新しい版があれば 1 度だけ通知します（Linux は Fcitx5 の通知、Windows はタスクバーの通知。クリックでリリースのページを開きます）。最初の確認は起動の 1 分後です。送るのは通常の HTTPS リクエスト（User-Agent は `Aster/<バージョン>`）だけで、入力した内容などは送りません。自動でインストールはしません。

止めるには設定の `CheckForUpdates` を無効にします（Windows は `%APPDATA%\Aster\config.ini` に `CheckForUpdates=false`）。`aster-cli --check-update` で手動で確認できます。

## CLI

```sh
./build/aster-cli -r kyouhaiitenkidesune
./build/aster-cli -c "鉄道の歴史を調べた。" きしゃがはしる
./build/aster-cli -P ありがと      # 読みの続きを予測してから変換
./build/aster-cli -l 4 へんかんかのうなもじ   # 先頭の 4 文字だけを変換（部分変換）
./build/aster-cli -M きょうはいいてんきですね # Mozc 方式の変換だけ（区切りとコストを表示）
./build/aster-cli -C "が良いので散歩した" てんき # カーソルの右の文章（右文脈）を付けて変換
./build/aster-cli --notation "ください できる" きてください # 先に出す表記を試す
./build/aster-cli --stats            # 学習の件数と、よく選ぶ候補（~/.local/share/aster のファイルから）
```

## 実装メモ

- zenz の GGUF は独自の pre-tokenizer 名 `gpt2-small-japanese-char` を持ち、upstream の llama.cpp では読み込めません。BPE の merges が文字境界をまたがないため、読み込み時に `kv_overrides` で `default` に差し替えています（モデルファイルは変更しません）。
- プロンプト形式: `[U+EE03 profile][U+EE02 左文脈]U+EE00<カタカナ読み>U+EE01<出力></s>`
- 入力の状態遷移（キー操作・変換・予測・学習）は `src/session.cpp` にあり、Fcitx5 アドオン（`src/engine.cpp`）と Windows の TSF テキストサービス（`windows/tip/`）が共有します。

## ライセンス

Aster のソースコードは [MIT License](LICENSE) です。

zenz モデル（Miwa-Keita/zenz-v3.2-small-gguf）は CC-BY-SA-4.0 です。単語辞書は Mozc のオープンソース辞書（IPAdic ベース。ライセンスは取得時に `dictionary-LICENSE.txt` として保存されます）から作ります。英単語リストは [wikipedia-word-frequency](https://github.com/IlyaSemenov/wikipedia-word-frequency)（MIT License、英語版 Wikipedia の単語頻度）から作ります（`english-LICENSE.txt`）。記号・顔文字・単漢字・異体字・誤読の一覧（`data/mozc-extras.tsv`）は Mozc のデータから `scripts/build-mozc-extras.py` で作っています（`data/mozc-extras-LICENSE.txt`）。単語辞書には Mozc の手動追加語（`dictionary_manual`）も含めます。Mozc 方式の変換には、同じ Mozc の辞書データの品詞の接続コスト（`connection_single_column.txt`）と品詞の一覧（`id.def`）をそのまま使います（`mozc-connection.txt`、`mozc-pos.txt`）。郵便番号の住所（`data/postal-codes.tsv`）は[日本郵便の郵便番号データ](https://www.post.japanpost.jp/service/search/zipcode/download/utf-zip.html)（2026 年 11 月 24 日更新分。日本郵便は著作権を主張せず、自由に配布できるとしています。`data/postal-codes-LICENSE.txt`）から `scripts/build-postal.py` で作っています。AZIK のローマ字表（`data/romaji-azik.tsv`）は [toriwasa/azik-roman-table](https://github.com/toriwasa/azik-roman-table)（CC0 1.0）から `scripts/build-azik.py` で作っています（`data/romaji-azik-LICENSE.txt`。AZIK の公式の配布物ではありません）。漢字の部品（`data/kanji-parts.tsv`）は、[EDRDG](https://www.edrdg.org/) の [KRADFILE](https://www.edrdg.org/krad/kradinf.html) と [KANJIDIC](https://www.edrdg.org/wiki/index.php/KANJIDIC_Project)（CC BY-SA 4.0、`data/kanji-parts-LICENSE.txt`）から `scripts/build-kanji-parts.py` で作っています。英訳（`data/translations.tsv`）は EJDict-hand から `scripts/build-translations.py` で作っています（`data/translations-LICENSE.txt`）。絵文字コードの一覧（`data/emoji-shortcodes.tsv`）は [iamcal/emoji-data](https://github.com/iamcal/emoji-data)（Slack と同じコード）と GitHub の [gemoji](https://github.com/github/gemoji) の別名から `scripts/build-shortcodes.py` で作っています（どちらも MIT License、`data/emoji-shortcodes-LICENSE.txt`）。意味の表示には、英単語は [EJDict-hand](https://github.com/kujirahand/EJDict)（パブリックドメイン、`ejdict-LICENSE.txt`）、日本語は[ウィクショナリー日本語版](https://ja.wiktionary.org/)（CC BY-SA 4.0、`data/wiktionary-meanings-LICENSE.txt`。2026 年 12 月 1 日のダンプから `scripts/build-wiktionary.py` で作った `data/wiktionary-meanings.tsv`）を使い、ウィクショナリーにない語は [日本語 WordNet](https://github.com/bond-lab/wnja) 1.1（NICT、`wordnet-LICENSE.txt`）で補います。日本語 WordNet の説明は英語版 WordNet の定義の翻訳なので、表現が硬いことがあります。Linux のパッケージには同梱せず、`aster-download-model` で取得します。Windows のインストーラはモデル（無改変）、辞書、Mozc の絵文字データ、英単語リスト、意味のデータを同梱し、それぞれのライセンス表記と、静的に組み込んだ llama.cpp（MIT）と、Vulkan と SPIR-V のヘッダーのライセンスを `licenses\` に入れています。
