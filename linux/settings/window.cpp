#include "window.h"

#include "chord.h"
#include "common.h"
#include "conf.h"
#include "datapage.h"
#include "romajidialog.h"
#include "textwordsdialog.h"
#include "usagepage.h"
#include "utf8.h"

#include <QAbstractItemView>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QScrollArea>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <utility>

namespace aster {

namespace fs = std::filesystem;

// WordDialog ----------------------------------------------------------------

WordDialog::WordDialog(const UserWord &word, bool add, QWidget *parent)
    : QDialog(parent), word_(word), reading_(new QLineEdit(qs(word.reading))),
      text_(new QLineEdit(qs(word.text))), comment_(new QLineEdit(qs(word.comment))),
      pos_(new QComboBox) {
    setWindowTitle(add ? QStringLiteral("単語の追加") : QStringLiteral("単語の編集"));
    reading_->setObjectName(QStringLiteral("reading"));
    text_->setObjectName(QStringLiteral("text"));
    comment_->setObjectName(QStringLiteral("comment"));
    pos_->setObjectName(QStringLiteral("pos"));
    for (const auto &name : userWordPos()) {
        pos_->addItem(qs(name));
    }
    const QString pos = word.pos.empty() ? QStringLiteral("名詞") : qs(word.pos);
    if (pos_->findText(pos) < 0) {
        pos_->addItem(pos);
    }
    pos_->setCurrentText(pos);

    auto *form = new QFormLayout(this);
    form->addRow(QStringLiteral("読み(&R)"), reading_);
    form->addRow(QStringLiteral("語(&W)"), text_);
    form->addRow(QStringLiteral("品詞(&P)"), pos_);
    form->addRow(QStringLiteral("コメント(&C)"), comment_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &WordDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);
    resize(420, sizeHint().height());
}

void WordDialog::accept() {
    const std::string reading = normalizeUserReading(trimmed(reading_->text()));
    // (Spaces around the word are a part of it.)
    QString typed = text_->text();
    const std::string text = isBlankText(typed.toStdString())
                                 ? std::string()
                                 : typed.replace(QLatin1Char('\t'), QLatin1Char(' ')).toStdString();
    if (reading.empty() || text.empty() || reading[0] == '!' || reading[0] == '#') {
        QMessageBox::information(this, kTitle, QStringLiteral("読みと語を入力してください。"));
        return;
    }
    word_ = {reading, text, pos_->currentText().toStdString(), trimmed(comment_->text())};
    QDialog::accept();
}

bool changeWord(QWidget *parent, const std::string &path, const UserWord &old,
                const UserWord &now) {
    UserDictionary dictionary;
    const auto bytes = readFile(path);
    if (!bytes || !dictionary.assign(*bytes)) {
        QMessageBox::critical(parent, kTitle,
                              QStringLiteral("辞書のファイルを読み込めません。\n") + qs(path));
        return false;
    }
    const bool renamed = now.reading != old.reading || now.text != old.text;
    if (renamed && dictionary.contains(now.reading, now.text)) {
        QMessageBox::information(parent, kTitle,
                                 QStringLiteral("同じ読みと語がもう登録されています。"));
        return false;
    }
    if (dictionary.contains(old.reading, old.text) ? !replaceUserWord(path, old, now)
                                                   : addUserWords(path, {now}) < 0) {
        QMessageBox::critical(parent, kTitle,
                              QStringLiteral("辞書を保存できません。\n") + qs(path));
        return false;
    }
    return true;
}

// Table -----------------------------------------------------------------------

class Table::Model : public QAbstractTableModel {
public:
    Model(const QStringList &headers, QObject *parent)
        : QAbstractTableModel(parent), headers_(headers) {}
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }
    int columnCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(headers_.size());
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
            return {};
        }
        return rows_[static_cast<size_t>(index.row())].value(index.column());
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        return role == Qt::DisplayRole && orientation == Qt::Horizontal
                   ? QVariant(headers_.value(section))
                   : QVariant();
    }
    void fill(std::vector<QStringList> rows) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }

private:
    QStringList headers_;
    std::vector<QStringList> rows_;
};

