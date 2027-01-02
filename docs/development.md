# 開発

[← README に戻る](../README.md)

- [ソースからビルド](#ソースからビルド)
- [パッケージとリリース](#パッケージとリリース)
- [コマンドラインの道具](#コマンドラインの道具)
- [仕組み](#仕組み)

## ソースからビルド

### 必要なもの

```sh
sudo dnf install cmake gcc-c++ extra-cmake-modules fcitx5-devel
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

| `cmake` のオプション | 内容 |
|---|---|
| `-DASTER_VULKAN=ON` | [GPU](settings.md#gpu) でも動くようにする（`vulkan-headers vulkan-loader-devel glslc spirv-headers-devel` が必要。シェーダーを作るので、ビルドが数分長くなる） |
| `-DASTER_BUILD_SETTINGS=ON` | 設定画面 `aster-settings` も作る（`qt6-qtbase-devel` が必要） |
| `-DASTER_BUNDLED_LLAMA=OFF` | システムの llama.cpp（`llama-cpp-devel`）を使う |

llama.cpp は、固定版のソースを取得して、Aster 専用のものをビルドします（Windows では静的に組み込み、Linux では `lib64/aster/` に入れます）。Fedora の `llama-cpp` は、どの x86-64 の CPU でも動くように高速な命令（AVX）を使わないので、CPU での変換が 3 倍ほど遅く、GPU を使わなくても ROCm を読み込みます（AMD の GPU を ROCm で使えるのは、こちらだけです）。0.24.1 までに作った `build/` では、システムのものを使う設定が残っているので、`-DASTER_BUNDLED_LLAMA=ON` を付けて `cmake` を実行し直してください。

### Windows

Visual Studio 2022 以降（ARM では C++ の ARM64 と ARM64EC のツールと LLVM も）、CMake、Python、Inno Setup を用意して Git Bash で実行します。

```sh
bash packaging/windows/build-installer.sh 0.31.1 dist   # ビルドとインストーラ作成（テストは CI で実行）
```

ARM 版の Windows で実行すると、ARM 用のインストーラを作ります。IME の DLL は、ARM と x64 のどちらのアプリからも読めるように、両方のコードを入れた形式（ARM64X）にします（`windows/arm64x.cmake`）。

開発中は `cmake -S . -B build -A x64 -DASTER_BUNDLED_LLAMA=ON` でビルドし、管理者権限で `regsvr32 build\Release\aster.dll` を実行して登録します。`aster-tip-test.exe` は登録した IME で RichEdit に実際に入力して確認するテストです。

## パッケージとリリース

GitHub で Release を公開すると、`.github/workflows/release.yml` が各ディストリのコンテナでパッケージを、Windows ランナーでインストーラを（どちらも、Arch を除いて x86_64 と ARM の両方で）ビルドし、Release に添付します。バージョンはタグから取ります（`v0.2.0` → `0.2.0`）。手動実行（workflow_dispatch）ではパッケージをワークフローの成果物としてだけ作ります。ローカルでは次のように作れます。

```sh
podman run --rm -v "$PWD":/src:z -w /src registry.fedoraproject.org/fedora:45 \
  sh packaging/build-package.sh fedora 0.31.1 dist   # ubuntu:26.04 / ubuntu:26.10 / archlinux:latest も同様
```

添付が終わると、`.github/workflows/repository.yml` が、`dnf`・`apt`・`pacman` で使う[リポジトリ](settings.md#linux-のパッケージ)（`https://aster.kataba.me/`、GitHub Pages）を作り直します。最新の 3 つのリリースのパッケージに署名し（`packaging/build-repository.sh`）、Fedora・Ubuntu・Arch Linux のコンテナで、入れることと前の版からの更新ができること（`packaging/test-repository.sh`）を確かめてから公開します。

同じサイトの[ブラウザーで試すページ](https://aster.kataba.me/try/)は、`packaging/build-web.sh <出力先>` で作ります（`podman` か `docker` が必要）。入力の処理と変換を Emscripten で WebAssembly にし、`web/` のページから動かします。

## コマンドラインの道具

変換を手で試すときに使います。

```sh
./build/aster-cli -r kyouhaiitenkidesune
./build/aster-cli -c "鉄道の歴史を調べた。" きしゃがはしる
./build/aster-cli -P ありがと      # 読みの続きを予測してから変換
./build/aster-cli -l 4 へんかんかのうなもじ   # 先頭の 4 文字だけを変換（部分変換）
./build/aster-cli -M きょうはいいてんきですね # Mozc 方式の変換だけ（区切りとコストを表示）
./build/aster-cli -C "が良いので散歩した" てんき # カーソルの右の文章（右文脈）を付けて変換
./build/aster-cli --notation "ください できる" きてください # 先に出す表記を試す
./build/aster-cli -T arigatuo        # 打ち間違いの補正（1 か所だけ直した読みとコスト）
./build/aster-cli -E kyouhagithubni  # ローマ字の中の英単語と、打ったとおりに入れる文字列
./build/aster-cli -E --chords "kyo u ha g i t h ub ni" # 同じことを同時押しで（1 組ごとに空白で区切る）
./build/aster-cli --names いながきくるみ # 固有名詞の辞書も使う
./build/aster-cli --language-model きかいがとまる # 言語モデルで候補を並べ直す
./build/aster-cli --translate "明日は休みです。" # 英語にする（モデルは aster-download-model --only translate）
./build/aster-cli --translate --to ko "明日は休みです。" # 韓国語にする（--only plamo）
./build/aster-cli --stats            # 学習の件数と、よく選ぶ候補（~/.local/share/aster のファイルから）
./build/aster-cli --learn-from メモ.txt # 書いた文章から、違う語に変換される語を探して覚える（どれを覚えるか尋ねる）
./build/aster-cli --assist http://localhost:11434 誤字を直す "検当した。" # 手元の LLM に書き換えさせる（--assist-model でモデルを選ぶ）
```

## 仕組み

### 変換

- **モデル**: zenz-v3.2 をビームサーチで動かし、複数の候補を出します。読みと合わない出力（文脈の丸写しなど）は、途中で取り除きます。
- **文脈**: 左文脈（アプリの surrounding text、なければ直前の確定履歴）とプロファイルを、モデルに渡します。文の途中に書き足すときは、カーソルの右の文章も使います（zenz-v3.2 の右文脈）。Wikipedia の文の途中の語 1,250 件で、正解が 1,032 件から 1,051 件に増えました。
- **辞書の語**: Mozc のオープンソース辞書の語も候補に加え、zenz で文脈上の確率を評価して並べます。モデルが知らない語を補います（おうと → 嘔吐）。
- **Mozc 方式との組み合わせ**: Mozc と同じく、辞書の語で読みを覆うラティスを作り、単語と品詞の接続のコストが最小の経路を取ります。このコストで zenz の候補の順位を調整します（しゅくだいをわすれた → 宿代を… より 宿題を…）。読みが短いほど、コストを重く見ます。zenz が Mozc の最良の結果を出さなかったときは、それを候補に加えます。モデルがないときは、Mozc 方式だけで変換します。
- **固有名詞の辞書**（`EnableNames`）: 単語辞書にない名前が読みの中にありそうな場所を、Mozc のコストで探します。上位 3 か所で、ここまでの 1 位の文のその部分を名前に替えた文を作り、zenz で採点します。zenz はほとんどの名前を知らず、確率をとても低く付けるので、名前の部分だけは Mozc のコストの差で評価し、読みが同じ名前どうしの順番に zenz の確率を使います。
- **言語モデル**（`UseLanguageModel`）: 1 位と差の小さい候補（6 つまで）を、小さな日本語の言語モデル（`src/languagemodel.cpp`）で採点し、zenz の順位と合わせて並べ直します。zenz は読みがどう書かれるかを、言語モデルは文章としてのありそうな度合いを知っています（きかいがとまる → 機械が止まる）。
- **部分変換**: 変換範囲を縮めたときも、後続の読みを含めて変換してから区切るので、文脈を考慮した結果になります。区切りをまたぐ語のない Mozc の経路も候補にします。
- **予測**: zenz-v3 の入力予測で読みの続きを推測し、それを変換します。次のキーを打つと、途中でやめます。[学習した語](dictionary.md#ほかの文での学習)も使います。
- **絵文字**: Mozc の絵文字データ（`mozc-extras.tsv`）を読みで引きます。Linux では、その後ろに、変換候補をキーに Fcitx5 の emoji アドオン（Unicode CLDR）で見つかるものも足します。

### プログラムの構成

- 変換はバックグラウンドで行います。変換中も入力を受け付け、先に打ったキーは結果が届いてから処理します。
- 入力の状態遷移（キー操作・変換・予測・学習）は `src/session.cpp` にあり、Fcitx5 アドオン（`src/engine.cpp`）と Windows の TSF テキストサービス（`windows/tip/`）が共有します。
- Windows では、常駐する `aster-server.exe` が変換します。モデルを 1 回だけ読み込み、各アプリの IME から名前付きパイプで依頼を受けます。ログオン時に起動し、止まっていれば IME が起動し直します。IME は、64bit と 32bit の両方のアプリで使えます（ARM 版の Windows では、ARM、x64、x86 のアプリ）。
- Windows の IME のテストは 2 つあります。`aster-tip-test` は、IME を本物の TSF に登録して入力欄に打ちます（Windows だけ。GitHub Actions で実行します）。`aster-tip-fake-test` は、TSF をまねた環境（`windows/faketsf.h`）で IME の DLL を動かすので、登録も画面もいらず、Wine でも動きます。

### モデルの扱い

- zenz の GGUF は独自の pre-tokenizer 名 `gpt2-small-japanese-char` を持ち、upstream の llama.cpp では読み込めません。BPE の merges が文字境界をまたがないため、読み込み時に `kv_overrides` で `default` に差し替えています（モデルファイルは変更しません）。
- プロンプトの形式: `[U+EE03 profile][U+EE02 左文脈][U+EE07 右文脈]U+EE00<カタカナ読み>U+EE01<出力></s>`
