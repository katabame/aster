// Works the settings window without a screen (QT_QPA_PLATFORM=offscreen):
//
//   aster-settings-test [directory for pictures of the pages]

#include "autobackup.h"
#include "handwritingwindow.h"
#include "trialwidget.h"
#include "diagnosispage.h"
#include "conf.h"
#include "datapage.h"
#include "history.h"
#include "keymap.h"
#include "keyspage.h"
#include "settingfields.h"
#include "textwordsdialog.h"
#include "synckey.h"
#include "testserver.h"
#include "updatespage.h"
#include "usagepage.h"
#include "window.h"

#include <QGuiApplication>
#include <QTextDocument>
#include <QAbstractButton>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QCheckBox>
#include <QMessageBox>
#include <QMouseEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <utility>

namespace {

int failures = 0;

void expect(const char *name, const std::string &got, const std::string &want) {
    if (got != want) {
        std::cerr << "FAIL " << name << ": got '" << got << "' want '" << want << "'\n";
        ++failures;
    } else {
        std::cout << "ok   " << name << "\n";
    }
}

std::string read(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Does `work` with the dialog that opens next.
void withDialog(const std::function<void(QDialog *)> &work) {
    QTimer::singleShot(0, [work] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            work(dialog);
        } else {
            std::cerr << "FAIL no dialog\n";
            ++failures;
        }
    });
}

void answerOk(QDialog *dialog) {
    if (auto *box = qobject_cast<QMessageBox *>(dialog)) {
        box->button(QMessageBox::Ok)->click();
    }
}

template <typename Widget>
Widget *child(QWidget &window, const char *name) {
    auto *found = window.findChild<Widget *>(QString::fromLatin1(name));
    if (!found) {
        std::cerr << "FAIL there is no " << name << "\n";
        std::exit(1);
    }
    return found;
}

void fill(QDialog *dialog, const char *field, const char *text) {
    child<QLineEdit>(*dialog, field)->setText(QString::fromUtf8(text));
}

void confTests() {
    using aster::confValue;
    using aster::withConfValue;
    const std::string conf = "# a comment\nProfile=x\nNotation=\"a, b\"\n\n[Keys/Commit]\n0=Return\n"
                             "Notation=no\n";
    expect("conf-value", confValue(conf, "Notation"), "a, b");
    expect("conf-none", confValue(conf, "Width"), "");
    expect("conf-set", withConfValue(conf, "Notation", "ください"),
           "# a comment\nProfile=x\nNotation=ください\n\n[Keys/Commit]\n0=Return\nNotation=no\n");
    expect("conf-add", withConfValue("[Keys]\n0=a\n", "Notation", "a, b"),
           "Notation=\"a, b\"\n[Keys]\n0=a\n");
    expect("conf-empty", withConfValue("", "Notation", "a"), "Notation=a\n");
    expect("conf-escapes", confValue(withConfValue("", "A", "x \"y\" \\z"), "A"), "x \"y\" \\z");
    // Not set (Fcitx5 puts a default into a comment), and set to nothing.
    expect("conf-not-set", aster::confSetting("# A=1\nB=\n", "A") ? "y" : "n", "n");
    expect("conf-set-empty", aster::confSetting("# A=1\nB=\n", "B").value_or("?"), "");

    // Lists, as Fcitx5 writes them.
    const std::string keys = "Profile=x\n\n[Keys]\n# Restyle=\nPredict=\n\n[Keys/Convert]\n0=space\n"
                             "1=Control+comma\n\n# [Keys/Cancel]\n# 0=Escape\n\n[Other]\n0=x\n";
    auto list = [](const std::string &text, const char *key) {
        const auto items = aster::confList(text, "Keys", key);
        std::string all = items ? "[" : "-";
        for (const auto &item : items.value_or(std::vector<std::string>())) {
            all += item + "|";
        }
        return all;
    };
    expect("conf-list", list(keys, "Convert") + list(keys, "Predict") + list(keys, "Cancel") + list(keys, "Restyle"),
           "[space|Control+comma|[--");
    auto with = [&](const std::string &text, const char *key, const aster::ConfList &items) {
        return aster::withConfList(text, "Keys", key, items);
    };
    std::string changed = with(keys, "Convert", {{"Henkan"}});
    expect("conf-list-set", list(changed, "Convert") + list(changed, "Predict") + confValue(changed, "Profile"),
           "[Henkan|[x");
    expect("conf-list-rest", changed.find("# [Keys/Cancel]\n# 0=Escape\n") != std::string::npos &&
                                     changed.find("[Other]\n0=x\n") != std::string::npos ? "y" : "n", "y");
    changed = with(changed, "Convert", std::vector<std::string>());
    expect("conf-list-none", list(changed, "Convert") + list(changed, "Predict"), "[[");
    changed = with(with(changed, "Convert", std::nullopt), "Predict", std::nullopt);
    expect("conf-list-default", list(changed, "Convert") + list(changed, "Predict"), "--");
    expect("conf-list-new", with("", "Block", {{"a", "b"}}), "[Keys/Block]\n0=a\n1=b\n");
    expect("conf-list-new-none", with("A=1\n", "Block", std::vector<std::string>()), "A=1\n\n[Keys]\nBlock=\n");
}

// Waits until `done` (10 seconds at most).
void waitFor(const std::function<bool()> &done) {
    for (int i = 0; i < 500 && !done(); ++i) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(20);
    }
}

// With a program in the place of aster-download-model.
void dataTests() {
    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    const std::string data = dir + "/aster", program = dir + "/bin/aster-download-model";
    std::filesystem::create_directories(data);
    std::filesystem::create_directories(dir + "/bin");
    std::ofstream(program) << R"(#!/bin/sh
if [ "$1" = --versions ]; then
    printf '%s\t%s\t%s\n' model 2 zenz-test.gguf dictionary 5 test-dictionary.tsv \
        english 1 test-english.txt meanings 1 test-meanings.tsv names 3 test-names.tsv \
        language-model 1 test-lm.gguf translate 1 test-cat.gguf plamo 1 test-plamo.gguf plamo-2b 1 test-plamo-2b.gguf
    exit 0
fi
cd "$(dirname "$0")/../aster"
echo "$2${3:+ $3}" >> asked
case $2 in
plamo) echo new > test-plamo.gguf; printf 'plamo\t1\n' >> data-version.txt ;;
model) printf '### 10.5%%\r##### 42.0%%\r' >&2; echo new > zenz-test.gguf; printf 'model\t2\n' >> data-version.txt ;;
dictionary) echo started > started; sleep 60 & echo $! > child; wait; echo new > test-dictionary.tsv ;;
english) echo "curl: (6) Could not resolve host" >&2; exit 6 ;;
meanings)
    printf '%s\n' "curl: (22) The requested URL returned error: 503" "Trying again in 5 seconds..." >&2
    until [ -e go ]; do sleep 0.02; done
    printf 'meanings\t1\n' >> data-version.txt ;;
esac
)";
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", QByteArray::fromStdString(dir + "/bin:") + path);
    std::ofstream(data + "/test-dictionary.tsv") << "old";
    std::ofstream(data + "/data-version.txt") << "dictionary\t4\n";
    std::ofstream(data + "/test-meanings.tsv") << "old";

    int changed = 0;
    auto page = std::make_unique<aster::DataPage>(QString::fromStdString(data), [&] { ++changed; });
    auto status = [&](const char *name) {
        return child<QLabel>(*page, name)->text().toStdString() + "/" +
               child<QPushButton>(*page, std::string(name).replace(
                                             std::string(name).size() - 6, 6, "Fetch").c_str())
                   ->text()
                   .toStdString();
    };
    auto message = [&] { return child<QLabel>(*page, "fetchMessage")->text().toStdString(); };
    expect("data-none", status("modelStatus"), "なし/取得");
    expect("data-newer", status("dictionaryStatus"), "あり（3 bytes）。新しいものがあります/更新");
    expect("data-unknown", status("meaningsStatus"), "あり（3 bytes）。版は不明/取得し直す");

    child<QPushButton>(*page, "modelFetch")->click();
    expect("data-busy", child<QPushButton>(*page, "dictionaryFetch")->isEnabled() ? "y" : "n", "n");
    waitFor([&] { return !page->busy(); });
    QApplication::processEvents();
    expect("data-fetched", status("modelStatus"), "あり（4 bytes）。最新です/取得し直す");
    expect("data-message", message(), "取得しました。");
    expect("data-changed", std::to_string(changed), "1");

    // Without a network.
    child<QPushButton>(*page, "englishFetch")->click();
    waitFor([&] { return !page->busy(); });
    QApplication::processEvents();
    expect("data-failed", message(),
           "取得できませんでした。今あるデータはそのままです。\ncurl: (6) Could not resolve host");

    // While the server is busy.
    child<QPushButton>(*page, "meaningsFetch")->click();
    expect("data-fetching", message(), "意味を取得しています… (1/1)");
    waitFor([&] { return message().find('\n') != std::string::npos; });
    expect("data-busy-server", message(),
           "意味を取得しています… (1/1)\nうまくつながらないので、少し待ってやり直しています。");
    std::ofstream(data + "/go") << "";
    waitFor([&] { return !page->busy(); });
    QApplication::processEvents();
    expect("data-busy-server-later", message(), "取得しました。");

    // The terms of PLaMo are to be agreed to, once.
    std::filesystem::remove(data + "/asked");
    for (const auto which : {QMessageBox::Cancel, QMessageBox::Ok}) {
        std::string told;
        withDialog([&, which](QDialog *dialog) {
            auto *box = qobject_cast<QMessageBox *>(dialog);
            told = box ? box->text().toStdString() : "no box";
            if (box) {
                box->button(which)->click();
            } else {
                dialog->reject();
            }
        });
        child<QPushButton>(*page, "plamoFetch")->click();
        expect("data-terms-told", told.find("仕事で使うとき") != std::string::npos ? "y" : told, "y");
        waitFor([&] { return !page->busy(); });
        QApplication::processEvents();
        expect("data-terms", read(data + "/asked"), which == QMessageBox::Ok ? "plamo --accept-plamo-license\n" : "");
    }
    expect("data-terms-fetched", status("plamoStatus"), "あり（4 bytes）。最新です/取得し直す");
    child<QPushButton>(*page, "plamoFetch")->click(); // (no question now: the test would stop)
    waitFor([&] { return !page->busy(); });
    QApplication::processEvents();
    expect("data-terms-again", message(), "取得しました。");

    // Stopped: what was there stays, and nothing it started goes on.
    child<QPushButton>(*page, "dictionaryFetch")->click();
    waitFor([&] { return std::filesystem::exists(data + "/child") && !read(data + "/child").empty(); });
    child<QPushButton>(*page, "fetchStop")->click();
    waitFor([&] { return !page->busy(); });
    QApplication::processEvents();
    expect("data-stopped", message(), "中止しました。今あるデータはそのままです。");
    expect("data-kept", read(data + "/test-dictionary.tsv"), "old");
    const int running = std::stoi(read(data + "/child"));
    // (Where nothing reaps orphans, as in CI's containers, it stays a zombie.)
    auto gone = [&] {
        const auto stat = read("/proc/" + std::to_string(running) + "/stat");
        const auto name = stat.rfind(')');
        return name == std::string::npos || stat.compare(name, 3, ") Z") == 0;
    };
    waitFor(gone);
    expect("data-children", gone() ? "gone" : "run", "gone");

    // All that is missing or old, one after another; the window is closed.
    std::filesystem::remove(data + "/asked");
    std::filesystem::remove(data + "/child");
    std::filesystem::remove(data + "/zenz-test.gguf");
    std::ofstream(data + "/zenz-old.gguf") << "old";
    page->load();
    expect("data-old-model", status("modelStatus"), "以前のモデルがあります/更新");
    child<QPushButton>(*page, "fetchAll")->click();
    waitFor([&] { return std::filesystem::exists(data + "/child") && !read(data + "/child").empty(); });
    expect("data-all", read(data + "/asked"), "model\ndictionary\n");
    page.reset();
    expect("data-closed", read(data + "/test-dictionary.tsv"), "old");

    // The names are wanted as the others are, and kept up to date.
    std::string optional;
    for (const char *version : {"", "2", "3"}) {
        std::ofstream versions(data + "/data-version.txt");
        versions << "model\t2\ndictionary\t5\nenglish\t1\nmeanings\t1\n";
        for (const char *file : {"zenz-test.gguf", "test-english.txt"}) {
            std::ofstream(data + "/" + file) << "new";
        }
        if (*version) {
            versions << "names\t" << version << "\n";
            std::ofstream(data + "/test-names.tsv") << "new";
        }
        versions.close();
        page = std::make_unique<aster::DataPage>(QString::fromStdString(data), [] {});
        optional += status("namesStatus") +
                    (child<QPushButton>(*page, "fetchAll")->isEnabled() ? "+ " : "- ");
    }
    expect("data-optional", optional,
           "なし/取得+ あり（3 bytes）。新しいものがあります/更新+ あり（3 bytes）。最新です/取得し直す- ");

    qputenv("PATH", QByteArray::fromStdString(dir));
    page = std::make_unique<aster::DataPage>(QString::fromStdString(data), [] {});
    expect("data-no-program", child<QPushButton>(*page, "fetchAll")->isEnabled() ? "y" : "n", "n");
    qputenv("PATH", path);
}

