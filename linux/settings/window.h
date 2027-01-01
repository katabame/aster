#pragma once

#include "sessionsettings.h"
#include "backup.h"
#include "blocklist.h"
#include "history.h"
#include "importwords.h"
#include "notation.h"
#include "romajiedit.h"
#include "settingfields.h"
#include "update.h"
#include "userdictionary.h"
#include "writingstyles.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollArea>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStringList>
#include <QTableView>
#include <QTableWidget>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace aster {

class TrialWidget;

class DataPage;
class DiagnosisPage;
struct Installed;
class FieldsWidget;
class KeysPage;
class UpdatesPage;
class UsagePage;

// Asks for a word: a new one, or what to change about one.
class WordDialog : public QDialog {
public:
    WordDialog(const UserWord &word, bool add, QWidget *parent = nullptr);
    const UserWord &word() const { return word_; }
    void accept() override;

private:
    UserWord word_;
    QLineEdit *reading_, *text_, *comment_;
    QComboBox *pos_;
};

// Puts `now` in the place of `old` in the user's dictionary (adds it when that
// is not there), and tells what went wrong. False: nothing was changed.
bool changeWord(QWidget *parent, const std::string &path, const UserWord &old,
                const UserWord &now);

// A table to choose rows of, with a field to search them.
class Table {
public:
    Table(const QStringList &headers, const char *name, QWidget *parent);
    void fill(std::vector<QStringList> rows);
    std::vector<size_t> selected() const; // rows as filled in
    void select(size_t row);

    QLineEdit *search;
    QTableView *view;

private:
    class Model;
    Model *model_;
    QSortFilterProxyModel *shown_;
};

// All settings of Aster, those that fcitx5-configtool has as well, and the user's words, what
// was learned, the words never to offer, the ways to write words, the tables of romaji and of
// chords, the data to convert with, how much was written, new versions, and the backup.
class SettingsWindow : public QMainWindow {
public:
    // Files that come with Aster.
    struct DataFiles {
        QString notation, azik, chords;
    };

    // `source`: of new versions.
    SettingsWindow(backup::Paths paths, const DataFiles &files, update::Source source = {});
    void showPage(SettingsPage page);

    // Opens a file in the text editor, and asks for the texts to learn from.
    // (Replaced in tests.)
    std::function<bool(const std::string &path)> openText;
    std::function<std::vector<MozcDictionary>()> findMozc = mozcDictionaries;
    std::function<QString()> chooseWords; // a file with words of another program
    std::function<QStringList()> chooseTexts;
    std::function<QString(const QString &last)> chooseFolder; // with such texts
    // Asks for a file with a kana layout.
    std::function<QString()> chooseLayoutFile;
    // Asks where to write a backup of this name, or for one to read ("").
    std::function<QString(const QString &name)> chooseBackup;

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    // The settings of a page, and what else is on it below them.
    FieldsWidget *fieldsOf(SettingsPage page, std::map<std::string, QWidget *> own = {});
    void addPage(SettingsPage page, QWidget *widget);
    // Something that the search finds.
    struct Place {
        QString label;
        std::string words; // to be found by, too
        SettingsPage page;
        QWidget *target = nullptr;
        std::string action; // a row of the page of keys
    };
    std::vector<Place> places() const;
    void search();
    void goTo(const Place &place);

    QWidget *wordsPage();
    QWidget *learnedPage();
    Installed installed(const std::string &data) const;
    QWidget *blockedPage();
    QWidget *notationPage();
    QWidget *romajiRow();
    QWidget *chordRow();
    QWidget *layoutRow();
    QWidget *assistantPage();
    QWidget *appsPage();
    QWidget *otherPage();
    QWidget *encryptionRow();

    void load(); // what changed since
    void loadWords(bool force = false);
    void loadLearned(bool force = false);
    void loadBlocked(bool force = false);
    void loadNotation();
    void loadRomaji();
    void loadChords();
    void loadLayout();

    void addWord();
    void editWord();
    void removeWords();
    void importWords();
    void addImported(const std::vector<UserWord> &words);
    void importContacts(const QString &path);
    void openDictionaries();
    void forget();
    void learnFromTexts(bool folder);
    void unblock();
    void chooseNotation(size_t group, int form);
    std::string romajiPath(const std::string &name) const;
    bool chooseRomaji(const std::string &name);
    void editRomaji();
    // `own`: it was the user's own table before. False: not saved.
    bool saveRomaji(QWidget *parent, const RomajiEditor &editor, bool own);
    bool chooseChords(const std::string &name);
    void importLayout();
    void editChords();
    void fitChords();
    TrialWidget *makeTrial(SettingValue value, QWidget *parent);
    std::string settingNow(const std::string &key) const;
    void openGuide();
    void editNotation();
    void findStyle();
    void chooseStyle();
    void changeStyle(const std::vector<StyleChange> &changes);
    // Has the input method use another table. False: the settings cannot be saved.
    bool chooseTable(const char *key, const std::string &name);
    void backUp();
    void restoreBackup(const QString &path);
    void loadBackups();
    // The files to share, encrypted or not.
    std::string sharedFolder() const;
    void loadEncryption();
    void encrypt();
    void stopEncrypting();
    void cannotSave(const std::string &path);

    const backup::Paths paths_;
    const QString notationFile_, azikFile_, chordsFile_;

    QLineEdit *search_;
    QListWidget *list_; // of the pages
    QStackedWidget *pages_; // and, last, what the search found
    QTableWidget *found_;
    std::vector<Place> foundPlaces_;
    std::map<SettingsPage, int> rows_; // of list_ and pages_
    std::map<SettingsPage, FieldsWidget *> fields_;
    KeysPage *keys_;
    DataPage *data_;
    UsagePage *usage_;
    UpdatesPage *updates_;
    Table *wordTable_, *learnedTable_, *blockedTable_;
    QLabel *wordStatus_, *learnedStatus_, *blockedStatus_;
    QPushButton *wordAdd_, *wordImport_, *wordEdit_, *wordRemove_, *forget_, *learnFrom_,
        *unblock_;
    std::vector<QComboBox *> notationForms_;

    std::vector<UserWord> words_;
    DiagnosisPage *diagnosis_;
    std::vector<UserHistory::Entry> learned_; // as listed
    QComboBox *learnedKind_; // which of them are
    std::vector<BlockList::Entry> blocked_;
    Notation notation_;
    QComboBox *romajiTable_;
    TrialWidget *trial_;
    QPushButton *romajiEdit_, *chordEdit_, *chordFit_, *guide_, *backUp_, *restore_, *ownNotation_ = nullptr, *notationLearned_ = nullptr, *notationStyles_;
    QComboBox *backups_;
    QPushButton *restoreMade_;
    QLabel *romajiStatus_;
    std::string romajiName_; // as in the settings
    QComboBox *chordTable_;
    QLabel *chordStatus_;
    QComboBox *layoutTable_;
    QPushButton *layoutImport_;
    QLabel *layoutStatus_;
    QLabel *encryption_;
    QPushButton *encrypt_, *stopEncrypting_;
};

} // namespace aster
