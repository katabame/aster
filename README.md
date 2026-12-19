# Aster

Linux（Fcitx5）と Windows で使える日本語入力（IME）です。ニューラルかな漢字変換 [Zenzai](https://github.com/azooKey/AzooKeyKanaKanjiConverter/blob/main/Docs/zenzai.md) を、手元のパソコンの中で動かします。前後の文章を読んで変換し、入力した内容を外に送ることはありません。

[インストール](#インストール)｜[基本の使い方](#基本の使い方)｜[くわしい説明](#くわしい説明)｜[リリース](https://github.com/katabame/aster/releases)

## できること

**変換**

- 前後の文章に合わせたかな漢字変換。文節ごとの選び直し、確定の取り消し、再変換もできます
- 入力中の予測（ありがと → ありがとうございます）と、選んだ候補の学習
- 打ち間違いの補正（arigatuo → もしかして: ありがとう）と、書いた文章の見直し（以外と簡単 → 意外と簡単）
- 同音異義語の使い分け（候補の横に短い意味を並べます）

**候補**

- 日付・計算・単位・郵便番号（きょう → 2026/12/16、`12*3=` → 36、1000001 → 東京都千代田区千代田）
- 絵文字・記号・顔文字（すし → 🍣、ひだり → ←、`:+1:` → 👍）
- 英訳・ローマ字（りんご → apple、とうきょう → Tokyo）
- 読めない漢字を部品で探す（さんずいあお → 清）、ふりがなを付ける（学校（がっこう））

**入力方式**

- ローマ字（AZIK や自作の表も可）、JIS かな入力、親指シフト（NICOLA）、ローマ字の同時押し
- 英単語の入力と補完（Shift+英字で開始）、ライブ変換

**辞書とデータ**

- ユーザー辞書。Mozc、Google 日本語入力、MS-IME から書き出した辞書も取り込めます
- 定型文、用途別の辞書、好みの表記（下さい → ください）
- バックアップと、ほかの端末との共有

## インストール

Intel・AMD（x86_64）と ARM（64 ビット）のパソコンで使えます。ファイルは [Releases](https://github.com/katabame/aster/releases) にあります。

### Windows 10 / 11

1. `aster-*-windows-x64-setup.exe`（ARM 版の Windows 11 では `aster-*-windows-arm64-setup.exe`）を実行します。モデルと辞書も入っています。
2. Win+Space で「Aster」に切り替えます（キーボードの一覧に自動で追加されます。場所は、設定 → 時刻と言語 → 言語と地域 → 日本語 → キーボード）。
3. 半角/全角キー（US キーボードでは Alt+`）でオンにします。タスクバーの「あ / A」でも切り替えられます。

Intel・AMD では、AVX2 に対応した CPU（Intel Haswell / AMD Excavator 以降）が必要です。更新するときも、新しいインストーラをそのまま実行します。再起動は不要ですが、開いたままのアプリは、開き直すまで古い版を使います（エクスプローラーなどは、サインインし直すまで）。

### Linux（Fcitx5）

1. パッケージを入れます。

   | ディストリビューション | コマンド |
   |---|---|
   | Fedora 45 | `sudo dnf install ./fcitx5-aster-*.rpm` |
   | Ubuntu 26.04、26.10 | `sudo apt install ./fcitx5-aster_*.deb` |
   | Arch Linux | `sudo pacman -U fcitx5-aster-*.pkg.tar.zst` |

   ファイル名の `x86_64`・`amd64` が Intel・AMD 用、`aarch64`・`arm64` が ARM 用です（Arch Linux は x86_64 だけ）。Ubuntu では、`ubuntu26.04` か `ubuntu26.10` の、使っている版のものを選びます。設定画面も入っています（Qt 6 を使います）。

2. モデルと辞書（約 180 MB）を取得し、Fcitx5 を再起動します。

   ```sh
   aster-download-model
   fcitx5 -rd
   ```

   設定画面の「データ」でも取得できます（[モデルと辞書の取得](docs/settings.md#モデルと辞書の取得)）。

3. `fcitx5-configtool` で、入力メソッドに「Aster」を追加します。

Ubuntu と Arch のパッケージには、AVX2 に対応した CPU が必要です。ARM 用の Ubuntu のパッケージには、ARMv8.2 の dotprod 命令に対応した CPU が必要です（Raspberry Pi 5 は使えます。Pi 4 ではモデルが動かず、辞書だけの変換になります）。Fedora のパッケージは、システムの llama-cpp を使います。

ほかの環境では、[ソースからビルド](docs/development.md)できます。

## 基本の使い方

読みをローマ字で打ち、Space で変換して、Enter で確定します。

| したいこと | キー |
|---|---|
| 変換する / 次の候補 | Space |
| 候補を番号で選ぶ | 1〜9 |
| 予測から選ぶ | 入力中に Tab |
| ひらがな / カタカナ / 半角カナにする | F6 / F7 / F8 |
| 英数字にする（全角 / 半角） | F9 / F10 |
| 文節を選ぶ | 変換中に ← / → |
| 区切りを変える | 変換中に Shift+← / → |
| 英単語を打つ | Shift+英字で開始、Space で終了 |
| 確定を取り消す | 確定の直後に Ctrl+BackSpace |
| 変換し直す（オフのまま打ったローマ字も） | 文字を選択して変換キー |
| 書いた文章の誤変換を探す | 文章を選択して Ctrl+Shift+H |
| ユーザー辞書に登録する | 変換中、確定の直後、文字の選択中に Ctrl+Shift+D |
| 候補を今後出さない | 変換中に Ctrl+Shift+Delete |

すべてのキーと、割り当ての変え方は [キー操作](docs/keys.md) にあります。

設定画面は次の方法で開きます。

- **Windows**: スタートメニューの「Aster の設定」か、タスクバーの「あ」を右クリックして「設定...」
- **Linux**: 変換や入力の設定は `fcitx5-configtool`、辞書・学習・データ・バックアップは「Aster の設定」（`aster-settings`）

ライブ変換、続きの予測、誤変換の指摘、GPU での変換などは、最初は無効です。[既定で無効の機能](docs/settings.md#既定で無効の機能) から選べます。

## くわしい説明

| 文書 | 内容 |
|---|---|
| [キー操作](docs/keys.md) | すべてのキー、文節ごとの変換、キーの割り当て |
| [入力方式](docs/input.md) | ローマ字表、AZIK、かな入力、親指シフト、同時押し、ライブ変換、英単語、絵文字コード、打ち間違いの補正 |
| [変換と候補](docs/conversion.md) | 日付・計算、漢字の部品、ふりがな、続きの予測、誤変換の指摘、文章の見直し、取り消しと再変換、表記の好み |
| [辞書と学習](docs/dictionary.md) | ユーザー辞書、定型文、学習の管理、ほかの端末との共有、バックアップ |
| [設定](docs/settings.md) | すべての設定、アプリごとの設定、モデルと辞書の取得、Discord への表示 |
| [開発](docs/development.md) | ビルド、パッケージ作り、コマンドラインの道具、変換の仕組み |
| [データの出典とライセンス](docs/licenses.md) | モデル、辞書、同梱しているデータ |

## プライバシー

- 変換はすべて手元のパソコンの中で行います。入力した内容は送りません。
- 通信するのは、1 時間に 1 回の[更新の確認](docs/settings.md#更新の確認)（GitHub。止められます）と、Linux でモデルと辞書を取得するときだけです。[Discord への表示](docs/settings.md#discord-への表示)を有効にすると、文字数と変換の回数を、同じパソコンの Discord アプリに渡します。
- 学習した語と、その直前の文字列（最大 10 文字）は、暗号化せずに手元のファイルに保存します。[共有](docs/dictionary.md#ほかの端末との共有)と[バックアップ](docs/dictionary.md#バックアップ)のファイルにも、そのまま入ります。パスワード欄では学習しません。[学習を止める](docs/dictionary.md#学習を止める)こともできます。

## 困ったとき

不具合や要望は [Issues](https://github.com/katabame/aster/issues) に書いてください。Windows のログは `%LOCALAPPDATA%\Aster\` にあります。

## ライセンス

Aster のソースコードは [MIT License](LICENSE) です。zenz モデルは CC-BY-SA-4.0、単語辞書は Mozc のオープンソース辞書（IPAdic ベース）から作っています。ほかのデータも含めた一覧は [データの出典とライセンス](docs/licenses.md) にあります。
