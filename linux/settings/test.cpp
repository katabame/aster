// Works the settings window without a screen (QT_QPA_PLATFORM=offscreen):
//
//   aster-settings-test [directory for pictures of the pages]

#include "conf.h"
#include "window.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTimer>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>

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

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const std::string pictures = argc > 1 ? argv[1] : "";
    confTests();

    QTemporaryDir home;
    const std::string dir = home.path().toStdString();
    const aster::backup::Paths paths{"linux", dir + "/aster.conf", dir + "/user-dictionary.tsv",
                                     dir + "/history.tsv", dir + "/blocked.tsv"};
    std::ofstream(paths.settings) << "Profile=me\nNotation=下さい\n\n[Keys/Commit]\n0=Return\n";
    std::ofstream(paths.userDictionary) << "# mine\nあすた\tAster\t固有名詞\tIME\nずんだ\tズンダ\t名詞\n";
    std::ofstream(paths.history) << "きょう\t今日\t100\t5\nあした\t明日\t90\t2\n";
    std::ofstream(paths.blocked) << "きょう\t凶\n\t狂\n";

    aster::SettingsWindow window(
        paths, QString::fromUtf8(ASTER_SOURCE_DIR "/data/notation.tsv"));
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