// Changes the romaji table in its window.
void romajiTests(QWidget &window, const aster::backup::Paths &paths, const std::string &pictures) {
    auto *tables = child<QComboBox>(window, "romajiTable");
    auto choices = [&] {
        std::string all;
        for (int i = 0; i < tables->count(); ++i) {
            all += (i == tables->currentIndex() ? "*" : " ") + tables->itemText(i).toStdString();
        }
        return all;
    };
    auto setting = [&] { return aster::confValue(read(paths.settings), "RomajiTable"); };
    auto rule = [](QDialog *dialog, const char *keys, const char *kana, const char *next) {
        fill(dialog, "ruleKeys", keys);
        fill(dialog, "ruleKana", kana);
        fill(dialog, "ruleNext", next);
        dialog->accept();
    };
    auto find = [](QDialog *dialog, const char *keys) { // the only row with this
        fill(dialog, "rulesSearch", keys);
        child<QTableView>(*dialog, "rules")->selectAll();
    };
    auto click = [](QDialog *dialog, const char *name) {
        child<QPushButton>(*dialog, name)->click();
    };
    auto typed = [](QDialog *dialog, const char *keys) {
        fill(dialog, "tryKeys", keys);
        return child<QLabel>(*dialog, "tryKana")->text().toStdString();
    };
    auto *edit = child<QPushButton>(window, "romajiEdit");
    expect("romaji-tables", choices(), "*標準 AZIK");

    // Left without saving: asked, and nothing is written.
    withDialog([&](QDialog *dialog) {
        withDialog([&](QDialog *one) { rule(one, "KQ", "かい", ""); });
        click(dialog, "ruleAdd");
        expect("romaji-try", typed(dialog, "kqsha"), "かいしゃ");
        withDialog(answerOk);
        dialog->reject();
    });
    edit->click();
    expect("romaji-cancelled", setting() + (std::filesystem::exists(paths.romaji) ? "y" : "n"), "n");

    withDialog([&](QDialog *dialog) {
        // What is refused is told, and can be put right.
        withDialog([&](QDialog *one) {
            withDialog(answerOk);
            rule(one, "ka", "かい", "");
            expect("romaji-refused", one->isVisible() ? "y" : "n", "y");
            rule(one, "kq", "かい", "");
        });
        click(dialog, "ruleAdd");
        find(dialog, "lye");
        withDialog([&](QDialog *one) { rule(one, "lye", "れ", ""); });
        click(dialog, "ruleEdit");
        expect("romaji-changed", typed(dialog, "lye"), "れ");
        find(dialog, "lye");
        click(dialog, "ruleRestore");
        expect("romaji-put-back", typed(dialog, "lye"), "ぇ");
        fill(dialog, "rulesSearch", "");
        if (!pictures.empty()) {
            std::filesystem::create_directories(pictures);
            find(dialog, "kq");
            fill(dialog, "rulesSearch", "");
            fill(dialog, "tryKeys", "kqshahagakkou");
            QApplication::processEvents();
            dialog->grab().save(QString::fromStdString(pictures + "/romaji.png"));
        }
        dialog->accept();
    });
    edit->click();
    expect("romaji-saved", setting() + "\n" + read(paths.romaji),
           "romaji.tsv\n# base: standard\nkq\tかい\n");
    expect("romaji-own", choices(), " 標準 AZIK*自分の表");

    // Another table made the user's own: asked, for there is one.
    tables->setCurrentIndex(1);
    emit tables->activated(1);
    expect("romaji-azik", setting(), "azik");
    withDialog([&](QDialog *dialog) {
        expect("romaji-azik-typed", typed(dialog, "kz"), "かん");
        find(dialog, "kz");
        click(dialog, "ruleRemove");
        expect("romaji-removed", typed(dialog, "kz"), "kz");
        withDialog(answerOk);
        dialog->accept();
    });
    edit->click();
    expect("romaji-azik-saved",
           setting() + " " + (read(paths.romaji).rfind("# base: azik\n", 0) == 0 &&
                                    read(paths.romaji).find("\nkz\t") == std::string::npos
                                ? "y"
                                : "n"),
           "romaji.tsv y");
    // All of it put back: the table itself is used again.
    withDialog([&](QDialog *dialog) {
        find(dialog, "削除");
        click(dialog, "ruleRestore");
        dialog->accept();
    });
    edit->click();
    expect("romaji-restored",
           setting() + choices() + (std::filesystem::exists(paths.romaji) ? "y" : "n"),
           "azik 標準*AZIKn");
    tables->setCurrentIndex(0);
    emit tables->activated(0);
    expect("romaji-standard", setting(), "");
}

// What Fcitx has to have, and the page with it.
void diagnosisTests(aster::SettingsWindow &window, const std::string &dir) {
    auto told = [&](const std::string &profile, bool addon, bool running) {
        std::ofstream(dir + "/profile") << profile;
        std::filesystem::create_directories(dir + "/addons");
        std::filesystem::remove(dir + "/addons/aster.so");
        if (addon) {
            std::ofstream(dir + "/addons/aster.so") << "x";
        }
        std::string kinds;
        for (const auto &one : aster::diagnoseFcitx(dir, {dir + "/addons"}, running)) {
            kinds += one.kind == aster::Finding::Kind::Good ? "y" : "n";
        }
        return kinds;
    };
    expect("fcitx-good", told("[Groups/0]\nName=Default\n\n[Groups/0/Items/1]\nName=aster\n", true, true), "yyy");
    expect("fcitx-bad", told("[Groups/0]\nName=aster\n\n[Groups/0/Items/0]\nName=mozc\n", false, false), "nnn");
    const auto gnome = [](const char *desktop, const char *session, bool panel, const char *modules) {
        std::string kinds;
        for (const auto &one : aster::diagnoseGnome(desktop, session, panel, modules)) {
            kinds += one.kind == aster::Finding::Kind::Good     ? "y"
                     : one.kind == aster::Finding::Kind::Notice ? "?"
                                                                : "n";
        }
        return kinds;
    };
    expect("gnome", gnome("ubuntu:GNOME", "wayland", true, "fcitx") + " " +
                        gnome("GNOME", "wayland", false, "") + " " +
                        gnome("GNOME", "x11", false, "") + gnome("KDE", "wayland", false, ""),
           "yy n? ");
    window.showPage(aster::SettingsPage::Diagnosis);
    QApplication::processEvents();
    const QString report = child<QPlainTextEdit>(window, "diagnosisReport")->toPlainText();
    expect("diagnosis-page", report.startsWith(QStringLiteral("Aster ")) &&
                                     report.contains(QStringLiteral("変換モデル: ")) &&
                                     report.contains(QStringLiteral("Fcitx5: ")) ? "y" : report.toStdString(), "y");
    child<QPushButton>(window, "diagnosisCopy")->click();
    expect("diagnosis-copied", QGuiApplication::clipboard()->text() == report ? "y" : "n", "y");
    window.showPage(aster::SettingsPage::Input);
}

// A kana layout, from a file in Shift_JIS as most of them are.
void layoutTests(aster::SettingsWindow &window, const aster::backup::Paths &paths) {
    auto *layouts = child<QComboBox>(window, "kanaLayout");
    auto *status = child<QLabel>(window, "layoutStatus");
    auto choices = [&] {
        std::string all;
        for (int i = 0; i < layouts->count(); ++i) {
            all += (i == layouts->currentIndex() ? "*" : " ") + layouts->itemText(i).toStdString();
        }
        return all;
    };
    auto setting = [&] { return aster::confValue(read(paths.settings), "KanaLayout"); };
    auto *import = child<QPushButton>(window, "layoutImport");
    expect("layout-none", choices() + (status->isHidden() ? "" : "s"), "*使わない");
    const std::string file = paths.layout + ".yab";
    std::ofstream(file, std::ios::binary)
        << "[\x94""z\x97\xf1""]\r\n\x96\xbc\x8f\xcc""=\x8e\x8e\x82\xb5""\r\n[\x83\x8d\x81""[\x83""}\x8e\x9a\x83""V\x83""t\x83""g\x96\xb3\x82\xb5""]\r\n\x96\xb3""\r\n\x82\xab"",\x82\xc4""\r\n<q>\r\n\x96\xb3""\r\n\x96\xb3"",\x82\xac"",s\x8d\xb6""\r\n";
    window.chooseLayoutFile = [&] { return QString::fromStdString(file); };
    import->click();
    expect("layout-imported", setting() + choices() + status->text().toStdString(),
           "layout.txt 使わない*試し試し: 3 個の打ち方を使えます。使えない定義: 1 個");
    expect("layout-copied", read(paths.layout).find("名称=試し") != std::string::npos ? "y" : "n", "y");
    // Another file that has none leaves it as it is.
    std::ofstream(file, std::ios::binary) << "no layout";
    withDialog(answerOk);
    import->click();
    expect("layout-refused", setting() + (read(paths.layout).find("試し") != std::string::npos ? "y" : "n"), "layout.txty");
    window.chooseLayoutFile = [] { return QString(); };
    import->click();
    layouts->setCurrentIndex(0);
    emit layouts->activated(0);
    expect("layout-off", setting() + choices(), "*使わない 試し");
    std::filesystem::remove(paths.layout);
    std::filesystem::remove(file);
}

