# キー操作

[← README に戻る](../README.md)

- [すべてのキー](#すべてのキー)
- [文節ごとの変換](#文節ごとの変換)
  - [文節の読みを直す](#文節の読みを直す)
- [キーの割り当て](#キーの割り当て)

## すべてのキー

ここにあるのは既定のキーです。[キーの割り当て](#キーの割り当て)で変えられます。

### 入力中

| キー | 動作 |
|---|---|
| Space / 変換 | 変換する（Space は、[英文](input.md#英文を続けて打つ)の途中では空白） |
| Tab / ↓ | 予測候補を選ぶ（予測がまだ届いていなければ待つ） |
| Enter | ひらがなのまま確定（ライブ変換では、表示どおりに確定） |
| ← → Home End BS Del | 編集（Ctrl+A/E/B/F/H も可） |
| Ctrl+← / Ctrl+→ | カーソルを前 / 次の文節へ |
| Ctrl+BackSpace | 左の文節を消す（確定を取り消した直後は、その前の確定も戻す） |
| Esc | 入力を破棄 |
| F6 / F7 / F8 | ひらがな / カタカナ / 半角カナ |
| F9 / F10 | 打ったキーを全角 / 半角の英数字で出す（きょう → ｋｙｏｕ / kyou） |
| Shift+英字 | 英単語モードを始める（以降の英字はローマ字変換しない） |
| `:` | 入力の先頭、空白や記号の後で: 絵文字コードを始める |

F6〜F10 は変換中も使えます。F9 と F10 は、続けて押すと 小文字 → 大文字 → 先頭だけ大文字 と変わります。打ったキーが分からないとき（かな入力、親指シフト、文の途中を直した後など）は、読みの中の英数字だけを変えます。

### 英単語と絵文字コード

| キー | 動作 |
|---|---|
| Tab / ↓ | 補完候補を選ぶ |
| 選んでいる間の Tab / ↓ / Space、Shift+Tab / ↑ | 次 / 前の候補 |
| 選んでいる間の Enter、1–9 | 決定 |
| 選んでいる間の Esc / BS | 入力どおりに戻す |
| 選んでいる間の Ctrl+Delete | 絵文字: 使ったものとして先に出すのをやめる |
| 選んでいる間のほかのキー | 決定してから入力 |
| Space | 英単語モードを抜ける（ローマ字入力に戻る） |
| Shift+Space | 英単語モードで空白を入れる（`New York` など） |

### 変換中

| キー | 動作 |
|---|---|
| Space / Tab / ↓、Shift+Tab / ↑ | 次 / 前の候補 |
| 1–9、0 | その番号の候補を選んで確定（0 は 10 番目） |
| → / ← | 最初 / 最後の文節を選ぶ（[文節ごとの変換](#文節ごとの変換)。文節が 1 つだけなら入力に戻る） |
| Shift+← / Shift+→ | 変換範囲を縮める / 伸ばす |
| Enter | 確定（残りの読みがあれば続けて変換） |
| Esc / BS | 変換を取り消して入力に戻る（文節を選んでいるときの BS は、[その文節だけ](#文節の読みを直す)を直す） |
| 文字キー | 確定してから入力を続ける |
| Ctrl+Delete | 選んでいる候補の学習を削除（学習した候補だけ） |
| Ctrl+Shift+Delete | 選んでいる候補を、この読みでは今後出さない（[候補に出さない語](dictionary.md#候補に出さない語)） |
| Ctrl+Shift+D | 選んでいる候補を[ユーザー辞書](dictionary.md#ユーザー辞書)に登録 |
| Ctrl+Shift+F | 選んでいる候補に[ふりがな](conversion.md#ふりがな)を付ける。続けて押すと形が変わる |
| Alt+; | 選んでいる候補か文節の[変え方の一覧](conversion.md#変換中の候補を変える)（言い換え、文体、LLM など） |

### 確定の直後と、文字の選択中

| キー | 動作 |
|---|---|
| Ctrl+BackSpace | 確定を取り消して変換中に戻す |
| Ctrl+Shift+D | 確定した文字列か、選択した文字列を[ユーザー辞書に登録](dictionary.md#キーで登録する) |
| Tab | 続きの言葉を選ぶ（[`PredictNext`](conversion.md#続きの予測) を有効にし、出ているときだけ） |
| Ctrl+Shift+H | 誤変換の指摘のとおりに直す（[`CheckHomophones`](conversion.md#誤変換の指摘) を有効にし、出ているときだけ） |
| Ctrl+Shift+H（文章を選択しているとき） | [誤変換らしい所を探す](conversion.md#文章の見直し) |
| 変換、Alt+; | カーソルの左を[再変換](conversion.md#確定の取り消しと再変換)。確定した直後なら、その確定を変換中に戻す |
| 変換（文字を選択しているとき） | 選択した文字列を再変換 |
| Alt+;（文字を選択しているとき） | 選択した文字列を変える。再変換・ひらがな・カタカナ・半角カナ・全角英数・半角英数・[ふりがな](conversion.md#ふりがな)・[文体をそろえる](conversion.md#文体をそろえる)・[表記をそろえる](conversion.md#表記をそろえる)・[言い換え](conversion.md#言い換え)・[LLM で書き換える](conversion.md#llm-で書き換える)（設定したときだけ）・[書き方を変える](conversion.md#日付や数の書き方を変える)（日付や数）・[調べる](conversion.md#選択した語を調べる)から、候補ウィンドウで選ぶ（数字か Enter。Esc かもう一度 Alt+; でやめる） |

US 配列のキーボードには変換キーがないので、Alt+; を使ってください。Excel は Alt+; を「可視セルだけを選択」に使うので、Excel ではアプリに渡します（変換キーは使えます）。

Ctrl+Shift+D を続けてもう一度押すと、登録した語の読み・品詞・コメントを直す画面が開きます。

選択した文字列を Alt+; で変えた直後は、Ctrl+BackSpace で元の文字列に戻せます。Linux では、[アプリによって](conversion.md#linux-のアプリによる違い)、選択した文字列を変えられないことがあります。一覧には、選択が変わるものだけが出ます（ひらがなだけの文字列に「ひらがな」は出ない）。どれも変わらない選択と、カーソルの左に再変換できるものがないときは、キーはアプリに渡ります。F6〜F10 や Ctrl+Shift+F は、何も入力していないときはアプリのものです（ブラウザーなどのショートカットと重ならないように、選択への操作はこのキー 1 つにまとめている）。

## 文節ごとの変換

変換中に → を押すと最初の文節、← を押すと最後の文節を選びます。選んでいる間は、次のように働きます。

- ← / →: 隣の文節へ移る
- Space、↑ / ↓: その文節の候補を選ぶ。数字で選ぶと次の文節へ移る
- Shift+← / Shift+→: その文節の区切りを変える（変えた文節と隣だけを変換し直す）
- F6〜F10: その文節だけに効く
- BackSpace: [その文節の読みを直す](#文節の読みを直す)
- Enter: 全体を確定する
- Esc: 文全体の変換に戻る

選び直した文節は、文全体とは別に学習します。← と → を今までのように「入力に戻る」にするには、`PrevSegment` と `NextSegment` を `none` にします（Ctrl+B と Ctrl+F は、いつも入力に戻ります）。

### 文節の読みを直す

長い文の途中の打ち間違いは、前後を変換したまま直せます。文節を選んで BackSpace を押すと、その文節だけがかなに戻ります。

> 会議の~~しよう~~を送ります: → で「しようを」を選ぶ → BackSpace → 読みを「しりょうを」に直す → Space → 会議の資料を送ります

- かなに戻っている間は、ふだんの入力と同じように打ち、← → や Ctrl+BackSpace で直せます。予測とライブ変換は出ません。
- Space か Enter で、その文節だけを変換し直します。F6〜F10 も使えます。
- Esc で、直す前に戻します。
- 全部消すと、そこに別の語を打てます。もう一度 BackSpace を押すと、前の文節に移ります。
- 入力欄を離れると、見えているとおりに確定します。

## キーの割り当て

設定画面の「キー」で、操作ごとにキーを割り当てます。キーは空白で区切って書き、`none` でその操作のキーをなくします。Linux では「キーを押して足す」を押してから、割り当てたいキーを押しても足せます。

Linux の Aster のオン/オフは、Fcitx5 本体の「グローバルオプション」→「ホットキー」で設定します（`fcitx5-configtool`）。

ファイルにも書けます。Linux では `~/.config/fcitx5/conf/aster.conf` の `[Keys/Convert]` などの節に、Windows では `%APPDATA%\Aster\config.ini` に `Key` + 操作名で書きます。書かない操作は既定のままです。

```ini
[Aster]
; Ctrl+J / Ctrl+K で候補を移動し、Ctrl+L でも確定する
KeyNextCandidate=space Henkan Tab Down Control+j
KeyPrevCandidate=Shift+space Shift+Henkan Shift+Tab Up Control+k
KeyCommit=Return Control+m Control+l
; オン/オフ（Windows だけ）。Ctrl+Space でも切り替える
KeyToggle=Zenkaku_Hankaku Alt+grave Control+space
```

キーは Fcitx5 と同じ名前で書きます（大文字と小文字は区別しません）。修飾キーは `Control+`（`Ctrl+`）、`Shift+`、`Alt+`、`Super+`（Windows キー）です。キーの名前は次のとおりです。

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
| `Backspace` | BackSpace Control+h | 入力中: 1 文字削除、変換中: 入力に戻る（文節を選んでいるときは、その文節の[読みを直す](#文節の読みを直す)） |
| `Delete` | Delete | 入力中: カーソルの右を削除 |
| `Left` / `Right` | Left Control+b / Right Control+f | 入力中: カーソル移動、変換中: 入力に戻る（← と → は、`PrevSegment` と `NextSegment` が先に働く） |
| `Home` / `End` | Home Control+a / End Control+e | 入力中: 先頭 / 末尾へ |
| `WordLeft` / `WordRight` | Control+Left / Control+Right | 入力中: 前 / 次の文節へ |
| `DeleteWord` | Control+BackSpace | 入力中: 左の文節を削除（確定を取り消した直後は、`UndoCommit` が先に働く） |
| `NextCandidate` | space Henkan Tab Down | 変換中: 次の候補 |
| `PrevCandidate` | Shift+space Shift+Henkan Shift+Tab Up | 変換中: 前の候補 |
| `NextPage` / `PrevPage` | Page_Down / Page_Up | 変換中: 次 / 前のページ |
| `PrevSegment` / `NextSegment` | Left / Right | 変換中: 前 / 次の文節を選ぶ（最初に押したときは最後 / 最初の文節）。← と → を候補の移動などに割り当てていれば、そちらが先に働く |
| `Shrink` / `Expand` | Shift+Left / Shift+Right | 変換中: 変換範囲を縮める / 伸ばす |
| `Hiragana` / `Katakana` / `HalfKatakana` / `FullAlpha` / `HalfAlpha` | F6 / F7 / F8 / F9 / F10 | ひらがな / カタカナ / 半角カナ / 全角英数 / 半角英数 |
| `Forget` | Control+Delete | 変換中: 選んでいる候補の学習を削除、最近の確定の一覧: 選んでいるものを一覧から消す、絵文字コードの候補: 先に出すのをやめる |
| `PauseLearning` | （なし） | いつでも: 学習を止める / 再開する |
| `ToggleLive` | （なし） | いつでも: [ライブ変換](input.md#ライブ変換)をオン / オフにする |
| `TogglePunctuation` | （なし） | いつでも: 句読点を 、。 と ，． の間で切り替える |
| `UndoCommit` | Control+BackSpace | 確定の直後: 確定を取り消して、変換中の状態に戻す（続けて押すと、前の確定も戻して 1 つにつなぐ） |
| `AddWord` | Control+Shift+d | 変換中: 選んでいる候補を、確定の直後: 確定した文字列を、文字を選択しているとき: その文字列を、ユーザー辞書に登録（続けて押すと、登録した語を直す） |
| `Reconvert` | Henkan | 文字を選択しているとき: 選択した文字列（ローマ字も）を、選択していないとき: カーソルの左を再変換 |
| `Block` | Control+Shift+Delete | 変換中: 選んでいる候補を、この読みでは今後出さない |
| `Furigana` | Control+Shift+f | 変換中: 選んでいる候補にふりがなを付ける |
| `Restyle` | なし | 文章を選択しているとき: 一覧を出さずに、文末の文体をそろえる（です・ます / だ・である） |
| `Respell` | なし | 文章を選択しているとき: 一覧を出さずに、[表記](conversion.md#表記をそろえる)を設定のとおりにそろえる |
| `Rephrase` | なし | 語を選択しているとき: 変え方の一覧を出さずに、[言い換え](conversion.md#言い換え)を出す |
| `Rewrite` | なし | 日付や数を選択しているとき: 変え方の一覧を出さずに、[書き方](conversion.md#日付や数の書き方を変える)を選ぶ |
| `LookUp` | なし | 語を選択しているとき: 変え方の一覧を出さずに、[読みと意味](conversion.md#選択した語を調べる)を見る |
| `Assist` | なし | 文章を選択しているとき: 変え方の一覧を出さずに、[LLM で書き換える](conversion.md#llm-で書き換える)内容を選ぶ |
| `EditSelection` | Alt+semicolon | 文字を選択しているとき: 変え方の一覧を出す、変換中: 選んでいる候補の[変え方の一覧](conversion.md#変換中の候補を変える)を出す、どちらでもないとき: カーソルの左を再変換 |
| `RecentCommits` | なし | 何も入力していないとき: [最近の確定の一覧](conversion.md#最近の確定の一覧)から、もう一度入れる |
| `FixCommit` | Control+Shift+h | 誤変換の指摘が出ているとき: そのとおりに直す、文章を選択しているとき: 誤変換らしい所を探す |
| `Toggle`（Windows） | Zenkaku_Hankaku Alt+grave | オン/オフ |
| `On` / `Off`（Windows） | Ime_On / Ime_Off | オン / オフ（IME オン・オフキー） |

`ToggleLive` と `TogglePunctuation` は、すべてのアプリに効き、設定そのものは書き換えません。設定を保存し直すか、Fcitx5（Windows ではサインイン）をやり直すと、設定のとおりに戻ります。[アプリごとの設定](settings.md#アプリごとの設定)より優先します。

Shift を付けたキーに何も割り当てていなければ、Shift なしのキーと同じ動作をします（Shift+Return でも確定）。補完候補を選んでいるときは、変換中と同じ `NextCandidate`、`PrevCandidate`、`Commit`、`Cancel` を使います。Windows のオン/オフのキーは、修飾キーを付けずに書くと修飾キーの状態にかかわらず反応します。ほかに `Hiragana_Katakana`、`Eisu_toggle`、`F1`〜`F24` も使えます。
