// Works the settings window without a screen (QT_QPA_PLATFORM=offscreen):
//
//   aster-settings-test [directory for pictures of the pages]

#include "conf.h"
#include "datapage.h"
#include "window.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>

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
        english 1 test-english.txt meanings 1 test-meanings.tsv
    exit 0
fi
cd "$(dirname "$0")/../aster"
echo "$2" >> asked
case $2 in
model) printf '### 10.5%%\r##### 42.0%%\r' >&2; echo new > zenz-test.gguf; printf 'model\t2\n' >> data-version.txt ;;
dictionary) echo started > started; sleep 60 & echo $! > child; wait; echo new > test-dictionary.tsv ;;
english) echo "curl: (6) Could not resolve host" >&2; exit 6 ;;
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

// The table of chords: chosen, and copied to be changed in a text editor.
void chordTests(aster::SettingsWindow &window, const aster::backup::Paths &paths) {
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
    child<QPushButton>(window, "chordEdit")->click();
    expect("chords-copied", read(paths.chords),
           read(ASTER_SOURCE_DIR "/data/chords-standard.tsv"));
    expect("chords-opened", opened, paths.chords);
    expect("chords-own", setting() + choices(), "chords.txt 使わない 付属の表*自分の表");
    // Another time: as the user left it. What cannot be used is told.
    std::ofstream(paths.chords) << "ds です\nky\tきょ\n";
    choose(0);
    expect("chords-off", setting(), "");
    child<QPushButton>(window, "chordEdit")->click();
    expect("chords-kept", read(paths.chords), "ds です\nky\tきょ\n");
    expect("chords-status", status->text().toStdString(),
           "1 組を使えます。使えない組: ky（ローマ字の音と重なるか、かなにできないもの）");
    std::ofstream(paths.chords) << "# nothing\n";
    choose(2);
    expect("chords-empty", status->text().toStdString(),
           "この表のファイルを読み込めないか、使える組が 1 つもありません。");
    // It cannot be opened: told.
    window.openText = [](const std::string &) { return false; };
    withDialog(answerOk);
    child<QPushButton>(window, "chordEdit")->click();
    std::filesystem::remove(paths.chords);
    choose(0);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const std::string pictures = argc > 1 ? argv[1] : "";
    confTests();
    dataTests();

    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    const aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv",
                                     dir + "/history.tsv", dir + "/blocked.tsv",
                                     dir + "/romaji.tsv", dir + "/chords.txt"};
    std::ofstream(paths.settings) << "Profile=me\nNotation=下さい\n\n[Keys/Commit]\n0=Return\n";
    std::ofstream(paths.userDictionary) << "# mine\nあすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\n";
    std::ofstream(paths.history) << "きょう\t今日\t100\t5\nあした\t明日\t90\t2\n";
    std::ofstream(paths.blocked) << "きょう\t凶\n\t狂\n";

    aster::SettingsWindow window(
        paths, {QString::fromUtf8(ASTER_SOURCE_DIR "/data/notation.tsv"),
                QString::fromUtf8(ASTER_SOURCE_DIR "/data/romaji-azik.tsv"),
                QString::fromUtf8(ASTER_SOURCE_DIR "/data/chords-standard.tsv")});
    window.show();
    QApplication::processEvents();
    auto *words = child<QTableView>(window, "words");
    auto *learned = child<QTableView>(window, "learned");
    auto *blocked = child<QTableView>(window, "blocked");
    auto rows = [](QTableView *view) { return std::to_string(view->model()->rowCount()); };
    expect("words", rows(words), "2");
    expect("learned", rows(learned), "2");
    expect("blocked", rows(blocked), "2");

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
    chordTests(window, paths);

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
        std::filesystem::create_directories(pictures);
        auto *pages = child<QTabWidget>(window, "pages");
        std::ofstream(paths.userDictionary) << "あすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\n";
        QApplication::sendEvent(&window, &activated);
        for (int i = 0; i < pages->count(); ++i) {
            pages->setCurrentIndex(i);
            QApplication::processEvents();
            window.grab().save(QString::fromStdString(pictures + "/page-" + std::to_string(i) +
                                                      ".png"));
        }
        aster::WordDialog dialog({"あすた", "Aster", "固有名詞", "IME"}, false);
        dialog.show();
        QApplication::processEvents();
        dialog.grab().save(QString::fromStdString(pictures + "/word.png"));
    }
    std::cout << (failures ? "some tests failed\n" : "all tests passed\n");
    return failures ? 1 : 0;
}