// The user's own ways to write words.
void notationTests(aster::SettingsWindow &window, const aster::backup::Paths &paths,
                   const std::string &pictures) {
    auto *edit = child<QPushButton>(window, "ownNotationEdit");
    auto click = [](QDialog *dialog, const char *name) {
        child<QPushButton>(*dialog, name)->click();
    };
    auto add = [&](QDialog *dialog, const char *preferred, const char *others, bool refused = false) {
        withDialog([=](QDialog *one) {
            fill(one, "notationPreferred", preferred);
            fill(one, "notationOthers", others);
            if (refused) {
                withDialog(answerOk);
                one->accept();
                expect("own-notation-refused", one->isVisible() ? "y" : "n", "y");
                one->reject();
                return;
            }
            one->accept();
        });
        click(dialog, "notationAdd");
    };
    withDialog([&](QDialog *dialog) {
        add(dialog, "お問い合わせ", "お問合せ、お問い合せ");
        add(dialog, "サーバー", "サーバ");
        add(dialog, "行う", "行う", true);
        child<QComboBox>(*dialog, "longVowel")->setCurrentIndex(1);
        if (!pictures.empty()) {
            QApplication::processEvents();
            dialog->grab().save(QString::fromStdString(pictures + "/own-notation.png"));
        }
        dialog->accept();
    });
    edit->click();
    expect("own-notation-saved", read(paths.notation), "＊ー\t＊\nお問い合わせ\tお問合せ\tお問い合せ\nサーバー\tサーバ\n");
    withDialog([&](QDialog *dialog) {
        child<QTableView>(*dialog, "ownNotation")->selectRow(0);
        click(dialog, "notationRemove");
        withDialog(answerOk);
        dialog->reject();
    });
    edit->click();
    expect("own-notation-cancelled", read(paths.notation).substr(0, 11), "＊ー\t＊\n");
    withDialog([&](QDialog *dialog) {
        child<QTableView>(*dialog, "ownNotation")->selectAll();
        click(dialog, "notationRemove");
        child<QComboBox>(*dialog, "longVowel")->setCurrentIndex(0);
        dialog->accept();
    });
    edit->click();
    expect("own-notation-emptied", read(paths.notation), "");
    std::filesystem::remove(paths.notation);

    // Many of them at once, as a kind of document has them. What has no tick stays.
    const std::string before = read(paths.settings);
    withDialog([&](QDialog *dialog) {
        auto *list = dialog->findChild<QTreeWidget *>("styleChanges");
        const int official = list->topLevelItemCount();
        expect("styles-official", official > 20 ? "y" : "n", "y");
        if (!pictures.empty()) {
            QApplication::processEvents();
            dialog->grab().save(QString::fromStdString(pictures + "/styles.png"));
        }
        child<QComboBox>(*dialog, "writingStyle")->setCurrentIndex(2);
        expect("styles-novel", list->topLevelItemCount() > 2 && list->topLevelItemCount() < official ? "y" : "n", "y");
        for (int row = 0; row < list->topLevelItemCount(); ++row) {
            const auto name = list->topLevelItem(row)->text(0);
            list->topLevelItem(row)->setCheckState(
                0, name.startsWith(QStringLiteral("数の書き方")) || name.startsWith(QStringLiteral("また"))
                       ? Qt::Checked : Qt::Unchecked);
        }
        dialog->accept();
    });
    child<QPushButton>(window, "notationStyles")->click();
    expect("styles-saved",
           std::string(read(paths.settings).find("NumberStyle=kanji") != std::string::npos ? "y" : "n") +
               (read(paths.settings).find("Notation=また\n") != std::string::npos ? "y" : "n") +
               (read(paths.settings).find("AlnumWidth") != std::string::npos ? "y" : "n"),
           "yyn");
    std::ofstream(paths.settings) << before;
}

// The field to try the settings in, and the guide.
class FakeConverter : public aster::Backend {
public:
    explicit FakeConverter(std::function<void(aster::ConversionResult)> to) : to_(std::move(to)) {}
    void submit(aster::ConversionRequest request) override {
        history = history || request.useHistory;
        if (request.kind != aster::RequestKind::Conversion) return;
        aster::ConversionResult result;
        result.id = request.id;
        result.kind = request.kind;
        result.kana = request.kana;
        result.length = request.length;
        result.modelAvailable = true;
        result.candidates = {"漢字" + std::to_string(request.kana.size())};
        QMetaObject::invokeMethod(qApp, [to = to_, result] { to(result); }, Qt::QueuedConnection);
    }
    void cancel() override {}
    void preload() override {}
    void record(const std::string &, const std::string &) override { history = true; }
    static bool history;

private:
    std::function<void(aster::ConversionResult)> to_;
};
bool FakeConverter::history = false;

void trialTests(aster::SettingsWindow &window, const aster::backup::Paths &paths,
                const std::string &pictures) {
    aster::TrialWidget::makeBackend = [](std::function<void(aster::ConversionResult)> to) {
        return std::make_unique<FakeConverter>(std::move(to));
    };
    auto key = [](QWidget *to, int code, const char *text, Qt::KeyboardModifiers held = Qt::NoModifier) {
        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, code, held, QString::fromUtf8(text));
            QCoreApplication::sendEvent(to, &event);
        }
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
    };
    auto plain = [](QWidget &in, const char *name) {
        QTextDocument text;
        text.setHtml(child<QLabel>(in, name)->text());
        return text.toPlainText().toStdString();
    };
    const std::string before = read(paths.settings);
    auto *trial = child<QWidget>(window, "trial");
    key(trial, Qt::Key_K, "k");
    key(trial, Qt::Key_A, "a");
    expect("trial-kana", plain(window, "trialText"), "か");
    key(trial, Qt::Key_Space, " ");
    expect("trial-converted", plain(window, "trialText"), "漢字1");
    key(trial, Qt::Key_Return, "\r");
    key(trial, Qt::Key_Backspace, "");
    expect("trial-committed", plain(window, "trialText"), "漢字");
    // Nothing is learned, and with another setting it does otherwise.
    expect("trial-learns", FakeConverter::history ? "y" : "n", "n");

    auto *open = child<QPushButton>(window, "guide");
    withDialog([&](QDialog *guide) {
        auto *next = child<QPushButton>(*guide, "guideNext");
        expect("guide-first", child<QAbstractButton>(*guide, "guideOption0")->isChecked() ? "y" : "n", "y");
        next->click();
        child<QAbstractButton>(*guide, "guideOption1")->click(); // live conversion
        auto *inGuide = child<QWidget>(*guide, "trial");
        inGuide->setFocus(); // (from then on it stays as it is)
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
        key(inGuide, Qt::Key_K, "k");
        key(inGuide, Qt::Key_A, "a");
        key(inGuide, Qt::Key_K, "k");
        key(inGuide, Qt::Key_I, "i");
        expect("guide-trial", plain(*guide, "trialText"), "漢字2|"); // (the caret)
        if (!pictures.empty()) guide->grab().save(QString::fromStdString(pictures + "/guide.png"));
        next->click();
        next->click();
        child<QAbstractButton>(*guide, "guideOption1")->click(); // numbers
        child<QPushButton>(*guide, "guideBack")->click();
        next->click();
        expect("guide-kept", child<QAbstractButton>(*guide, "guideOption1")->isChecked() ? "y" : "n", "y");
        next->click();
        // (None of them: there are keys of the user's own.)
        expect("guide-keys", child<QAbstractButton>(*guide, "guideOption0")->isChecked() ? "y" : "n", "n");
        child<QAbstractButton>(*guide, "guideOption2")->click(); // the keys of ATOK
        if (!pictures.empty()) guide->grab().save(QString::fromStdString(pictures + "/guide-keys.png"));
        next->click();
        expect("guide-not-saved", read(paths.settings) == before ? "y" : "n", "y");
        next->click();
    });
    open->click();
    const std::string conf = read(paths.settings);
    expect("guide-saved", aster::confValue(conf, "LiveConversion") + aster::confValue(conf, "NumberStyle") +
                              "|" + aster::confValue(conf, "ChordInput") + aster::confValue(conf, "Profile"),
           "Truearabic|me");
    auto keysOf = [&](const char *name) {
        const auto keys = aster::confList(read(paths.settings), "Keys", name);
        std::string out = keys ? "" : "default";
        for (const auto &one : keys.value_or(std::vector<std::string>())) out += one + " ";
        return out;
    };
    expect("guide-keys-saved", keysOf("Shrink") + "|" + keysOf("PrevSegment") + "|" + keysOf("Commit"),
           "Left Control+k Control+Shift+Left |Shift+Left |default");
    // The same from the page of the keys, where what would change is shown first.
    for (const int which : {1, 0}) {
        withDialog([&, which](QDialog *dialog) {
            auto *changes = child<QTableWidget>(*dialog, "keyPresetChanges");
            auto *use = child<QPushButton>(*dialog, "keyPresetUse");
            expect("preset-used", std::string(child<QAbstractButton>(*dialog, which == 1 ? "keyPreset2" : "keyPreset1")->isChecked() ? "y" : "n") +
                                      std::to_string(changes->rowCount()) + (use->isEnabled() ? "y" : "n"), "y0n");
            child<QAbstractButton>(*dialog, which == 1 ? "keyPreset1" : "keyPreset0")->click();
            expect("preset-changes", changes->rowCount() > 15 && use->isEnabled() ? "y" : std::to_string(changes->rowCount()), "y");
            if (!pictures.empty() && which == 1) dialog->grab().save(QString::fromStdString(pictures + "/keypreset.png"));
            use->click();
        });
        child<QPushButton>(window, "keyPreset")->click();
        expect("preset-saved", keysOf("Hiragana") + "|" + keysOf("Shrink") + "|" + keysOf("Commit"),
               which == 1 ? "F6 Control+u |Shift+Left Control+k |Return Control+m Control+Return " : "default|default|default");
    }
    std::ofstream(paths.settings) << before;
    withDialog([](QDialog *guide) { guide->reject(); });
    open->click();
    expect("guide-cancelled", read(paths.settings) == before ? "y" : "n", "y");
    aster::TrialWidget::makeBackend = nullptr;
}

// A kanji that is written with the mouse.
void handwritingTests(const std::string &pictures) {
    aster::HandwritingWindow window(ASTER_SOURCE_DIR "/data/strokes.tsv", ASTER_SOURCE_DIR "/data/kanji-parts.tsv");
    window.show();
    QApplication::processEvents();
    auto *area = static_cast<aster::WritingArea *>(child<QWidget>(window, "writing"));
    auto *found = child<QListWidget>(window, "writingFound");
    auto send = [area](QEvent::Type type, QPointF at) {
        QMouseEvent event(type, at, area->mapToGlobal(at), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(area, &event);
    };
    auto stroke = [&send](std::vector<QPointF> points) {
        send(QEvent::MouseButtonPress, points.front());
        for (const auto &point : points) send(QEvent::MouseMove, point);
        send(QEvent::MouseButtonRelease, points.back());
    };
    expect("writing-none", std::to_string(found->count()), "0");
    stroke({{40, 100}, {200, 96}}); // 大, not very well
    stroke({{120, 30}, {118, 100}, {90, 160}, {40, 200}});
    stroke({{122, 102}, {150, 160}, {205, 205}});
    std::string three;
    for (int row = 0; row < std::min(3, found->count()); ++row) three += found->item(row)->data(Qt::UserRole).toString().toStdString();
    expect("writing-found", three.find("大") != std::string::npos ? "y" : three, "y");
    if (!pictures.empty()) {
        std::filesystem::create_directories(pictures);
        window.grab().save(QString::fromStdString(pictures + "/handwriting.png"));
    }
    found->setCurrentRow(0);
    emit found->itemClicked(found->item(0));
    expect("writing-copied", QGuiApplication::clipboard()->text().toStdString(),
           found->item(0)->data(Qt::UserRole).toString().toStdString());
    child<QPushButton>(window, "writingUndo")->click();
    expect("writing-undone", std::to_string(area->strokes().size()), "2");
    child<QPushButton>(window, "writingClear")->click();
    expect("writing-cleared", std::to_string(found->count()), "0");
    // By their keys, while the mouse is still held: that stroke is over.
    for (const char *name : {"writingUndo", "writingClear"}) {
        send(QEvent::MouseButtonPress, {40, 100});
        child<QPushButton>(window, name)->click();
        send(QEvent::MouseMove, {60, 100});
        send(QEvent::MouseButtonRelease, {80, 100});
        expect("writing-while-drawn", std::to_string(area->strokes().size()), "0");
    }
}

// The times of keys pressed together, found from what is typed in a window.
void timingTests(aster::SettingsWindow &window, const aster::backup::Paths &paths,
                 const std::string &pictures) {
    auto *fit = child<QPushButton>(window, "chordFit");
    auto type = [](QDialog *dialog, unsigned long time, int key, bool down) {
        QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::NoModifier);
        event.setTimestamp(time);
        QCoreApplication::sendEvent(dialog, &event);
    };
    withDialog([&](QDialog *dialog) {
        auto *use = child<QPushButton>(*dialog, "timingUse");
        expect("timing-not-yet", use->isEnabled() ? "y" : "n", "n");
        // Slow fingers: 70 ms between the two keys, which are let go of soon after.
        unsigned long time = 1000;
        const std::string first = child<QLabel>(*dialog, "timingSentence")->text().toStdString();
        for (int line = 0; line < 8; ++line) {
            for (int i = 0; i < 4; ++i, time += 300) {
                type(dialog, time, Qt::Key_K, true);
                type(dialog, time + 70, Qt::Key_A, true);
                type(dialog, time + 110, Qt::Key_K, false);
                type(dialog, time + 130, Qt::Key_A, false);
            }
            if (line == 0) {
                expect("timing-typed", child<QLabel>(*dialog, "timingTyped")->text().toStdString(), "かかかか");
                type(dialog, time, Qt::Key_Backspace, true);
                expect("timing-again", child<QLabel>(*dialog, "timingTyped")->text().toStdString(), "");
                type(dialog, time, Qt::Key_Return, true); // (nothing is typed: it stays)
                expect("timing-stays", child<QLabel>(*dialog, "timingSentence")->text().toStdString(), first);
                type(dialog, time + 10, Qt::Key_A, true);
                type(dialog, time + 90, Qt::Key_A, false);
            }
            type(dialog, time + 95, Qt::Key_Return, true);
            type(dialog, time + 99, Qt::Key_Return, false);
        }
        expect("timing-over", use->isEnabled() && !child<QLabel>(*dialog, "timingStatus")->text().isEmpty() ? "y" : "n", "y");
        if (!pictures.empty()) {
            dialog->grab().save(QString::fromStdString(pictures + "/timing.png"));
        }
        use->click();
    });
    fit->click();
    expect("timing-kept", aster::confValue(read(paths.settings), "ChordTiming"), "");
}