Table::Table(const QStringList &headers, const char *name, QWidget *parent)
    : search(new QLineEdit), view(new QTableView), model_(new Model(headers, parent)),
      shown_(new QSortFilterProxyModel(parent)) {
    view->setObjectName(QString::fromLatin1(name));
    search->setObjectName(QString::fromLatin1(name) + QStringLiteral("Search"));
    search->setPlaceholderText(QStringLiteral("検索"));
    search->setClearButtonEnabled(true);
    shown_->setSourceModel(model_);
    shown_->setFilterKeyColumn(-1);
    QObject::connect(search, &QLineEdit::textChanged, shown_,
                     &QSortFilterProxyModel::setFilterFixedString);
    view->setModel(shown_);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setAlternatingRowColors(true);
    view->verticalHeader()->hide();
    view->horizontalHeader()->setStretchLastSection(true);
    view->setColumnWidth(0, 180);
    view->setColumnWidth(1, 200);
}

void Table::fill(std::vector<QStringList> rows) { model_->fill(std::move(rows)); }

std::vector<size_t> Table::selected() const {
    std::vector<size_t> rows;
    for (const auto &index : view->selectionModel()->selectedRows()) {
        rows.push_back(static_cast<size_t>(shown_->mapToSource(index).row()));
    }
    return rows;
}

void Table::select(size_t row) {
    const auto index = shown_->mapFromSource(model_->index(static_cast<int>(row), 0));
    if (index.isValid()) {
        view->selectRow(index.row());
        view->scrollTo(index);
    }
}

// SettingsWindow --------------------------------------------------------------

SettingsWindow::SettingsWindow(backup::Paths paths, const DataFiles &files)
    : openText([](const std::string &path) {
          return QDesktopServices::openUrl(QUrl::fromLocalFile(qs(path)));
      }),
      chooseTexts([this] {
          return QFileDialog::getOpenFileNames(
              this, QStringLiteral("自分で書いた文章を選ぶ"), QDir::homePath(),
              QStringLiteral("テキスト (*.txt *.md *.org *.tex *.csv *.tsv *.html);;"
                             "すべてのファイル (*)"));
      }),
      paths_(std::move(paths)), notationFile_(files.notation), azikFile_(files.azik),
      chordsFile_(files.chords), pages_(new QTabWidget) {
    setWindowTitle(kTitle);
    pages_->setObjectName(QStringLiteral("pages"));
    pages_->addTab(wordsPage(), QStringLiteral("ユーザー辞書"));
    pages_->addTab(learnedPage(), QStringLiteral("学習"));
    pages_->addTab(blockedPage(), QStringLiteral("候補に出さない語"));
    pages_->addTab(notationPage(), QStringLiteral("表記"));
    pages_->addTab(romajiPage(), QStringLiteral("ローマ字表"));
    data_ = new DataPage(qs(pathFromUtf8(paths_.userDictionary).parent_path().string()),
                         [] { reloadFcitx(); });
    pages_->addTab(data_, QStringLiteral("データ"));
    usage_ = new UsagePage((pathFromUtf8(paths_.history).parent_path() / "usage.tsv").string(),
                           paths_.settings);
    pages_->addTab(usage_, QStringLiteral("入力の記録"));
    pages_->addTab(backupPage(), QStringLiteral("バックアップ"));
    setCentralWidget(pages_);
    resize(720, 560);
    loadWords(true);
    loadLearned(true);
    loadBlocked(true);
    loadNotation();
    loadRomaji();
    loadChords();
}

// A word may have been added, or text learned, while another window had the
// focus.
void SettingsWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        load();
    }
}

void SettingsWindow::load() {
    loadWords();
    loadLearned();
    loadBlocked();
    loadNotation();
    loadRomaji();
    loadChords();
    data_->load();
    usage_->load();
}

void SettingsWindow::showData() { pages_->setCurrentWidget(data_); }

void SettingsWindow::cannotSave(const std::string &path) {
    QMessageBox::critical(this, kTitle, QStringLiteral("保存できません。\n") + qs(path));
}

namespace {

// The search field and the table, then buttons with the status below.
QWidget *tablePage(Table *table, QLabel *status, std::initializer_list<QPushButton *> buttons) {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(table->search);
    layout->addWidget(table->view, 1);
    auto *row = new QHBoxLayout;
    for (auto *button : buttons) {
        row->addWidget(button);
    }
    row->addStretch(1);
    layout->addLayout(row);
    status->setWordWrap(true);
    layout->addWidget(status);
    return page;
}

} // namespace

// The user's words ------------------------------------------------------------

