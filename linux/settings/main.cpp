// aster-settings: the settings, the user's dictionary, what was learned and so on, in a
// window. (fcitx5-configtool has the settings, too.)
//
//   aster-settings               the window
//   aster-settings --data        the same, with the data to convert with
//   aster-settings --updates     the same, with new versions and the release notes
//   aster-settings --edit-word   only changes a word of the user's dictionary:
//                                its reading and text come on standard input,
//                                with a tab between them (arguments could be
//                                seen by other users)

#include "handwritingwindow.h"
#include "window.h"

#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QStandardPaths>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace {

int editWord(const std::string &path) {
    std::string line;
    std::getline(std::cin, line);
    const size_t tab = line.find('\t');
    if (tab == std::string::npos) {
        std::cerr << "aster-settings: no word on standard input\n";
        return 2;
    }
    aster::UserWord word{aster::normalizeUserReading(line.substr(0, tab)), // as it is in the file
                         line.substr(tab + 1), "名詞", ""};
    aster::UserDictionary dictionary;
    dictionary.load(path);
    for (const auto &known : dictionary.words()) {
        if (known.reading == word.reading && known.text == word.text) {
            word = known;
        }
    }
    aster::WordDialog dialog(word, false);
    while (dialog.exec() == QDialog::Accepted) {
        if (dialog.word() == word || aster::changeWord(&dialog, path, word, dialog.word())) {
            return 0;
        }
    }
    return 1;
}

} // namespace

int main(int argc, char **argv) {
    const bool edit = argc == 2 && std::strcmp(argv[1], "--edit-word") == 0;
    const bool data = argc == 2 && std::strcmp(argv[1], "--data") == 0;
    const bool updates = argc == 2 && std::strcmp(argv[1], "--updates") == 0;
    const bool handwriting = argc == 2 && std::strcmp(argv[1], "--handwriting") == 0;
    if (argc > 1 && !edit && !data && !updates && !handwriting && argv[1][0] == '-' && argv[1][1] == '-') {
        std::cerr << "usage: aster-settings [--data | --updates | --handwriting | --edit-word]\n";
        return 2;
    }
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("aster-settings"));
    QGuiApplication::setDesktopFileName(QStringLiteral("aster-settings"));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("fcitx-aster")));
    const auto paths = aster::backup::pathsHere();
    if (paths.userDictionary.empty()) {
        std::cerr << "aster-settings: no home directory\n";
        return 1;
    }
    if (edit) {
        return editWord(paths.userDictionary);
    }
    auto dataFile = [](const char *variable, const QString &name) {
        const char *set = std::getenv(variable);
        return set && *set ? QString::fromLocal8Bit(set)
                           : QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                                    QStringLiteral("aster/") + name);
    };
    if (handwriting) {
        aster::HandwritingWindow window(
            dataFile("ASTER_STROKES", QStringLiteral("strokes.tsv")).toStdString(),
            dataFile("ASTER_KANJI_PARTS", QStringLiteral("kanji-parts.tsv")).toStdString());
        window.show();
        return QApplication::exec();
    }
    aster::SettingsWindow window(
        paths, {dataFile("ASTER_NOTATION", QStringLiteral("notation.tsv")),
                dataFile("ASTER_AZIK", QStringLiteral("romaji-azik.tsv")),
                dataFile("ASTER_CHORDS", QStringLiteral("chords-standard.tsv"))});
    if (data || updates) {
        window.showPage(data ? aster::SettingsPage::Data : aster::SettingsPage::Updates);
    }
    window.show();
    return QApplication::exec();
}