// The table of chords: chosen, changed in its window, and as a text.
void chordTests(aster::SettingsWindow &window, const aster::backup::Paths &paths,
                const std::string &pictures) {
    auto *tables = child<QComboBox>(window, "chordTable");
    auto *status = child<QLabel>(window, "chordStatus");
    auto choices = [&] {
        std::string all;
        for (int i = 0; i < tables->count(); ++i) {
            all += (i == tables->currentIndex() ? "*" : " ") + tables->itemText(i).toStdString();
        }
        return all;
    };
    auto choose = [&](int i) {
        tables->setCurrentIndex(i);
        emit tables->activated(i);
    };
    auto setting = [&] { return aster::confValue(read(paths.settings), "ChordTable"); };
    expect("chords-none", choices() + (status->isHidden() ? "" : "s"), "*使わない 付属の表");
    choose(1);
    expect("chords-standard", setting(), "standard");
    expect("chords-standard-status",
           status->text().endsWith(QStringLiteral(" 組を使えます。")) && !status->isHidden() ? "y"
                                                                                             : "n",
           "y");
    std::string opened;
    window.openText = [&opened](const std::string &path) {
        opened += path;
        return true;
    };
    auto *edit = child<QPushButton>(window, "chordEdit");
    auto click = [](QDialog *dialog, const char *name) {
        child<QPushButton>(*dialog, name)->click();
    };
    // Left without saving: nothing is written.
    auto one = [](QDialog *dialog, const char *keys, const char *kana) {
        fill(dialog, "chordKeys", keys);
        fill(dialog, "chordKana", kana);
        dialog->accept();
    };
    withDialog([&](QDialog *dialog) {
        withDialog([&](QDialog *added) {
            withDialog(answerOk);
            one(added, "ky", "きょ");
            expect("chords-refused", added->isVisible() ? "y" : "n", "y");
            expect("chords-keys-listed", added->findChild<QComboBox *>()->itemText(0).toStdString(), "{Space}");
            one(added, "ZX", "ぜひとも");
        });
        click(dialog, "chordAdd");
        fill(dialog, "chordTry", "xz");
        expect("chords-typed", child<QLabel>(*dialog, "chordTyped")->text().toStdString(), "ぜひとも");
        if (!pictures.empty()) {
            std::filesystem::create_directories(pictures);
            QApplication::processEvents();
            dialog->grab().save(QString::fromStdString(pictures + "/chords.png"));
        }
        withDialog(answerOk);
        dialog->reject();
    });
    edit->click();
    expect("chords-cancelled", setting() + (std::filesystem::exists(paths.chords) ? "y" : "n"), "standardn");
    {
        // From what was learned: only those that are chosen.
        const std::string learned = read(paths.history);
        std::ofstream(paths.history) << "ぎょうむれんらく\t業務連絡\t1\t20\nぶんせきけっか\t分析結果\t1\t10\n";
        withDialog([&](QDialog *dialog) {
            withDialog([&](QDialog *chosen) {
                auto *list = chosen->findChild<QListWidget *>("chordSuggested");
                expect("chords-suggested", std::to_string(list->count()), "2");
                list->item(1)->setCheckState(Qt::Checked);
                if (!pictures.empty()) {
                    chosen->grab().save(QString::fromStdString(pictures + "/chords-suggested.png"));
                }
                chosen->accept();
            });
            click(dialog, "chordSuggest");
            fill(dialog, "chordsSearch", "ぶんせき");
            expect("chords-suggested-added",
                   std::to_string(child<QTableView>(*dialog, "chords")->model()->rowCount()), "1");
            fill(dialog, "chordsSearch", "ぎょうむ");
            expect("chords-suggested-left",
                   std::to_string(child<QTableView>(*dialog, "chords")->model()->rowCount()), "0");
            withDialog(answerOk);
            dialog->reject();
        });
        edit->click();
        std::ofstream(paths.history) << learned;
    }
    withDialog([&](QDialog *dialog) { click(dialog, "chordText"); });
    edit->click();
    expect("chords-copied", read(paths.chords),
           read(ASTER_SOURCE_DIR "/data/chords-standard.tsv"));
    expect("chords-opened", opened, paths.chords);
    expect("chords-own", setting() + choices(), "chords.txt 使わない 付属の表*自分の表");
    // Another time: as the user left it. What cannot be used is told.
    std::ofstream(paths.chords) << "ds です\nky\tきょ\n";
    choose(0);
    expect("chords-off", setting(), "");
    withDialog([&](QDialog *dialog) { dialog->accept(); });
    edit->click();
    expect("chords-kept", read(paths.chords), "ds です\nky\tきょ\n");
    expect("chords-status", status->text().toStdString(),
           "1 組を使えます。使えない組: ky（ローマ字の音と重なるか、かなにもキーにもできないもの）");
    std::ofstream(paths.chords) << "# nothing\n";
    choose(2);
    expect("chords-empty", status->text().toStdString(),
           "この表のファイルを読み込めないか、使える組が 1 つもありません。");
    // It cannot be opened: told.
    window.openText = [](const std::string &) { return false; };
    withDialog([&](QDialog *dialog) {
        withDialog(answerOk);
        click(dialog, "chordText");
    });
    edit->click();
    // One is changed, one is taken away: what else is in the file stays.
    std::ofstream(paths.chords) << "# mine\nds です\n\nms\tます\n";
    withDialog([&](QDialog *dialog) {
        fill(dialog, "chordsSearch", "ds");
        child<QTableView>(*dialog, "chords")->selectAll();
        withDialog([&](QDialog *changed) { one(changed, "ds", "でーす"); });
        click(dialog, "chordChange");
        fill(dialog, "chordsSearch", "ms");
        child<QTableView>(*dialog, "chords")->selectAll();
        click(dialog, "chordRemove");
        dialog->accept();
    });
    edit->click();
    expect("chords-changed", read(paths.chords), "# mine\nds\tでーす\n\n");
    std::filesystem::remove(paths.chords);
    choose(0);
}

} // namespace

// With a program in the place of aster-cli: it writes what `script` says.
void textWordTests(const std::string &dir, const std::string &pictures) {
    aster::backup::Paths paths;
    const std::string data = dir + "/texts", program = dir + "/bin/aster-cli",
                      before = qEnvironmentVariable("PATH").toStdString();
    std::filesystem::create_directories(data);
    std::filesystem::create_directories(dir + "/bin");
    paths.settings = data + "/aster.conf";
    paths.userDictionary = data + "/user-dictionary.tsv";
    paths.history = data + "/history.tsv";
    std::ofstream(paths.settings) << "UseGpu=True\nThreads=4\nEnableNames=True\nUseLanguageModel=True\nNotation=\"ください, できる\"\n"
                                     "ModelPath=~/other.gguf\n";
    qputenv("PATH", (dir + "/bin:" + before).c_str());
    auto write = [&](const std::string &script) {
        std::ofstream(program, std::ios::trunc)
            << "#!/bin/sh\nprintf '%s\\n' \"$@\" > " << data << "/arguments\n" << script;
        std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    };
    aster::SettingsWindow window(paths, {});
    window.show();
    window.chooseTexts = [] { return QStringList(); };
    auto *start = child<QPushButton>(window, "learnFrom");
    write(""); // (there may be no other aster-cli here, which would be told in a window)
    start->click(); // (nothing chosen: nothing opens)
    expect("texts-none", std::filesystem::exists(data + "/arguments") ? "ran" : "", "");
    window.chooseTexts = [] { return QStringList({"/a b.txt", "/c.txt"}); };
    auto waitFor = [](const std::function<bool()> &done) {
        for (int i = 0; i < 500 && !done(); ++i) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(1);
        }
        return done();
    };
    auto message = [](QDialog *dialog) {
        return child<QLabel>(*dialog, "textMessage")->text().toStdString();
    };

    write("printf 'progress\\t500\\nword\\tさいとう\\t齋藤\\t斎藤\\t12\\t4\\t齋藤さんに\\nwo'\n"
          "printf 'rd\\tきてい\\t既定\\t規定\\t3\\t2\\t既定の値\\nunreadable\\t/c.txt\\nend\\t40\\n'\n");
    withDialog([&](QDialog *dialog) {
        auto *table = child<QTableWidget>(*dialog, "textWords");
        expect("texts-found", waitFor([&] { return table->rowCount() == 2; }) ? "y" : "n", "y");
        expect("texts-message", message(dialog),
               "書いてあるとおりに出ない語が 2 個ありました。読みが違うものと、覚えないものを"
               "外してください。\n読めなかったファイル（テキストは UTF-8 か UTF-16、PDF は文字を含むもので、"
               "pdftotext が必要です）:\n　/c.txt");
        if (!pictures.empty()) {
            QApplication::processEvents();
            dialog->grab().save(QString::fromStdString(pictures + "/texts.png"));
        }
        auto *all = child<QCheckBox>(*dialog, "textAll");
        auto *learn = child<QPushButton>(*dialog, "textLearn");
        std::string states = all->isChecked() && learn->isEnabled() ? "y" : "n";
        all->click(); // none
        states += !learn->isEnabled() && table->item(1, 0)->checkState() == Qt::Unchecked ? "y" : "n";
        all->click();
        table->sortItems(3); // (the least often first)
        table->item(0, 0)->setCheckState(Qt::Unchecked);
        states += !all->isChecked() && learn->isEnabled() ? "y" : "n";
        expect("texts-chosen", states, "yyy");
        learn->click();
    });
    start->click();
    expect("texts-arguments", read(data + "/arguments"),
           "-m\n" + QDir::homePath().toStdString() +
               "/other.gguf\n-t\n4\n--notation\nください, できる\n--gpu\n--names\n--language-model\n--latin\nall\n--text-words\n"
               "/a b.txt\n/c.txt\n");
    {
        // The field to try the settings in converts with the same files.
        const auto fake = std::exchange(aster::TrialWidget::makeBackend, nullptr);
        write("");
        std::filesystem::remove(data + "/arguments");
        QKeyEvent pressed(QEvent::KeyPress, Qt::Key_K, Qt::NoModifier, QStringLiteral("k"));
        QCoreApplication::sendEvent(child<QWidget>(window, "trial"), &pressed);
        const std::string want = "--backend\n-m\n" + QDir::homePath().toStdString() +
                                 "/other.gguf\n--notation\nください, できる\n--latin\nall\n--names\n--language-model\n";
        waitFor([&] { return read(data + "/arguments") == want; });
        expect("trial-arguments", read(data + "/arguments"), want);
        aster::TrialWidget::makeBackend = fake;
    }
    const auto left = aster::HistoryChanges::find(paths.history);
    expect("texts-learned",
           left.learned.size() == 1 ? left.learned[0].reading + left.learned[0].text : "", "さいとう齋藤");
    expect("texts-shown", child<QLabel>(window, "learnedStatus")->text().startsWith(
                              QStringLiteral("学習した候補: 1 件")) ? "y" : "n", "y");

    // What else can come of it. Nothing is learned then.
    for (const auto &[script, want] :
         {std::pair("printf 'end\\t12\\n'\n", "覚える語はありませんでした。どの語も、今の変換で"
                                                "書いてあるとおりに出ます。"),
          std::pair("printf 'file\\t1\\t2\\t/a\\nend\\t0\\n'\n", "日本語の文章がありません。"),
          std::pair("printf 'end\\t0\\n'\n", "前に調べてから変わった文書はありません。"),
          std::pair("echo first >&2\necho no lattice >&2\nexit 1\n",
                    "調べられませんでした。\nno lattice"),
          std::pair("exit 0\n", "調べられませんでした。\n")}) { // (it did not come to the end)
        write(script);
        withDialog([&](QDialog *dialog) {
            waitFor([&] { return message(dialog) == want; });
            expect("texts-end", message(dialog), want);
            expect("texts-nothing", child<QPushButton>(*dialog, "textLearn")->isEnabled() ? "y" : "n",
                   "n");
            child<QPushButton>(*dialog, "textClose")->click();
        });
        start->click();
    }
    // A folder: which documents were looked at is kept, once the words were seen to.
    const std::string seenPath = data + "/texts-seen.tsv";
    write("printf 'file\\t5\\t6\\t/docs/a.docx\\nfile\\t7\\t8\\t/docs/b.pdf\\nleft\\t3\\nword\\tかわふね\\t川舩\\t川船\\t2\\t2\\t川舩\\nend\\t9\\n'\n");
    std::filesystem::remove(seenPath);
    std::string asked = "?";
    window.chooseFolder = [&](const QString &last) {
        asked = last.toStdString();
        return QStringLiteral("/docs");
    };
    for (const bool learns : {false, true}) {
        withDialog([&, learns](QDialog *dialog) {
            waitFor([&] { return child<QTableWidget>(*dialog, "textWords")->rowCount() == 1; });
            expect("texts-folder", message(dialog),
                   "書いてあるとおりに出ない語が 1 個ありました。読みが違うものと、覚えないものを外してください。\n"
                   "2 個のファイルを調べました。まだ 3 個あります（もう一度フォルダーを選ぶと、続きを調べます）。");
            child<QPushButton>(*dialog, learns ? "textLearn" : "textClose")->click();
        });
        child<QPushButton>(window, "learnFolder")->click();
        expect("texts-folder-asked", asked, "");
        expect("texts-folder-seen", read(seenPath), learns ? "# folder\t/docs\n/docs/a.docx\t5\t6\n/docs/b.pdf\t7\t8\n" : "");
    }
    window.chooseFolder = [&](const QString &last) {
        asked = last.toStdString();
        return QString();
    };
    child<QPushButton>(window, "learnFolder")->click();
    expect("texts-folder-last", asked, "/docs");
    // Stopped: the program ends, too.
    write("echo $$ > " + data + "/pid\nprintf 'progress\\t300\\n'\nexec sleep 60\n");
    withDialog([&](QDialog *dialog) {
        auto *progress = child<QProgressBar>(*dialog, "textProgress");
        expect("texts-progress", waitFor([&] { return progress->value() == 300; }) ? "y" : "n", "y");
        if (!pictures.empty()) {
            dialog->grab().save(QString::fromStdString(pictures + "/texts-running.png"));
        }
        child<QPushButton>(*dialog, "textClose")->click();
    });
    start->click();
    const pid_t pid = std::atoi(read(data + "/pid").c_str());
    expect("texts-stopped", pid > 0 && ::kill(pid, 0) != 0 ? "y" : "n", "y");
    expect("texts-one", std::to_string(aster::HistoryChanges::find(paths.history).learned.size()), "2");

    std::filesystem::remove(program);
    qputenv("PATH", (dir + "/bin").c_str());
    withDialog(answerOk); // (that there is no such program)
    start->click();
    qputenv("PATH", before.c_str());
}