QWidget *SettingsWindow::wordsPage() {
    wordTable_ = new Table({QStringLiteral("読み"), QStringLiteral("語"), QStringLiteral("品詞"),
                            QStringLiteral("コメント")},
                           "words", this);
    wordStatus_ = new QLabel;
    wordStatus_->setObjectName(QStringLiteral("wordStatus"));
    wordAdd_ = button("wordAdd", QStringLiteral("追加(&A)..."));
    wordEdit_ = button("wordEdit", QStringLiteral("編集(&E)..."));
    wordRemove_ = button("wordRemove", QStringLiteral("削除(&D)"));
    wordImport_ = button("wordImport", QStringLiteral("取り込む(&I)..."));
    auto *open = button("openDictionaries", QStringLiteral("用途別の辞書のフォルダーを開く(&F)"));
    connect(wordAdd_, &QPushButton::clicked, this, [this] { addWord(); });
    connect(wordEdit_, &QPushButton::clicked, this, [this] { editWord(); });
    connect(wordRemove_, &QPushButton::clicked, this, [this] { removeWords(); });
    connect(wordImport_, &QPushButton::clicked, this, [this] { importWords(); });
    connect(open, &QPushButton::clicked, this, [this] { openDictionaries(); });
    connect(wordTable_->view, &QTableView::doubleClicked, this, [this] { editWord(); });
    onSelection(wordTable_, [this] {
        const size_t count = wordTable_->selected().size();
        wordEdit_->setEnabled(count == 1);
        wordRemove_->setEnabled(count > 0);
    });
    return tablePage(wordTable_, wordStatus_,
                     {wordAdd_, wordEdit_, wordRemove_, wordImport_, open});
}

void SettingsWindow::loadWords(bool force) {
    UserDictionary dictionary;
    const auto bytes = readFile(paths_.userDictionary);
    const bool readable = bytes && dictionary.assign(*bytes);
    auto words = dictionary.words();
    if (!force && words == words_ && readable == wordAdd_->isEnabled()) {
        return; // (the selection stays)
    }
    words_ = std::move(words);
    std::vector<QStringList> rows;
    rows.reserve(words_.size());
    for (const auto &word : words_) {
        rows.push_back({qs(word.reading), qs(word.text), qs(word.pos), qs(word.comment)});
    }
    wordTable_->fill(std::move(rows));
    wordAdd_->setEnabled(readable);
    wordImport_->setEnabled(readable);
    wordStatus_->setText(
        readable ? QString::number(words_.size()) +
                       QStringLiteral(" 語。ここでの変更はすぐに保存され、次の変換から使われます。")
                 : QStringLiteral("辞書のファイルを読み込めません（文字コードは UTF-8 か UTF-16 です）: ") +
                       qs(paths_.userDictionary));
}

void SettingsWindow::addWord() {
    WordDialog dialog({}, true, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    changeWord(this, paths_.userDictionary, {}, dialog.word());
    loadWords();
    for (size_t i = 0; i < words_.size(); ++i) {
        if (words_[i].reading == dialog.word().reading && words_[i].text == dialog.word().text) {
            wordTable_->select(i);
        }
    }
}

void SettingsWindow::editWord() {
    const auto rows = wordTable_->selected();
    if (rows.size() != 1) {
        return;
    }
    const UserWord old = words_[rows[0]];
    WordDialog dialog(old, false, this);
    if (dialog.exec() != QDialog::Accepted || dialog.word() == old) {
        return;
    }
    changeWord(this, paths_.userDictionary, old, dialog.word());
    loadWords();
    for (size_t i = 0; i < words_.size(); ++i) {
        if (words_[i].reading == dialog.word().reading && words_[i].text == dialog.word().text) {
            wordTable_->select(i);
        }
    }
}

void SettingsWindow::removeWords() {
    std::vector<UserWord> words;
    for (const size_t row : wordTable_->selected()) {
        words.push_back(words_[row]);
    }
    if (words.empty() ||
        QMessageBox::question(this, kTitle,
                              words.size() == 1
                                  ? QStringLiteral("「") + qs(words[0].text) +
                                        QStringLiteral("」を削除しますか？")
                                  : QString::number(words.size()) +
                                        QStringLiteral(" 語を削除しますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    if (removeUserWords(paths_.userDictionary, words) < 0) {
        cannotSave(paths_.userDictionary);
    }
    loadWords();
}

void SettingsWindow::importWords() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("取り込むファイル（Mozc、Google 日本語入力、MS-IME の書き出し）"),
        QDir::homePath());
    if (path.isEmpty()) {
        return;
    }
    UserDictionary dictionary;
    if (!dictionary.load(path.toStdString()) || dictionary.empty()) {
        QMessageBox::warning(
            this, kTitle,
            QStringLiteral("単語が見つかりません。読み、語、品詞をタブで区切った UTF-8 か UTF-16 の"
                           "ファイルを選んでください。"));
        return;
    }
    const int added = addUserWords(paths_.userDictionary, dictionary.words());
    if (added < 0) {
        cannotSave(paths_.userDictionary);
    }
    loadWords();
    if (added >= 0) {
        wordStatus_->setText(QString::number(added) +
                             QStringLiteral(" 語を取り込みました（登録済みの語を除く）。"));
    }
}

void SettingsWindow::openDictionaries() {
    const fs::path folder = pathFromUtf8(paths_.userDictionary).parent_path() / "dictionaries";
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec || !QDesktopServices::openUrl(QUrl::fromLocalFile(qs(folder.string())))) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("フォルダーを開けません。\n") + qs(folder.string()));
    }
}

