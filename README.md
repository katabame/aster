# Aster

Linux（Fcitx5）と Windows で使える日本語入力（IME）です。ニューラルかな漢字変換 [Zenzai](https://github.com/azooKey/AzooKeyKanaKanjiConverter/blob/main/Docs/zenzai.md) を、手元のパソコンの中で動かします。前後の文章を読んで変換し、入力した内容を外に送ることはありません。

[インストール](#インストール)｜[基本の使い方](#基本の使い方)｜[くわしい説明](#くわしい説明)｜[ブラウザーで試す](https://aster.kataba.me/try/)｜[リリース](https://github.com/katabame/aster/releases)

## できること

**変換**

- 前後の文章に合わせたかな漢字変換。文節ごとの選び直し、確定の取り消し、再変換もできます
- 入力中の予測（ありがと → ありがとうございます）と、選んだ候補の学習（齋藤 を選ぶと、ほかの文でも 齋藤）。自分で書いた文章から、名前や用語をまとめて覚えることもできます
- 打ち間違いの補正（arigatuo → もしかして: ありがとう）と、書いた文章の見直し（以外と簡単 → 意外と簡単）
- 選んだ文章の文体や表記をそろえる（本だ。 → 本です。、見て下さい． → 見てください。）、語を言い換える（重要な → 大切な、使って → 用いて）、このパソコンで動く LLM に書き換えさせる、日付や数の書き方を変える（2026/12/27 → 令和8年12月27日）、読みと意味を調べる
- 文章の見直し（脱字、ら抜き、慣用句の誤り、文体の混在など）と、チャットで Enter を押す前の確認（既定では無効）
- 日本語で打って英語で入れる（明日の会議は3時からです → The meeting tomorrow starts at 3 pm.）。英語の文章を日本語にすることもできます。小さな翻訳モデルをこのパソコンの中で動かし、文章はどこにも送りません
- 同音異義語の使い分け（候補の横に短い意味を並べます）

**候補**

- 住所（市区町村の後の町名は、日本郵便のデータで変換します）と、その郵便番号
- 日付・営業日・時間・計算・単位・郵便番号（きょう → 2026/12/16、3えいぎょうびご → 2026/12/21、`14:35-15:10` → 35分、`12*3=` → 36、`1000えんの3わりびき` → 700円、1000001 → 東京都千代田区千代田）
- 絵文字・記号・顔文字（すし → 🍣、ひだり → ←、`:+1:` → 👍）
- 英訳・ローマ字（りんご → apple、とうきょう → Tokyo）
- 読めない漢字を、部品（さんずいあお → 清）か手書きで探す、ふりがなを付ける（学校（がっこう））

**入力方式**

- ローマ字（AZIK も可。表は設定画面で編集できます）、JIS かな入力、親指シフト（NICOLA）、新下駄配列や薙刀式などの定義ファイル（.yab、.bnz）、ローマ字の同時押し（D+S → です のように、語を 1 回で入れる表も使えます。判定の時間は、自分の指に合わせられます）
- 英単語の入力と補完（Shift+英字で開始）。ローマ字に混ぜて打った英単語も見分けます（kyouhagithubnipushsuru → 今日はgithubにpushする）。英文も続けて打てます（git push origin main）
- URL、ファイル名、小数などは打ったとおりに（https://…、main.cpp、3.14）。端末のコマンド（/clear、!ls）も、オンのまま打てます
- ライブ変換

**辞書とデータ**

- ユーザー辞書。Mozc、Google 日本語入力、MS-IME から書き出した辞書も取り込めます
- 固有名詞の辞書（Wikipedia の見出しから 69 万件。いながきくるみ → 稲垣来泉）
- 定型文（名前などを埋める穴も作れます）、用途別の辞書、好みの表記（下さい → ください、三人 → 3人）
- バックアップと、ほかの端末との共有

## インストール

Intel・AMD（x86_64）と ARM（64 ビット）のパソコンで使えます。

### Windows 10 / 11

1. [Releases](https://github.com/katabame/aster/releases) の `aster-*-windows-x64-setup.exe`（ARM 版の Windows 11 では `aster-*-windows-arm64-setup.exe`）を実行します。モデルと辞書も入っています。
2. Win+Space で「Aster」に切り替えます（キーボードの一覧に自動で追加されます。場所は、設定 → 時刻と言語 → 言語と地域 → 日本語 → キーボード）。
3. 半角/全角キー（US キーボードでは Alt+`）でオンにします。タスクバーの「あ / A」でも切り替えられます。

Intel・AMD では、AVX2 に対応した CPU（Intel Haswell / AMD Excavator 以降）が必要です。更新は、新しい版の通知か「Aster の設定」の「更新」から、ブラウザーを開かずにできます（[くわしい説明](docs/settings.md#更新のしかたとリリースノート)）。再起動は不要ですが、開いたままのアプリは、開き直すまで古い版を使います（エクスプローラーなどは、サインインし直すまで）。

### Linux（Fcitx5）

1. パッケージのリポジトリを登録して、Aster を入れます。次からは、いつものシステムの更新で新しい版になります。

   **Fedora 45**（途中で、[署名の鍵](docs/settings.md#linux-のパッケージ)を使うかどうかを聞かれます）

   ```sh
   sudo dnf config-manager addrepo --from-repofile=https://aster.kataba.me/aster.repo
   sudo dnf install fcitx5-aster
   ```

   **Ubuntu 26.04、26.10**

   ```sh
   sudo wget -O /etc/apt/sources.list.d/aster.sources https://aster.kataba.me/ubuntu/$(lsb_release -cs).sources
   sudo apt update
   sudo apt install fcitx5-aster
   ```

   **Arch Linux**（Intel・AMD だけ）

   ```sh
   curl -fsS https://aster.kataba.me/aster.asc | sudo pacman-key --add -
   sudo pacman-key --lsign-key BD23B96CFF46383CA7BE5E71709E1FE3CB9EAD2B
   printf '\n[aster]\nServer = https://aster.kataba.me/arch/$arch\n' | sudo tee -a /etc/pacman.conf
   sudo pacman -Syu fcitx5-aster
   ```

   設定画面も入ります（Qt 6 を使います）。[ファイルをダウンロードして入れる](docs/settings.md#ダウンロードして入れる)こともできます。

2. モデルと辞書（約 180 MB）を取得し、Fcitx5 を再起動します。

   ```sh
   aster-download-model
   fcitx5 -rd
   ```

   設定画面の「データ」でも取得できます（[モデルと辞書の取得](docs/settings.md#モデルと辞書の取得)）。

3. `fcitx5-configtool` で、入力メソッドに「Aster」を追加します。

Intel・AMD では AVX2 に対応した CPU（Intel Haswell / AMD Excavator 以降）、ARM では ARMv8.2 の dotprod 命令に対応した CPU（Raspberry Pi 5 など）が必要です。対応していない CPU（Raspberry Pi 4 など）ではモデルが動かず、辞書だけの変換になります。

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
| 変換し直す（オフのまま打ったローマ字も） | カーソルをその右に置いて Alt+; か変換キー |
| 選択した文字列を変える（カタカナ、ふりがな、文体、敬語、表記、言い換え、英語、日付や数の書き方、LLM での書き換えなど）、読みと意味を調べる | 文字を選択して Alt+;（変換中の候補にも使える） |
| 書いた文章の誤変換を探す | 文章を選択して Ctrl+Shift+H |
| ほかの操作（最近の確定、学習を止める、設定など）を選ぶ | Alt+; の一覧の最後の「ほかの操作…」 |
| ユーザー辞書に登録する | 変換中、確定の直後、文字の選択中に Ctrl+Shift+D |
| 候補を今後出さない | 変換中に Ctrl+Shift+Delete |

すべてのキーと、割り当ての変え方は [キー操作](docs/keys.md) にあります。

設定画面は次の方法で開きます。

- **Windows**: スタートメニューの「Aster の設定」か、タスクバーの「あ」を右クリックして「設定...」
- **Linux**: アプリの一覧の「Aster の設定」（`aster-settings`）

ライブ変換、続きの予測、誤変換の指摘、固有名詞の辞書、GPU での変換などは、最初は無効です。[既定で無効の機能](docs/settings.md#既定で無効の機能) から選べます。

## くわしい説明

| 文書 | 内容 |
|---|---|
| [キー操作](docs/keys.md) | すべてのキー、文節ごとの変換、キーの割り当て |
| [入力方式](docs/input.md) | ローマ字表、AZIK、かな入力、親指シフト、自分のかな配列、同時押し、ライブ変換、英単語、絵文字コード、端末のコマンド、打ち間違いの補正 |
| [変換と候補](docs/conversion.md) | 日付・計算、漢字の部品、ふりがな、続きと文全体の予測、誤変換の指摘、文章の見直し、文体と表記をそろえる、言い換え、日付や数の書き方、語を調べる、英語にする、LLM での書き換え、取り消しと再変換、最近の確定の一覧、表記の好み |
| [辞書と学習](docs/dictionary.md) | ユーザー辞書、定型文、固有名詞の辞書、学習の管理、文章から学ぶ、ほかの端末との共有、バックアップ |
| [設定](docs/settings.md) | すべての設定、アプリごとの設定（端末だけライブ変換を止める、など）、モデルと辞書の取得、入力の記録、Discord への表示、Linux のパッケージ |
| [開発](docs/development.md) | ビルド、パッケージ作り、コマンドラインの道具、変換の仕組み |
| [データの出典とライセンス](docs/licenses.md) | モデル、辞書、同梱しているデータ |

## プライバシー

- 変換はすべて手元のパソコンの中で行います。入力した内容は送りません。
- 通信するのは、1 時間に 1 回の[更新の確認](docs/settings.md#更新の確認)（GitHub。止められます）、設定画面で更新やリリースノートを見るとき、Linux でモデルと辞書を取得するとき、[翻訳のモデル](docs/conversion.md#英語にする)を取得するとき（使う人だけ）だけです。[Discord への表示](docs/settings.md#discord-への表示)を有効にすると、文字数と変換の回数を、同じパソコンの Discord アプリに渡します。
- [LLM での書き換え](docs/conversion.md#llm-で書き換える)（最初は無効）を使うと、選択した文章を、同じパソコンで動いている LLM のサーバーに渡します。ほかのパソコンには送りません。
- 学習した語と、その直前の文字列（最大 10 文字）は、暗号化せずに手元のファイルに保存します。[共有](docs/dictionary.md#ほかの端末との共有)と[バックアップ](docs/dictionary.md#バックアップ)のファイルにも入ります（この 2 つは、合言葉を決めて暗号化できます）。パスワード欄では学習しません。[学習を止める](docs/dictionary.md#学習を止める)こともできます。
- [入力の記録](docs/settings.md#入力の記録)（最初は無効）に残すのは、1 日ごとの文字数、変換の回数、打つ速さだけです。

## 困ったとき

不具合や要望は [Issues](https://github.com/katabame/aster/issues) に書いてください。Windows のログは `%LOCALAPPDATA%\Aster\` にあります。

## ライセンス

Aster のソースコードは [MIT License](LICENSE) です。zenz モデルは CC-BY-SA-4.0、単語辞書は Mozc のオープンソース辞書（IPAdic ベース）から作っています。ほかのデータも含めた一覧は [データの出典とライセンス](docs/licenses.md) にあります。