// The settings of the pages: each goes into the file at once.
void fieldTests(const std::string &pictures) {
    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    const aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv",
                                     dir + "/history.tsv", dir + "/blocked.tsv",
                                     dir + "/romaji.tsv", dir + "/chords.txt",
                                     dir + "/own-notation.tsv", dir + "/layout.txt"};
    std::ofstream(paths.settings) << "# ライブ変換\n# LiveConversion=False\nPageSize=7\nPunctuation=，．\n"
                                     "ThumbLeftKey=\nChordInput=True\n\n[Keys/Commit]\n0=Return\n";
    aster::SettingsWindow window(paths, {});
    window.show();
    QApplication::processEvents();
    auto setting = [&](const char *key) {
        return aster::confSetting(read(paths.settings), key).value_or("-");
    };
    auto shown = [&](const char *key) {
        const auto *label = child<QLabel>(window, (std::string(key) + "Note").c_str());
        return label->isHidden() ? std::string() : label->text().toStdString();
    };
    auto reset = [&](const char *key) {
        return child<QToolButton>(window, (std::string(key) + "Reset").c_str());
    };
    // Each of the settings is there, as it is in the file or by default.
    std::string missing;
    for (const auto &field : aster::settingFields()) {
        const std::string_view key = field.key;
        if (key != "RomajiTable" && key != "ChordTable" && key != "KanaLayout" && key != "Notation" &&
            !window.findChild<QWidget *>(QString::fromLatin1(field.key))) {
            missing += std::string(key) + " ";
        }
    }
    expect("fields-all", missing, "");
    auto *live = child<QCheckBox>(window, "LiveConversion");
    auto *size = child<QSpinBox>(window, "PageSize");
    auto *marks = child<QComboBox>(window, "Punctuation");
    auto *kana = child<QComboBox>(window, "KanaInput");
    auto *thumb = child<QLineEdit>(window, "ThumbLeftKey");
    expect("fields-shown",
           std::string(live->isChecked() ? "y" : "n") +
               (child<QCheckBox>(window, "ChordInput")->isChecked() ? "y" : "n") +
               (child<QCheckBox>(window, "UseContext")->isChecked() ? "y" : "n") +
               std::to_string(size->value()) + marks->currentText().toStdString() +
               kana->currentText().toStdString() + thumb->text().toStdString(),
           "nyy7，．ローマ字入力");
    expect("fields-reset", std::string(reset("LiveConversion")->isHidden() ? "n" : "y") +
                               (reset("PageSize")->isHidden() ? "n" : "y"), "ny");

    live->click();
    expect("field-check", setting("LiveConversion"), "True");
    live->click();
    expect("field-uncheck", setting("LiveConversion"), "False");
    size->setValue(5);
    expect("field-number-soon", setting("PageSize"), "7");
    waitFor([&] { return setting("PageSize") == "5"; });
    expect("field-number", setting("PageSize"), "5");
    reset("PageSize")->click();
    expect("field-default", setting("PageSize") + (reset("PageSize")->isHidden() ? "n" : "y"), "9n");
    marks->setCurrentIndex(3);
    emit marks->activated(3);
    kana->setCurrentIndex(1);
    emit kana->activated(1);
    expect("field-choice", setting("Punctuation") + setting("KanaInput"), "、．True");
    auto type = [&](const char *key, const char *text) {
        auto *edit = child<QLineEdit>(window, key);
        edit->setText(QString::fromUtf8(text));
        emit edit->editingFinished();
    };
    type("Profile", "山田/エンジニア ");
    expect("field-text", setting("Profile"), "山田/エンジニア");
    type("Profile", "");
    expect("field-text-none", setting("Profile"), "");
    // What cannot be is told, and not saved.
    type("ThumbLeftKey", "Hoge");
    expect("field-key", setting("ThumbLeftKey") + "/" + shown("ThumbLeftKey"),
           "/「Hoge」というキーはありません。\n（まだ保存していません）");
    type("ThumbLeftKey", "space");
    expect("field-key-right", setting("ThumbLeftKey") + "/" + shown("ThumbLeftKey"), "space/");
    type("AssistantUrl", "https://example.com");
    expect("field-url", setting("AssistantUrl") + (shown("AssistantUrl").empty() ? "" : "told"), "-told");
    type("AppSettings", "foot = Hoge=1");
    expect("field-apps", setting("AppSettings") + (shown("AppSettings").empty() ? "" : "told"), "-told");
    type("AppSettings", "foot = LiveConversion=false");
    expect("field-apps-right", setting("AppSettings") + shown("AppSettings"), "foot = LiveConversion=false");
    expect("fields-rest", read(paths.settings).find("[Keys/Commit]\n0=Return\n") != std::string::npos ? "y" : "n", "y");

    // What there is to tell below a setting.
    auto told = [&](const char *key) {
        QEvent activated(QEvent::ActivationChange);
        window.activateWindow();
        waitFor([&] { return window.isActiveWindow(); });
        QApplication::sendEvent(&window, &activated);
        return shown(key);
    };
    expect("gpu-none", told("UseGpu"), "");
    std::ofstream(dir + "/gpu-state.txt") << "gpu\tRadeon\n";
    expect("gpu-told", told("UseGpu"), "GPU で動いています: Radeon");
    std::filesystem::remove(dir + "/gpu-state.txt");
    expect("gpu-off", told("UseGpu"), "");
    // (The model is only for those who want it, and they have to fetch it.)
    expect("language-model-off", told("UseLanguageModel"), "");
    child<QCheckBox>(window, "UseLanguageModel")->click();
    expect("language-model-on", setting("UseLanguageModel") + told("UseLanguageModel").substr(0, 24), "Trueモデルがまだあり");
    std::ofstream(dir + "/llm-jp-3-150m.gguf") << "model";
    expect("language-model-there", told("UseLanguageModel"), "");
    std::filesystem::remove(dir + "/llm-jp-3-150m.gguf");
    child<QCheckBox>(window, "UseLanguageModel")->click();

    // Keys.
    auto *keys = child<QTableWidget>(window, "keys");
    auto *edit = child<QLineEdit>(window, "keyEdit");
    auto *set = child<QPushButton>(window, "keySet");
    auto *status = child<QLabel>(window, "keyStatus");
    auto rowOf = [](aster::KeyAction action) { return static_cast<int>(action); };
    auto of = [&](aster::KeyAction action) { return keys->item(rowOf(action), 1)->text().toStdString(); };
    auto list = [&](const char *name) {
        const auto items = aster::confList(read(paths.settings), "Keys", name);
        std::string all = items ? "[" : "-";
        for (const auto &item : items.value_or(std::vector<std::string>())) {
            all += item + "|";
        }
        return all;
    };
    expect("keys", of(aster::KeyAction::Commit) + "/" + of(aster::KeyAction::Predict) + "/" +
                       of(aster::KeyAction::Restyle), "Return/Tab Down/（なし）");
    keys->setCurrentCell(rowOf(aster::KeyAction::Commit), 0);
    edit->setText(QStringLiteral("Return ctrl+m Control+j"));
    set->click();
    expect("keys-set", list("Commit"), "[Return|Control+m|Control+j|");
    edit->setText(QStringLiteral("Return hoge"));
    set->click();
    expect("keys-unknown", list("Commit") + status->text().toStdString(),
           "[Return|Control+m|Control+j|「hoge」というキーはありません。");
    child<QPushButton>(window, "keyDefault")->click();
    expect("keys-default", list("Commit") + of(aster::KeyAction::Commit), "-Return Control+m");
    keys->setCurrentCell(rowOf(aster::KeyAction::Predict), 0);
    edit->setText(QStringLiteral("none"));
    set->click();
    expect("keys-none", list("Predict") + of(aster::KeyAction::Predict), "[（なし）");
    // By pressing it.
    auto *press = child<QPushButton>(window, "keyPress");
    auto pressed = [&](int key, Qt::KeyboardModifiers held, const char *text = "") {
        press->setChecked(true);
        QKeyEvent event(QEvent::KeyPress, key, held, QString::fromUtf8(text));
        QApplication::sendEvent(press, &event);
        return edit->text().toStdString() + (press->isChecked() ? "?" : "");
    };
    keys->setCurrentCell(rowOf(aster::KeyAction::Restyle), 0);
    expect("keys-press", pressed(Qt::Key_R, Qt::ControlModifier | Qt::ShiftModifier), "Control+Shift+r");
    expect("keys-press-more", pressed(Qt::Key_Backtab, Qt::ShiftModifier), "Control+Shift+r Shift+Tab");
    expect("keys-press-sign", pressed(Qt::Key_Semicolon, Qt::AltModifier, ";"),
           "Control+Shift+r Shift+Tab Alt+semicolon");
    expect("keys-pressed", list("Restyle"), "[Control+Shift+r|Shift+Tab|Alt+semicolon|");
    expect("keys-twice", status->text().startsWith(QStringLiteral("ほかの操作にも割り当てられているキー: Alt+;（")) ? "y" : "n", "y");
    expect("keys-press-shift", pressed(Qt::Key_Shift, Qt::ShiftModifier).back() == '?' ? "waits" : "", "waits");
    press->setChecked(false);

    // Searching.
    auto *search = child<QLineEdit>(window, "settingsSearch");
    auto *found = child<QTableWidget>(window, "found");
    auto *list_ = child<QListWidget>(window, "pageList");
    auto names = [&] {
        std::string all;
        for (int row = 0; row < found->rowCount(); ++row) {
            all += found->item(row, 0)->text().toStdString() + "/" + found->item(row, 1)->text().toStdString() + "\n";
        }
        return all;
    };
    search->setText(QStringLiteral("らいぶ"));
    expect("search", names(), "ライブ変換（入力しながら変換する）/変換\n"
                              "ライブ変換中に 。！？ を打つと確定する/変換\n"
                              "ライブ変換で迷った同音語を、打っている間に知らせる/変換\n"
                               "キー: ライブ変換をオン / オフにする/キー\n");
    expect("search-shown", found->isVisible() ? "y" : "n", "y");
    if (!pictures.empty()) {
        window.grab().save(QString::fromStdString(pictures + "/search.png"));
    }
    emit found->cellClicked(1, 0);
    QApplication::processEvents();
    expect("search-go", list_->currentItem()->text().toStdString() + "/" +
                            (window.focusWidget() ? window.focusWidget()->objectName().toStdString() : "") +
                            "/" + search->text().toStdString() + (found->isVisible() ? "?" : ""),
           "変換/CommitOnPeriod/");
    search->setText(QStringLiteral("KeyRephrase"));
    expect("search-key", names(), "キー: 選択した語の言い換えを選ぶ/キー\n");
    emit search->returnPressed();
    expect("search-key-go", list_->currentItem()->text().toStdString() + std::to_string(keys->currentRow()),
           "キー" + std::to_string(rowOf(aster::KeyAction::Rephrase)));
    search->setText(QStringLiteral("半角にそろえる"));
    expect("search-choice", names(), "数字と英字の幅/文字の書き方\n");
    search->clear();
    expect("search-back", found->isVisible() ? "found" : list_->currentItem()->text().toStdString(), "キー");
}