// Learning --------------------------------------------------------------------

QWidget *SettingsWindow::learnedPage() {
    learnedTable_ = new Table(
        {QStringLiteral("語"), QStringLiteral("読み"), QStringLiteral("選んだ回数")}, "learned",
        this);
    learnedStatus_ = new QLabel;
    learnedStatus_->setObjectName(QStringLiteral("learnedStatus"));
    forget_ = button("forget", QStringLiteral("選んだものを忘れる(&F)"));
    connect(forget_, &QPushButton::clicked, this, [this] { forget(); });
    onSelection(learnedTable_, [this] { forget_->setEnabled(!learnedTable_->selected().empty()); });
    learnFrom_ = button("learnFrom", QStringLiteral("文章から学ぶ(&T)…"));
    learnFrom_->setToolTip(QStringLiteral(
        "自分で書いた文章（テキストファイル）から、今は違う語に変換される語を探して、"
        "選んだものを覚えます。文章は、このパソコンの外には送りません。"));
    connect(learnFrom_, &QPushButton::clicked, this, [this] { learnFromTexts(); });
    return tablePage(learnedTable_, learnedStatus_, {forget_, learnFrom_});
}

void SettingsWindow::loadLearned(bool force) {
    UserHistory history;
    history.load(paths_.history);
    HistoryChanges::find(paths_.history).apply(history); // (not taken yet)
    auto stats = history.stats(history.size(), static_cast<int64_t>(std::time(nullptr)));
    learnedStatus_->setText(QStringLiteral("学習した候補: %1 件。選んだ回数の合計: %2 回。"
                                           "この 1 週間に選んだ候補: %3 件。")
                                .arg(stats.entries)
                                .arg(stats.choices)
                                .arg(stats.lastWeek));
    if (!force && stats.top == learned_) {
        return;
    }
    learned_ = std::move(stats.top);
    std::vector<QStringList> rows;
    rows.reserve(learned_.size());
    for (const auto &entry : learned_) {
        rows.push_back({qs(entry.text), qs(entry.reading), QString::number(entry.count)});
    }
    learnedTable_->fill(std::move(rows));
}

// (The input method has the history in memory: it is left the changes.)
void SettingsWindow::forget() {
    HistoryChanges changes;
    const auto now = static_cast<int64_t>(std::time(nullptr));
    for (const size_t row : learnedTable_->selected()) {
        const auto &entry = learned_[row];
        changes.forgotten.push_back({entry.reading, entry.text, std::max(now, entry.time)});
    }
    if (changes.forgotten.empty()) {
        return;
    }
    if (!changes.leave(paths_.history)) {
        cannotSave(paths_.history);
    }
    loadLearned();
}

