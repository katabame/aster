#pragma once

#include "backup.h"
#include "blocklist.h"
#include "history.h"
#include "notation.h"
#include "userdictionary.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStringList>
#include <QTableView>
#include <QTabWidget>

#include <set>
#include <vector>

namespace aster {

class DataPage;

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

// What is not in fcitx5-configtool: the user's words, what was learned, the
// words never to offer, the ways to write words, the data to convert with, and the
// backup.
class SettingsWindow : public QMainWindow {
public:
    explicit SettingsWindow(backup::Paths paths, const QString &notationFile);
    void showData(); // that page

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    QWidget *wordsPage();
    QWidget *learnedPage();
    QWidget *blockedPage();
    QWidget *notationPage();
    QWidget *backupPage();

    void load(); // what changed since
    void loadWords(bool force = false);
    void loadLearned(bool force = false);
    void loadBlocked(bool force = false);
    void loadNotation();

    void addWord();
    void editWord();
    void removeWords();
    void importWords();
    void openDictionaries();
    void forget();
    void unblock();
    void chooseNotation(size_t group, int form);
    void backUp();
    void restoreBackup();
    void cannotSave(const std::string &path);

    const backup::Paths paths_;
    const QString notationFile_;

    QTabWidget *pages_;
    DataPage *data_;
    Table *wordTable_, *learnedTable_, *blockedTable_;
    QLabel *wordStatus_, *learnedStatus_, *blockedStatus_;
    QPushButton *wordAdd_, *wordImport_, *wordEdit_, *wordRemove_, *forget_, *unblock_;
    std::vector<QComboBox *> notationForms_;

    std::vector<UserWord> words_;
    std::vector<UserHistory::Entry> learned_;
    std::vector<BlockList::Entry> blocked_;
    Notation notation_;
};

} // namespace aster