// The passphrase of the files to share, and of the backup.
void encryptionTests(const std::string &pictures) {
    QTemporaryDir home;
    const std::string dir = home.path().toStdString(), shared = dir + "/shared";
    const aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv",
                                     dir + "/history.tsv", dir + "/blocked.tsv",
                                     dir + "/romaji.tsv", dir + "/chords.txt",
                                     dir + "/own-notation.tsv", dir + "/layout.txt"};
    std::ofstream(paths.settings) << "PageSize=5\n";
    std::ofstream(paths.history) << "きょう\t今日\t100\t5\n";
    aster::SettingsWindow window(paths, {});
    window.show();
    window.showPage(aster::SettingsPage::Learning);
    QApplication::processEvents();
    auto *status = child<QLabel>(window, "encryption");
    auto *encrypt = child<QPushButton>(window, "encrypt"), *stop = child<QPushButton>(window, "stopEncrypting");
    auto state = [&] {
        return status->text().toStdString() + (encrypt->isEnabled() ? " +" : " -") +
               (stop->isVisible() ? "+" : "-");
    };
    expect("encryption-no-folder", state().substr(state().size() - 3), " --");
    // As another device wrote it.
    std::filesystem::create_directories(shared + "/other");
    const std::string other = shared + "/other/history.tsv";
    const aster::secret::Cost little{64, 1};
    aster::joinSync(other, shared, "correct horse", false, little);
    const auto key = aster::readSyncKey(other);
    std::ofstream(shared + "/aster-0123456789ab.enc", std::ios::binary)
        << *aster::secret::encrypt("# aster-sync 1\n", *key);
    auto *folder = child<QLineEdit>(window, "SyncFolder");
    folder->setText(QString::fromStdString(shared));
    emit folder->editingFinished();
    expect("encryption-locked", state(),
           "ほかの端末のファイルが暗号化されています。合言葉を入れるまで、この端末は共有しません。 +-");
    if (!pictures.empty()) {
        window.grab().save(QString::fromStdString(pictures + "/encryption.png"));
    }
    // Too short; then one that does not fit, and not that one after all; then the right one.
    std::string told;
    withDialog([&](QDialog *dialog) {
        fill(dialog, "passphrase", "short");
        withDialog([&](QDialog *box) {
            told = static_cast<QMessageBox *>(box)->text().left(4).toStdString();
            box->reject();
        });
        dialog->accept();
        child<QPushButton>(*dialog, "passphraseMake")->click();
        told += std::to_string(child<QLineEdit>(*dialog, "passphrase")->text().size());
        if (!pictures.empty()) {
            dialog->grab().save(QString::fromStdString(pictures + "/passphrase.png"));
        }
        fill(dialog, "passphrase", "correct house");
        QTimer::singleShot(0, [&] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            told += box ? "?" : "-";
            if (box && !pictures.empty()) {
                box->grab().save(QString::fromStdString(pictures + "/passphrase-wrong.png"));
            }
            for (auto *button : box ? box->buttons() : QList<QAbstractButton *>()) {
                if (button->text().contains(QStringLiteral("入れ直す"))) {
                    withDialog([&](QDialog *again) {
                        fill(again, "passphrase", " correct horse\n");
                        again->accept();
                    });
                    button->click();
                    return;
                }
            }
        });
        dialog->accept();
    });
    encrypt->click();
    expect("encryption-asked", told, "8 文字24?");
    expect("encryption-joined", state(), "共有するファイルを暗号化しています。 ++");
    expect("encryption-key", aster::readSyncKey(paths.history) == key ? "y" : "n", "y");
    if (!pictures.empty()) {
        window.grab().save(QString::fromStdString(pictures + "/encryption-on.png"));
    }
    withDialog([](QDialog *dialog) { dialog->reject(); });
    stop->click();
    expect("encryption-kept", aster::readSyncKey(paths.history) ? "y" : "n", "y");
    withDialog(answerOk);
    stop->click();
    expect("encryption-stopped", std::string(aster::readSyncKey(paths.history) ? "y" : "n") + state().substr(state().size() - 3),
           "n +-");

    // The backup, encrypted and not.
    std::string file;
    window.chooseBackup = [&](const QString &name) {
        file = name.isEmpty() ? file : dir + "/" + name.toStdString();
        return QString::fromStdString(file);
    };
    auto save = [&](const char *passphrase) {
        withDialog([passphrase](QDialog *dialog) {
            fill(dialog, "passphrase", passphrase);
            withDialog(answerOk);
            dialog->accept();
        });
        child<QPushButton>(window, "backUp")->click();
        return std::filesystem::path(file).filename().string() + (aster::backup::isEncrypted(file) ? " encrypted" : "");
    };
    expect("backup-plain", save(""), "aster-backup.txt");
    expect("backup-encrypted", save("correct horse"), "aster-backup.enc encrypted");
    std::ofstream(paths.settings) << "PageSize=9\n";
    std::string asked;
    withDialog([&](QDialog *box) { // (whether to put it back at all)
        withDialog([&](QDialog *dialog) {
            fill(dialog, "passphrase", "wrong");
            withDialog([&](QDialog *again) {
                asked = again->findChild<QLabel *>()->text().left(12).toStdString();
                fill(again, "passphrase", "correct horse");
                withDialog(answerOk);
                again->accept();
            });
            dialog->accept();
        });
        answerOk(box);
    });
    child<QPushButton>(window, "restore")->click();
    expect("backup-restored", asked + " " + read(paths.settings), "この合言葉では読めません PageSize=5\n");
    // Those that Aster made by itself.
    auto *made = child<QComboBox>(window, "backups");
    auto *back = child<QPushButton>(window, "restoreMade");
    expect("backups-none", made->currentText().toStdString() + (back->isEnabled() ? "y" : "n"), "まだありませんn");
    const std::string autos = aster::backup::autoFolder(paths.history);
    std::ofstream(paths.settings) << "PageSize=3\n";
    aster::backup::save(paths, autos + "/aster-20261226.txt");
    std::ofstream(paths.settings) << "PageSize=4\n";
    aster::backup::save(paths, autos + "/aster-20270102.txt");
    std::ofstream(paths.settings) << "PageSize=9\n";
    aster::SettingsWindow later(paths, {});
    made = child<QComboBox>(later, "backups");
    expect("backups", std::to_string(made->count()) + made->currentText().section(QStringLiteral("（"), 0, 0).toStdString(), "22027年1月2日");
    made->setCurrentIndex(1);
    withDialog([&](QDialog *box) {
        withDialog(answerOk);
        answerOk(box);
    });
    child<QPushButton>(later, "restoreMade")->click();
    expect("backups-restored", read(paths.settings), "PageSize=3\n");
}