void SettingsWindow::learnFromTexts() {
    const QString program = QStandardPaths::findExecutable(QStringLiteral("aster-cli"));
    if (program.isEmpty()) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("aster-cli が見つかりません。fcitx5-aster の"
                                            "パッケージを確かめてください。"));
        return;
    }
    const QStringList files = chooseTexts();
    if (files.isEmpty()) {
        return;
    }
    // (As the input method converts.)
    QStringList arguments;
    const std::string settings = readFile(paths_.settings).value_or("");
    for (const auto &[key, option] :
         {std::pair("ModelPath", "-m"), std::pair("DictionaryPath", "-d"), std::pair("Threads", "-t"),
          std::pair("BeamWidth", "-b"), std::pair("Notation", "--notation")}) {
        if (const std::string value = confValue(settings, key); !value.empty()) {
            arguments << QString::fromLatin1(option) << qs(value);
        }
    }
    for (const auto &[key, option] : {std::pair("UseGpu", "--gpu"), std::pair("EnableNames", "--names")}) {
        if (confValue(settings, key) == "True") {
            arguments << QString::fromLatin1(option);
        }
    }
    TextWordsDialog dialog(program, arguments << QStringLiteral("--text-words") << files, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    HistoryChanges changes;
    for (const auto &word : dialog.chosen()) {
        changes.learned.push_back(
            {word.reading, word.text, static_cast<int64_t>(std::time(nullptr)), 1, {}});
    }
    if (!changes.leave(paths_.history)) {
        cannotSave(paths_.history);
    }
    loadLearned();
}

// Words never to offer ----------------------------------------------------------

QWidget *SettingsWindow::blockedPage() {
    blockedTable_ =
        new Table({QStringLiteral("読み"), QStringLiteral("語")}, "blocked", this);
    blockedStatus_ = new QLabel;
    blockedStatus_->setObjectName(QStringLiteral("blockedStatus"));
    unblock_ = button("unblock", QStringLiteral("また候補に出す(&U)"));
    connect(unblock_, &QPushButton::clicked, this, [this] { unblock(); });
    onSelection(blockedTable_, [this] { unblock_->setEnabled(!blockedTable_->selected().empty()); });
    return tablePage(blockedTable_, blockedStatus_, {unblock_});
}

void SettingsWindow::loadBlocked(bool force) {
    BlockList list;
    list.setPath(paths_.blocked);
    list.refresh();
    std::vector<BlockList::Entry> entries(list.entries().begin(), list.entries().end());
    if (!force && entries == blocked_) {
        return;
    }
    blocked_ = std::move(entries);
    std::vector<QStringList> rows;
    for (const auto &[reading, text] : blocked_) {
        rows.push_back(
            {reading.empty() ? QStringLiteral("（すべての読み）") : qs(reading), qs(text)});
    }
    blockedTable_->fill(std::move(rows));
    blockedStatus_->setText(
        QString::number(blocked_.size()) +
        QStringLiteral(" 語。変換中に Ctrl+Shift+Delete で候補に出さないようにした語です。"));
}

void SettingsWindow::unblock() {
    std::set<BlockList::Entry> entries;
    for (const size_t row : blockedTable_->selected()) {
        entries.insert(blocked_[row]);
    }
    BlockList list;
    list.setPath(paths_.blocked);
    if (!list.change({}, entries)) {
        cannotSave(paths_.blocked);
    }
    loadBlocked();
}

// Ways to write words ------------------------------------------------------------

QWidget *SettingsWindow::notationPage() {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    if (notationFile_.isEmpty() || !notation_.load(notationFile_.toStdString())) {
        layout->addWidget(note(QStringLiteral("表記の一覧（notation.tsv）が見つかりません。")));
        layout->addStretch(1);
        return page;
    }
    layout->addWidget(note(QStringLiteral(
        "文の途中の語も、選んだ表記を先に出します（元の表記はその次に残ります）。変更はすぐに保存されます。")));
    auto *list = new QWidget;
    auto *form = new QFormLayout(list);
    for (size_t i = 0; i < notation_.groups().size(); ++i) {
        const auto &group = notation_.groups()[i];
        QStringList names;
        auto *combo = new QComboBox;
        combo->setObjectName(QStringLiteral("notation%1").arg(i));
        combo->setFocusPolicy(Qt::StrongFocus);
        combo->installEventFilter(this); // (see eventFilter)
        combo->addItem(QStringLiteral("（決めない）"));
        for (const auto &one : group.forms) {
            combo->addItem(qs(one.name));
            names << qs(one.name);
        }
        connect(combo, &QComboBox::activated, this,
                [this, i](int chosen) { chooseNotation(i, chosen); });
        form->addRow(names.join(QStringLiteral(" / ")), combo);
        notationForms_.push_back(combo);
    }
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);
    return page;
}

void SettingsWindow::loadNotation() {
    notation_.prefer(confValue(readFile(paths_.settings).value_or(""), "Notation"));
    for (size_t i = 0; i < notationForms_.size(); ++i) {
        const auto &preferred = notation_.groups()[i].preferred;
        notationForms_[i]->setCurrentIndex(preferred ? static_cast<int>(*preferred) + 1 : 0);
    }
}

