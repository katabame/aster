# 設定

[← README に戻る](../README.md)

- [設定のしかた](#設定のしかた)
- [既定で無効の機能](#既定で無効の機能)
- すべての設定: [変換](#変換)、[候補](#候補)、[入力](#入力)、[文字の書き方](#文字の書き方)、[学習と辞書](#学習と辞書)、[LLM で書き換える](#llm-で書き換える)、[候補ウィンドウの見た目](#候補ウィンドウの見た目windows)、[そのほか](#そのほか)
- [アプリごとの設定](#アプリごとの設定)
- [モデルと辞書の取得](#モデルと辞書の取得)
- [入力の記録](#入力の記録)
- [Discord への表示](#discord-への表示)
- [更新の確認](#更新の確認)
- [GNOME で使う](#gnome-で使う): 候補の窓と環境変数
- [診断](#診断): うまく動かないとき
- [Linux のパッケージ](#linux-のパッケージ)

## 設定のしかた

| | 設定画面 | ファイル |
|---|---|---|
| Linux | 「Aster の設定」（`aster-settings`） | `~/.config/fcitx5/conf/aster.conf` |
| Windows | 「Aster の設定」 | `%APPDATA%\Aster\config.ini` |

設定画面は、Linux と Windows で同じ並びです。このページの設定と[キーの割り当て](keys.md#キーの割り当て)のほか、ユーザー辞書の編集と取り込み、学習した候補の検索と削除、[文章から学ぶ](dictionary.md#文章から学ぶ)、候補に出さない語、表記の好み、[ローマ字表の編集](input.md#表の編集)、[入力の記録](#入力の記録)の表示、[更新とリリースノート](#更新のしかたとリリースノート)、バックアップができます。上の検索欄に「ライブ」や `LiveConversion` のように打つと、設定を名前で探せます。

- **Linux**: アプリの一覧の「Aster の設定」で開きます。変更はすぐに保存し、すぐに使われます。既定と違う設定には ↺ が付き、押すと既定に戻ります。[モデルと辞書の取得](#モデルと辞書の取得)もできます。同じ設定は `fcitx5-configtool` でも変えられます。
- **Windows**: スタートメニューの「Aster の設定」か、タスクバーの「あ」の右クリックメニューの「設定...」で開きます。変更は「適用」か「OK」で保存し、入力欄に次に移ったときから使われます。

`config.ini` は直接書き換えることもできます（UTF-8。設定画面は、コメントや知らない項目をそのまま残します）。

```ini
[Aster]
Profile=山田/エンジニア
NumCandidates=8
EnableEmoji=false
```

## はじめに、試し打ち

- **はじめに**: 設定画面の左下の「はじめに...」を押すと、入力方式、ライブ変換、予測と知らせ、書き方、キー（MS-IME 風・ATOK 風）、固有名詞の順に、よく使う設定を選べます。どのページにも打って試せる欄があり、最後にまとめて保存します。途中でやめれば、何も変わりません。
- **試し打ち**: 設定画面の下にある欄は、画面の今の設定で打てます（Windows では、保存する前の設定でも）。打ったものは学習せず、入力の記録にも数えません。辞書への登録と、クリップボードからの貼り付けもできません。
- 変換する語の辞書と、GPU・スレッドの数は、試し打ちでも今動いているものと同じです。Windows では、表記・数の書き方・固有名詞の辞書は、保存した後に試し打ちにも効きます。

## 既定で無効の機能

好みや環境によって合わないことがあるので、最初は無効にしています。

| 機能 | 設定 |
|---|---|
| [ライブ変換](input.md#ライブ変換): 入力しながら変換する | `LiveConversion` |
| [句点で確定する](input.md#句点で確定する): ライブ変換中に 。！？ を打つと確定する | `CommitOnPeriod` |
| [言語モデルで並べ直す](conversion.md#言語モデルで候補を並べ直す): 同音語の取り違えを減らす（モデルの取得が必要） | `UseLanguageModel` |
| [続きの予測](conversion.md#続きの予測): 確定した後に、続きの言葉を出す | `PredictNext` |
| [文全体の予測](conversion.md#文全体の予測): 分けて確定した文を、次から予測に出す | `PredictPhrases` |
| [迷った同音語](conversion.md#迷った同音語): 打っている間に、もう一方の同音語を知らせる | `HintHomophones` |
| [送る前の確認](conversion.md#送る前の確認): チャットの Enter の前に、誤変換を知らせる | `CheckBeforeSend` |
| [誤変換の指摘](conversion.md#誤変換の指摘): 同音の誤変換らしい語を知らせる | `CheckHomophones` |
| [登録の提案](dictionary.md#登録の提案): 何度も続けて打った語の登録をすすめる | `SuggestWords` |
| [LLM で書き換える](conversion.md#llm-で書き換える): このパソコンで動く LLM に、選択した文章を直させる | `AssistantUrl` |
| [英語にする](conversion.md#英語にする): 打った文や選択した文章を、このパソコンの中で英語に訳す | （設定はなく、モデルを取得すると使える） |
| [かっこを閉じる](#かっこを閉じる): 「 を打つと「」を入れる | `AutoCloseBrackets` |
| 日本語と英数字の間に空白を入れる | `SpaceAroundAlnum` |
| 数を算用数字か漢数字にそろえる | `NumberStyle` |
| 数字と英字の幅をそろえる | `AlnumWidth` |
| [子音の重ね打ち](input.md#子音の重ね打ち): wwww を「っっっw」にしない | `KeepRepeatedLetters` |
| [記号の幅](#記号の幅): `(` を（、！を `!` で書く、など | `Symbols`、`HalfWidthSymbols` |
| 全角のチルダ（～）を波ダッシュ（〜）にする | `WaveDash` |
| [GPU で変換する](#gpu) | `UseGpu` |
| [かな入力](input.md#かな入力)、[親指シフト](input.md#親指シフト)、[同時押し](input.md#同時押し入力) | `KanaInput`、`ThumbShift`、`ChordInput` |
| [自分のかな配列](input.md#自分のかな配列): 新下駄配列、薙刀式、月配列などの定義ファイルでかなを打つ | `KanaLayout` |
| [語を 1 回で入れる](input.md#語を-1-回で入れる): 同時押しで D+S → です | `ChordTable` |
| [ほかの端末との共有](dictionary.md#ほかの端末との共有)と、その[暗号化](dictionary.md#共有するファイルの暗号化) | `SyncFolder` |
| [入力の記録](#入力の記録): 1 日ごとの文字数、変換の回数、打つ速さを残し、グラフで見る | `KeepUsage` |
| [Discord への表示](#discord-への表示) | `DiscordPresence` |

## 変換

| 設定 | 既定 | 内容 |
|---|---|---|
| `UseContext` | 有効 | カーソルの前（と後ろ）の文章を変換に使う |
| `Profile` | 空 | 変換の参考にするプロフィール（例: `山田/エンジニア`） |
| `AppProfiles` | 空 | アプリごとのプロフィール（例: `Code.exe, foot = 山田/エンジニア; thunderbird = 山田/営業`）。書いていないアプリでは `Profile` を使う |
| `UseLanguageModel` | 無効 | 小さな言語モデルで、上位の[候補を並べ直す](conversion.md#言語モデルで候補を並べ直す)。モデルは別に取得する |
| `LiveConversion` | 無効 | [ライブ変換](input.md#ライブ変換)を使う |
| `CommitOnPeriod` | 無効 | ライブ変換中に 。！？ を打つと、[その文を確定する](input.md#句点で確定する) |
| `EnablePrediction` | 有効 | 入力中に予測候補を出す |
| `NumPredictions` | 4 | 予測候補の数 |
| `PredictNext` | 無効 | 確定した後に、[続きの言葉](conversion.md#続きの予測)を出す |
| `PredictPhrases` | 無効 | 分けて確定した文を 2 回書いたら、[文全体を予測](conversion.md#文全体の予測)に出す |
| `HintHomophones` | 無効 | ライブ変換で、どちらもありそうな同音語があるとき、打っている間に[知らせる](conversion.md#迷った同音語) |
| `CheckHomophones` | 無効 | 同音の誤変換らしい語を、確定した後に[知らせる](conversion.md#誤変換の指摘) |
| `NumCandidates` | 6 | モデルが出す候補の数 |
| `BeamWidth` | 6 | 探索の幅（大きいほど遅い） |
| `Threads` | 0 | 変換に使うスレッドの数（0 で自動: CPU の数の半分で、16 まで。Linux では、ほかのプログラムが CPU を使っていると減らす） |
| `UseGpu` | 無効 | モデルを [GPU](#gpu) で動かす |

### GPU

`UseGpu` を有効にすると、モデルを GPU（Vulkan で動くもの）で動かします。手元の Radeon 8060S では、長い文（16 文字以上）の変換が、CPU のおよそ半分の時間になりました。短い読みでは、ほとんど変わりません。Intel・AMD（x86_64）の Windows と Linux で使えます。ARM では CPU だけです。

Linux では、GPU の Vulkan のドライバーが必要です（多くの環境で最初から入っています。Fedora は `mesa-vulkan-drivers`、Ubuntu は `mesa-vulkan-drivers`、Arch は `vulkan-radeon`・`vulkan-intel` など、NVIDIA は専用のドライバー）。

GPU で読み込めないときや、正しく変換できないときは CPU で動きます。どちらで動いているかは、設定画面の「モデル」に表示します。GPU を試している間に Aster が落ちたときは、次から CPU で動かします。もう一度試すには、いったん無効にして（Windows では「適用」を押し）、有効に戻します。

## 候補

| 設定 | 既定 | 内容 |
|---|---|---|
| `PageSize` | 9 | 1 ページの候補の数（10 まで） |
| `ShowMeanings` | 有効 | 選んでいる候補の意味を表示する |
| `ShowMeaningList` | 有効 | 意味の分かる候補が 2 つ以上並んだとき、候補の横に短い意味を付ける（`ShowMeanings` が有効なときだけ） |
| `EnableEmoji` | 有効 | 絵文字 |
| `EnableSymbols` | 有効 | 記号と顔文字（ひだり → ←、にこにこ → (^^) など） |
| `EnableSingleKanji` | 有効 | 単漢字と旧字体（あい → 藍、学校 → 學校） |
| `EnableKanjiParts` | 有効 | [部品の名前で探した漢字](conversion.md#漢字を部品で探す)（さんずいあお → 清） |
| `EnableDateTime` | 有効 | 日付と時刻（きょう → 2026/12/16、3えいぎょうびご → 2026/12/21、いま → 14:05、`12/31まで` → あと15日、`14:35-15:10` → 35分、にゅーよーくのいま、`1985ねんうまれ` → 41歳 など） |
| `EnableCalculator` | 有効 | 計算の結果（`12*3=` → 36、`1000えんの3わりびき` → 700円、税込と税抜）、数字の別の書き方（1234 → 1,234）、単位の換算、新しい UUID（`uuid`） |
| `EnablePostalCode` | 有効 | 郵便番号の住所（1000001 → 東京都千代田区千代田）と、住所の郵便番号 |
| `EnableTranslations` | 有効 | 英訳（りんご → apple） |
| `EnableRomaji` | 有効 | ローマ字（とうきょう → Tokyo、TOKYO、Tōkyō） |
| `FuriganaStyle` | `paren` | [ふりがな](conversion.md#ふりがな)を付けたとき、最初に出す形。`paren`、`html`、`aozora` |

## 入力

| 設定 | 既定 | 内容 |
|---|---|---|
| `RomajiTable` | 空 | [ローマ字表](input.md#ローマ字表)。空なら標準、`azik` なら AZIK、`romaji.tsv` なら設定画面で作った自分の表、ほかはファイルのパス |
| `KeepRepeatedLetters` | 無効 | [同じ子音を 3 つ以上重ねたとき](input.md#子音の重ね打ち)に「っ」にしない（wwww はそのまま） |
| `KanaInput` | 無効 | JIS 配列の[かなで入力](input.md#かな入力)する |
| `KanaLayout` | 空 | [自分のかな配列](input.md#自分のかな配列)。空なら使わず、`layout.txt` なら設定画面で読み込んだもの、ほかはファイル（UTF-8 か UTF-16）のパス |
| `ThumbShift` | 無効 | [親指シフト](input.md#親指シフト)（NICOLA）で入力する |
| `ThumbLeftKey` / `ThumbRightKey` | `Muhenkan` / `Henkan` | 左 / 右の親指キー |
| `ThumbShiftTime` | 100 | 親指シフトで同時とみなす時間（ミリ秒） |
| `ChordInput` | 無効 | ローマ字の[同時押し](input.md#同時押し入力)で入力する |
| `ChordTiming` | 空 | 同時に押したとみなす時間（ミリ秒の数を 6 つ。[指に合わせる](input.md#判定を指に合わせる)で決まる）。空なら標準の `25, 50, 90, 60, 50, 60` |
| `ChordTable` | 空 | 同時押しで[語を 1 回で入れる](input.md#語を-1-回で入れる)表。空なら使わず、`standard` なら付属の表（D+S → です）、`chords.txt` なら自分の表、ほかはファイルのパス |
| `CorrectTypos` | 有効 | [打ち間違い](input.md#打ち間違いの補正)（arigatuo → ありがとう）と、[覚え間違い](conversion.md#候補に出るもの)（しゅみれーしょん → シミュレーション）を直した候補を出す |
| `CorrectKeyShift` | 有効 | 手が 1 キー横にずれた入力を直す（lupijs → きょうは） |
| `CorrectEnglish` | 有効 | [かなのまま打った英単語](input.md#かなのまま打った英単語correctenglish)と[英文](input.md#英文を続けて打つ)を見分ける（へっぉ → hello、ぎてゅbに → githubに、`push␣it` → push it） |
| `KeepTyped` | 有効 | [URL、ファイル名、数の記号など](input.md#打ったとおりに入れる文字列)を打ったとおりに入れる（https://…、main.cpp、3.14） |
| `EnableEnglishCompletion` | 有効 | 英単語モードで英単語を補完する |
| `EnableEmojiShortcodes` | 有効 | `:+1:` のような[絵文字コード](input.md#絵文字コード)を使う |

キーの割り当ては [キー操作](keys.md#キーの割り当て) にあります。

## 文字の書き方

| 設定 | 既定 | 内容 |
|---|---|---|
| `Punctuation` | `、。` | 句読点。`、。`、`，．`、`，。`、`、．` のどれか |
| `Symbols` | 空 | 全角で書くか半角で書くかを決める記号。[使いたい形を並べる](#記号の幅)（例: `（）：!?`） |
| `HalfWidthSymbols` | 無効 | ！？〜 を半角の ! ? ~ で入力する（`Symbols` に `!?~` を並べたのと同じ） |
| `WaveDash` | 無効 | 候補の全角のチルダ（～、U+FF5E）を波ダッシュ（〜、U+301C）にする（あ～ → あ〜）。`~` を打って入るのは、もともと 〜 です |
| `FullWidthSpace` | 有効 | Space で全角の空白を入れる（[英文](input.md#英文を続けて打つ)のすぐ後では半角） |
| `KeypadDirect`（Windows） | 無効 | 何も入力していないとき、テンキーの数字と記号は、変換せずにそのまま入れる（入力中は、これまでどおり一緒に変換する）。Linux では、いつもそのまま入る |
| `NumberStyle` | `keep` | 数の書き方。`keep`（変換結果のまま）、`arabic`（3人、20分前、500円）、`kanji`（三人、二十分前、五百円）。[くわしく](conversion.md#数の書き方) |
| `LatinNames` | `all` | [略語と製品名](conversion.md#略語と製品名)を英字で先に出す。`all`（えーぴーあい → API、でぃすこーど → Discord）、`abbreviations`（略語だけ）、`none`（変えない） |
| `AlnumWidth` | `keep` | 変換した数字と英字の幅。`keep`（変換結果のまま）、`half`（半角）、`full`（全角） |
| `SpaceAroundAlnum` | 無効 | 日本語と英数字の間に半角の空白を入れる（第3回Linux入門 → 第 3 回 Linux 入門） |
| `AutoCloseBrackets` | 無効 | [かっこを閉じる](#かっこを閉じる) |
| `Notation` | 空 | 先に出す[表記](conversion.md#表記の好み)（例: `ください, できる, 子ども`）。一覧にない語は、設定画面の「[自分の表記](conversion.md#自分の表記)」で決める |

- **`Punctuation`** は、入力中の表示、候補、確定する文字列で使います。学習とユーザー辞書には 、。 で記録するので、切り替えても学習は分かれません。顔文字と記号の候補はそのままです。
- **`AlnumWidth`** を `full` にしても、英単語モードで打ったつづりは半角のままです。F9 と F10、「1234」の別の書き方のように幅を選んだ候補、記号と顔文字は変えません。ユーザー辞書の語にも効きます。
- **`SpaceAroundAlnum`** が確定済みの文字との間に空白を入れるのは、アプリがカーソルの前の文字を教えるときだけです。
- **`WaveDash`** は、記号と顔文字の候補、F9 で全角にした文字は変えません。`HalfWidthSymbols` も有効なら、どちらも半角の ~ になります。学習とユーザー辞書には変える前の形で記録します。
- `Symbols` も、学習とユーザー辞書には変える前の形で記録します（`/` `[` `]` のキーで入れたものを除く）。
- 書いてある文章をこれらの設定に合わせるには、選択して Alt+; の「[表記をそろえる](conversion.md#表記をそろえる)」を使います。
- `AlnumWidth`、`SpaceAroundAlnum`、`AutoCloseBrackets` は、パスワード欄では働きません。学習とユーザー辞書には変える前の形で記録するので、切り替えても学習は分かれません。

### 記号の幅

`Symbols` に並べた記号は、並べた形で入ります。例: `（）：!?`

| 並べる記号 | 働き |
|---|---|
| `（）：` など | 打ったとおりの半角で入る記号を、全角にする |
| `!?` など | 全角で入る記号を、半角にする |
| `／` か `/` | `/` のキーで、・ の代わりにその形を入れる（・ は `z/` で入る） |
| `［］` か `[]` | `[` と `]` のキーで、「」の代わりにその形を入れる |

- 候補にも効きます（(笑) → （笑））。記号と顔文字の候補、日付と計算の答え、F9 と F10 は変えません。
- 英数字に挟まれた記号（`12:30`、`Q&A`）、日付の `12/25`、URL、絵文字コードは、全角にしません。パスワード欄でも全角にしません。
- 1 つの記号を両方の形で書いたときは、先に書いた形になります。`”` `’` `￥` も書けます。
- `/` `[` `]` のキーが変わるのは、ローマ字入力のときです。自分のローマ字表でこれらのキーに別の文字を割り当てていれば、そちらが入ります。
- 、。 は `Punctuation` で決めます。ー は変わりません。

### かっこを閉じる

`AutoCloseBrackets` を有効にすると、何も入力していないときに 「 を打つと「」を確定し、カーソルを間に置きます。『』（）【】なども同じです。

- すぐ右に同じ閉じかっこがあるときに閉じかっこを打つと、それを飛び越えます。中の言葉と続けて `きょう」` や `きょう」は` と打って確定しても、閉じかっこは 1 つです（アプリがカーソルの右の文字を教えるときだけ。Wayland に直接つないだ Qt のアプリでは、2 つになることがあります）。
- Wayland では、Shift を押したまま `(` に続けて `NASA` などを打つと、閉じかっこは補いません。
- `(1+2)/4=` のような式は、`=` を打つと、確定した `()` を消して式全体を計算します。カーソルの前後の文字を教えないアプリでは、`()` の中に答えが入ります。
- Linux の GTK 4 のアプリを Fcitx5 のモジュール（`GTK_IM_MODULE=fcitx`）で動かしているときは、カーソルを間に戻せないので、打ったかっこだけが入ります。Wayland に直接つなげば使えます。
- Windows の、TSF に対応していない古いアプリでは、カーソルを間に戻せないので、かっこを補いません。

## 学習と辞書

| 設定 | 既定 | 内容 |
|---|---|---|
| `EnableLearning` | 有効 | 選んだ候補を[学習する](dictionary.md#学習のしくみ) |
| `EnableNames` | 有効 | 人名・作品名・地名などの[固有名詞の辞書](dictionary.md#固有名詞の辞書)を使う |
| `SuggestWords` | 無効 | 何度も続けて確定した名詞の組を、[ユーザー辞書に登録するようすすめる](dictionary.md#登録の提案) |
| `CheckBeforeSend` | 空 | Enter で送る前に、誤変換を[調べる](conversion.md#送る前の確認)アプリ（例: `discord, slack`）。`terminal` は端末すべて |
| `NoLearningApps` | 空 | 学習しないアプリ（例: `keepassxc, foot`）。学習した候補も表示しない |
| `AppDictionaries` | 空 | 特定のアプリだけで使う[辞書](dictionary.md#用途別の辞書)（例: `Code.exe = programming; WINWORD.EXE = 医療, 法律`） |
| `SyncFolder` | 空 | 学習とユーザー辞書をほかの端末と[共有する](dictionary.md#ほかの端末との共有)フォルダー（空なら共有しない） |

## LLM で書き換える

[選択した文章を、このパソコンで動く LLM に書き換えさせる](conversion.md#llm-で書き換える)ための設定です。

| 設定 | 既定 | 内容 |
|---|---|---|
| `AssistantUrl` | 空 | LLM のサーバーの URL（空なら使わない）。このパソコンのもの（`localhost`、`127.0.0.1`、`[::1]`）だけを使える |
| `AssistantModel` | 空 | モデルの名前（空なら、サーバーの一覧の最初のもの） |
| `AssistantCommands` | 空 | 一覧に足す自分の指示。`名前 = 指示` を `;` で区切る（例: `敬語 = 取引先への敬語にする; 要約 = 1 文に要約する`）。`=` がなければ、名前がそのまま指示になる。6 つまで |

サーバーは、OpenAI と同じ形の API（`/v1/chat/completions`）を持つものなら使えます。

- **[ollama](https://ollama.com/)**: `ollama pull モデルの名前` でモデルを取得し、`AssistantUrl` に `http://localhost:11434` と書きます。名前の最後が `:cloud` か `-cloud` のモデルは、文章を ollama 社のサーバーに送るので使えません。
- **llama-server**（llama.cpp）: `llama-server -m モデル.gguf --port 8080` で動かし、`http://localhost:8080` と書きます。
- 考えてから答えるモデルには、考えずに答えるように頼みます。モデルによっては従わず、時間がかかります。
- Aster はモデルを取得も起動もしません。サーバーが止まっていれば、使ったときにそう知らせます。

## 読み上げと、候補を自分で描くアプリ（Windows）

設定はありません。いつも働きます。

- **読み上げ**: ナレーターや NVDA などの読み上げソフトに、候補ウィンドウの内容を伝えます。選んだ候補が変わるたびに、候補と、その説明・意味が分かるようにします。
- **候補を自分で描くアプリ**: 全画面のゲームなど、候補をアプリの画面の中に描くアプリでは、候補をアプリに渡し、Aster の候補ウィンドウは出しません。
- どちらも、まねた環境でのテストだけで確かめていて、実際の読み上げソフトやゲームでは確かめていません。うまく働かないときは知らせてください。

## 候補ウィンドウの見た目（Windows）

| 設定 | 既定 | 内容 |
|---|---|---|
| `CandidateFontSize` | 12 | 文字の大きさ（ポイント。8〜32）。注釈の大きさも一緒に変わる |
| `CandidateFont` | `Yu Gothic UI` | フォント |
| `ColorScheme` | `system` | 配色。`system`（Windows のアプリのモードに合わせる）、`light`、`dark` |
| `ColorBackground` | 空 | 背景 |
| `ColorText` | 空 | 文字 |
| `ColorSelected` | 空 | 選んでいる候補の背景 |
| `ColorSelectedText` | 空 | 選んでいる候補の文字 |
| `ColorComment` | 空 | 番号と注釈 |
| `ColorBorder` | 空 | 枠 |

- 色は `#E4DAF6` のように書き、空なら配色の色を使います。設定画面の「候補ウィンドウ」では、見本を見ながら選べます。
- `ColorScheme` が `system` のときに `ColorBackground` を変えると、残りの色はその背景の明るさに合わせて決まります。
- Windows のハイコントラストを使っている間は、Windows の色を使います。

Linux では、候補ウィンドウの色は Fcitx5 のテーマで、文字は `fcitx5-configtool` のアドオン「クラシックユーザーインターフェース」で変えます。

## そのほか

| 設定 | 既定 | 内容 |
|---|---|---|
| `OffApps` | 空 | オフで始める[アプリ](#アプリごとの設定)。あとから手でオンにできる |
| `AsciiFields` | `email, tel, number` | オフで始める[入力欄の種類](#入力欄の種類)。`email`、`tel`、`number`、`url` から選ぶ。`none` なら使わない |
| `EscapeOffApps` | 空 | 何も入力していないときに Esc か Ctrl+[ を押すとオフにする[アプリ](#アプリごとの設定)（vim など）。キーはアプリにも届く |
| `CommandApps` | `terminal` | 行の先頭の `/` で始まる[コマンドをそのまま打つ](input.md#コマンド)[アプリ](#アプリごとの設定)。`terminal` は端末すべて、`none` は使わない（例: `terminal, discord`） |
| `AppSettings` | 空 | [特定のアプリだけで変える設定](#特定のアプリだけで変える設定)（例: `foot = LiveConversion=false; WINWORD.EXE = Punctuation=，．`） |
| `ShowMode`（Windows） | 有効 | オンとオフを切り替えたとき、カーソルのそばに `あ` か `A` を 1 秒だけ表示する |
| `CheckForUpdates` | 有効 | [新しいリリース](#更新の確認)を確認して通知する |
| `AutoBackup` | 有効 | 週に 1 回、設定・辞書・学習した候補の[バックアップを自動で作る](dictionary.md#自動バックアップ)（このパソコンの中に、5 つまで） |
| `KeepUsage` | 無効 | 入力した文字数、変換の回数、打つ速さを、[日ごとに記録する](#入力の記録)（文章は記録しない） |
| `DiscordPresence` | 無効 | [Discord](#discord-への表示) のプロフィールに、Aster を使っていることを表示する |
| `DiscordAlways` | 無効 | 入力していないときも Discord に表示する |
| `DiscordSpeed` | 無効 | Discord に、[打つ速さ](#打つ速さ)（毎分の文字数）も表示する |
| `DiscordClientId` | 空 | 自分で作った Discord のアプリケーションの ID |
| `ModelPath` | 空 | モデルのパス |
| `DictionaryPath` | 空 | 単語辞書のパス |

### データを探す場所

`ModelPath` と `DictionaryPath` が空のとき、Linux では環境変数、`~/.local/share/aster/`、`/usr/local/share/aster/`、`/usr/share/aster/` の順に探します。

| データ | ファイル | 環境変数 |
|---|---|---|
| モデル | `zenz-v3.2-small.gguf` | `$ASTER_MODEL` |
| 単語辞書 | `dictionary.tsv` | `$ASTER_DICTIONARY` |
| 意味 | `meanings.tsv` | `$ASTER_MEANINGS` |
| 英単語 | `english.txt` | `$ASTER_ENGLISH` |
| 固有名詞 | `names.tsv` | `$ASTER_NAMES` |
| 言語モデル | `llm-jp-3-150m.gguf` | `$ASTER_LANGUAGE_MODEL` |
| 翻訳のモデル | `plamo-3-translate-2b.gguf`、`plamo-3-translate-0.8b.gguf`、`cat-translate-0.8b.gguf`（先にあるものから使う） | `$ASTER_TRANSLATOR` |

Mozc 方式の変換に使う `mozc-connection.txt` と `mozc-pos.txt` は、単語辞書と同じディレクトリから読みます。品詞のつながりの表は、速く読めるように `mozc-connection.bin`（Linux は `~/.cache/aster/`、Windows は `%LOCALAPPDATA%\Aster\`、約 14 MB）にも書きます。消しても、次に使うときに作り直します。辞書がなくても動きます。0.2.0 以前に取得した辞書には品詞がないので、`aster-download-model` で取得し直してください。

## アプリごとの設定

`OffApps`、`EscapeOffApps`、`CommandApps`、`CheckBeforeSend`、`NoLearningApps`（と、`AppProfiles`・`AppSettings` の `=` の左）には、アプリの名前をカンマか空白で区切って書きます。名前に空白を含むアプリは、カンマで区切ります（`Adobe Premiere Pro.exe, Code.exe`）。大文字と小文字、`.exe` の有無は区別しません。

- Linux: Fcitx5 が受け取るプログラム名です（`firefox`、`foot` など）。`org.mozilla.firefox` のような名前は、最後の部分だけでも指定できます。名前は、`fcitx5-diagnose` の出力の `program:` で確かめられます。名前を伝えないアプリには使えません。
- Windows: 実行ファイルの名前です（`Code.exe`、`WindowsTerminal` など）。

`OffApps` のアプリでは、入力欄に最初に移ったときだけオフになります。

`EscapeOffApps` は、vim のように Esc で命令を打つ状態に戻るアプリのためのものです。入力中の Esc は、いつもどおり入力を取り消すだけです。端末の中の vim で使うには、`foot` や `WindowsTerminal.exe` のような端末の名前を書きます（その端末で動くすべてのプログラムで働きます）。

Linux では、どちらも、Fcitx5 の入力メソッドの一覧で Aster より前にキーボードがあることが必要です。

### 入力欄の種類

ウェブページなどの、メールアドレス・電話番号・数字の入力欄に移ると、オフで始めます。ほかの欄に移ると、オンに戻ります。

- その欄でオンにすれば、欄を離れるまでオンのままです。もともとオフにしていたときは、何も変えません。
- どの種類で働くかは `AsciiFields` に書きます。URL の欄（ブラウザーのアドレスバーを含むことがあります）は、`url` を足すと対象になります。
- 欄の種類は、アプリが教えたときだけ分かります。教えないアプリでは、いつもどおりです。

### 特定のアプリだけで変える設定

`AppSettings` には、`アプリ = 設定=値, 設定=値` を `;` で区切って並べます。書いていないアプリと設定では、いつもの値を使います。

```
foot, WindowsTerminal.exe = LiveConversion=false, FullWidthSpace=false; WINWORD.EXE = Punctuation=，．, AlnumWidth=full
```

| 変えられる設定 | 値 |
|---|---|
| `Punctuation`（句読点） | `、。`、`，．`、`，。`、`、．` |
| `AlnumWidth`（数字と英字の幅） | `keep`、`half`、`full` |
| `SpaceAroundAlnum`（日本語と英数字の間に空白） | `true`、`false` |
| `AutoCloseBrackets`（かっこを閉じる） | `true`、`false` |
| `FullWidthSpace`（Space で全角の空白） | `true`、`false` |
| `LiveConversion`（ライブ変換） | `true`、`false` |
| `EnablePrediction`（入力中の予測） | `true`、`false` |
| `PredictNext`（続きの予測） | `true`、`false` |

- 設定と設定の間は、半角のカンマ（`,`）で区切ります。同じアプリの同じ設定を 2 回書くと、後に書いたほうを使います
- 分からない設定や値は、Linux では保存したときに通知で、Windows では設定画面で知らせます

## モデルと辞書の取得

Linux では、モデルと辞書はパッケージに入っていません。設定画面の「データ」か、`aster-download-model` で取得します（約 210 MB。ほかに、候補を並べ直す言語モデルは約 100 MB、翻訳のモデルは 530 MB〜1.8 GB）。

- 設定画面の「データ」には、モデル、単語辞書、英単語、意味、固有名詞、言語モデル、翻訳のモデルのそれぞれについて、あるか、新しくできるかを表示します。途中で止めても、今あるデータは残ります。取得したものは、Fcitx5 を再起動しなくても使われます
- [言語モデル](conversion.md#言語モデルで候補を並べ直す)と[翻訳のモデル](conversion.md#英語にする)は、「足りないものを取得」にも、オプションのない `aster-download-model` にも含みません。それぞれの「取得」か、`aster-download-model --only language-model`（翻訳は `--only translate`、`--only plamo`、`--only plamo-2b`）で取得します
- 一部だけ取得するには `aster-download-model --only model,dictionary`（ほかは `english`、`meanings`、`names`、`language-model`、`translate`、`plamo`、`plamo-2b`）。`--versions` は、取得できる版を表示します。取得した版は、データと同じディレクトリの `data-version.txt` に記録します
- 取得先が混んでいるときや、途中で切れたときは、少し待ってやり直します（1 つのファイルにつき 4 回まで、長くて 3 分半ほど）。それでも取得できなければ、今あるデータを残して終わります
- モデルがないまま使い始めると、一度だけ通知で知らせます

## 入力の記録

設定の `KeepUsage` を有効にすると、Aster で確定した文字数、変換の回数、打つ速さを 1 日ごとに記録します。設定画面の「入力の記録」で、今日とこの 30 日の合計、30 日分のグラフ（文字数か速さ）、記録のあるすべての日の数を見られます。

- 残すのは、日付と数だけです。入力した文章や読み、入力したアプリの名前は残しません。パスワード欄での入力は数えません。
- 記録は `usage.tsv`（Linux は `~/.local/share/aster/`、Windows は `%APPDATA%\Aster\`）に入り、確定してから数秒後に書きます。[ほかの端末との共有](dictionary.md#ほかの端末との共有)と[バックアップ](dictionary.md#バックアップ)には入れず、どこにも送りません。
- 有効にする前の入力は入りません。無効にすると新しく記録しなくなり、それまでの記録は残ります。消すには「記録を消す...」を押します。
- [学習を止めている](dictionary.md#学習を止める)間の入力も数えます。確定を取り消しても、数は減りません。

### 打つ速さ

速さは、確定した文字数（漢字かな交じり）を、打っていた時間で割った、1 分あたりの文字数です。

- 打っていた時間は、キーとキーの間を足したものです。3 秒より長く空いた所は、考えていたか読んでいたものとして数えません。候補を選んだ時間や打ち直しの時間は入ります。
- 「打ち直し」は、押したキーのうち BackSpace の割合です。
- 数えるのは、Aster に届いたキーだけです。矢印キーやショートカットのようにアプリに渡したキーと、オフのときの入力は入りません。
- 打った時間が 10 秒に足りない日の速さと、押したキーが 50 に足りない日の打ち直しは、表示しません。0.25 までに記録した日にもありません。

## Discord への表示

設定の `DiscordPresence` を有効にすると（Windows は `%APPDATA%\Aster\config.ini` に `DiscordPresence=true`）、Aster で入力している間、Discord のプロフィールに「日本語を入力中」と、その日に確定した文字数と変換の回数（例: 今日 1,234 文字・56 回変換）が表示されます。`DiscordSpeed` も有効にすると、[打つ速さ](#打つ速さ)が付きます（例: 今日 1,234 文字・56 回変換・毎分 98 文字）。最後に入力してから 5 分たつと消えます。

- 入力した文字や読みは送りません。送るのは、上の数だけです。パスワード欄での入力は数えません。
- 数はその日のもので、日付が変わると 0 に戻ります。Fcitx5 や `aster-server` を再起動したときも 0 に戻りますが、[入力の記録](#入力の記録)（`KeepUsage`）を有効にしていれば、その日の続きから数えます。
- 同じパソコンで動いている Discord のデスクトップアプリとだけやり取りします（Linux は `$XDG_RUNTIME_DIR/discord-ipc-0` など、Windows は `\\.\pipe\discord-ipc-0`）。Flatpak と Snap の Discord にも対応しています。
- Aster の画像の右下に、使っている OS のロゴ（Windows、Arch、Fedora、Ubuntu）が小さく付きます。ほかのディストリビューション（派生版を含む）では付きません。送るのは OS の名前だけで、バージョンは送りません。
- 表示には、[Aster のサイト](https://aster.kataba.me)を開く「Asterを使ってみる」と、このリポジトリを開く「GitHub」の 2 つのボタンが付きます（Discord の仕様で、ボタンはほかの人からだけ見えます）。
- 入力していないときも表示し続けるには、`DiscordAlways` も有効にします。5 分以上入力していない間は「待機中」と表示し、経過時間は表示を始めてからの時間になります。Windows では `aster-server` が動いている間（Aster を使ったアプリがある間）表示します。
- 自分で作った Discord のアプリケーションを使う場合は、`DiscordClientId` にその Application ID を設定します。

## 更新の確認

Aster は 1 時間に 1 回、GitHub の API（`https://api.github.com/repos/katabame/aster/releases/latest`）に最新のリリースを問い合わせ、新しい版があれば 1 度だけ通知します（Linux は Fcitx5 の通知、Windows はタスクバーの通知）。通知を押すと、設定画面の「更新」が開きます。最初の確認は起動の 1 分後です。送るのは通常の HTTPS リクエスト（User-Agent は `Aster/<バージョン>`）だけで、入力した内容などは送りません。勝手にダウンロードしたり、インストールしたりはしません（Linux で[リポジトリ](#linux-のパッケージ)から入れていれば、次のシステムの更新で新しい版になります）。

止めるには設定の `CheckForUpdates` を無効にします（Windows は `%APPDATA%\Aster\config.ini` に `CheckForUpdates=false`）。`aster-cli --check-update` で手動で確認できます。

### 更新のしかたとリリースノート

設定画面の「更新」に、新しい版があるかと、最近の 30 版のリリースノートが出ます。このページを開いたときにも、GitHub に問い合わせます（`CheckForUpdates` を無効にしているときは、「GitHub で確かめる」を押したときだけです）。

**Windows**: 「（版の番号）に更新する」を押すと、そのまま更新できます。

1. インストーラ（約 110 MB）を GitHub からダウンロードします。この間は「中止」で止められます。
2. GitHub が公開している SHA-256 と同じファイルかを確かめてから、インストーラを起動します。違うファイルは使わずに消します。
3. Windows が変更の許可を求めるので、「はい」を選びます。インストーラに署名がないので、発行元は「不明」と出ます。「いいえ」を選ぶと、何も変わりません。
4. 進み具合が少しの間出て、終わると設定画面が新しい版で開き直します。保存していない設定があるときは、画面をそのまま残します。

再起動は要りません。開いているアプリは、開き直すまで前の版を使います（エクスプローラーなどは、サインインし直すまで）。うまくいかないとき（セキュリティの設定がインストーラを止めたときなど）は、「ブラウザーで開く」でリリースのページを開き、インストーラを自分でダウンロードして実行してください。結果は `%LOCALAPPDATA%\Aster\settings.log` に残ります。0.26.1 までの版にはこのページがないので、同じように自分で実行します。

**Linux**: いつものシステムの更新で新しい版になります。すぐに更新するためのコマンドが、使っているディストリビューションに合わせて出ます。[リポジトリ](#linux-のパッケージ)を登録していないときは、登録のしかたを案内します。

## GNOME で使う

GNOME（Wayland）では、アプリと Fcitx5 の間に GNOME Shell が入るので、次の 2 つを用意します。どちらも、「[診断](#診断)」のページで確かめられます。

1. **候補の窓**: GNOME の拡張機能 [Input Method Panel](https://extensions.gnome.org/extension/261/kimpanel/)（kimpanel）を入れて、有効にします。ないと、Chrome などで候補が出ません。
2. **環境変数**: `~/.config/environment.d/fcitx5.conf` に次の 2 行を書いて、サインインし直します（Fcitx5 の GTK と Qt のモジュールも入れておきます）。

   ```
   GTK_IM_MODULE=fcitx
   QT_IM_MODULE=fcitx
   ```

環境変数がなくても入力と変換はできますが、GNOME はアプリの名前を伝えないので、[アプリごとの設定](#アプリごとの設定)はアプリごとに分けられません（どのアプリも `gnome-shell` という名前になります）。また、GTK 3・Qt・LibreOffice と、まだ何も入力していない Firefox では、選択した文字を変えられません（元の文字のまま残します）。Chrome は、環境変数があっても GNOME を通るので、名前は伝わりません。GTK 4 のアプリでは、環境変数があると[できないこと](#かっこを閉じる)があります。

クリップボードを使う操作（整えて貼り付ける、手書きで漢字を探す）は、XWayland が動いているときに働きます（ふつうの GNOME では動いています）。

## 診断

うまく動かないときは、設定画面の「診断」を開くと、必要なものがそろっているかを調べて、直し方を表示します。

- 変換モデルと辞書のデータ、GPU、ローマ字と同時押しの表、ユーザー辞書と学習の読み書き、共有するフォルダー、誤りのある設定を調べます。Linux では、Fcitx5 が動いているか、アドオンがあるか、入力メソッドの一覧に Aster が入っているか、GNOME で[要るもの](#gnome-で使う)があるかも、Windows では、変換サーバーが動いているかも調べます。
- 「コピー」を押すと、不具合を報告するときに貼り付けられます。入力した文章、辞書の語、学習した候補、ユーザー名は入りません。アプリの一覧やフォルダーのように自由に書ける設定は、変えたことだけが入り、値は入りません。
- 調べた結果は、どこにも送りません。

## Linux のパッケージ

[README のコマンド](../README.md#linuxfcitx5)は、パッケージのリポジトリ `https://aster.kataba.me/` を登録します。新しい版は、リリースの少し後から、いつものシステムの更新で入ります。`dnf`・`apt`・`pacman` は、署名を確かめてから入れます。

- 署名の鍵の指紋は `BD23 B96C FF46 383C A7BE 5E71 709E 1FE3 CB9E AD2B` です
- Ubuntu を新しい版にした後は、README のコマンドをもう一度実行します（Ubuntu の版ごとに別のパッケージです）
- 登録をやめるには、Fedora では `/etc/yum.repos.d/aster.repo`、Ubuntu では `/etc/apt/sources.list.d/aster.sources` を消します。Arch Linux では、`/etc/pacman.conf` の `[aster]` とその次の行を消します

リポジトリには、最新の 3 つの版があります。前の版に戻すには、次のようにします（次のシステムの更新で、また新しい版になります）。

| ディストリビューション | コマンド |
|---|---|
| Fedora | `sudo dnf downgrade fcitx5-aster` |
| Ubuntu | `sudo apt install fcitx5-aster=0.31.1`（ある版は `apt list -a fcitx5-aster` で分かります） |
| Arch Linux | `sudo pacman -U https://aster.kataba.me/arch/x86_64/fcitx5-aster-0.31.1-1-x86_64.pkg.tar.zst` |

### ダウンロードして入れる

リポジトリを使わないときは、[Releases](https://github.com/katabame/aster/releases) のファイルを入れます。新しい版も、同じように自分で入れます。

| ディストリビューション | コマンド |
|---|---|
| Fedora 45 | `sudo dnf install ./fcitx5-aster-*.rpm` |
| Ubuntu 26.04、26.10 | `sudo apt install ./fcitx5-aster_*.deb` |
| Arch Linux | `sudo pacman -U fcitx5-aster-*.pkg.tar.zst` |

ファイル名の `x86_64`・`amd64` が Intel・AMD 用、`aarch64`・`arm64` が ARM 用です（Arch Linux は x86_64 だけ）。Ubuntu では、`ubuntu26.04` か `ubuntu26.10` の、使っている版のものを選びます。