// How much was written on each day.
void usageTests(const std::string &pictures) {
    using std::chrono::days;
    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    const std::string file = dir + "/usage.tsv";
    const auto today = aster::localToday();
    aster::UsagePage page(file);
    page.resize(720, 510);
    auto text = [&](const char *name) { return child<QLabel>(page, name)->text().toStdString(); };
    auto numbers = [&] {
        return text("usageToday") + "/" + text("usageTodayConversions") + "/" + text("usageTotal") + "/" +
               text("usageTotalConversions");
    };
    auto paces = [&] { return text("usageTodayPace") + "/" + text("usageTotalPace"); };
    auto *graph = child<QWidget>(page, "usageGraph");
    auto *table = child<QTableWidget>(page, "usageDays");
    auto *clear = child<QPushButton>(page, "usageClear");
    page.show();
    QApplication::processEvents();
    expect("usage-none", numbers() + (clear->isEnabled() ? "?" : ""),
           "0 文字/変換 0 回/0 文字/変換 0 回");
    expect("usage-pace-none", paces(), "/");
    if (!pictures.empty()) {
        page.grab().save(QString::fromStdString(pictures + "/usage-none.png"));
    }

    // The last 30 days are in the graph and the sum; the table has all.
    std::vector<aster::UsageDay> kept;
    for (int ago = 40; ago >= 0; --ago) {
        if (ago % 7 != 3) { // (nothing was written on some days)
            const auto characters = static_cast<uint64_t>(ago == 12 ? 6543 : 400 + ago * 731 % 3000);
            kept.push_back({today - days(ago), characters, static_cast<uint64_t>(20 + ago)});
            if (ago < 20) { // (since an update)
                kept.back().pace = {characters, characters * static_cast<uint64_t>(600 - ago * 97 % 200),
                                    characters * 4, characters / 5};
            }
        }
    }
    std::ofstream(file) << aster::usageText(kept);
    page.load();
    QApplication::processEvents();
    uint64_t characters = 0, conversions = 0;
    for (const auto &day : aster::lastDays(kept, today, 30)) {
        characters += day.characters;
        conversions += day.conversions;
    }
    expect("usage-readable", child<QLabel>(page, "usageStatus")->isVisible() ? "told" : "", "");
    expect("usage-numbers", numbers(),
           "400 文字/変換 20 回/" + aster::groupDigits(characters) + " 文字/変換 " +
               aster::groupDigits(conversions) + " 回");
    expect("usage-table", std::to_string(table->rowCount()) + " " + table->item(0, 0)->text().toStdString() + " " +
                              table->item(0, 1)->text().toStdString() + " " + table->item(1, 2)->text().toStdString(),
           std::to_string(kept.size()) + " " + aster::longDate(today) + " 400 21");
    auto *bars = static_cast<aster::UsageGraph *>(graph);
    auto tip = [&](int fromRight) { return bars->tipAt({graph->width() - fromRight, 20}).toStdString(); };
    expect("usage-tip", tip(16), "<b>400 文字</b><br>変換 20 回<br>毎分 100 文字・打ち直し 5%<br>" +
                                     aster::longDate(today));
    expect("usage-pace", text("usageTodayPace") + "/" + table->item(0, 3)->text().toStdString() + "/" +
                             table->item(0, 4)->text().toStdString() + "/" +
                             table->item(static_cast<int>(kept.size()) - 1, 3)->text().toStdString(),
           "毎分 100 文字・打ち直し 5%/100/5%/");
    expect("usage-pace-total", text("usageTotalPace").substr(0, 8), "毎分 1");
    auto *measure = child<QComboBox>(page, "usageMeasure");
    measure->setCurrentIndex(1);
    expect("usage-tip-speed", tip(16), "<b>毎分 100 文字</b><br>打ち直し 5%<br>400 文字・変換 20 回<br>" +
                                           aster::longDate(today));
    if (!pictures.empty()) {
        page.grab().save(QString::fromStdString(pictures + "/usage-speed.png"));
    }
    measure->setCurrentIndex(0);
    expect("usage-tip-outside", tip(5) + bars->tipAt({3, 20}).toStdString(), "");
    std::string seen;
    for (int x = 0; x < graph->width(); ++x) { // (each of the days has a place)
        if (const auto now = bars->tipAt({x, 90}).toStdString(); !now.empty() && seen.find(now) == std::string::npos) {
            seen += now + "\n";
        }
    }
    expect("usage-tips", std::to_string(std::count(seen.begin(), seen.end(), '\n')), "30");
    if (!pictures.empty()) {
        page.grab().save(QString::fromStdString(pictures + "/usage.png"));
        QPalette dark;
        for (const auto &[role, color] :
             {std::pair(QPalette::Window, 0x202020), std::pair(QPalette::Base, 0x191919),
              std::pair(QPalette::AlternateBase, 0x242424), std::pair(QPalette::Button, 0x303030),
              std::pair(QPalette::WindowText, 0xefefef), std::pair(QPalette::Text, 0xefefef),
              std::pair(QPalette::ButtonText, 0xefefef)}) {
            dark.setColor(role, QColor::fromRgb(static_cast<QRgb>(color)));
        }
        page.setPalette(dark);
        QMouseEvent move(QEvent::MouseMove, QPointF(graph->width() / 2.0, 60),
                         graph->mapToGlobal(QPointF(graph->width() / 2.0, 60)), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QApplication::sendEvent(graph, &move);
        page.grab().save(QString::fromStdString(pictures + "/usage-dark.png"));
        // (Few and small numbers, in a narrow window.)
        std::ofstream(file) << aster::usageText({{today - days(1), 3, 1}, {today, 7, 2}});
        page.load();
        page.resize(420, 420);
        QApplication::processEvents();
        page.grab().save(QString::fromStdString(pictures + "/usage-few.png"));
        std::ofstream(file) << aster::usageText(kept);
        page.load();
    }

    // Deleted only when that is wanted.
    withDialog([](QDialog *dialog) { dialog->reject(); });
    clear->click();
    expect("usage-clear-not", read(file), aster::usageText(kept));
    withDialog(answerOk);
    clear->click();
    expect("usage-clear", read(file) + numbers() + std::to_string(table->rowCount()) +
                              (clear->isEnabled() ? "?" : ""),
           "0 文字/変換 0 回/0 文字/変換 0 回0");
}

// Handles what comes until `done` (or for ten seconds).
bool waitUntil(const std::function<bool()> &done) {
    for (int i = 0; i < 500 && !done(); ++i) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(20);
    }
    return done();
}

// New versions, from a server that stands in for GitHub.
void updatesTests(const std::string &pictures) {
    {
        // How each system gets them.
        QTemporaryDir root;
        const std::string dir = root.path().toStdString();
        auto way = [&](const char *system) {
            const auto found = aster::updateWay(system, dir);
            return found.command.toStdString() + (found.text.contains(QStringLiteral("登録のしかた")) ? "register" : "") +
                   (found.text.contains(QStringLiteral("README")) ? "README" : "");
        };
        auto file = [&](const std::string &path, const std::string &text) {
            std::filesystem::create_directories(std::filesystem::path(dir + path).parent_path());
            std::ofstream(dir + path) << text;
        };
        expect("update-way-not-registered", way("fedora") + way("ubuntu") + way("arch") + way(""),
               "registerregisterregisterREADME");
        file("/etc/yum.repos.d/aster.repo", "[aster]\n");
        file("/etc/apt/sources.list.d/aster.sources", "Types: deb\n");
        file("/etc/pacman.conf", "[options]\n#[aster]\n[extra]\n");
        expect("update-way-fedora", way("fedora"), "sudo dnf upgrade --refresh fcitx5-aster\nfcitx5 -rd");
        expect("update-way-ubuntu", way("ubuntu"),
               "sudo apt update\nsudo apt install --only-upgrade fcitx5-aster\nfcitx5 -rd");
        expect("update-way-arch-not", way("arch"), "register");
        file("/etc/pacman.conf", "[options]\n[extra]\nServer = x\n\n[aster]\nServer = y\n");
        expect("update-way-arch", way("arch"), "sudo pacman -Syu\nfcitx5 -rd");
        expect("update-way-other", way("debian"), "README");
    }
    const std::string current = aster::update::currentVersion();
    // (When the releases were published, by the clock of this computer.)
    const std::string day = aster::longDate(
        aster::localDay(std::chrono::sys_days(std::chrono::year(2026) / 12 / 26) + std::chrono::hours(12)));
    auto release = [](const std::string &version, const std::string &notes) {
        return R"({"tag_name":"v)" + version + R"(","published_at":"2026-12-26T12:00:00Z","body":")" + notes + "\"}";
    };
    std::mutex mutex; // (the server answers on a thread of its own)
    std::string releases =
        "[" + release("99.0.0", "Windows でも、Aster の中で更新できるようになりました。\\r\\n\\r\\n## 新しい機能\\r\\n\\r\\n"
                                "- **更新**: `aster-settings` の「更新」で、[リリースノート](https://example.com/a)を読めます。"
                                "<b>x</b>\\r\\n  - その中\\r\\n\\r\\n| | 前 | 今 |\\r\\n|---|---|---|\\r\\n| 変換 | 106 ms | 5 ms |") +
        "," + release(current, "今の版の **説明**。") + "," + release("0.1.0", "最初の版") + "]";
    size_t asked = 0;
    aster::TestServer server([&](const aster::TestServer::Request &) -> aster::TestServer::Reply {
        std::lock_guard lock(mutex);
        ++asked;
        return {200, releases};
    });
    auto set = [&](const std::string &to) {
        std::lock_guard lock(mutex);
        releases = to;
    };
    const auto source = *aster::update::testSource(server.address());
    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv", dir + "/history.tsv",
                               dir + "/blocked.tsv", dir + "/romaji.tsv", dir + "/chords.txt",
                                     dir + "/own-notation.tsv", dir + "/layout.txt"};
    {
        std::ofstream(paths.settings) << "CheckForUpdates=False\n";
        aster::SettingsWindow window(paths, {}, source);
        window.show();
        auto *status = child<QLabel>(window, "updateStatus");
        auto *look = child<QPushButton>(window, "updateLook");
        auto *list = child<QComboBox>(window, "releases");
        auto *notes = child<QTextBrowser>(window, "releaseNotes");
        window.showPage(aster::SettingsPage::Updates);
        QApplication::processEvents();
        // Who does not want Aster to look for new versions: only when asked to.
        expect("update-off", status->text().toStdString() + (look->isVisible() ? " look" : ""),
               "今の版は " + current + " です。 look");
        expect("update-off-asked", std::to_string(server.requests().size()), "0");
        look->click();
        expect("update-looking", status->text().toStdString() + (look->isEnabled() ? " again" : ""),
               "新しい版があるか、GitHub で確かめています…");
        const std::string there = "新しい版 99.0.0 があります（今の版は " + current + "）。";
        waitUntil([&] { return status->text().toStdString() == there; });
        expect("update-there", status->text().toStdString() + (look->isVisible() ? " look" : ""), there);
        expect("update-way-shown", child<QLabel>(window, "updateWay")->isVisible() ? "y" : "n", "y");
        expect("update-releases", std::to_string(list->count()) + " " + list->currentText().toStdString(),
               "3 99.0.0　" + day + "　新しい版");
        const std::string text = notes->toPlainText().toStdString();
        expect("update-notes", text.find("新しい機能\n更新: aster-settings の「更新」で、リリースノートを読めます。") !=
                                           std::string::npos && text.find("**") == std::string::npos ? "y" : text, "y");
        list->setCurrentIndex(1);
        expect("update-notes-now", list->currentText().toStdString() + " " + notes->toPlainText().toStdString(),
               current + "　" + day + "　今の版 今の版の 説明。");
        // Known now: it is not asked for again.
        window.showPage(aster::SettingsPage::Other);
        window.showPage(aster::SettingsPage::Updates);
        QApplication::processEvents();
        expect("update-asked-once", std::to_string(server.requests().size()), "1");
    }
    {
        // On a system with a command, and with the page alone.
        aster::UpdatesPage page(source, {QStringLiteral("端末で"), QStringLiteral("sudo x\nfcitx5 -rd")});
        page.show();
        page.open(true);
        auto *command = child<QLabel>(page, "updateCommand");
        waitUntil([&] { return command->isVisible(); });
        expect("update-command", command->isVisible() ? command->text().toStdString() : "", "sudo x\nfcitx5 -rd");
        child<QPushButton>(page, "updateCopy")->click();
        expect("update-copied", QGuiApplication::clipboard()->text().toStdString(), "sudo x\nfcitx5 -rd\n");
    }
    {
        set("[" + release(current, "a") + "]");
        std::ofstream(paths.settings) << "\n";
        aster::SettingsWindow window(paths, {}, source);
        window.show();
        auto *status = child<QLabel>(window, "updateStatus");
        auto *look = child<QPushButton>(window, "updateLook");
        window.showPage(aster::SettingsPage::Updates); // (looks by itself)
        waitUntil([&] { return status->text().toStdString() == "Aster " + current + " は最新です。"; });
        expect("update-newest", status->text().toStdString() + (look->isVisible() && look->isEnabled() ? " look" : ""),
               "Aster " + current + " は最新です。 look");
        expect("update-newest-way", child<QLabel>(window, "updateWay")->isVisible() ? "y" : "n", "n");
        set(R"({"message":"API rate limit exceeded"})");
        const size_t before = server.requests().size();
        look->click();
        waitUntil([&] { return server.requests().size() > before && look->isEnabled(); });
        expect("update-known-stays", status->text().toStdString(), "Aster " + current + " は最新です。");
    }
    {
        aster::UpdatesPage page(*aster::update::testSource("http://127.0.0.1:1"), aster::updateWay("fedora"));
        page.show();
        page.open(true);
        auto *status = child<QLabel>(page, "updateStatus");
        const std::string want = "今の版は " + current + " です。\nGitHub に問い合わせられませんでした。ネットワークの接続を確かめて、もう一度試してください。";
        waitUntil([&] { return status->text().toStdString() == want; });
        expect("update-not-reached", status->text().toStdString(), want);
        page.open(true); // (and gone while it looks)
    }
    if (!pictures.empty()) {
        set("[" + release("99.0.0", "Windows でも、Aster の中で更新できるようになりました。\\r\\n\\r\\n## 新しい機能\\r\\n\\r\\n"
                                    "- **更新**: `aster-settings` の「更新」で、[リリースノート](https://example.com/a)を"
                                    "読めます。\\r\\n  - その中\\r\\n\\r\\n| | 前 | 今 |\\r\\n|---|---|---|\\r\\n| 変換 | 106 ms | 5 ms |") + "]");
        aster::SettingsWindow window(paths, {}, source);
        window.show();
        window.showPage(aster::SettingsPage::Updates);
        waitUntil([&] { return child<QLabel>(window, "updateWay")->isVisible(); });
        window.grab().save(QString::fromStdString(pictures + "/updates.png"));
        aster::UpdatesPage page(source, {QStringLiteral("いつものシステムの更新で、新しい版になります。すぐに更新するには、"
                                                        "端末で次のコマンドを実行してください。"),
                                         QStringLiteral("sudo dnf upgrade --refresh fcitx5-aster\nfcitx5 -rd")});
        page.resize(700, 560);
        page.show();
        page.open(true);
        waitUntil([&] { return child<QLabel>(page, "updateCommand")->isVisible(); });
        page.grab().save(QString::fromStdString(pictures + "/updates-command.png"));
    }
}