void SettingsWindow::chooseNotation(size_t group, int form) {
    loadNotation(); // (changed elsewhere meanwhile)
    const auto text = readFile(paths_.settings);
    const std::string names = notation_.settingWith(
        group, form > 0 ? std::optional<size_t>(static_cast<size_t>(form) - 1) : std::nullopt);
    if (!text || !writeFile(paths_.settings, withConfValue(*text, "Notation", names))) {
        cannotSave(paths_.settings);
    } else {
        reloadFcitx();
    }
    loadNotation();
}

// The tables of romaji and of chords ---------------------------------------------

QWidget *SettingsWindow::romajiPage() {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(note(QStringLiteral(
        "どのキーでどのかなを打つかを決める表です。選ぶとすぐに切り替わります。")));
    romajiTable_ = new QComboBox;
    romajiTable_->setObjectName(QStringLiteral("romajiTable"));
    romajiEdit_ = button("romajiEdit", QStringLiteral("編集(&E)..."));
    connect(romajiTable_, &QComboBox::activated, this, [this] {
        chooseRomaji(romajiTable_->currentData().toString().toStdString());
    });
    connect(romajiEdit_, &QPushButton::clicked, this, [this] { editRomaji(); });
    auto *row = new QHBoxLayout;
    row->addWidget(romajiTable_, 1);
    row->addWidget(romajiEdit_);
    layout->addLayout(row);
    romajiStatus_ = note(QString());
    romajiStatus_->setObjectName(QStringLiteral("romajiStatus"));
    layout->addWidget(romajiStatus_);
    layout->addSpacing(8);
    layout->addWidget(note(QStringLiteral(
        "標準や AZIK を編集して保存すると、元の表は変えずに「自分の表」を作って切り替えます。\n\n"
        "同時押し入力と、手がずれた入力の補正は、標準の表のときだけ働きます。")));

    layout->addSpacing(16);
    auto *box = new QGroupBox(QStringLiteral("同時押しで入れる語の表"));
    auto *chords = new QVBoxLayout(box);
    chords->addWidget(note(QStringLiteral(
        "D と S を同時に押すと「です」のように、語を 1 回で入れるための表です。"
        "Fcitx5 の設定の「ローマ字のキーを同時に押して入力する」を有効にすると働きます。")));
    chordTable_ = new QComboBox;
    chordTable_->setObjectName(QStringLiteral("chordTable"));
    auto *edit = button("chordEdit", QStringLiteral("自分の表を開く(&O)..."));
    connect(chordTable_, &QComboBox::activated, this, [this] {
        chooseChords(chordTable_->currentData().toString().toStdString());
    });
    connect(edit, &QPushButton::clicked, this, [this] { editChords(); });
    auto *chordRow = new QHBoxLayout;
    chordRow->addWidget(chordTable_, 1);
    chordRow->addWidget(edit);
    chords->addLayout(chordRow);
    chordStatus_ = note(QString());
    chordStatus_->setObjectName(QStringLiteral("chordStatus"));
    chords->addWidget(chordStatus_);
    layout->addWidget(box);
    layout->addStretch(1);
    return page;
}

namespace {

// A file named in the settings, as the input method finds it.
std::string namedPath(const std::string &name) {
    if (name.rfind("~/", 0) == 0) {
        return QDir::homePath().toStdString() + name.substr(1);
    }
    return name.find('/') != std::string::npos
               ? name
               : QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                        QStringLiteral("aster/") + qs(name))
                     .toStdString();
}

} // namespace

std::string SettingsWindow::romajiPath(const std::string &name) const {
    return name == "azik"            ? azikFile_.toStdString()
           : name == kOwnRomajiTable ? paths_.romaji
                                     : namedPath(name);
}

void SettingsWindow::loadRomaji() {
    romajiName_ = confValue(readFile(paths_.settings).value_or(""), "RomajiTable");
    const bool own = RomajiTable::load(paths_.romaji) != nullptr;
    romajiTable_->clear();
    romajiTable_->addItem(QStringLiteral("標準"), QString());
    if (!azikFile_.isEmpty() || romajiName_ == "azik") {
        romajiTable_->addItem(QStringLiteral("AZIK"), QStringLiteral("azik"));
    }
    if (own || romajiName_ == kOwnRomajiTable) {
        romajiTable_->addItem(QStringLiteral("自分の表"), qs(kOwnRomajiTable));
    }
    if (romajiTable_->findData(qs(romajiName_)) < 0) {
        romajiTable_->addItem(qs(romajiName_), qs(romajiName_));
    }
    romajiTable_->setCurrentIndex(romajiTable_->findData(qs(romajiName_)));
    const bool usable = romajiName_.empty() || RomajiTable::load(romajiPath(romajiName_));
    romajiEdit_->setEnabled(usable);
    romajiStatus_->setText(usable ? QString()
                                  : QStringLiteral("この表のファイルを読み込めないので、標準の表を使っています。"));
    romajiStatus_->setVisible(!usable);
}

bool SettingsWindow::chooseTable(const char *key, const std::string &name) {
    const auto text = readFile(paths_.settings);
    const bool saved = text && (confValue(*text, key) == name ||
                                writeFile(paths_.settings, withConfValue(*text, key, name)));
    if (!saved) {
        cannotSave(paths_.settings);
    } else {
        reloadFcitx();
    }
    return saved;
}

bool SettingsWindow::chooseRomaji(const std::string &name) {
    const bool saved = chooseTable("RomajiTable", name);
    loadRomaji();
    return saved;
}

void SettingsWindow::editRomaji() {
    loadRomaji(); // (changed elsewhere meanwhile)
    const std::string name = romajiName_;
    RomajiEditor editor(readFile(azikFile_.toStdString()).value_or(""));
    if (name == "azik" ? !editor.start(RomajiEditor::Base::Azik)
                       : !name.empty() && !editor.open(readFile(romajiPath(name)).value_or(""))) {
        return; // (the button is disabled)
    }
    RomajiDialog dialog(editor, this);
    dialog.save = [&] { return saveRomaji(&dialog, editor, name == kOwnRomajiTable); };
    dialog.exec();
}

bool SettingsWindow::saveRomaji(QWidget *parent, const RomajiEditor &editor, bool own) {
    std::error_code ec;
    const fs::path path = pathFromUtf8(paths_.romaji);
    if (!editor.changed()) { // (never so without a base)
        if (!chooseRomaji(editor.base() == RomajiEditor::Base::Azik ? "azik" : "")) {
            return false;
        }
        if (own) {
            fs::remove(linkTarget(path), ec);
            loadRomaji();
        }
        return true;
    }
    if (!own && fs::exists(path, ec) &&
        QMessageBox::question(parent, kTitle,
                              QStringLiteral("前に作った「自分の表」があります。この表に置き換えますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return false;
    }
    if (!writeFile(paths_.romaji, editor.text())) {
        cannotSave(paths_.romaji);
        return false;
    }
    return chooseRomaji(kOwnRomajiTable);
}

void SettingsWindow::loadChords() {
    const std::string name = confValue(readFile(paths_.settings).value_or(""), "ChordTable");
    std::error_code ec;
    chordTable_->clear();
    chordTable_->addItem(QStringLiteral("使わない"), QString());
    chordTable_->addItem(QStringLiteral("付属の表"), QString::fromLatin1(kStandardChordTable));
    if (name == kOwnChordTable || fs::exists(pathFromUtf8(paths_.chords), ec)) {
        chordTable_->addItem(QStringLiteral("自分の表"), QString::fromLatin1(kOwnChordTable));
    }
    if (chordTable_->findData(qs(name)) < 0) {
        chordTable_->addItem(qs(name), qs(name));
    }
    chordTable_->setCurrentIndex(chordTable_->findData(qs(name)));
    QString status;
    if (!name.empty()) {
        const auto table = ChordTable::load(name == kStandardChordTable ? chordsFile_.toStdString()
                                            : name == kOwnChordTable    ? paths_.chords
                                                                        : namedPath(name));
        status = table ? qs(describeChords(*table))
                       : QStringLiteral("この表のファイルを読み込めないか、使える組が 1 つもありません。");
    }
    chordStatus_->setText(status);
    chordStatus_->setVisible(!status.isEmpty());
}

bool SettingsWindow::chooseChords(const std::string &name) {
    const bool saved = chooseTable("ChordTable", name);
    loadChords();
    return saved;
}

// The user's own table, in a text editor: at first a copy of the one that comes
// with Aster.
void SettingsWindow::editChords() {
    std::error_code ec;
    if (!fs::exists(pathFromUtf8(paths_.chords), ec)) {
        const auto standard = readFile(chordsFile_.toStdString());
        if (!standard || standard->empty() || !writeFile(paths_.chords, *standard)) {
            cannotSave(paths_.chords);
            return;
        }
    }
    if (chooseChords(kOwnChordTable) && !openText(paths_.chords)) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("ファイルを開けません。テキストエディターで開いてください。\n") +
                                 qs(paths_.chords));
    }
}