// Words of other programs, and the names of an address book.
void importTests(const std::string &pictures) {
    QTemporaryDir home;
    const std::string dir = home.path().toStdString(), data = dir + "/aster";
    std::filesystem::create_directories(data);
    aster::backup::Paths paths;
    paths.settings = data + "/aster.conf";
    paths.userDictionary = data + "/user-dictionary.tsv";
    paths.history = data + "/history.tsv";
    aster::SettingsWindow window(paths, {});
    window.show();
    std::string file;
    window.findMozc = [] { return std::vector<aster::MozcDictionary>(); }; // (not that of who runs this)
    window.chooseWords = [&] { return QString::fromStdString(file); };
    auto *start = child<QPushButton>(window, "wordImport");
    auto status = [&] { return child<QLabel>(window, "wordStatus")->text().toStdString(); };
    start->click(); // (nothing chosen)
    file = dir + "/words.txt";
    std::ofstream(file) << "!Microsoft IME\nかわふね\t川舩\t姓\n";
    start->click();
    expect("import-words", status() + "|" + read(paths.userDictionary), "1 語を取り込みました（登録済みの語を除く）。|かわふね\t川舩\t姓\n");
    // Of ATOK, by the names of parts of speech there.
    file = dir + "/atok.txt";
    std::ofstream(file) << "!!ATOK_TANGO_TEXT_HEADER_1\nかわふね\t川舩\t固有人姓*\nえがく\t描く\tカ行五段*\n";
    start->click();
    expect("import-atok", read(paths.userDictionary), "かわふね\t川舩\t姓\nえがく\t描く\t動詞カ行五段\n");
    // That of Mozc is found, and offered as long as it has more.
    const std::string mozc = dir + "/user_dictionary.db";
    std::ofstream(mozc, std::ios::binary) << std::string("\x12\x1b\x22\x19\x0a\x0f", 6) + "うつくしい\x12\x06麗";
    window.findMozc = [mozc] { return std::vector<aster::MozcDictionary>{{"Mozc", mozc}}; };
    file.clear();
    start->click(); // (that one is broken)
    std::ofstream(mozc, std::ios::binary) << std::string("\x12\x1e\x22\x1c\x0a\x0f", 6) + "うつくしい" + std::string("\x12\x09", 2) + "麗しい";
    for (const char *press : {"mozcOther", "mozcTake"}) {
        withDialog([press](QDialog *dialog) { child<QPushButton>(*dialog, press)->click(); });
        start->click();
    }
    expect("import-mozc", read(paths.userDictionary), "かわふね\t川舩\t姓\nえがく\t描く\t動詞カ行五段\nうつくしい\t麗しい\t名詞\n");
    start->click(); // (there is no more: nothing is asked)
    std::ofstream(paths.userDictionary) << "かわふね\t川舩\t姓\n";
    window.findMozc = [] { return std::vector<aster::MozcDictionary>(); };
    file = dir + "/people.VCF";
    std::ofstream(file) << "BEGIN:VCARD\nN:山田;太郎;;;\nEND:VCARD\n";
    withDialog(answerOk); // (told that there is none)
    start->click();
    std::ofstream(file) << "BEGIN:VCARD\nN:齋藤;翔太;;;\nX-PHONETIC-LAST-NAME:さいとう\nX-PHONETIC-FIRST-NAME:しょうた\nEND:VCARD\n"
                           "BEGIN:VCARD\nN:山田;太郎;;;\nEND:VCARD\n";
    const std::string made = data + "/dictionaries/contacts.tsv";
    for (const bool puts : {false, true}) {
        withDialog([&, puts](QDialog *dialog) {
            expect("import-contacts", child<QLabel>(*dialog, "contactsTold")->text().toStdString(),
                   "2 人の連絡先に、読みの付いた名前が 2 個ありました。入れない語を外してください。"
                   "読みの付いていない 1 人は入れません。\n"
                   "用途別の辞書（contacts.tsv）に入れます。メールアドレスや電話番号は読みません。");
            if (!pictures.empty()) {
                QApplication::processEvents();
                dialog->grab().save(QString::fromStdString(pictures + "/contacts.png"));
            }
            child<QTableWidget>(*dialog, "contactsWords")->item(1, 0)->setCheckState(Qt::Unchecked);
            child<QPushButton>(*dialog, puts ? "contactsPut" : "contactsClose")->click();
        });
        start->click();
        expect("import-contacts-put", read(made), puts ? "# 連絡先から取り込んだ名前\nさいとう\t齋藤\t姓\t連絡先\n" : "");
    }
    expect("import-contacts-status", status(), "1 語を、用途別の辞書 contacts.tsv に入れました。次の変換から使われます。");
    expect("import-contacts-apart", read(paths.userDictionary), "かわふね\t川舩\t姓\n");
}

int main(int argc, char **argv) {
    // (It takes a second. A window that nobody closes is a failure, too.)
    ::alarm(120);
    QApplication app(argc, argv);
    const std::string pictures = argc > 1 ? argv[1] : "";
    confTests();
    dataTests();

    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    if (!pictures.empty()) {
        std::filesystem::create_directories(pictures);
    }
    textWordTests(dir, pictures);
    importTests(pictures);
    fieldTests(pictures);
    usageTests(pictures);
    encryptionTests(pictures);
    updatesTests(pictures);
    const aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv",
                                     dir + "/history.tsv", dir + "/blocked.tsv",
                                     dir + "/romaji.tsv", dir + "/chords.txt",
                                     dir + "/own-notation.tsv", dir + "/layout.txt"};
    std::ofstream(paths.settings) << "Profile=me\nNotation=下さい\n\n[Keys/Commit]\n0=Return\n";
    std::ofstream(paths.userDictionary) << "# mine\nあすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\n";
    std::ofstream(paths.history) << "きょう\t今日\t100\t5\nあした\t明日\t90\t2\n";
    std::ofstream(paths.blocked) << "きょう\t凶\n\t狂\n";
    std::ofstream(dir + "/usage.tsv") << aster::usageText({{aster::localToday(), 1234, 56}});

    aster::SettingsWindow window(
        paths, {QString::fromUtf8(ASTER_SOURCE_DIR "/data/notation.tsv"),
                QString::fromUtf8(ASTER_SOURCE_DIR "/data/romaji-azik.tsv"),
                QString::fromUtf8(ASTER_SOURCE_DIR "/data/chords-standard.tsv")},
        *aster::update::testSource("http://127.0.0.1:1")); // (nobody answers there)
    window.show();
    QApplication::processEvents();
    auto *words = child<QTableView>(window, "words");
    auto *learned = child<QTableView>(window, "learned");
    auto *blocked = child<QTableView>(window, "blocked");
    auto rows = [](QTableView *view) { return std::to_string(view->model()->rowCount()); };
    expect("words", rows(words), "2");
    expect("learned", rows(learned), "2");
    expect("blocked", rows(blocked), "2");
    expect("usage", child<QLabel>(window, "usageToday")->text().toStdString(), "1,234 文字");

    // Add, change and remove a word.
    withDialog([](QDialog *dialog) {
        fill(dialog, "reading", "ズンダモチ");
        fill(dialog, "text", "ずんだ餅");
        child<QComboBox>(*dialog, "pos")->setCurrentText(QStringLiteral("固有名詞"));
        dialog->accept();
    });
    child<QPushButton>(window, "wordAdd")->click();
    expect("word-add", read(paths.userDictionary),
           "# mine\nあすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\nずんだもち\tずんだ餅\t固有名詞\n");
    withDialog([](QDialog *dialog) {
        fill(dialog, "comment", "菓子");
        dialog->accept();
    });
    child<QPushButton>(window, "wordEdit")->click(); // (the one added is selected)
    expect("word-edit", read(paths.userDictionary),
           "# mine\nあすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\nずんだもち\tずんだ餅\t固有名詞\t菓子\n");
    child<QLineEdit>(window, "wordsSearch")->setText(QStringLiteral("ズンダ"));
    expect("word-search", rows(words), "1");
    words->selectAll();
    withDialog(answerOk);
    child<QPushButton>(window, "wordRemove")->click();
    expect("word-remove", read(paths.userDictionary),
           "# mine\nあすた\tAster\t固有名詞\tIME\nずんだもち\tずんだ餅\t固有名詞\t菓子\n");
    child<QLineEdit>(window, "wordsSearch")->clear();

    // What was learned: the file stays, the change is left for the engine.
    const std::string before = read(paths.history);
    auto *kinds = child<QComboBox>(window, "learnedKind");
    std::string listed;
    for (const int kind : {1, 2, 0}) {
        kinds->setCurrentIndex(kind);
        child<QPushButton>(window, "learnedAll")->click();
        listed += rows(learned) + "/" +
                  std::to_string(learned->selectionModel()->selectedRows().size()) + " ";
    }
    expect("learned-kinds", listed, "2/2 0/0 2/2 ");
    learned->clearSelection();
    learned->selectRow(0);
    child<QPushButton>(window, "forget")->click();
    expect("forget", rows(learned), "1");
    expect("forget-file", read(paths.history), before);
    const auto left = aster::HistoryChanges::find(paths.history);
    expect("forget-left", left.forgotten.empty() ? "" : left.forgotten[0].text, "今日");

    blocked->selectRow(1);
    child<QPushButton>(window, "unblock")->click();
    expect("unblock", rows(blocked), "1");

    // The way to write a word goes into the settings, the rest stays.
    auto *form = child<QComboBox>(window, "notation0");
    expect("notation", form->currentText().toStdString(), "下さい");
    form->setCurrentIndex(1);
    emit form->activated(1);
    expect("notation-set", read(paths.settings),
           "Profile=me\nNotation=ください\n\n[Keys/Commit]\n0=Return\n");
    form->setCurrentIndex(0);
    emit form->activated(0);
    expect("notation-unset", read(paths.settings),
           "Profile=me\nNotation=\n\n[Keys/Commit]\n0=Return\n");

    romajiTests(window, paths, pictures);
    chordTests(window, paths, pictures);
    timingTests(window, paths, pictures);
    trialTests(window, paths, pictures);
    handwritingTests(pictures);
    notationTests(window, paths, pictures);
    layoutTests(window, paths);
    diagnosisTests(window, dir);

    // A file that cannot be read is not written over.
    std::ofstream(paths.userDictionary, std::ios::binary) << "\x82\xa0\t\x88\x9f\n";
    QEvent activated(QEvent::ActivationChange);
    window.activateWindow();
    for (int i = 0; i < 100 && !window.isActiveWindow(); ++i) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QApplication::sendEvent(&window, &activated);
    expect("words-unreadable",
           child<QPushButton>(window, "wordAdd")->isEnabled() ? "enabled" : "disabled", "disabled");

    if (!pictures.empty()) {
        auto *pages = child<QListWidget>(window, "pageList");
        std::ofstream(paths.userDictionary) << "あすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\n";
        QApplication::sendEvent(&window, &activated);
        for (int i = 0; i < pages->count(); ++i) {
            pages->setCurrentRow(i);
            QApplication::processEvents();
            window.grab().save(QString::fromStdString(pictures + "/page-" + std::to_string(i / 10) +
                                                      std::to_string(i % 10) + ".png"));
        }
        aster::WordDialog dialog({"あすた", "Aster", "固有名詞", "IME"}, false);
        dialog.show();
        QApplication::processEvents();
        dialog.grab().save(QString::fromStdString(pictures + "/word.png"));
    }
    std::cout << (failures ? "some tests failed\n" : "all tests passed\n");
    return failures ? 1 : 0;
}