// Backup ----------------------------------------------------------------------

QWidget *SettingsWindow::backupPage() {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(note(QStringLiteral(
        "設定、ユーザー辞書、用途別の辞書、学習した候補、候補に出さない語、自分の表（ローマ字、同時押し）を、1 つのファイルに保存します。"
        "ほかのパソコンに移すときや、入れ直すときに使えます。\n\n"
        "ファイルは暗号化されません。打った言葉（学習した候補）が入るので、置き場所に注意してください。")));
    auto *save = button("backUp", QStringLiteral("バックアップを保存(&S)..."));
    auto *restore = button("restore", QStringLiteral("バックアップから戻す(&R)..."));
    connect(save, &QPushButton::clicked, this, [this] { backUp(); });
    connect(restore, &QPushButton::clicked, this, [this] { restoreBackup(); });
    auto *row = new QHBoxLayout;
    row->addWidget(save);
    row->addWidget(restore);
    row->addStretch(1);
    layout->addLayout(row);
    layout->addSpacing(16);
    layout->addWidget(note(QStringLiteral(
        "入力方式、変換、キーなどの設定は、Fcitx5 の設定（fcitx5-configtool）の Aster にあります。")));
    layout->addStretch(1);
    return page;
}

void SettingsWindow::backUp() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("バックアップの保存先"),
        QDir::homePath() + QStringLiteral("/aster-backup.txt"));
    if (path.isEmpty()) {
        return;
    }
    switch (backup::save(paths_, path.toStdString())) {
    case backup::Error::None:
        QMessageBox::information(this, kTitle, QStringLiteral("バックアップを保存しました。"));
        break;
    case backup::Error::CannotWrite:
        QMessageBox::critical(this, kTitle, QStringLiteral("ファイルに書き込めません。"));
        break;
    default:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("Aster の設定か辞書のファイルを読み込めません。"));
        break;
    }
}

void SettingsWindow::restoreBackup() {
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("戻すバックアップ"),
                                                      QDir::homePath());
    if (path.isEmpty() ||
        QMessageBox::question(
            this, kTitle,
            QStringLiteral("辞書、学習した候補、候補に出さない語は、今あるものに加えます（消しません）。\n"
                           "設定と、自分の表（ローマ字、同時押し）は、バックアップのものに置き換えます"
                           "（直前のものは、名前の最後に .bak を付けて残します）。\n\n"
                           "バックアップから戻しますか？"),
            QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    backup::Restored done;
    const auto error = backup::restore(paths_, path.toStdString(), &done);
    if (done.settings || done.romaji || done.chords) {
        reloadFcitx();
    }
    load();
    switch (error) {
    case backup::Error::None:
        QMessageBox::information(
            this, kTitle,
            QStringLiteral("バックアップから戻しました。\n加えたもの: ユーザー辞書 %1 語、用途別の辞書 %2 個、"
                           "候補に出さない語 %3 語。学習した候補 %4 件を、今あるものと合わせました。")
                    .arg(done.words)
                    .arg(done.dictionaries)
                    .arg(done.blocked)
                    .arg(done.learned) +
                (done.otherSettings
                     ? QStringLiteral("\n設定は、ほかの OS のものなので使いませんでした。")
                     : QString()));
        break;
    case backup::Error::CannotRead:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("バックアップか、Aster の設定か辞書のファイルを読み込めません。"
                                             "何も変えていません。"));
        break;
    case backup::Error::Damaged:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("ファイルが壊れているか、Aster のバックアップではありません。"
                                             "何も変えていません。"));
        break;
    case backup::Error::Newer:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("新しい版の Aster のバックアップです。Aster を更新してください。"
                                             "何も変えていません。"));
        break;
    case backup::Error::CannotWrite:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("一部のファイルに書き込めませんでした。"));
        break;
    }
}

// The wheel goes through the list, not through the forms of the word under
// the pointer.
bool SettingsWindow::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::Wheel && qobject_cast<QComboBox *>(object)) {
        event->ignore();
        return true;
    }
    return QMainWindow::eventFilter(object, event);
}

} // namespace aster
